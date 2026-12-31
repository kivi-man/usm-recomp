// Saves of the PC version (2005) as saves of this one: a file put into pc_saves/ beside the exe goes into an empty slot
// at the next start. tools/pc_save.py is the same by hand; the format is in NOTES.md, "Saves of the PC version".
//
// - Only before the game runs, and only into a slot with nothing in it. A slot in use is never written.
// - The PC file is only read. What came in is noted in pc_saves/imported.txt by its contents, so it comes in once, even when
//   its slot has been written over since.
// - Progress, place, statistics and the scripts' variables are the PC's; sound, controls and camera those of a save already
//   there, else the game's own at a new game.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "kernel/crypto.h"

#ifdef _WIN32
#include <imgui.h>

namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

constexpr size_t kVars = 0x17C0;  // the scripts' variables, twice: as they are, as a new game has them
constexpr size_t kPcSize = 0x4000, kPcOptions = 0x3C, kPcVars = 0x190;
constexpr size_t kSize = 0x8000, kOptions = 0x48, kVarsAt = 0x1A0, kSigned = 0x7FE0;
constexpr size_t kCity = 0x114;  // in the options: here this version has 4 bytes more, then both the city's name
static_assert(kPcVars + 4 - kPcOptions == kVarsAt - kOptions);

std::string g_notice;  // UTF-8, shown at the start

template <class T> T At(const Bytes& b, size_t at) {
    T v;
    std::memcpy(&v, &b[at], sizeof(v));
    return v;
}
template <class T> void Put(Bytes& b, size_t at, T v) { std::memcpy(&b[at], &v, sizeof(v)); }

std::optional<Bytes> ReadAll(const fs::path& p, size_t size) {
    std::error_code ec;
    if (fs::file_size(p, ec) != size || ec) return {};
    std::ifstream f(p, std::ios::binary);
    Bytes b(size);
    if (!f.read(reinterpret_cast<char*>(b.data()), std::streamsize(size))) return {};
    return b;
}

// XCalculateSignature over the save, with the keys of our kernel (kernel/xboxkrnl.cpp), which are zero
std::array<uint8_t, 20> Signature(const Bytes& b) {
    const uint8_t key[16] = {};
    std::array<uint8_t, 20> s;
    crypto::Hmac(key, sizeof(key), b.data(), kSigned, nullptr, 0, s.data());
    return s;
}
bool Ours(const Bytes& b) { const auto s = Signature(b); return std::equal(s.begin(), s.end(), &b[kSigned]); }
bool Empty(const Bytes& b) { return std::all_of(b.begin(), b.begin() + kSigned, [](uint8_t c) { return c == 0; }); }

// nullptr, or why this is no save of the PC version
const char* WhyNot(const Bytes& b) {
    const auto u = [&](int i) { return At<uint16_t>(b, size_t(i) * 2); };
    if (u(0) < 2005 || u(0) >= 2100 || u(1) < 1 || u(1) > 12 || u(2) < 1 || u(2) > 31 || u(3) > 23 || u(4) > 59 || u(5) > 59) return "no date";
    if (At<uint32_t>(b, 0x10) != kVars) return "another size of the scripts' variables";
    if (At<uint32_t>(b, kPcOptions + 0x1C) != 1000 || At<uint32_t>(b, kPcOptions + 0x20) != 3000 || At<uint32_t>(b, kPcOptions + 0x24) != 7000)
        return "the hero meter's levels are not where they should be";
    if (std::memcmp(&b[kPcOptions + kCity], "ultimate_spiderman", 19)) return "the city's name is not where it should be";
    if (std::any_of(b.begin() + kPcVars + 2 * kVars, b.end(), [](uint8_t c) { return c != 0; })) return "something behind the scripts' variables";
    const float played = At<float>(b, kPcVars);
    if (!(played >= 0 && played < 1e8f) || uint32_t(played) != At<uint32_t>(b, 0xC)) return "the playing time does not agree";
    return nullptr;
}

Bytes Convert(const Bytes& pc, const Bytes* settings) {
    Bytes b(kSize);
    std::copy_n(&pc[0], 0x14, &b[0]);        // date, playing time in seconds, size of the variables
    std::memcpy(&b[0x14], "21:34:50", 8);    // when this version was built
    std::string name;
    for (size_t i = 0x2E; i < 0x39 && pc[i]; i++) name += char(pc[i]);
    name.erase(name.find_last_not_of(' ') + 1);
    if (name.empty() || std::any_of(name.begin(), name.end(), [](char c) { return c < 0x20 || c > 0x7E; })) name = "PLAYER01";
    std::memcpy(&b[0x2E], name.data(), name.size());
    std::memcpy(&b[0x3A], "AV05301W-AV", 11);
    const size_t o = kOptions;
    std::copy_n(&pc[kPcOptions], kCity, &b[o]);
    std::copy(&pc[kPcOptions + kCity], &pc[kPcVars], &b[o + kCity + 4]);
    if (settings) {  // game_setting_vars.h's names: OPT_SCORE_DISPLAY to OPT_CONT_CONFIG, RUN_SENSITIVITY to SHOW_STYLE_SCORE, CAM_INVERTED_X and _Y
        constexpr std::pair<size_t, size_t> kSettings[] = {{0x30, 0x14}, {0x58, 0x07}, {0x6C, 0x02}};
        for (const auto& [at, n] : kSettings) std::copy_n(&(*settings)[o + at], n, &b[o + at]);
    } else {  // as 0x001566D0 sets them for a new game
        Put<uint32_t>(b, o + 0x30, 0x0101), Put<uint32_t>(b, o + 0x34, 1), Put(b, o + 0x38, 1.0f), Put(b, o + 0x3C, 0.6f), Put<uint32_t>(b, o + 0x40, 0);
        Put(b, o + 0x58, 0.7f), Put<uint16_t>(b, o + 0x5C, 0), b[o + 0x5E] = 0, Put<uint16_t>(b, o + 0x6C, 0);
    }
    std::copy_n(&pc[kPcVars], 2 * kVars, &b[kVarsAt]);
    const auto s = Signature(b);
    std::copy(s.begin(), s.end(), &b[kSigned]);
    return b;
}

// the folder with the game's three saves: it is there once the game has saved or made a profile
fs::path Slots(const fs::path& hdd) {
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(hdd / "E" / "UDATA" / "41560035", ec))
        if (fs::exists(e.path() / "AV05301W-AVUltimate Spider-Man0", ec)) return e.path();
    return {};
}
fs::path Slot(const fs::path& in, int i) { return in / ("AV05301W-AVUltimate Spider-Man" + std::to_string(i)); }

// story_moments.txt may remember what an earlier save of that slot had seen (src/retail/story_moments.cpp)
void ForgetMoments(int slot) {
    const fs::path p = app::ExeDir() / (app::Instance() > 1 ? "story_moments-" + std::to_string(app::Instance()) + ".txt" : std::string("story_moments.txt"));
    std::string all;
    if (std::ifstream f(p); f) {
        for (std::string l; std::getline(f, l);)
            if (l.rfind("slot " + std::to_string(slot) + " ", 0) != 0) all += l + "\n";
    } else return;
    std::ofstream(p, std::ios::trunc) << all;
}

std::string Utf8(const fs::path& p) {
    const auto s = p.u8string();
    return {s.begin(), s.end()};
}
}  // namespace

// before the game runs (app::kGame.init)
void ImportPcSaves() {
    std::error_code ec;
    const fs::path from = app::ExeDir() / "pc_saves", list = from / "imported.txt";
    if (!fs::is_directory(from, ec)) return;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(from, ec))
        if (e.is_regular_file(ec) && e.path().filename() != "imported.txt") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::string known;
    if (std::ifstream f(list, std::ios::binary); f) known.assign(std::istreambuf_iterator<char>(f), {});
    const bool tr = app::Get().language == app::kTurkish || app::Get().menu_language == 1;
    const auto say = [&](const std::string& s) { g_notice += (g_notice.empty() ? "" : "\n") + s; };
    const fs::path to = Slots(app::ExeDir() / (app::Instance() > 1 ? "hdd" + std::to_string(app::Instance()) : std::string("hdd")));

    for (const fs::path& p : files) {
        const std::string name = Utf8(p.filename());
        const auto pc = ReadAll(p, kPcSize);
        if (const char* why = pc ? WhyNot(*pc) : "not 16384 bytes") {
            LOGW("pc saves: %s is no save of the PC version: %s", name.c_str(), why);
            say(name + (tr ? ": PC sürümünün kaydı değil" : ": not a save of the PC version"));
            continue;
        }
        const uint8_t key[16] = {};
        uint8_t sum[20];
        crypto::Hmac(key, sizeof(key), pc->data(), pc->size(), nullptr, 0, sum);
        std::string id;
        for (const uint8_t c : sum) id += "0123456789abcdef"[c >> 4], id += "0123456789abcdef"[c & 15];
        if (known.find(id) != std::string::npos) continue;
        if (to.empty()) {
            LOGI("pc saves: %s waits, the game has made no saves yet", name.c_str());
            say(name + (tr ? ": önce oyunda yeni bir profil oluştur, sonra oyunu yeniden başlat" : ": first create a new profile in the game, then start it again"));
            continue;
        }
        int slot = -1;
        std::optional<Bytes> settings;
        uint64_t newest = 0;
        for (int i = 0; i < 3; i++) {
            const auto s = ReadAll(Slot(to, i), kSize);
            if (!s) continue;  // not there or something else: not ours to write
            if (Empty(*s)) {
                if (slot < 0) slot = i;
                continue;
            }
            uint64_t date = 0;
            for (size_t k = 0; k < 6; k++) date = date << 10 | (At<uint16_t>(*s, k * 2) & 0xFFF);
            if (Ours(*s) && date >= newest) newest = date, settings = s;
        }
        if (slot < 0) {
            LOGI("pc saves: %s waits, no slot is empty", name.c_str());
            say(name + (tr ? ": boş kayıt yuvası yok, hiçbir kayda dokunulmadı" : ": no save slot is empty, nothing was changed"));
            continue;
        }
        // whole beside the slot first, then in its place. Noted before that: a file that cannot be noted would come again and again
        const fs::path part = to.parent_path() / "pc_save.tmp";
        const Bytes out = Convert(*pc, settings ? &*settings : nullptr);
        bool ok = false;
        if (std::ofstream f(part, std::ios::binary | std::ios::trunc); f) f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size())), f.close(), ok = bool(f);
        if (ok) {
            std::ofstream f(list, std::ios::binary | std::ios::app);
            f << id << " slot " << slot + 1 << " " << name << "\n";
            f.close(), ok = bool(f);
        }
        if (ok) fs::rename(part, Slot(to, slot), ec), ok = !ec;
        if (!ok) {
            LOGE("pc saves: %s could not be written", name.c_str());
            fs::remove(part, ec);
            say(name + (tr ? ": yazılamadı" : ": could not be written"));
            continue;
        }
        known += id;
        ForgetMoments(slot + 1);
        LOGI("pc saves: %s is in slot %d now", name.c_str(), slot + 1);
        say(name + (tr ? ": PC kaydı " + std::to_string(slot + 1) + ". yuvaya eklendi (Load Saved Game)" : ": the PC save is in slot " + std::to_string(slot + 1) + " now (Load Saved Game)"));
    }
}

// app::kGame.ui: what became of them, for some seconds from the first picture
void DrawPcSaves(double) {
    if (g_notice.empty()) return;
    using clock = std::chrono::steady_clock;
    static const auto from = clock::now();
    const float t = std::chrono::duration<float>(clock::now() - from).count(), solid = std::clamp(std::min(t / 0.4f, 16 - t), 0.0f, 1.0f);
    if (t > 16) {
        g_notice.clear();
        return;
    }
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImFont* font = ImGui::GetFont();
    const float size = screen.y * 0.028f, pad = size * 0.6f;
    const ImVec2 wide = font->CalcTextSizeA(size, 1e6f, screen.x * 0.8f, g_notice.c_str()), at{(screen.x - wide.x) / 2, screen.y * 0.90f - wide.y};
    ImDrawList* d = ImGui::GetForegroundDrawList();
    d->AddRectFilled({at.x - pad, at.y - pad}, {at.x + wide.x + pad, at.y + wide.y + pad}, IM_COL32(0, 0, 0, int(190 * solid)), pad * 0.5f);
    d->AddText(font, size, at, IM_COL32(255, 255, 255, int(255 * solid)), g_notice.c_str(), nullptr, screen.x * 0.8f);
}
#endif
