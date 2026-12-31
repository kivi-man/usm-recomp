#include "app/story_moments.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include <imgui.h>

#include "app/app.h"
#include "core/agent.h"
#include "core/input.h"
#include "gpu/far_city.h"

namespace app::moments {

namespace {

using Clock = std::chrono::steady_clock;

float Smooth(float t) { return t = std::clamp(t, 0.0f, 1.0f), t * t * (3 - 2 * t); }
uint32_t Hash(uint32_t x) {
    x ^= x >> 16, x *= 0x7feb352d, x ^= x >> 15, x *= 0x846ca68b;
    return x ^ x >> 16;
}
float Chance(uint32_t a, uint32_t b = 0) { return float(Hash(a * 7919 + b * 104729 + 17) & 0xFFFFFF) / float(0xFFFFFF); }

// ---- words

struct Card {
    std::atomic<bool> asked{false}, on{false};
    Clock::time_point from;  // the first picture that shows it
    float at() const { return std::chrono::duration<float>(Clock::now() - from).count(); }
};
Card g_opening, g_years;
std::atomic<bool> g_skip{false};
std::atomic<float> g_black{0}, g_tint{0};
std::atomic<uint32_t> g_tint_colour{0x960C08};
ImFont* g_font = nullptr;

constexpr float kOpening = 3.9f, kYears = 6.2f, kSkipped = 0.25f;

struct Glyphs {  // a line of single letters, set apart
    ImFont* font;
    float size, gap;
    float width(const std::string& s) const {
        float w = 0;
        each(s, [&](const char* a, const char* b, float x) { w = x + font->CalcTextSizeA(size, 1e6f, 0, a, b).x; });
        return w;
    }
    template <class F> void each(const std::string& s, F f) const {
        float x = 0;
        for (size_t i = 0; i < s.size();) {
            size_t n = i + 1;
            while (n < s.size() && (uint8_t(s[n]) & 0xC0) == 0x80) n++;
            f(s.data() + i, s.data() + n, x);
            x += font->CalcTextSizeA(size, 1e6f, 0, s.data() + i, s.data() + n).x + gap;
            i = n;
        }
    }
    void draw(ImDrawList* d, float x, float y, const std::string& s, uint32_t c) const {
        each(s, [&](const char* a, const char* b, float at) { d->AddText(font, size, {std::floor(x + at), y}, c, a, b); });
    }
};

uint32_t White(float a) { return IM_COL32(232, 232, 236, int(255 * std::clamp(a, 0.0f, 1.0f))); }

// a line torn in strips, its colours apart. broken 0: as it is
void Torn(ImDrawList* d, const Glyphs& g, float x, float y, const std::string& s, float solid, float broken, uint32_t beat) {
    if (broken <= 0.01f) return g.draw(d, x, y, s, White(solid));
    const float w = g.width(s), h = g.size * 1.15f;
    constexpr int kStrips = 11;
    for (int i = 0; i < kStrips; i++) {
        const float top = y + h * float(i) / kStrips, r = Chance(beat, uint32_t(i));
        if (r < 0.16f * broken) continue;  // gone for now
        const float off = r > 0.45f ? (Chance(beat, uint32_t(i) + 50) - 0.5f) * broken * g.size * 1.5f : 0, apart = broken * g.size * (0.03f + 0.10f * Chance(beat, 99));
        d->PushClipRect({x - w, top}, {x + w * 2, top + h / kStrips + 0.5f}, true);
        g.draw(d, x + off - apart, y, s, IM_COL32(255, 40, 50, int(150 * solid)));
        g.draw(d, x + off + apart, y, s, IM_COL32(40, 200, 255, int(150 * solid)));
        g.draw(d, x + off, y, s, White(solid * (r < 0.3f ? 0.5f : 1.0f)));
        d->PopClipRect();
    }
}

void Opening(ImDrawList* d, ImVec2 screen, float t, float over) {
    const Glyphs g{g_font, screen.y * 0.062f, screen.y * 0.020f};
    const uint32_t beat = uint32_t(t * 26);
    const float turn = std::clamp((t - 1.75f) / 0.75f, 0.0f, 1.0f);  // from one to the other
    float broken = turn > 0 && turn < 1 ? 0.35f + 0.65f * std::sin(turn * 3.14159f) : 0;
    if (t > 2.95f && t < 3.03f) broken = 0.4f;  // once more, as if it had not quite held
    static const std::string kFrom = "EARTH-1610", kTo = "EARTH-45561";
    std::string s = turn < 0.5f ? kFrom : kTo;
    if (turn > 0.12f && turn < 0.9f) {
        if (Chance(beat, 7) < 0.3f) s = turn < 0.5f ? kTo : kFrom;
        for (size_t i = 6; i < s.size(); i++)
            if (Chance(beat, uint32_t(i) + 200) < 0.55f * std::sin(turn * 3.14159f)) s[i] = char('0' + Hash(beat * 31 + uint32_t(i)) % 10);
    }
    const float solid = Smooth((t - 0.35f) / 0.5f) * Smooth((kOpening - 0.35f - t) / 0.35f) * over;
    Torn(d, g, (screen.x - g.width(s)) / 2, screen.y * 0.5f - g.size * 0.6f, s, solid, broken, beat);
}

void Years(ImDrawList* d, ImVec2 screen, float t) {
    const bool tr = Get().language == kTurkish;
    const std::string first = tr ? "2 YIL " : "2 YEARS ", one = tr ? "SONRA" : "LATER", two = tr ? "ÖNCE" : "EARLIER";
    const Glyphs g{g_font, screen.y * 0.056f, screen.y * 0.018f};
    const float start = g.width(first) + g.gap, wide = start + (g.width(one) + g.width(two)) / 2, x = (screen.x - wide) / 2, y = screen.y * 0.5f - g.size * 0.6f;
    const float solid = Smooth((t - 0.5f) / 0.9f) * (t > kYears - 0.55f ? 0 : 1);  // it goes out all at once
    if (solid <= 0) return;
    const uint32_t beat = uint32_t(t * 30);
    const float restless = Smooth((t - 1.7f) / 2.2f);
    // which one it is changes, faster and faster, and both are there in between
    const float phase = 0.9f * std::sin(5.2f * t + 2.4f * std::sin(2.1f * t)) + 0.5f * std::sin(13 * t + 1) * restless;
    float w = std::clamp(0.5f + phase * 0.9f, 0.0f, 1.0f);
    if (t < 1.7f) w = 0;
    w *= std::min(1.0f, restless * 3);
    const float shake = restless * g.size * 0.045f;
    auto off = [&](uint32_t k) { return (Chance(beat, k) - 0.5f) * 2 * shake; };
    g.draw(d, x + off(1) * 0.25f, y, first, White(solid));
    const float broken = restless * (Chance(beat, 5) < 0.35f ? 0.55f : 0.10f);
    if (w < 0.96f) Torn(d, g, x + start + off(2), y + off(3) * 0.5f, one, solid * (1 - w), broken, beat);
    if (w > 0.04f) Torn(d, g, x + start + off(4), y + off(5) * 0.5f, two, solid * w, broken, beat + 77);
}

// ---- sounds

struct Voice {
    Sound s;
    float t, gain;
    uint32_t seed;
    float a = 0, b = 0, c = 0;  // what its filters remember
    int take = -1;              // the recording it plays instead of Sample()
    float speed = 1, pan = 0;
    bool boxed = false;
};
std::mutex g_sound_lock;
std::vector<Voice> g_voices;
float g_level = 1, g_want = 1, g_step = 1;  // the game's own sound; a second's change

// ---- the recordings: "GRV1", how many, then each: kind, rate, samples, 16 bit

struct Take {
    uint32_t kind = 0, rate = 48000;
    std::vector<int16_t> at;
};
constexpr uint32_t kKinds = 9;
int Kind(Sound s) {
    switch (s) {
        case Sound::Heart: return 0;
        case Sound::Creak: return 1;
        case Sound::Crack: return 2;
        case Sound::Soil: return 3;
        case Sound::Burst: return 4;
        case Sound::Thunder: case Sound::Far: return 5;
        case Sound::Fire: return 6;
        case Sound::Sense: return 7;
        case Sound::Line: return 8;
        default: return -1;
    }
}
const std::vector<Take>& Takes() {
    static const std::vector<Take> all = [] {
        std::vector<Take> v;
        auto read = [&](const char* name) {  // all of it or nothing
            std::ifstream f(gpu::far_city::Beside(name), std::ios::binary);
            char head[4] = {};
            uint32_t n = 0;
            const size_t before = v.size();
            if (!f.read(head, 4) || std::memcmp(head, "GRV1", 4) || !f.read(reinterpret_cast<char*>(&n), 4) || n > 200) return;
            for (uint32_t i = 0; i < n; i++) {
                uint32_t h[3];
                if (!f.read(reinterpret_cast<char*>(h), 12) || h[0] >= kKinds || h[1] < 8000 || h[1] > 96000 || !h[2] || h[2] > 3000000) return v.resize(before);
                v.push_back({h[0], h[1], std::vector<int16_t>(h[2])});
                if (!f.read(reinterpret_cast<char*>(v.back().at.data()), std::streamsize(h[2]) * 2)) return v.resize(before);
            }
        };
        read("grave_sounds.bin");
        read("night_sounds.bin");
        return v;
    }();
    return all;
}
int Pick(Sound s, int which, uint32_t seed) {
    static int last[kKinds] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};
    const int kind = Kind(s);
    std::vector<int> of;
    for (size_t i = 0; kind >= 0 && i < Takes().size(); i++)
        if (Takes()[i].kind == uint32_t(kind)) of.push_back(int(i));
    if (of.empty()) return -1;
    if (which >= 0) return last[kind] = of[size_t(which) % of.size()];
    if (of.size() > 1) std::erase(of, last[kind]);
    return last[kind] = of[seed % of.size()];
}

float Lasts(Sound s) {
    switch (s) {
        case Sound::Glitch: return 0.75f;
        case Sound::Heart: return 0.7f;
        case Sound::Creak: return 1.6f;
        case Sound::Crack: return 0.6f;
        case Sound::Soil: return 2.4f;
        case Sound::Burst: return 1.4f;
        case Sound::Door: return 0.8f;
        case Sound::Hum: return 6.6f;
        case Sound::Thunder: case Sound::Far: return 7.0f;
        case Sound::Swell: return 6.0f;
        case Sound::Fire: case Sound::Sense: case Sound::Line: return 0;  // only as recordings
    }
    return 0;
}

float Sample(Voice& v, float dt) {
    const float t = v.t;
    v.seed = v.seed * 1664525 + 1013904223;
    const float n = float(int32_t(v.seed)) / 2147483648.0f, all = Lasts(v.s), end = std::min(1.0f, (all - t) * 20);
    auto low = [&](float& kept, float in, float hz) { return kept += (in - kept) * std::min(1.0f, 6.2832f * hz * dt); };
    auto tone = [&](float hz) { return std::sin(6.28318f * hz * t); };
    switch (v.s) {
        case Sound::Glitch: {  // a poor line: short pieces of buzz and noise
            const uint32_t piece = uint32_t(t * 34);
            if (Chance(piece, 1) < 0.35f) return 0;
            const float hz = 70 + 900 * Chance(piece, 2) * Chance(piece, 3), square = tone(hz) > 0 ? 1.0f : -1.0f;
            return low(v.a, Chance(piece, 4) < 0.5f ? square * 0.5f : n, 3200) * 0.16f * end * std::min(1.0f, t * 30);
        }
        case Sound::Heart: {
            float s = 0;
            for (const float at : {0.0f, 0.27f})
                if (const float u = t - at; u > 0) s += std::sin(6.28318f * (44 * u + 1.1f * (1 - std::exp(-u * 26)))) * std::exp(-u * 13) * std::min(1.0f, u * 160) * (at > 0 ? 0.65f : 1.0f);
            return low(v.a, s, 220) * 0.95f;
        }
        case Sound::Creak: {  // wood under a load: a slow rattle with a tone of its own
            const float speed = 26 + 30 * std::sin(t * 2.3f + float(v.seed % 1)) + 14 * t;
            v.c += speed * dt;
            if (v.c > 1) v.c -= 1, v.a += 0.8f;
            v.a -= v.a * dt * 240, v.b += v.a * dt * 9000 - v.b * dt * 160;
            const float ring = v.a * std::sin(6.28318f * 410 * t) + 0.5f * v.a * std::sin(6.28318f * 730 * t);
            return ring * 0.38f * std::sin(3.14159f * std::min(1.0f, t / all));
        }
        case Sound::Crack: {  // a board that gives way: a few snaps on one another's heels
            float s = 0;
            static constexpr float kAt[] = {0, 0.035f, 0.06f, 0.15f, 0.19f, 0.31f};
            for (int i = 0; i < 6; i++)
                if (const float u = t - kAt[i]; u > 0) s += std::exp(-u * (i == 0 ? 55 : 95)) * (i == 0 ? 1.0f : 0.55f);
            const float body = std::sin(6.28318f * 145 * t) * std::exp(-t * 24) * 0.7f;
            const float bright = low(v.a, n, 3400), dull = low(v.b, bright, 420);
            return ((bright - dull) * s * 1.1f + body) * 0.62f * end;
        }
        case Sound::Soil: case Sound::Burst: {  // grains that run
            const float shape = v.s == Sound::Soil ? std::sin(3.14159f * std::sqrt(t / all)) * (0.55f + 0.45f * Chance(uint32_t(t * 19), 3)) : std::exp(-t * 4.2f) * std::min(1.0f, t * 200);
            if (Chance(uint32_t(v.seed >> 7), 5) < 0.006f) v.c = 1;
            v.c -= v.c * dt * 700;
            const float s = low(v.a, n * 0.5f + n * v.c * 5, 1500), under = low(v.b, s, 160);
            const float thump = v.s == Sound::Burst ? std::sin(6.28318f * 58 * t) * std::exp(-t * 15) * 0.7f : 0;
            return ((s - under) * shape * 0.75f + thump) * end;
        }
        case Sound::Door: {
            const float thump = (tone(66) + 0.5f * tone(97)) * std::exp(-t * 14);
            return (thump * 0.8f + (low(v.a, n, 900)) * std::exp(-t * 38) * 1.2f) * std::min(1.0f, t * 400) * 0.8f;
        }
        case Sound::Thunder: case Sound::Far: {  // the near one tears first; both roll away in uneven swells
            const bool near_by = v.s == Sound::Thunder;
            const uint32_t swell = uint32_t(t * 2.6f);
            const float in = t * 2.6f - float(swell), roll = 0.25f + 0.75f * (Chance(swell, 21) * (1 - Smooth(in)) + Chance(swell + 1, 21) * Smooth(in));
            const float deep = low(v.b, low(v.a, n, near_by ? 190.0f : 110.0f), near_by ? 120.0f : 75.0f);
            const float tear = near_by ? low(v.c, n, 2600) * std::exp(-t * 7) * (0.4f + 0.6f * Chance(uint32_t(t * 60), 22)) * 0.55f : 0;
            return (deep * roll * (near_by ? 6.5f : 6.0f) * std::exp(-t * 0.55f) * Smooth(t / (near_by ? 0.05f : 0.7f)) + tear) * Smooth((all - t) / 1.5f);
        }
        case Sound::Swell: {  // much water, far below: it presses more than it sounds, and heaves
            const float heave = 0.62f + 0.38f * std::sin(6.28318f * 0.31f * t - 1.2f);
            const float deep = low(v.b, low(v.a, n, 95), 60), wash = low(v.c, n, 420) * 0.055f * heave * heave;
            return (deep * 5.2f * heave + (tone(33) + 0.7f * tone(35.1f)) * 0.10f + wash) * Smooth(t / 1.7f) * Smooth((all - t) / 0.4f);
        }
        case Sound::Hum: return (tone(41) + tone(43.3f) + 0.6f * tone(61.7f)) * 0.17f * Smooth(t / 1.2f) * Smooth((all - t) / 0.7f);
        case Sound::Fire: case Sound::Sense: case Sound::Line: return 0;
    }
    return 0;
}

bool Over(const Voice& v) { return v.t >= (v.take < 0 ? Lasts(v.s) : float(Takes()[size_t(v.take)].at.size()) / float(Takes()[size_t(v.take)].rate) / v.speed); }
float Recorded(Voice& v, float dt) {
    const Take& r = Takes()[size_t(v.take)];
    const float at = v.t * v.speed * float(r.rate);
    const size_t i = size_t(at);
    if (i + 1 >= r.at.size()) return 0;
    float x = (float(r.at[i]) + (float(r.at[i + 1]) - float(r.at[i])) * (at - float(i))) / 32768.0f;
    if (v.s == Sound::Far)  // what the way leaves of it
        for (float* k : {&v.a, &v.b}) x = *k += (x - *k) * std::min(1.0f, 6.2832f * 420 * dt);
    return x;
}

// inside the coffin: boards a hand's breadth away take the brightness and throw the rest back at once
struct Coffin {
    float a = 0, b = 0, c = 0;
    std::vector<float> past = std::vector<float>(4096);
    uint32_t at = 0;
    float operator()(float x, float dt) {
        const float k = std::min(1.0f, 6.2832f * 2300 * dt);
        auto back = [&](float ms) { return past[(at - std::min(4000u, uint32_t(ms / 1000 / dt) + 1)) & 4095]; };
        const float near_by = 0.34f * back(1.9f) - 0.28f * back(3.1f) + 0.24f * back(4.6f) + 0.20f * back(6.7f) - 0.16f * back(9.4f) + 0.13f * back(13.1f);
        c += (near_by - c) * std::min(1.0f, 6.2832f * 900 * dt);
        a += (x - a) * k, b += (a - b) * k;
        past[at++ & 4095] = b + c * 0.75f;
        return b + c;
    }
} g_coffin;

// ---- controls

std::atomic<bool> g_hold{false};
std::atomic<uint32_t> g_wait{0};  // controllers that still have a button down from before
std::atomic<float> g_x{0}, g_y{0};
std::atomic<bool> g_press{false};
std::atomic<float> g_slow{0};      // how far the left stick goes at most, 0: as always
std::atomic<bool> g_may{false}, g_yes{false}, g_down{true};
std::atomic<int64_t> g_asked{0};  // when the line about leaving came, ms
int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }
constexpr int64_t kAsks = 3500;

}  // namespace

void StartOpening() {
    if (g_opening.asked.exchange(true)) return;
    g_opening.on = true;
    SetQuiet(0, 0.02f);
}
bool OpeningOn() { return g_opening.on; }
void ShowYears() { g_years.asked = false, g_years.on = true; }
float YearsTime() { return kYears; }
void HideYears() { g_years.on = false; }
void OfferSkip(bool may) {
    if (g_may.exchange(may) != may) g_down = true, g_yes = false, g_asked = 0;  // what is held down from before says nothing
}
bool Skipped() { return g_yes.exchange(false); }
void SetBlack(float how) { g_black = how; }
void SetTint(float how, uint32_t rgb) { g_tint_colour = rgb, g_tint = how; }

void SetQuiet(float level, float seconds) {
    std::lock_guard lock(g_sound_lock);
    g_want = level, g_step = 1 / std::max(0.01f, seconds);
}
void Play(Sound s, float gain, float later, int which, bool boxed, float pan) {
    if (Kind(s) >= 0) Takes();  // read before the lock, the sound's own thread waits for that
    std::lock_guard lock(g_sound_lock);
    if (g_voices.size() >= 40) return;
    Voice v{s, -later, gain, Hash(uint32_t(g_voices.size()) * 77 + uint32_t(Clock::now().time_since_epoch().count())) | 1};
    v.take = Pick(s, which, v.seed >> 8), v.boxed = boxed && v.take >= 0, v.pan = std::clamp(pan, -1.0f, 1.0f);
    if (v.take >= 0 && s != Sound::Heart && s < Sound::Fire)  // never twice the same
        v.speed = 0.94f + 0.12f * Chance(v.seed, 1), v.gain *= 0.9f + 0.2f * Chance(v.seed, 2);
    g_voices.push_back(v);
}
void StopSounds() {
    std::lock_guard lock(g_sound_lock);
    g_voices.clear();
}

void Mix(float* b, uint32_t frames, uint32_t rate) {
    std::lock_guard lock(g_sound_lock);
    const float dt = 1.0f / float(rate);
    if (g_level != 1 || g_want != 1)
        for (uint32_t i = 0; i < frames; i++) {
            g_level += std::clamp(g_want - g_level, -g_step * dt, g_step * dt);
            b[i * 2] *= g_level, b[i * 2 + 1] *= g_level;
        }
    if (!g_voices.empty())
        for (uint32_t i = 0; i < frames; i++) {
            float sum = 0, boxed = 0, side = 0;
            for (Voice& v : g_voices) {
                if (v.t >= 0 && !Over(v)) {
                    const float x = (v.take < 0 ? Sample(v, dt) : Recorded(v, dt)) * v.gain;
                    (v.boxed ? boxed : sum) += x, side += x * v.pan * 0.6f;
                }
                v.t += dt;
            }
            sum += g_coffin(boxed, dt);
            auto full = [](float x) { return 0.9f * std::tanh(x / 0.9f); };  // many at once stay below full
            b[i * 2] += full(sum - side), b[i * 2 + 1] += full(sum + side);
        }
    std::erase_if(g_voices, [](const Voice& v) { return Over(v); });
    // agent knob "momwav" N, each new value: the next 30 seconds, or N of them if that is more, of all sound into agent/moments.raw (stereo floats)
    if (agent::On()) {
        static double done = 0;
        static FILE* f = nullptr;
        static uint32_t left = 0;
        if (agent::Knob("momwav") != done) {
            done = agent::Knob("momwav");
            if (f) fclose(f);
            f = fopen("agent/moments.raw", "wb"), left = rate * uint32_t(std::clamp(done, 30.0, 200.0));
        }
        if (f) {
            fwrite(b, 8, frames, f);
            if (left <= frames) fclose(f), f = nullptr;
            else left -= frames;
        }
    }
}

void HoldControls(bool hold) {
    if (g_hold.exchange(hold) && !hold) g_wait = 0xF;
    if (!hold) g_x = g_y = 0;
}
void SlowWalk(bool on, float most) { g_slow = on ? most : 0; }
void Press(bool a) { g_press = a; }
void SetStick(float x, float y) { g_x = x, g_y = y; }

bool TakesPad(int port, input::Pad& p) {
    const uint32_t bit = 1u << (port & 3);
    bool pressed = p.buttons != 0;
    for (const uint8_t a : p.analog) pressed = pressed || a > 0x20;
    const bool opening = g_opening.on;
    if (opening && pressed) g_skip = true;
    if (opening || g_hold) g_wait.fetch_or(bit);
    else if (!pressed) g_wait.fetch_and(~bit);
    if (g_may && port == 0) {
        const bool down = p.analog[0] > 0x20 || (p.buttons & 0x10);  // A, start
        if (down && !g_down) {
            const int64_t now = Now();
            if (now - g_asked < kAsks) g_yes = true, g_asked = 0;
            else g_asked = now;
        }
        g_down = down;
    }
    if (const float most = g_slow; most > 0 && !g_hold && !opening) {
        const float x = float(p.lx) / 32767, y = float(p.ly) / 32767, l = std::sqrt(x * x + y * y), k = l > most ? most / l : 1;
        p.lx = int16_t(float(p.lx) * k), p.ly = int16_t(float(p.ly) * k);
        p.buttons &= 0x10;  // start
        for (uint8_t& a : p.analog) a = 0;
        return true;
    }
    if (!(g_wait.load() & bit)) return false;
    const bool there = p.connected;
    p = input::Pad{};
    p.connected = there;
    if (g_hold && g_press && port == 0) p.analog[0] = 0xFF;
    if (g_hold && port == 0) p.lx = int16_t(std::clamp(g_x.load(), -1.0f, 1.0f) * 32767), p.ly = int16_t(std::clamp(g_y.load(), -1.0f, 1.0f) * 32767);
    return true;
}

void SetFont(ImFont* f) { g_font = f; }

void Draw() {
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    if (!g_font) g_font = ImGui::GetFont();
    auto cover = [&](uint32_t c) { d->AddRectFilled({0, 0}, screen, c); };
    if (const float t = g_tint; t > 0) {  // the picture only, not the bars about it
        const float aspect = Widescreen() ? 16.0f / 9 : 4.0f / 3, w = std::min(screen.x, screen.y * aspect), h = w / aspect;
        d->AddRectFilled({(screen.x - w) / 2, (screen.y - h) / 2}, {(screen.x + w) / 2, (screen.y + h) / 2}, IM_COL32(g_tint_colour >> 16 & 255, g_tint_colour >> 8 & 255, g_tint_colour & 255, int(255 * std::min(t, 1.0f))));
    }
    if (const float b = g_black; b > 0) cover(IM_COL32(0, 0, 0, int(255 * std::min(b, 1.0f))));
    static bool opening = false, years = false;
    static float skipped = -1;
    if (g_opening.on) {
        if (!opening) opening = true, g_opening.from = Clock::now(), Play(Sound::Glitch, 0.8f, 1.72f), Play(Sound::Glitch, 0.3f, 2.95f);
        const float t = g_opening.at();
        if (skipped < 0 && g_skip && t > 0.15f) skipped = t, StopSounds();
        const float over = skipped < 0 ? 1 : 1 - (t - skipped) / kSkipped;
        cover(IM_COL32(0, 0, 0, int(255 * std::clamp(std::min((kOpening - t) / 0.3f, over * 2), 0.0f, 1.0f))));
        if (over > 0) Opening(d, screen, t, over);
        if (t > kOpening || over <= 0) g_opening.on = false, SetQuiet(1, 0.8f);
    }
    if (g_years.on) {
        if (!g_years.asked.exchange(true)) g_years.from = Clock::now(), years = true;
        const float t = g_years.at();
        cover(IM_COL32(0, 0, 0, 255));
        Years(d, screen, t);
        if (t > kYears) g_years.on = false;
    }
    if (const float left = float(g_asked + kAsks - Now()) / 1000; g_may && left > 0) {
        ImFont* plain = ImGui::GetFont();  // the other has capitals only
        const char* say = Get().language == kTurkish ? "Geçmek için yeniden bas" : "Press again to skip";
        const float size = screen.y * 0.030f, solid = Smooth(left / 0.4f) * Smooth((float(kAsks) / 1000 - left) / 0.2f);
        const ImVec2 wide = plain->CalcTextSizeA(size, 1e6f, 0, say), at{screen.x * 0.94f - wide.x, screen.y * 0.80f};
        d->AddText(plain, size, {at.x + 1.5f, at.y + 1.5f}, IM_COL32(0, 0, 0, int(200 * solid)), say);
        d->AddText(plain, size, at, White(solid * 0.9f), say);
    }
}

}  // namespace app::moments
