// Subtitles for the game's speech, from assets/subtitles.tsv (setting "subtitles"; English, or Turkish with
// app::kTurkish). The game has no words for what is said and no subtitles of its own.
//
// What is heard is read from the sound library's own table each frame, not hooked at each way a line can start: voice
// boxes, scripts, cut scenes and films all end in an nsl source, and a line that is skipped, cut off or paused shows it
// there. Of nsl (src/nsl/nslSource.cpp):
//   0x004ED764 the pool of sources: +0x00 its nodes, +0x10 the first live one, +0x1C a node's size, +0x20 how many,
//     +0x24 mask; a node: +0 the next one, +8 its id, negative at the list's end. id & mask is the place in both tables
//   [0x004ED790] the sources, 0xF8 each: +0x5C where it is (x, y, z), +0x78 how far it is heard, +0xC8 its wave's id,
//     +0xD4 state: 1 waiting, 2 being read, 3 ready, 4 heard, 5 paused; one that is over leaves the list
//   0x004C9608 the wave banks, 0x1C each: +0 id, +4 3 when loaded, +0x18 the bank: +0x40 how many waves, +0x44 the waves
//   a wave (0x28, as in the WAVEBK11 file): +0 its name's hash (h * 33 + c, lower case), +5 bit 0 heard from a place,
//     +0x0C samples, +0x20 samples a second
//   of a source also: +0xD0 its voice (16 bits, -1 none)
//   0x004ED7E8 the voices, 0xE0 each: +0xC3 bit 1 a stream; 0x00507CC8 their Xbox side, 0x6C each: +0x30 the stream
//   0x004B922C the listener's place
// A line's time is that of the samples played (StreamHeard); a sound that is no stream counts while its state is 4.
//
// The file: hash, start, end, sure, English, Turkish, tabs between, seconds from the line's start ("" "" for all of it).
// " / " in a text parts two speakers. Written by tools/subtitles.py.
// Agent knob "sublog 1": every wave that starts and stops, with and without words, "2" each change of a source's state;
// "subtest 1" shows a long line.
// Environment USM_SUBTITLES=path: another file.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "game_texts.h"
#include "kernel/memory.h"

void StringSize(X86Context& ctx, uint8_t* base, uint32_t font, uint32_t text, uint32_t sx, uint32_t sy, float& w, float& h);  // wide_ui.cpp
double StreamHeard(uint32_t obj);  // sdk/runtime/xdk/dsound.cpp
extern bool g_subtitle_string;  // wide_ui.cpp: the string drawn now is no menu's
X86_EXTERN_FUNC(sub_00307070);  // nglListAddString

namespace {

constexpr uint32_t kPool = 0x004ED764, kSources = 0x004ED790, kBanks = 0x004C9608, kListener = 0x004B922C, kVoices = 0x004ED7E8,
                   kStreams = 0x00507CC8;
constexpr uint32_t kComicFont = 0x004E1FE8;
constexpr float kScale = 0.9f, kStep = 19.5f, kBottom = 467, kWidest = 560;  // on the 640x480 grid
constexpr float kNear = 22;        // metres: farther voices are the street's noise, not said to the player
constexpr float kLeast = 1.1f;     // seconds a short line stays to be read, when nothing cut it off
constexpr int kRows = 2, kRowBytes = 160;

struct Cue {
    float from, to;  // to 0: the line's end
    std::string text[2];
};
std::unordered_map<uint32_t, std::vector<Cue>> g_cues;

struct Heard {
    uint32_t wave = 0;
    float t = 0, length = 0, far_ = 0;  // seconds heard, of; metres away
    int rank = 0;                       // 0 the hero and everything without a place, 1 the others
    bool live = false, new_ = true, paused = false, placed = false;
    uint32_t order = 0;
};
std::map<uint32_t, Heard> g_heard;  // by the source's id
uint32_t g_order = 0;

float F(uint8_t* base, uint32_t a) { return X86_MEMF32(a); }
uint32_t Bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

// in the characters of the game's comic font, which has only capitals for some letters: all of them capitals
std::string Encoded(const std::string& utf8, bool turkish) {
    std::string s;
    for (size_t i = 0; i < utf8.size();) {
        uint32_t u = uint8_t(utf8[i++]);
        const int more = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
        if (more) u &= 0x3Fu >> more;
        for (int k = 0; k < more && i < utf8.size(); k++) u = u << 6 | (uint8_t(utf8[i++]) & 0x3F);
        if (u == 0x2026) { s += "..."; continue; }
        if (u == 'i') u = turkish ? 0x130 : 'I';
        else if ((u >= 'a' && u <= 'z') || (u >= 0xE0 && u <= 0xFE && u != 0xF7)) u -= 0x20;
        else if (u == 0x15F || u == 0x11F) u--;
        else if (u == 0x201C || u == 0x201D) u = '"';
        else if (u == 0x2018) u = '\'';
        if (u == 0xC2) u = 'A';  // no such letters in the font
        else if (u == 0xCE) u = turkish ? 0x130 : 'I';
        else if (u == 0xDB) u = 'U';
        else if (u == 0xC9) u = 'E';
        s += char(game_texts::Code(u));
    }
    return s;
}

void Load() {
    static bool done = false;
    if (done) return;
    done = true;
    const char* other = std::getenv("USM_SUBTITLES");  // to try another file
    std::ifstream f(other ? std::filesystem::path(other) : app::ExeDir() / "assets" / "subtitles.tsv", std::ios::binary);
    size_t n = 0;
    for (std::string l; std::getline(f, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        std::vector<std::string> c(1);
        for (char ch : l) {
            if (ch == '\t') c.emplace_back();
            else c.back() += ch;
        }
        if (c.size() < 6 || c[0].size() != 8 || c[0].find_first_not_of("0123456789ABCDEFabcdef") != std::string::npos) continue;
        Cue q{std::strtof(c[1].c_str(), nullptr), std::strtof(c[2].c_str(), nullptr), {Encoded(c[4], false), Encoded(c[5], true)}};
        if (q.text[0].empty() && q.text[1].empty()) continue;
        g_cues[uint32_t(std::strtoul(c[0].c_str(), nullptr, 16))].push_back(std::move(q));
        n++;
    }
    LOGI("subtitles: %zu lines for %zu sounds", n, g_cues.size());
}

uint32_t Wave(uint8_t* base, uint32_t id) {  // 0x003541B0
    const uint32_t bank = kBanks + (id >> 16 & 0x1F) * 0x1C;
    if (X86_MEM32(bank) != (id | 0xFFFF) || X86_MEM32(bank + 4) != 3) return 0;
    const uint32_t b = X86_MEM32(bank + 0x18), at = id & 0xFFFF;
    return b && at <= X86_MEM32(b + 0x40) ? X86_MEM32(b + 0x44) + at * 0x28 : 0;
}

// how far the sound itself has come, by what the mixer took of it: a stream that stutters takes its words along.
// -1: not known (a short sound in memory), the clock counts
double Played(uint8_t* base, uint32_t src) {
    const int32_t v = int16_t(X86_MEM16(src + 0xD0));
    if (v < 0 || v >= int32_t(X86_MEM32(0x004BA334)) || !(X86_MEM8(kVoices + uint32_t(v) * 0xE0 + 0xC3) & 2)) return -1;
    const uint32_t stream = X86_MEM32(kStreams + uint32_t(v) * 0x6C + 0x30);
    return stream ? StreamHeard(stream) : -1;
}

float Between(uint8_t* base, uint32_t a, uint32_t b) {
    float d = 0;
    for (uint32_t i = 0; i < 12; i += 4) d += (F(base, a + i) - F(base, b + i)) * (F(base, a + i) - F(base, b + i));
    return std::sqrt(d);
}

void Listen(uint8_t* base) {
    using clock = std::chrono::steady_clock;
    static clock::time_point last = clock::now();
    const auto now = clock::now();
    const float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    const bool log = agent::On() && agent::Knob("sublog") > 0;
    for (auto& [id, h] : g_heard) h.live = false;

    const uint32_t nodes = X86_MEM32(kPool), size = X86_MEM32(kPool + 0x1C), count = X86_MEM32(kPool + 0x20),
                   mask = X86_MEM32(kPool + 0x24), sources = X86_MEM32(kSources);
    const uint32_t first = X86_MEM32(kPool + 0x10);
    if (nodes && sources && first && count <= 1024) {
        const uint32_t world = X86_MEM32(0x00507490), hero = world ? X86_MEM32(world + 0x230) : 0, po = hero ? X86_MEM32(hero + 0x14) : 0;
        uint32_t id = X86_MEM32(first + 8);
        for (uint32_t guard = 0; int32_t(id) >= 0 && (id & mask) < count && guard < count; guard++) {
            const uint32_t node = nodes + (id & mask) * size, src = sources + (id & mask) * 0xF8;
            if (X86_MEM32(node + 8) != id) break;
            const uint32_t this_id = id, next = X86_MEM32(node);
            id = next ? X86_MEM32(next + 8) : 0xFFFFFFFFu;
            const uint32_t state = X86_MEM8(src + 0xD4), wave = Wave(base, X86_MEM32(src + 0xC8));
            auto it = g_heard.find(this_id);
            if (agent::On() && agent::Knob("sublog") > 1) {
                static std::map<uint32_t, uint32_t> was;
                const uint32_t look = state | X86_MEM8(src + 0xD6) << 8 | X86_MEM8(src + 0xD7) << 16;
                if (was[this_id] != look) agent::Out("sub source %08X wave %08X %08X state %06X voice %04X", this_id, X86_MEM32(src + 0xC8), wave ? X86_MEM32(wave) : 0, look, X86_MEM16(src + 0xD0));
                was[this_id] = look;
            }
            if (!wave || (state != 4 && state != 5)) continue;
            const uint32_t hash = X86_MEM32(wave);
            if (it != g_heard.end() && it->second.wave != hash) g_heard.erase(it), it = g_heard.end();
            if (it == g_heard.end()) {
                if (state != 4 || (!log && !g_cues.count(hash))) continue;
                Heard h;
                h.wave = hash;
                h.order = ++g_order;
                h.placed = X86_MEM8(wave + 5) & 1;
                h.length = float(X86_MEM32(wave + 0x0C)) / float(std::max(1u, X86_MEM32(wave + 0x20) & 0xFFFF));
                it = g_heard.emplace(this_id, h).first;
            } else if (state == 4 && !it->second.paused) {
                it->second.t += dt;
            }
            Heard& h = it->second;
            const bool begins = h.new_;
            h.new_ = false;
            if (const double t = Played(base, src); t >= 0 && state == 4) h.t = float(t);
            h.live = true, h.paused = state == 5;
            h.far_ = h.placed ? Between(base, src + 0x5C, kListener) : 0;
            const float hero_far = h.placed && po ? Between(base, src + 0x5C, X86_MEM32(hero + 0x14) + 48) : 0;
            h.rank = hero_far < 2.5f ? 0 : 1;
            if (log && begins && state == 4) agent::Out("sub start %08X %.2f s placed %d far %.1f hero %.1f reach %.0f words %d", hash, h.length, h.placed, h.far_, hero_far, F(base, src + 0x78), int(g_cues.count(hash)));
        }
    }
    for (auto it = g_heard.begin(); it != g_heard.end();) {
        Heard& h = it->second;
        if (h.live) { ++it; continue; }
        // over: one that ran to its end stays till it can be read, one that was cut off goes at once
        const bool whole = h.t > h.length - 0.35f;
        if (log && h.order) agent::Out("sub stop %08X heard %.2f of %.2f", h.wave, h.t, h.length), h.order = 0;
        h.paused = false;
        h.t += dt;
        if (!whole || h.t > std::max(kLeast, h.length + 0.15f)) it = g_heard.erase(it);
        else ++it;
    }
}

const std::string* Words(const Heard& h) {
    const auto it = g_cues.find(h.wave);
    if (it == g_cues.end() || h.paused || (h.placed && h.rank && h.far_ > kNear)) return nullptr;
    const Cue* found = nullptr;
    for (size_t i = 0; i < it->second.size(); i++) {
        const Cue& c = it->second[i];
        const float to = c.to > 0 ? c.to : std::max(h.length + 0.15f, kLeast);
        if (h.t >= c.from && h.t < to) found = &c;
    }
    if (!found) return nullptr;
    const std::string& s = found->text[app::Get().language == app::kTurkish && !found->text[1].empty()];
    return s.empty() ? nullptr : &s;
}

// a text in rows, no wider than kWidest: as even as they come. " / " parts two speakers: a row each
std::vector<std::string> Rows(X86Context& ctx, uint8_t* base, uint32_t font, uint32_t mem, const std::string& s, float scale, std::vector<float>& widths) {
    auto width = [&](const std::string& t) {
        const size_t n = std::min(t.size(), size_t(kRowBytes - 1));
        std::memcpy(X86_HOST(mem), t.data(), n);
        X86_MEM8(mem + uint32_t(n)) = 0;
        float w = 0, h = 0;
        StringSize(ctx, base, font, mem, Bits(scale), Bits(scale), w, h);
        return w;
    };
    if (const size_t two = s.find(" / "); two != std::string::npos) {
        const std::string a = "- " + s.substr(0, two), b = "- " + s.substr(two + 3);
        widths = {width(a), width(b)};
        return {a, b};
    }
    const float all = s.size() < kRowBytes ? width(s) : 1e9f;
    if (all <= kWidest) {
        widths = {all};
        return {s};
    }
    float best = 1e9f;
    std::vector<std::string> rows;
    for (size_t i = s.find(' '); i != std::string::npos; i = s.find(' ', i + 1)) {
        const std::string a = s.substr(0, i), b = s.substr(i + 1);
        if (a.size() >= kRowBytes || b.size() >= kRowBytes) continue;
        const float wa = width(a), wb = width(b), w = std::max(wa, wb);
        if (w < best) best = w, rows = {a, b}, widths = {wa, wb};
    }
    if (rows.empty()) rows = {s.substr(0, kRowBytes - 1)}, widths = {kWidest};
    return rows;
}

}  // namespace

std::string GameLetters(const std::string& utf8, bool turkish) { return Encoded(utf8, turkish); }  // for others

// at the end of a frame's 2D, over it: game::render_ui (photo_mode.cpp) and the films (below)
void SubtitlesDraw(X86Context& ctx, uint8_t* base) {
    static uint32_t mem = 0;
    Load();
    Listen(base);
    const uint32_t font = X86_MEM32(kComicFont);
    if (!app::Get().subtitles || !font) return;
    // at most two: the hero's and what has no place first, then the nearest; the later one below
    std::vector<std::pair<const Heard*, const std::string*>> say;
    for (const auto& [id, h] : g_heard)
        if (const std::string* s = Words(h)) say.push_back({&h, s});
    std::sort(say.begin(), say.end(), [](const auto& a, const auto& b) {
        return a.first->rank != b.first->rank ? a.first->rank < b.first->rank : a.first->far_ < b.first->far_;
    });
    static const Heard kTest{};
    static const std::string kTestWords = Encoded("ÇĞIİÖŞÜ çğıiöşü: Pijamalı hasta yağız şoföre çabucak güvendi, örümcek ağlarının arasından geçip gitti!", true);
    if (agent::On() && agent::Knob("subtest") > 0) say.assign(1, {&kTest, &kTestWords});
    // two of the street's voices at once are noise
    if (say.size() > 1 && say[1].first->rank && say[0].first->rank) say.resize(1);
    if (say.size() > 2) say.resize(2);
    if (say.size() == 2 && *say[0].second == *say[1].second) say.resize(1);
    if (say.empty()) return;
    std::stable_sort(say.begin(), say.end(), [](const auto& a, const auto& b) { return a.first->order < b.first->order; });
    if (!mem) mem = mem::AllocSystem(kRowBytes * (kRows * 2 + 1));
    if (!mem) return;

    std::vector<std::string> rows;
    std::vector<float> widths;
    std::vector<float> scales;
    struct Laid {
        std::vector<std::string> rows;
        std::vector<float> widths;
        float scale;
    };
    static std::unordered_map<const std::string*, Laid> laid;  // the texts stay where they are: each measured once
    for (const auto& [h, s] : say) {
        auto it = laid.find(s);
        if (it == laid.end()) {
            Laid l{{}, {}, kScale};
            l.rows = Rows(ctx, base, font, mem, *s, l.scale, l.widths);
            if (const float most = *std::max_element(l.widths.begin(), l.widths.end()); most > kWidest) {  // a long one: smaller
                l.scale = std::max(0.6f, kScale * kWidest / most);
                l.rows = Rows(ctx, base, font, mem, *s, l.scale, l.widths);
            }
            it = laid.emplace(s, std::move(l)).first;
        }
        const Laid& l = it->second;
        for (size_t i = 0; i < l.rows.size(); i++) rows.push_back(l.rows[i]), widths.push_back(l.widths[i]), scales.push_back(l.scale);
    }
    const X86Context kept = ctx;
    auto put = [&](uint32_t text, float x, float y, float scale, uint32_t colour) {
        const uint32_t a[] = {0, font, text, Bits(x), Bits(y), Bits(0), colour, Bits(scale), Bits(scale)};
        ctx.esp = (kept.esp - 0x100) & ~15u;
        for (uint32_t i = 0; i < 9; i++) X86_MEM32(ctx.esp + i * 4) = a[i];
        sub_00307070(ctx, base);
        ctx = kept;
    };
    g_subtitle_string = true;
    // the texts must outlive this call: the list is drawn later. One set of rows a frame, two sets in turn
    for (size_t i = 0; i < rows.size() && i < kRows * 2; i++) {
        const uint32_t text = mem + uint32_t(i + 1) * kRowBytes;
        const size_t n = std::min(rows[i].size(), size_t(kRowBytes - 1));
        std::memcpy(X86_HOST(text), rows[i].data(), n);
        X86_MEM8(text + uint32_t(n)) = 0;
        const float x = 320 - widths[i] / 2, y = kBottom - kStep * float(rows.size() - i);
        for (int k = 0; k < 8; k++) {  // the dark edge
            static constexpr float dx[] = {-1.7f, 0, 1.7f, -1.7f, 1.7f, -1.7f, 0, 1.7f}, dy[] = {-1.2f, -1.4f, -1.2f, 0, 0, 1.2f, 1.4f, 1.2f};
            put(text, x + dx[k], y + dy[k], scales[i], 0xFF000000);
        }
        put(text, x, y, scales[i], 0xFFFFFFFF);
    }
    g_subtitle_string = false;
}

X86_EXTERN_FUNC(__imp__sub_001C5BC0);
X86_FUNC(sub_001C5BC0) {  // movie_manager::render
    __imp__sub_001C5BC0(ctx, base);
    SubtitlesDraw(ctx, base);
}
