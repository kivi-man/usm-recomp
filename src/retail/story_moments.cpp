// Five moments round the game's own story, which stays as it is.
//
// - A start: a few words on black over the title's loading (sdk/runtime/app/story_moments.cpp).
// - Once in a playthrough, about the middle of the story, in free roam: the music stops, the sky is red and another
//   Earth hangs in it for some seconds (gpu/story_stage.cpp). Nobody says a word.
// - Once, rather before that: who stands still high over the city has it under water for two seconds (ocean.h), the wave this
//   world remembers and never had. Whoever moves sees nothing.
// - Once, late in it or after it, walking in the street before the Parkers' house: for some seconds it is the night Peter Parker
//   died there in another world. A fire behind him, his neighbours before him, and they see what he does not (night.cpp). It ends
//   before he can look, in the middle of a word.
// - After the story: "Go home", the Parkers' house on the map; down the cellar (basement.cpp), the doors shut, words that
//   will not settle, a grave; then the player stands before the house again. Once in a playthrough.
//
// How far the story is: the script manager's variables, tables [0x005077D8] (in the saves) and [0x005077DC]: how many bytes
// +0, their values +4, +0xC pairs of a name and where its value is, sorted by name, +0x10 how many. All are floats.
// gv_num_current_story is the number of the mission that is next, but not in the order of the story: Reach().
//
// What has been seen is not in the game's saves but in a file of ours beside the program, for each save slot: read with a
// loaded game, forgotten with a new one, written when it is saved and when a moment has been seen.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "app/app.h"
#include "app/photo.h"
#include "app/story_moments.h"
#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "game_texts.h"
#include "gpu/far_city.h"
#include "gpu/night_fire.h"
#include "gpu/painted_suit.h"
#include "gpu/story_stage.h"
#include "gpu/suit_damage.h"
#include "gpu/unmasked.h"
#include "kernel/memory.h"
#include "night.h"
#include "ocean.h"

#ifdef _WIN32

float FrameSeconds();                          // frame_wait.cpp
void EchoFrame(X86Context& ctx, uint8_t* base, uint32_t hero, uint32_t cam, bool quiet);  // echo.cpp
void EchoGone();
void EchoNew();
void EchoLoad(int slot);
void EchoSave(int slot);
float LookAlong(X86Context& ctx, uint8_t* base, const float* from, const float* to);  // web_ropes.cpp
float CellarOpen();                            // basement.cpp: how far the doors are, 0 to 1
bool CellarThere();                            // its room is loaded
bool HouseIn();                                // house.cpp: in the Parkers' rooms, how far their door is open
float HouseOpen();
int CellarZone();                              // 0 in the city
void SuitDamageBack();                         // suit_damage.cpp
void MaskHold(bool off);                       // unmasked.cpp
bool CrowdCarNear(uint8_t* base, const float at[3], float metres);  // crowd.cpp
extern bool g_subtitle_string;                 // wide_ui.cpp
std::string GameLetters(const std::string& utf8, bool turkish);  // subtitles.cpp
void StringSize(X86Context& ctx, uint8_t* base, uint32_t font, uint32_t text, uint32_t sx, uint32_t sy, float& w, float& h);  // wide_ui.cpp

X86_EXTERN_FUNC(sub_00307070);         // nglListAddString
X86_EXTERN_FUNC(__imp__sub_00013D00);  // us_lighting_switch_time_of_day
X86_EXTERN_FUNC(__imp__sub_000F6190);  // aeps::DoSpideySenseEffect(0, the hero, seconds)
X86_EXTERN_FUNC(__imp__sub_000D2050);  // an entity (esi) put at a point (edi), one argument
X86_EXTERN_FUNC(__imp__sub_000ADF80);
X86_EXTERN_FUNC(__imp__sub_000C8200);
X86_EXTERN_FUNC(__imp__sub_001CC250);  // fe_mini_map_dot::fe_mini_map_dot(what kind, ...)
X86_EXTERN_FUNC(__imp__sub_001CE600);  // its place in the map's list given up: the dot in edx, the map in esi

bool StoryEnded(bool now = false);
namespace {

namespace moments = app::moments;
namespace stage = gpu::story_stage;
using moments::Sound;

constexpr uint32_t kWorld = 0x00507490, kGame = 0x00507844, kMissions = 0x00507A78, kCutScenes = 0x00520860, kOverride = 0x00506E40;
constexpr uint32_t kTimeOfDay = 0x004BED70, kMap = 0x004E1FF8, kComicFont = 0x004E1FE8;
constexpr float kPi = 3.14159265f;

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V3 a) { return std::sqrt(Dot(a, a)); }
V3 Unit(V3 a, V3 other = {0, 1, 0}) {
    const float l = Len(a);
    return l > 1e-5f ? a * (1 / l) : other;
}
V3 Mix(V3 a, V3 b, float t) { return a + (b - a) * t; }
V3 Read(uint8_t* base, uint32_t at) { return {X86_MEMF32(at), X86_MEMF32(at + 4), X86_MEMF32(at + 8)}; }
void Write(uint8_t* base, uint32_t at, V3 v) { X86_MEMF32(at) = v.x, X86_MEMF32(at + 4) = v.y, X86_MEMF32(at + 8) = v.z; }

#include "rig.inl"

constexpr V3 kHouse{-1287, 6, -787};             // on the map
constexpr V3 kDoors{-1293.0f, 1, -779.7f};       // before the cellar doors, between two houses
constexpr V3 kBefore{-1268, 1.0f, -775};         // where the player is afterwards: the pavement before the house
constexpr V3 kGrave{-1293, 420, -770};           // over the city, nothing of which reaches there

// ---- what has been seen

enum : uint32_t { kSeenSky = 1, kSeenEnd = 2, kSeenWave = 4, kSeenNight = 8 };
struct Seen {
    uint32_t flags = 0, reach = 0;
};
Seen g_slots[3], g_now;
int g_slot = -1;  // the one this playthrough was loaded from or saved to
bool g_read = false;
bool g_ended = false;  // the end was seen once in any slot: the title's own line stays, whatever becomes of the slot

std::filesystem::path File() { return app::ExeDir() / (app::Instance() > 1 ? "story_moments-" + std::to_string(app::Instance()) + ".txt" : std::string("story_moments.txt")); }  // --instance N has saves of its own, hddN
void ReadFile() {
    if (std::exchange(g_read, true)) return;
    std::ifstream f(File());
    for (std::string l; std::getline(f, l);) {
        int slot = 0;
        unsigned flags = 0, reach = 0;
        if (std::sscanf(l.c_str(), "slot %d seen %u story %u", &slot, &flags, &reach) == 3 && slot >= 1 && slot <= 3) g_slots[slot - 1] = {flags, reach};
        if (l.rfind("ended 1", 0) == 0) g_ended = true;  // not in files of older versions
    }
}
void WriteFile() {
    std::ofstream f(File(), std::ios::trunc);
    f << "# which story moments each save slot has seen (1 the sky, 2 the end, 4 the flood, 8 the night at the house; added up), and how far its story was\n";
    for (int i = 0; i < 3; i++) f << "slot " << i + 1 << " seen " << g_slots[i].flags << " story " << g_slots[i].reach << "\n";
    if (g_ended) f << "ended 1\n";
}
int g_ask = 0;                  // the developer page wants this part
bool g_shown = false;          // it runs for that page: does not count as seen
uint32_t g_shown_flags = 0;
void Keep() {  // this playthrough's into its slot
    if (g_shown) return;
    if (g_slot < 0 || g_slot > 2) return;
    ReadFile();
    if (g_slots[g_slot].flags == g_now.flags && g_slots[g_slot].reach == g_now.reach) return;
    g_slots[g_slot] = g_now;
    WriteFile();
}

// ---- the game's state

uint32_t Variable(uint8_t* base, const char* name) {
    for (const uint32_t table : {0x005077D8u, 0x005077DCu}) {
        const uint32_t t = X86_MEM32(table), list = t ? X86_MEM32(t + 0xC) : 0, n = t ? X86_MEM32(t + 0x10) : 0;
        for (uint32_t i = 0; list && i < n && i < 2000; i++)
            if (const uint32_t s = X86_MEM32(list + i * 8); s && !std::strcmp(reinterpret_cast<const char*>(X86_HOST(s)), name)) return X86_MEM32(list + i * 8 + 4);
    }
    return 0;
}

// how far the story is, 1 to 23, by the number of the mission that is next; 0: that number says nothing (a goal of the city's)
uint32_t Reach(int number) {
    switch (number) {
        case 36: return 3;
        case 30: return 7;
        case 25: return 8;
        case 27: return 10;
        case 28: return 11;
        case 38: return 12;
        case 31: return 15;
        case 32: return 17;
        case 33: return 18;
        case 41: case 42: return 23;
        case 12: case 13: case 14: case 21: return 0;
        default: return number >= 1 && number <= 23 ? uint32_t(number) : 0;
    }
}
constexpr uint32_t kEarly = 5, kMiddle = 11, kLate = 22;  // the red sky's part of the story is from the middle on, the flood's begins earlier

struct State {
    uint32_t hero = 0, cam = 0;
    V3 at, ahead;       // the hero, the way the camera looks
    V3 up, eye;         // the hero's upright, the camera's place
    // Spider-Man in no mission; and no call for help close by; and none for some way
    bool plays = false, open = false, quiet = false, free = false;
    bool done = false;  // the story is over
};
uint32_t Camera(uint8_t* base) {
    const uint32_t game = X86_MEM32(kGame);
    if (const uint32_t c = X86_MEM32(kOverride)) return c;
    return game ? X86_MEM32(game + 0x5C) : 0;
}
// The mission manager's script [+0x40], its name at +8, is there as soon as something could begin close by: a mission
// of the story (s07_..., v09_...), a race, a call for help (pn12_...), which stands somewhere in the city nearly always and
// counts only near it. What runs says so in the scripts' variables; those to fight (2) and the places of calls for help (15, 16) are dots on the map: what kind +0x20, where +0x14.
bool Busy(uint8_t* base, V3 at, float near_by) {
    const uint32_t missions = X86_MEM32(kMissions), script = missions ? X86_MEM32(missions + 0x40) : 0, name = script ? X86_MEM32(script + 8) : 0;
    if (!missions) return true;
    if (name && (X86_MEM8(name) == 's' || X86_MEM8(name) == 'v') && X86_MEM8(name + 1) >= '0' && X86_MEM8(name + 1) <= '9') return true;
    static constexpr const char* kRuns[] = {"g_mission_status", "g_story_active", "g_mission_music_active", "g_torch_race_active", "g_torch_race_running",
        "g_trick_race_running", "g_trick_mission_running", "g_ready_to_race", "g_tour_active", "g_thugs_active", "g_endurance_tracker_active", "gv_arena_active"};
    static uint32_t at_[std::size(kRuns)], tables = 0;
    static int again = 0;
    if (const uint32_t t = X86_MEM32(0x005077D8) + X86_MEM32(0x005077DC); t != tables || --again < 0) {
        tables = t, again = 300;
        for (size_t i = 0; i < std::size(kRuns); i++) at_[i] = Variable(base, kRuns[i]);
    }
    const bool call = name && X86_MEM8(name) == 'p' && X86_MEM8(name + 1) == 'n';
    for (size_t i = 0; i < std::size(kRuns); i++)
        if (at_[i] && X86_MEMF32(at_[i]) != 0 && !(i == 0 && (call || !script))) {
            if (static int n = 0; agent::On() && agent::Knob("momlog") > 2 && n++ % 30 == 0)
                agent::Out("moments busy: %s %.1f, script %s", kRuns[i], X86_MEMF32(at_[i]), name ? reinterpret_cast<const char*>(X86_HOST(name)) : "none");
            return true;
        }
    const uint32_t hud = X86_MEM32(kMap), map = hud ? X86_MEM32(hud + 4) : 0, end = map ? X86_MEM32(map + 0x36C) : 0;
    for (uint32_t p = map ? X86_MEM32(map + 0x368) : 0; p && p < end; p += 4) {
        const uint32_t dot = X86_MEM32(p), kind = dot ? X86_MEM32(dot + 0x20) : 0;
        if (kind != 2 && kind != 15 && kind != 16) continue;
        const V3 there = Read(base, dot + 0x14);
        if (std::hypot(there.x - at.x, there.z - at.z) < near_by) return true;
    }
    return false;
}
State Look(uint8_t* base) {
    State s;
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    s.cam = Camera(base);
    if (!hero || !X86_MEM32(hero + 0x14) || !s.cam || !X86_MEM32(s.cam + 0x14)) return s;
    s.hero = hero;
    s.at = Read(base, X86_MEM32(hero + 0x14) + 0x30);
    s.ahead = Unit(Read(base, X86_MEM32(s.cam + 0x14) + 0x20), {0, 0, 1});
    s.up = Unit(Read(base, X86_MEM32(hero + 0x14) + 0x10)), s.eye = Read(base, X86_MEM32(s.cam + 0x14) + 0x30);
    const uint32_t ai = X86_MEM32(hero + 0x8C);
    const bool plays = ai && X86_MEM32(ai + 0x420) == 1 && !X86_MEM8(kCutScenes + 0xE1) && !X86_MEM8(kCutScenes + 0xE2);
    s.plays = plays, s.open = plays && !Busy(base, s.at, 0), s.quiet = s.open && !Busy(base, s.at, 30), s.free = s.quiet && !Busy(base, s.at, 60);
    static uint32_t tables = 0, story = 0, finished = 0;
    static int again = 0;
    if (const uint32_t t = X86_MEM32(0x005077D8) + X86_MEM32(0x005077DC); t != tables || !story || --again < 0)
        tables = t, story = Variable(base, "gv_num_current_story"), finished = Variable(base, "gv_story_finished"), again = 300;
    int number = story ? int(X86_MEMF32(story)) : 0;
    s.done = finished && X86_MEMF32(finished) != 0;
    if (agent::On()) {
        if (const int n = int(agent::Knob("momstory"))) number = n;
        if (agent::Knob("momdone")) s.done = true;
    }
    if (const uint32_t r = Reach(number)) g_now.reach = r;
    return s;
}

template <class F> void Calling(X86Context& ctx, F f) {  // with a stack of its own, all registers kept
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    f();
    ctx = kept;
}
void SwitchTime(X86Context& ctx, uint8_t* base, uint32_t time) {
    Calling(ctx, [&] {
        ctx.esp -= 4;
        X86_MEM32(ctx.esp + 4) = time, X86_MEM32(ctx.esp) = 0;
        __imp__sub_00013D00(ctx, base);
    });
}
void Put(X86Context& ctx, uint8_t* base, uint32_t who, V3 where) {
    Calling(ctx, [&] {
        const uint32_t at = ctx.esp + 0x40;
        Write(base, at, where);
        ctx.esi = who, ctx.edi = at;
        X86_MEM32(ctx.esp) = 0;
        ctx.esp -= 4;
        X86_MEM32(ctx.esp) = 0;
        __imp__sub_000D2050(ctx, base);
    });
    if (X86_MEM32(X86_MEM32(who) + 0x128) != 0x000ADF80) return;
    Calling(ctx, [&] {  // and at rest
        const uint32_t s = ctx.esp;
        Write(base, s + 0x20, {});
        ctx.ecx = who;
        ctx.esp -= 4;
        X86_MEM32(ctx.esp) = 0;
        __imp__sub_000ADF80(ctx, base);
        if (!ctx.eax) return;
        ctx.esp = s;
        X86_MEM32(s) = s + 0x20;
        ctx.ecx = 0;
        ctx.esp -= 4;
        X86_MEM32(ctx.esp) = 0;
        __imp__sub_000C8200(ctx, base);
    });
}

// ---- where we are in it

enum class Act { None, Sky, Wave, Night, Walk, Shut, Words, Dark, Grave, After, Back };
Act g_part = Act::None;
float g_t = 0;          // seconds in this part
float g_calm = 0;       // seconds of free roam in the right part of the story
float g_clock = 0;
V3 g_to;                // the way to the second Earth
float g_red = 0;        // how much of the red sky there is
bool g_break = false;   // the red sky is to go at once
int g_time_was = -1;    // the time of day, to be put back
float g_home = 0;       // seconds since "Go home" was first there
bool g_goal = false;
uint64_t g_cues = 0;    // sounds of this part that have been played
bool g_drawn = false;   // the game is in play, not paused
stage::Params g_stage;

void Go(Act p) {
    static const char* const kNames[] = {"none", "sky", "wave", "night", "walk", "shut", "words", "dark", "grave", "after", "back"};
    LOGI("story moments: %s", kNames[int(p)]);
    if (agent::On()) agent::Out("moment %s", kNames[int(p)]);
    g_part = p, g_t = 0, g_cues = 0;
    if (p == Act::None && std::exchange(g_shown, false)) g_now.flags = g_shown_flags;
}
bool Ending() { return g_part >= Act::Walk; }
bool Cue(uint32_t n, float at) {
    if (g_t < at || (g_cues >> n & 1)) return false;
    g_cues |= 1ull << n;
    return true;
}

// the red sky: it flickers in, stands, and flickers out
constexpr float kSkyIn = 0.75f, kSkyOut = 6.4f, kSkyEnd = 7.2f;
float Red(float t) {
    if (t < kSkyIn || t > kSkyEnd) return 0;
    static constexpr float kIn[] = {1, 0, 0.7f, 0.15f, 1, 0.8f}, kOut[] = {0.4f, 1, 0, 0.6f, 0, 0.2f};
    if (t < kSkyIn + 0.42f) return kIn[int((t - kSkyIn) / 0.07f)];
    if (t > kSkyOut) return t < kSkyOut + 0.42f ? kOut[int((t - kSkyOut) / 0.07f)] : 0;
    return 1;
}
void StartSky(const State& s) {
    Go(Act::Sky);
    g_break = false;
    const float yaw = std::atan2(s.ahead.x, s.ahead.z) + 0.10f, high = 23 * kPi / 180;
    g_to = {std::sin(yaw) * std::cos(high), std::sin(high), std::cos(yaw) * std::cos(high)};
    moments::SetQuiet(0, 0.10f);
    moments::Play(Sound::Hum, 1, 0.5f);
}
void StopSky(float back) {
    g_red = 0, moments::SetTint(0), moments::StopSounds(), moments::SetQuiet(1, back);
    Go(Act::None);
}

// the flood: the city falls silent, stands under water from one picture to the next, and has never done so
constexpr float kWaveIn = 1.9f, kWaveOut = 4.3f, kWaits = 17, kApart = 600;
float g_still = 0;       // seconds in one place, high up
V3 g_stood;              // that place
float g_since = kApart;  // seconds of play since the last moment: they do not follow on one another's heels
bool g_under = false;    // it is under water now

bool Stands(const State& s) { return s.at.y > 28 && s.up.y > 0.9f && Len(s.at - g_stood) < 0.12f; }
V3 g_walked;             // the night: where he was a picture ago
float g_halt = 0;        // seconds he may not go on, somebody stands there
float g_lift = 0;        // the water a little higher or lower, so that no flat roof lies just at its line: that would be all foam
float Height(const State& s) { return std::clamp(s.at.y * 0.55f, 15.0f, 38.0f); }  // the water: up to ten storeys, well below the roof

// How much of the picture would be water where a street, a park or a low roof is now: lines from the camera through its points, a few
// each frame, begun anew when the camera turns. It comes only once, so it waits for a view worth it
constexpr int kAcross = 18, kDown = 10, kPoints = kAcross * kDown;
constexpr float kEnough = 0.15f;  // a street far below is 0.10, an avenue 0.16, a crossing 0.35: the hero's own roof fills a third
int g_point = 0, g_wet = 0, g_land = 0;
constexpr int kSteps = 20;  // half metres from 4 m under that height to 6 m over it
int g_met[kSteps];          // how many lines end on something so high
float g_part_land = 0, g_good = 0;  // the share that was measured; seconds this view has been good
V3 g_faced;
void Measure(X86Context& ctx, uint8_t* base, const State& s, float dt) {
    if (Len(s.ahead - g_faced) > 0.04f) g_faced = s.ahead, g_point = 0, g_part_land = g_good = 0;
    if (!g_point) g_wet = g_land = 0, std::fill(g_met, g_met + kSteps, 0);
    g_good = g_part_land >= kEnough ? g_good + dt : 0;
    const float level = Height(s);
    if (s.eye.y < level + 6) return void(g_part_land = 0);
    for (int n = 0; n < 9; n++) {
        const int i = g_point % kAcross, k = g_point / kAcross;
        V3 way;
        if (!SeaLine((i + 0.5f) / kAcross, (k + 0.5f) / kDown, &way.x)) return;
        const float l = way.y < -0.02f ? (level - s.eye.y) / way.y : 1e9f;
        if (l < 600) {
            const V3 bed = s.eye + way * (l + (level + 2.4f) / -way.y);  // on to just over the river
            const float d = LookAlong(ctx, base, &s.eye.x, &bed.x), met = d < 0 ? 0 : s.eye.y + way.y * d - level;
            if (d < 0) g_wet++;
            else {
                if (met < 0) g_wet++, g_land++;
                if (const int step = int(std::floor((met + 4) * 2)); step >= 0 && step < kSteps) g_met[step]++;
            }
        }
        if (++g_point < kPoints) continue;
        g_part_land = float(g_land) / kPoints;
        float least = 1e9f;
        for (int o = -6; o <= 6; o++) {  // foam and wet wall reach 2 m up, and what is 1 m under shows through as foam
            float cost = 0.25f * std::abs(o);
            for (int k = 5; k < 12; k++) cost += float(g_met[std::clamp(o + k, 0, kSteps - 1)]);
            if (cost < least) least = cost, g_lift = o * 0.5f;
        }
        if (agent::On() && agent::Knob("momlog")) agent::Out("moments water %.2f of the picture, over land %.2f, lifted by %.1f", float(g_wet) / kPoints, g_part_land, g_lift);
        g_point = 0;
        return;
    }
}
void Flood(const State& s, bool on) {
    if (on == g_under) return;
    g_under = on;
    if (!on) return SeaCalm(), moments::SetTint(0);
    SeaSet(Height(s) + g_lift, 2.2f, true);
    moments::SetTint(0.30f, 0x0E2028);
}
void StopWave(float back) {
    if (g_part != Act::Wave) return;
    if (g_t > kWaveIn + 0.8f) g_now.flags |= kSeenWave, g_since = g_shown ? g_since : 0, Keep();
    Flood({}, false), SeaExpect(false);
    moments::StopSounds(), moments::SetQuiet(1, back);
    g_still = 0;
    Go(Act::None);
}

void Restore(X86Context* ctx, uint8_t* base) {  // whatever we hold, given back
    if (ctx && g_time_was >= 0) SwitchTime(*ctx, base, uint32_t(g_time_was));
    g_time_was = -1, g_stage.flash = 0;
    gpu::suit_damage::Stage(0, 0);
    moments::OfferSkip(false), moments::HoldControls(false);
}

// ---- the night at the house

// the street before it, both pavements; the cellar doors are 20 m off on another side
constexpr float kNightLeft = -1270.6f, kNightRight = -1247, kNightNorth = -803, kNightSouth = -767;
constexpr uint32_t kNightFrom = 17;   // how far the story is: after the great escape, five missions from its end
constexpr float kDark = 0.5f, kThere = 1.0f, kSense = 3.5f, kEnd = 4.65f, kAlong = 0.36f;  // kAlong: how far the stick goes
float g_before = 0;                   // seconds of walking there
V3 g_front;                           // the way to the people
bool g_bare = false, g_dark = false, g_was_open = false;  // asked for by the developer it comes even while something of the game's runs

bool InStreet(V3 at) { return at.x > kNightLeft && at.x < kNightRight && at.z > kNightNorth && at.z < kNightSouth && at.y < 1.7f; }
bool PlanNight(X86Context& ctx, uint8_t* base, const State& s, int least) {
    const float at[3] = {s.at.x, s.at.y, s.at.z}, way[3] = {s.ahead.x, 0, s.ahead.z};
    return NightPlan(ctx, base, at, way, least);
}
void StartNight(const State& s) {
    Go(Act::Night);
    g_front = Unit(V3{s.ahead.x, 0, s.ahead.z}, {0, 0, 1}), g_dark = g_bare = false, g_was_open = s.open;
    moments::SetQuiet(0, 0.03f);
}
// as if a film was cut: nothing fades
void StopNight(X86Context* ctx, uint8_t* base) {
    if (g_part != Act::Night) return;
    if (g_t > 1.6f) g_now.flags |= kSeenNight, g_since = g_shown ? g_since : 0, Keep();
    moments::StopSounds(), moments::SetQuiet(1, 0.02f), moments::SlowWalk(false);
    NightOver(), gpu::night_fire::Expect(false);
    MaskHold(false), gpu::painted_suit::Stage(nullptr), gpu::suit_damage::Stage(0, 0), SuitDamageBack();
    if (ctx && g_time_was >= 0 && X86_MEM32(kTimeOfDay) == 1) SwitchTime(*ctx, base, uint32_t(g_time_was));  // else a mission has set its own
    g_time_was = -1, g_dark = false, g_before = 0;
    Go(Act::None);
}
void Night(X86Context& ctx, uint8_t* base, const State& s) {
    const bool held = agent::On() && agent::Knob("momhold");  // for pictures: it stays at that second, whatever the camera does
    if (held && g_t > float(agent::Knob("momhold"))) g_t = float(agent::Knob("momhold"));
    if (!g_bare && g_t >= kDark - 0.035f) g_bare = true, gpu::painted_suit::Stage(""), MaskHold(true);  // it shows a picture later than the rest
    if (!g_dark && g_t >= kDark) {
        g_dark = true;
        PlanNight(ctx, base, s, 5);  // where he has come to by now
        g_time_was = int(X86_MEM32(kTimeOfDay)), SwitchTime(ctx, base, 1);
        gpu::suit_damage::Stage(0.001f, 0);  // torn, whatever the setting
        moments::Play(Sound::Fire, 1.0f, 0, 0);
    }
    if (g_dark) NightShow(true, g_t >= kThere);
    const float at[3] = {s.at.x, s.at.y, s.at.z}, turned = std::clamp((g_t - kSense - 0.04f) / 0.26f, 0.0f, 1.0f);
    NightStep(base, at, g_t, turned);
    // he walks, slowly, and not through them
    const V3 v = s.at - g_walked;
    g_walked = s.at;
    const bool stops = NightNear(at, &v.x) < 1.9f && Len(V3{v.x, 0, v.z}) > 0.001f;
    g_halt = stops ? 0.25f : std::max(0.0f, g_halt - FrameSeconds());
    moments::SlowWalk(true, g_halt > 0 ? 0.001f : agent::On() && agent::Knob("momalong") ? float(agent::Knob("momalong")) : kAlong);

    static constexpr struct { float at; int line; float gain, pan; } kLines[] = {{1.75f, 0, 1, -0.45f}, {2.25f, 1, 1, 0.40f}, {3.02f, 2, 1, -0.15f}, {kSense + 0.22f, 3, 1, 0.12f}};
    for (uint32_t i = 0; i < std::size(kLines); i++)
        if (Cue(i, kLines[i].at)) moments::Play(Sound::Line, kLines[i].gain, 0, kLines[i].line, false, kLines[i].pan);
    if (Cue(8, kSense)) {
        moments::Play(Sound::Sense, 1, 0, 0);
        Calling(ctx, [&] {
            ctx.ecx = 0, ctx.edx = s.hero;
            X86_MEMF32(ctx.esp) = 1.0f;
            ctx.esp -= 4;
            X86_MEM32(ctx.esp) = 0;
            __imp__sub_000F6190(ctx, base);
        });
    }
    // nobody ever sees what is there: it is over before the camera comes round
    const V3 look = Unit(V3{s.ahead.x, 0, s.ahead.z}, g_front);
    const bool round = Dot(look, g_front) < -0.17f;
    if (!held && (g_t >= kEnd || round || !s.plays || (g_was_open && !s.open) || app::photo::On() || s.at.y > 3 || CellarZone())) StopNight(&ctx, base);
}

// ---- the walk down

void Walk(uint8_t* base, const State& s) {
    const V3 goal = s.at.z > -780.7f && std::fabs(s.at.x - kDoors.x) > 0.5f ? kDoors : V3{-1293.0f, 0, -786.9f};
    const V3 way{goal.x - s.at.x, 0, goal.z - s.at.z}, front = Unit(V3{s.ahead.x, 0, s.ahead.z}, {0, 0, 1}), right{front.z, 0, -front.x};
    const V3 d = Unit(way) * std::min(0.62f, Len(way) * 0.8f);
    const bool wait = s.at.z > -781.5f && goal.z < -785 && CellarOpen() < 0.9f;  // the doors first
    moments::SetStick(wait ? 0 : Dot(d, right), wait ? 0 : Dot(d, front));
}

// ---- the grave: the body, about kGrave, facing +z; g_t its seconds. They come out in tries: each takes them a little
// farther, then the earth has them back in part, and they rest on what holds, shaking.

struct Key {
    float t, v;
};
template <size_t N> float At(const Key (&k)[N], float t) {
    if (t <= k[0].t) return k[0].v;
    for (size_t i = 1; i < N; i++)
        if (t < k[i].t) return Lerp(k[i - 1].v, k[i].v, Smooth((t - k[i - 1].t) / (k[i].t - k[i - 1].t)));
    return k[N - 1].v;
}

constexpr float kLast = 48.5f, kTurn = 50.5f, kPages = 53.6f, kEach = 5.7f, kOver = 0.9f, kNight = kPages + 3 * kEach - kOver;  // the last pose; the head turns; the newspapers, each so long with the way to the next; black
//                                rest                     try, slip                             try, slip                             a small one
constexpr Key kHigh[] = {{9, -0.86f}, {11, -0.80f}, {14, -0.80f}, {16.2f, -0.66f}, {17.0f, -0.77f}, {20.2f, -0.76f}, {22.9f, -0.47f}, {23.7f, -0.60f}, {26.2f, -0.58f}, {28.8f, -0.43f}, {29.7f, -0.50f},
                         {32.4f, -0.48f}, {35.0f, -0.16f}, {35.9f, -0.31f}, {39.0f, -0.29f}, {41.8f, 0.05f}, {42.7f, -0.02f}, {45.2f, 0.02f}, {47.6f, 0.27f}, {48.6f, 0.23f}};
constexpr Key kBackward[] = {{30, -0.10f}, {35, -0.20f}, {41.8f, -0.36f}, {45.2f, -0.40f}, {47.6f, -0.55f}};
constexpr Key kLean[] = {{14, 0.05f}, {16.2f, 0.10f}, {22.9f, 0.18f}, {23.7f, 0.30f}, {32.4f, 0.32f}, {35.0f, 0.62f}, {35.9f, 0.78f}, {39.0f, 0.74f}, {41.8f, 0.92f}, {42.7f, 1.10f}, {45.2f, 1.08f}, {47.6f, 1.36f}};
// against the chest: under 0 thrown back
constexpr Key kHeadBack[] = {{14, 0.35f}, {15.4f, -0.30f}, {17.2f, 0.30f}, {20.4f, 0.35f}, {22.0f, -0.55f}, {23.0f, -0.50f}, {24.2f, 0.62f}, {26.4f, 0.55f}, {28.4f, -0.35f}, {30.0f, 0.55f}, {32.6f, 0.60f}, {34.0f, -0.55f},
                             {35.2f, -0.45f}, {36.6f, 0.45f}, {39.2f, 0.40f}, {40.8f, -0.75f}, {41.9f, -0.65f}, {43.6f, 0.05f}, {45.4f, 0.0f}, {47.2f, -0.85f}, {48.8f, -0.62f}, {kTurn, -0.64f}, {kTurn + 2.4f, -0.92f}};
constexpr Key kHeadTurn[] = {{20, 0}, {22.6f, 0.25f}, {24.2f, -0.12f}, {32.6f, -0.1f}, {34.4f, 0.2f}, {36.6f, -0.18f}, {40.8f, 0.12f}, {43.6f, -0.12f}, {kTurn, -0.10f}, {kTurn + 2.4f, -0.85f}};
constexpr Key kTilt[] = {{14, 0}, {16.2f, 0.12f}, {17, -0.05f}, {22.9f, 0.16f}, {23.7f, 0.05f}, {28.8f, -0.18f}, {30, 0.02f}, {35, 0.12f}, {35.9f, -0.10f}, {39, -0.06f}, {41.8f, 0.14f}, {42.7f, -0.10f}, {47, -0.10f}};
constexpr Key kEffort[] = {{8.6f, 0}, {9.2f, 0.6f}, {10.5f, 0.2f}, {14, 0.2f}, {14.8f, 1}, {16.4f, 1}, {17.3f, 0.35f}, {20.2f, 0.25f}, {21, 1}, {23, 1}, {24, 0.45f}, {26.2f, 0.3f}, {27, 1}, {29, 0.9f}, {30, 0.4f}, {32.4f, 0.4f},
                           {33.2f, 1}, {35.2f, 1}, {36.4f, 0.55f}, {39, 0.4f}, {39.8f, 1}, {42, 1}, {43.5f, 0.6f}, {45.2f, 0.6f}, {46, 0.9f}, {47.2f, 0.5f}, {49.5f, 0.22f}};
// how open the ground is: it does not close behind them
constexpr Key kOpen[] = {{13.6f, 0}, {16.2f, 0.12f}, {20.4f, 0.13f}, {22.9f, 0.40f}, {26.4f, 0.42f}, {28.8f, 0.52f}, {32.6f, 0.54f}, {35.0f, 0.74f}, {39.2f, 0.76f}, {41.8f, 1}};
// the hands: x and z on the ground, how high over it, 0 up and 1 flat, how the fingers are closed
constexpr Key kRx[] = {{11, 0.20f}, {19.0f, 0.20f}, {20.0f, 0.17f}, {26.4f, 0.17f}, {27.2f, 0.28f}, {31.0f, 0.28f}, {31.9f, 0.46f}, {39.0f, 0.46f}, {39.9f, 0.48f}};
constexpr Key kRz[] = {{10.6f, 0.05f}, {11.6f, 0.23f}, {12.0f, 0.23f}, {12.9f, 0.13f}, {13.3f, 0.25f}, {14.2f, 0.23f}, {16.2f, 0.21f}, {16.9f, 0.12f}, {19.0f, 0.13f}, {19.9f, 0.36f}, {20.8f, 0.34f}, {22.9f, 0.30f}, {23.6f, 0.18f},
                       {26.4f, 0.18f}, {27.2f, 0.32f}, {29.7f, 0.27f}, {31.0f, 0.27f}, {31.9f, 0.14f}, {35.0f, 0.12f}, {35.8f, 0.06f}, {39.0f, 0.06f}, {39.9f, 0.21f}};
constexpr Key kRh[] = {{3.2f, -0.55f}, {5.4f, -0.03f}, {6.4f, 0.0f}, {7.0f, -0.02f}, {7.6f, -0.17f}, {8.6f, -0.16f}, {9.3f, 0.06f}, {10.6f, 0.10f}, {11.2f, 0.13f}, {11.6f, 0}, {12.9f, 0}, {13.1f, 0.05f}, {13.35f, 0}, {19.0f, 0},
                       {19.5f, 0.12f}, {19.9f, 0}, {26.4f, 0}, {26.8f, 0.08f}, {27.2f, 0}, {31.0f, 0}, {31.45f, 0.10f}, {31.9f, 0}, {39.0f, 0}, {39.45f, 0.10f}, {39.9f, 0}};
constexpr Key kRf[] = {{10.7f, 0}, {11.6f, 1}};
constexpr Key kRc[] = {{4.4f, 0.75f}, {5.6f, 0.15f}, {6.9f, 0.55f}, {7.5f, 0.85f}, {8.8f, 0.8f}, {9.6f, 0.05f}, {11.5f, 0.02f}, {12.6f, 0.62f}, {13.1f, 0.15f}, {14.4f, 0.60f}, {16.9f, 0.70f}, {19.2f, 0.30f}, {19.8f, 0.0f}, {21.0f, 0.55f}, {23.6f, 0.68f},
                       {26.5f, 0.3f}, {27.1f, 0.02f}, {28.0f, 0.55f}, {31.2f, 0.3f}, {31.8f, 0.05f}, {33.4f, 0.40f}, {39.3f, 0.3f}, {40, 0.05f}, {41, 0.34f}};
constexpr Key kLx[] = {{28.6f, -0.25f}, {29.4f, -0.36f}, {42.5f, -0.36f}, {43.4f, -0.27f}};
constexpr Key kLz[] = {{28.6f, 0.0f}, {29.4f, 0.20f}, {35.0f, 0.16f}, {35.8f, 0.09f}, {42.5f, 0.09f}, {43.4f, 0.44f}, {45.4f, 0.44f}, {47.4f, 0.36f}};
constexpr Key kLh[] = {{25.4f, -0.60f}, {27.2f, -0.22f}, {27.7f, -0.22f}, {28.6f, 0.10f}, {29.0f, 0.13f}, {29.4f, 0}, {42.5f, 0}, {43.0f, 0.12f}, {43.4f, 0}};
constexpr Key kLf[] = {{28.7f, 0}, {29.3f, 1}};
constexpr Key kLc[] = {{27.4f, 0.8f}, {28.3f, 0.05f}, {29.3f, 0.03f}, {30.6f, 0.45f}, {33.2f, 0.45f}, {35.8f, 0.66f}, {42.4f, 0.4f}, {42.9f, 0.0f}, {44.6f, 0.05f}, {46.0f, 0.40f}, {48.0f, 0.22f}};

// lightning: when, how bright, where to the right of the stone, its shape, how long till it is heard
struct Strike {
    float at, bright, where, shape, later;
};
constexpr Strike kStrikes[] = {{2.6f, 0.45f, 0.55f, 1, 2.6f}, {9.3f, 0.8f, -0.45f, 2, 1.7f}, {16.0f, 0.5f, 0.40f, 3, 2.4f}, {22.6f, 1.0f, 0.42f, 4, 1.1f}, {30.6f, 0.5f, -0.62f, 5, 2.2f},
                               {35.0f, 0.85f, 0.60f, 6, 1.5f}, {41.6f, 1.1f, -0.40f, 7, 0.9f}, {kLast - 0.6f, 1.25f, 0.44f, 8, 0.55f}, {kTurn + 0.6f, 0.8f, -0.42f, 12, 1.6f}, {kPages, 1.1f, 0.3f, 9, 1.0f}, {kPages + kEach - 0.6f, 0.7f, 0.3f, 10, 1.4f}, {kPages + 2 * kEach - 0.6f, 0.9f, 0.3f, 11, 0.8f}};
void Lightning() {
    g_stage.flash = 0;
    for (const Strike& s : kStrikes) {
        const float u = g_t - s.at;
        if (u < 0 || u > 1.6f) continue;
        // it flickers: three strokes down the same way
        float f = std::exp(-u * 13);
        if (u > 0.13f) f = std::max(f, 0.85f * std::exp(-(u - 0.13f) * 11));
        if (u > 0.34f) f = std::max(f, 0.60f * std::exp(-(u - 0.34f) * 4.2f));
        g_stage.flash = s.bright * f, g_stage.bolt[0] = s.where, g_stage.bolt[1] = s.shape;
    }
}

void PoseGrave(Rig& g) {
    const float t = g_t, effort = At(kEffort, t);
    // muscles at their end shake; between the tries the whole back breathes
    auto shake = [&](float seed) { return effort * (0.55f * std::sin(t * 41 + seed) + 0.45f * std::sin(t * 57.3f + seed * 2.3f)) * (0.6f + 0.4f * std::sin(t * 5.1f + seed)); };
    const float breath = std::sin(t * 6.2832f / 1.75f), rest = t < 16 ? 0 : 1 - 0.6f * effort;
    const Axes a{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const V3 hips = kGrave + V3{0.05f * At(kTilt, t) + 0.003f * shake(1), At(kHigh, t) + 0.004f * shake(2) + 0.006f * breath * rest, At(kBackward, t)};
    const float lean = At(kLean, t) + 0.030f * breath * rest + 0.012f * shake(3), roll = At(kTilt, t) + 0.010f * shake(4);
    const Axes pelvis = a.turned(lean * 0.65f, roll * 0.4f, 0), top = a.turned(lean, roll, -0.5f * roll);
    const float head = At(kHeadBack, t) + 0.05f * breath * rest + 0.02f * shake(5);
    // the shoulders go up round the neck
    const float hunch = Smooth((t - 21) / 2) * (0.58f + 0.12f * effort) + 0.05f * breath * rest, up0 = Smooth((t - 25.5f) / 2.5f), up1 = Smooth((t - 3) / 2) * (1 - 0.6f * Smooth((t - 20) / 3));
    g.trunk(hips, pelvis, top, a.turned(lean + head, 0.7f * roll, At(kHeadTurn, t)), std::max(hunch, 0.5f * up0 * (1 - Smooth((t - 29) / 2))), std::max(hunch, 0.55f * up1));
    if (const float hangs = Smooth((t - 44) / 3); hangs > 0) {  // the head hangs between the shoulders, not over them
        const Axes face = a.turned(lean + head, 0.7f * roll, At(kHeadTurn, t)), neck = top.turned(Lerp(0.1f, 1.0f, hangs), 0, 0.3f * At(kHeadTurn, t));
        g.put(g.of(Neck), neck.trunk()), g.put(g.of(Head), face.trunk());
        for (int k = 0; k < 2; k++) g.shoulder(k, Lerp(hunch, 0.15f, hangs), -0.75f * hangs);
    }
    for (int k = 0; k < 2; k++) {
        const float s = k ? 1.0f : -1.0f;
        const float x = k ? At(kRx, t) : At(kLx, t), z = k ? At(kRz, t) : At(kLz, t), h = k ? At(kRh, t) : At(kLh, t), flat = k ? At(kRf, t) : At(kLf, t);
        // before it holds, it feels about
        const float loose = (k ? Smooth((t - 9) / 1) * (1 - Smooth((t - 11) / 0.5f)) : Smooth((t - 28) / 0.5f) * (1 - Smooth((t - 29) / 0.3f))), feels = k && t < 7.4f ? 0.35f : 0;
        const V3 way{(loose * 0.05f + feels * 0.03f) * std::sin(t * 3.3f), feels * 0.02f * std::sin(t * 4.7f), loose * 0.04f * std::sin(t * 2.3f + 1)};
        V3 wrist = kGrave + V3{x, stage::Ground(g_stage, x, z) + Lerp(0, 0.055f, flat) + h, z} + way + V3{shake(6 + s), 0.5f * shake(8 + s), shake(9 + s)} * 0.003f;
        // no farther than the arm goes: rather nearer on the ground than in the air
        const V3 from = g.pos(Upper, k);
        const float all = (Len(g.t[g.of(Fore, k)]) + Len(g.t[g.of(Hand, k)])) * 0.985f, high = wrist.y - from.y, flat_way = std::hypot(wrist.x - from.x, wrist.z - from.z);
        if (std::hypot(high, flat_way) > all) {
            const float can = std::sqrt(std::max(0.0f, all * all - high * high)), w = flat_way > 1e-3f ? std::min(1.0f, can / flat_way) : 1;
            wrist.x = from.x + (wrist.x - from.x) * w, wrist.z = from.z + (wrist.z - from.z) * w;
            if (std::fabs(high) > all) wrist.y = from.y + std::copysign(all, high);
        }
        // the elbow: out and back, up when the arm has weight on it
        g.arm(k, wrist, V3{s * 0.95f, Lerp(0.05f, 0.75f, flat), -0.55f});
        const float last = Smooth((t - 45) / 2), aside = k ? Smooth((t - 31) / 1) : 0;
        const V3 down = k ? V3{0.10f + 0.75f * aside, -0.20f, 1 - 0.45f * aside} : V3{-0.22f, Lerp(-0.16f, 0.10f, last), 1};
        const float wave = loose * 0.3f * std::sin(t * 2.9f);
        g.hand(k, Unit(Mix(V3{0.12f * s + wave, 1, 0.12f}, down, flat)), Unit(Mix(V3{-0.2f * s, 0.05f, 1}, V3{0, -1, -0.15f}, flat)));
        const float curl = std::clamp((k ? At(kRc, t) : At(kLc, t)) + 0.03f * shake(11 + s) + feels * 0.35f * std::sin(t * 6 + s), 0.0f, 1.0f);
        g.fingers(k, curl, curl * 0.9f + 0.03f, curl * 0.6f);
        const float spread = (1 - curl) * 0.17f;
        for (int f = 1; f < 5; f++)
            if (const int i = g.of(Finger + f * 3, k); i >= 0) {
                const float turn = (float(f) - 2.5f) * spread * (k ? -1.0f : 1.0f), c = std::cos(turn), n = std::sin(turn);
                g.l[i] = Times(g.l[i], M3{{c, n, 0}, {-n, c, 0}, {0, 0, 1}});
            }
    }
    // the legs stay in the earth: straight down, however far the back leans
    const Axes below = a.turned(0.12f * lean, 0, 0);
    g.hang(0, below, 0, 0.06f, 0.10f), g.hang(1, below, 0, 0.06f, 0.14f);
    g.finish();
    // where mud falls from
    const V3 drip[3] = {g.pos(Head) - kGrave + top.f * 0.06f, g.pos(Upper, 0) - kGrave, g.pos(Upper, 1) - kGrave};
    for (int i = 0; i < 3; i++) g_stage.drip[i][0] = drip[i].x, g_stage.drip[i][1] = drip[i].y, g_stage.drip[i][2] = drip[i].z;
    if (static double told = 0; agent::On() && agent::Knob("mombody") != told) {
        told = agent::Knob("mombody");
        auto say = [&](const char* n, V3 p) { agent::Out("moments body %s %.2f %.2f %.2f", n, p.x - kGrave.x, p.y - kGrave.y, p.z - kGrave.z); };
        say("hips", hips), say("head", g.pos(Head)), say("shoulders", g.pos(Upper, 0)), say("shoulder r", g.pos(Upper, 1)), say("hand l", g.pos(Hand, 0)), say("hand r", g.pos(Hand, 1)), say("knee", g.pos(Calf, 1)), say("foot", g.pos(Foot, 1));
        for (int k = 0; k < 2; k++)  // how far under the ground they are
            for (const int part : {Thigh, Calf, Foot, Toe}) {
                const V3 v = g.pos(part, k) - kGrave;
                agent::Out("moments under %.2f %d %d %.2f", t, k, part, stage::Ground(g_stage, v.x, v.z) - v.y);
            }
    }
}

struct Shot {
    V3 eye, look;
    float fov;
};
Shot GraveShot() {
    if (g_t >= kPages) {  // over each front page in turn, as somebody bent over it reads: a little nearer and down it meanwhile
        const float t = g_t - kPages;
        const int i = std::clamp(int(t / kEach), 0, 2);
        const float go = i < 2 ? Smooth((t - float(i + 1) * kEach + kOver) / kOver) : 0;
        auto over = [&](int page) {
            const float u = Smooth((t - float(page) * kEach + kOver) / kEach), turn = stage::kPapers[page][2] * 0.8f;
            const V3 up{-std::sin(turn), 0, -std::cos(turn)}, mid = kGrave + V3{stage::kPapers[page][0], 0.05f, stage::kPapers[page][1]} - up * Lerp(0.003f, 0.008f, u);
            return Shot{mid + V3{0, 0.29f * Lerp(1.0f, 0.95f, u), 0} - up * 0.018f, mid, 0.86f};
        };
        const Shot a = over(i), b = over(std::min(i + 1, 2));
        return {Mix(a.eye, b.eye, go), Mix(a.look, b.look, go), a.fov};
    }
    // near the ground at the hand; then slowly back and before him, low; for the last pose nearer
    static constexpr Key kX[] = {{2, 0.62f}, {12, 0.50f}, {24, 0.32f}, {36, 0.12f}, {47, -0.06f}, {kTurn, -0.06f}, {kPages, -0.16f}}, kY[] = {{2, 0.55f}, {12, 0.50f}, {24, 0.45f}, {36, 0.42f}, {47, 0.30f}},
                         kZ[] = {{2, 1.05f}, {12, 0.66f}, {22, 0.70f}, {36, 0.88f}, {47, 0.76f}, {kPages, 0.70f}}, kUp[] = {{2, 0.24f}, {12, 0.20f}, {24, 0.27f}, {36, 0.33f}, {47, 0.35f}};
    const float sway = 0.006f;
    return {kGrave + V3{At(kX, g_t) + sway * std::sin(g_t * 0.9f), At(kY, g_t) + sway * std::sin(g_t * 1.3f), At(kZ, g_t)}, kGrave + V3{Lerp(0.12f, 0, Smooth((g_t - 14) / 12)), At(kUp, g_t), Lerp(0, -0.4f, Smooth((g_t - 14) / 12))}, 0.86f};
}
Shot LawnShot() {
    if (agent::On() && agent::Knob("momeyey") != 0) {  // to try others: "momeyex", "y", "z", "momlookx", "y", "z"
        auto k = [](const char* n) { return float(agent::Knob(n)); };
        return {{k("momeyex"), k("momeyey"), k("momeyez")}, {k("momlookx"), k("momlooky"), k("momlookz")}, 1.0f};
    }
    const float k = Smooth(g_t / 9);
    return {Mix(V3{-1297.4f, 2.05f, -776.5f}, V3{-1296.5f, 1.75f, -777.3f}, k), Mix(V3{-1293.4f, 0.8f, -781.0f}, V3{-1293.0f, 0.35f, -782.3f}, k), 1.0f};
}

uint8_t g_view_was[64];
uint32_t g_view_cam = 0, g_view_flags, g_view_mode, g_view_fov;

// ---- the objective

struct Dot_ {
    uint32_t at = 0;
    bool in(uint8_t* base) const {
        const uint32_t map = Map(base), end = map ? X86_MEM32(map + 0x36C) : 0;
        for (uint32_t p = map ? X86_MEM32(map + 0x368) : 0; at && p && p < end; p += 4)
            if (X86_MEM32(p) == at) return true;
        return false;
    }
    static uint32_t Map(uint8_t* base) {
        const uint32_t hud = X86_MEM32(kMap);
        return hud ? X86_MEM32(hud + 4) : 0;
    }
    void show(X86Context& ctx, uint8_t* base) {
        if (!Map(base)) return;
        if (!in(base)) {
            if (!at) at = mem::AllocSystem(0x40, 16);
            std::memset(X86_HOST(at), 0, 0x40);
            Calling(ctx, [&] {
                ctx.ecx = at;
                X86_MEM32(ctx.esp) = 0x11;  // yellow, as nothing else in the city is after the story
                X86_MEMF32(ctx.esp + 4) = kHouse.x, X86_MEMF32(ctx.esp + 8) = kHouse.y, X86_MEMF32(ctx.esp + 12) = kHouse.z;
                ctx.esp -= 4;
                X86_MEM32(ctx.esp) = 0;
                __imp__sub_001CC250(ctx, base);
            });
            LOGI("story moments: the house is on the map");
        }
        Write(base, at + 0x14, kHouse);
        X86_MEM8(at + 0x24) = X86_MEM8(at + 0x25) = 1, X86_MEM8(at + 0x26) = 0;
    }
    void hide(X86Context& ctx, uint8_t* base) {
        if (!in(base)) return;
        X86_MEM8(at + 0x24) = X86_MEM8(at + 0x25) = 0, X86_MEM8(at + 0x26) = 1;
        Calling(ctx, [&] {
            ctx.edx = at, ctx.esi = Map(base);
            ctx.esp -= 4;
            X86_MEM32(ctx.esp) = 0;
            __imp__sub_001CE600(ctx, base);
        });
        at = 0;  // its pictures stay with it: no dot of ours is made in the same place again
    }
} g_dot;

void DrawGoal(X86Context& ctx, uint8_t* base) {
    // there for a while at first, then now and again
    const float t = g_home < 9 ? g_home : std::fmod(g_home - 9, 60.0f) - 54, all = g_home < 9 ? 9.0f : 6.0f;
    const float solid = Smooth(t / 0.6f) * Smooth((all - t) / 0.8f);
    const uint32_t font = X86_MEM32(kComicFont);
    if (!g_goal || solid <= 0.02f || !font) return;
    static uint32_t mem = 0;
    if (!mem) mem = mem::AllocSystem(64);
    const bool tr = app::Get().language == app::kTurkish;
    const std::string s = GameLetters(tr ? "Eve git" : "Go home", tr);
    std::memcpy(X86_HOST(mem), s.c_str(), s.size() + 1);
    const auto bits = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
    constexpr float kScale = 0.95f;
    float w = 0, h = 0;
    StringSize(ctx, base, font, mem, bits(kScale), bits(kScale), w, h);
    const uint32_t alpha = uint32_t(solid * 255) << 24;
    g_subtitle_string = true;
    auto put = [&](float x, float y, uint32_t colour) {
        Calling(ctx, [&] {
            const uint32_t a[] = {0, font, mem, bits(x), bits(y), bits(0), colour, bits(kScale), bits(kScale)};
            for (uint32_t i = 0; i < 9; i++) X86_MEM32(ctx.esp + i * 4) = a[i];
            sub_00307070(ctx, base);
        });
    };
    const float x = 320 - w / 2, y = 52;
    for (int i = 0; i < 8; i++) put(x + 1.6f * std::cos(float(i) * kPi / 4), y + 1.4f * std::sin(float(i) * kPi / 4), alpha);
    put(x, y, alpha | 0xF2F2F2);
    g_subtitle_string = false;
}

}  // namespace

// ---- the game's hooks

// developer.cpp
void MomentsAsk(int part) { g_ask = part; }
void MomentsPut(X86Context& ctx, uint8_t* base, uint32_t who, const float* at) { Put(ctx, base, who, {at[0], at[1], at[2]}); }
bool DeveloperSave(uint8_t* base, bool before);
void PeterSave(uint8_t* base, bool before);  // peter.cpp
void PeterGone();
bool PeterDresses(uint8_t* base);
bool CityBusy(uint8_t* base, const float at[3], float near_by) { return Busy(base, {at[0], at[1], at[2]}, near_by); }
void DeveloperNewGame();

// wide_ui.cpp: the title and every load run in this state
void MomentsLoading(X86Context& ctx, uint8_t* base) {
    moments::StartOpening();
    EchoGone();
    StopWave(0.5f), StopNight(nullptr, base);
    g_still = 0, SeaExpect(false);
    if (g_part != Act::None) {
        moments::StopSounds(), moments::SetBlack(0), moments::SetTint(0), moments::SetQuiet(1, 0.5f);
        Restore(nullptr, base);
        g_red = 0;
        Go(Act::None);
    }
    g_calm = g_home = 0, g_goal = false;
}

static int g_boxed = 0;  // steps in a row that something has stopped the game
void MomentsPaused(X86Context& ctx, uint8_t* base) {
    StopWave(0.05f), StopNight(&ctx, base);
    g_still = 0;
    // with the controls held only the game's own boxes do that ("a red dot on the mini-map..."): not shown in our scenes,
    // and answered. What stays all the same is given back with its buttons.
    if (Ending() && g_boxed < 120) return moments::Press(++g_boxed % 12 < 4);
    moments::Press(false), moments::HoldControls(false), moments::SetBlack(0), g_drawn = false;
}

// each step of the game in play, before its own (wide_ui.cpp)
void MomentsFrame(X86Context& ctx, uint8_t* base) {
    const float dt = std::clamp(FrameSeconds(), 0.0f, 0.1f);
    const State s = Look(base);
    g_drawn = true, g_boxed = 0;
    moments::Press(false);
    if (!s.hero) return StopWave(0.05f), StopNight(&ctx, base);
    EchoFrame(ctx, base, s.hero, s.cam, s.quiet && g_part != Act::Night);
    g_t += dt, g_clock += dt, g_since += dt;
    int go = 0;
    if (agent::On()) {
        // agent knob "momgo", each new value: its last digit 2 the red sky, 3 the walk down the cellar (the hero is put before
        // it), 4 the words, 5 the dark, 6 the grave, 7 the flood, 8 the night at the house, 9 stops all; "momseen" N + 1: what counts as seen
        static double done = 0, seen = 0;
        if (agent::Knob("momgo") != done) done = agent::Knob("momgo"), go = int(done) % 10;
        if (agent::Knob("momseen") != seen) {
            seen = agent::Knob("momseen");
            if (seen > 0) g_now.flags = uint32_t(seen) - 1, g_since = kApart;
        }
        static int n = 0;
        if (agent::Knob("momlog") && n++ % 30 == 0)
            if (agent::Knob("momlog") > 1) {
                const uint32_t m = X86_MEM32(kMissions), script = m ? X86_MEM32(m + 0x40) : 0;
                std::string runs = script && X86_MEM32(script + 8) ? reinterpret_cast<const char*>(X86_HOST(X86_MEM32(script + 8))) : "-";
                for (const char* v : {"g_mission_status", "g_story_active", "g_mission_music_active", "g_thugs_active"})
                    if (const uint32_t a = Variable(base, v)) runs += " " + std::string(v) + "=" + std::to_string(int(X86_MEMF32(a)));
                agent::Out("moments script %s", runs.c_str());
            }
        if (agent::Knob("momlog") && n % 30 == 1)
            agent::Out("moments part %d t %.2f free %d story %u done %d seen %u slot %d calm %.0f goal %d hero %.1f %.1f %.1f", int(g_part), g_t, s.free, g_now.reach, s.done, g_now.flags,
                       g_slot, g_calm, g_goal, s.at.x, s.at.y, s.at.z);
    }
    if (const int asked = std::exchange(g_ask, 0); asked && g_part == Act::None) go = asked, g_shown = true, g_shown_flags = g_now.flags;
    if (static int later = 0; go > 1 || later) {  // Peter puts his suit on first: they are Spider-Man's
        if (go) later = go;
        go = 0;
        if (later == 9 || !PeterDresses(base)) go = std::exchange(later, 0);
    }
    if (go == 9) StopWave(0.05f), StopNight(&ctx, base);
    if (go == 9 && g_part != Act::None) {
        moments::StopSounds(), moments::SetBlack(0), moments::SetTint(0), moments::SetQuiet(1, 0.5f), Restore(&ctx, base);
        g_red = 0;
        Go(Act::None);
    }

    const bool roams = s.free && !app::photo::On() && s.at.y > -0.5f;

    // the flood
    if (Len(s.at - g_stood) >= 0.12f) {
        if (g_part == Act::Wave) StopWave(0.05f);
        g_stood = s.at, g_still = 0;
    }
    if (g_part == Act::None) {
        const bool now = roams && !HouseIn() && !s.done && !(g_now.flags & kSeenWave) && g_now.reach >= kEarly && g_now.reach <= kLate && g_since >= kApart;
        g_still = now && Stands(s) ? g_still + dt : 0;
        if (g_still > 5) Measure(ctx, base, s, dt);
        else g_part_land = g_good = 0;
        SeaExpect(g_still > 5 || go == 7);
        const float wait = agent::On() && agent::Knob("momwait") > 0 ? float(agent::Knob("momwait")) : kWaits;
        if (go == 7 || (g_still > wait && g_good > 1.5f && SeaFlood())) {
            Go(Act::Wave);
            moments::SetQuiet(0, 1.5f), moments::Play(Sound::Swell, 0.4f);  // felt more than heard
        }
    }
    if (g_part == Act::Wave) {
        const bool held = agent::On() && agent::Knob("momhold");  // for pictures: it stays
        if (held && g_t > kWaveIn + 1) g_t = kWaveIn + 1;
        SeaExpect(true);
        if (!g_under) Measure(ctx, base, s, dt);
        if (!roams || !Stands(s) || g_t >= kWaveOut) StopWave(0.05f);
        else if (g_t >= kWaveIn && (g_under || SeaFlood())) Flood(s, true);
    }

    // the red sky
    if (g_part == Act::None) {
        const bool now = roams && !HouseIn() && !s.done && !(g_now.flags & kSeenSky) && g_now.reach >= kMiddle && g_now.reach <= kLate && g_since >= kApart;
        g_calm = now ? g_calm + dt : 0;
        const float wait = agent::On() && agent::Knob("momwait") > 0 ? float(agent::Knob("momwait")) : 45;
        const bool sees = s.ahead.y > -0.38f && (s.at.y > 22 || g_calm > wait * 4);  // the sky is in the picture
        if (go == 2 || (g_calm > wait && sees && (g_still < 3 || (g_still > 60 && g_good <= 0)))) StartSky(s);
    }
    if (g_part == Act::Sky) {
        if (!roams) g_break = true;  // something of the game's began
        if (g_t >= 3) g_now.flags |= kSeenSky;
        if (g_break || g_t >= kSkyEnd) {
            if (g_now.flags & kSeenSky) g_since = 0, Keep();
            StopSky(g_break ? 0.2f : 1.6f);
            g_calm = 0;
        } else {
            g_red = Red(g_t);
            moments::SetTint(0.24f * g_red);
        }
    }

    // the night at the house
    if (g_part == Act::None) {
        const bool near_by = InStreet(s.at) && !CellarZone() && CellarOpen() < 0.01f && !HouseIn() && HouseOpen() < 0.01f;
        const bool may = roams && near_by && !(g_now.flags & kSeenNight) && (s.done || (agent::On() && agent::Knob("momnight")) || (g_now.reach >= kNightFrom && g_now.reach <= kLate)) && g_since >= kApart;
        static int g_wait = 0;  // pictures the developer's page has waited for the fire
        if (go == 8) {
            g_wait = 240;
            if (!InStreet(s.at)) Put(ctx, base, s.hero, V3{-1259.5f, 1.2f, -776});
        }
        gpu::night_fire::Expect(may || g_wait > 0);
        const V3 v = s.at - g_walked;
        const float speed = dt > 0 ? std::hypot(v.x, v.z) / dt : 0;
        g_walked = s.at;
        const bool goes = may && s.up.y > 0.95f && speed > 0.6f && speed < 9 && std::fabs(v.y) < 0.05f;
        g_before = goes ? g_before + dt : may ? std::max(0.0f, g_before - dt) : 0;
        const float at[3] = {s.at.x, s.at.y, s.at.z};
        const bool ready = gpu::night_fire::Ready();
        // his own suit has a face under it; in another costume the night waits
        if (g_before > 1.3f && ready && gpu::unmasked::SuitNear() && !CrowdCarNear(base, at, 9)) {
            if (PlanNight(ctx, base, s, 11)) StartNight(s);
            else g_before = 0.9f;  // no room this way; again in a moment
        }
        if (static int n = 0; near_by && agent::On() && agent::Knob("momlog") && n++ % 15 == 0)
            agent::Out("moments night: may %d walked %.1f ready %d suit %d car %d", may, g_before, ready, gpu::unmasked::SuitNear(), CrowdCarNear(base, at, 9));
        if (g_wait > 0 && g_part == Act::None && --g_wait < 195 && ready && s.plays && !app::photo::On()) {
            g_wait = 0;
            if (PlanNight(ctx, base, s, 5)) StartNight(s);
            else g_shown = false, LOGI("story moments: no room for the night here");
        }
        else if (g_wait == 1) g_shown = false;
    }
    if (g_part == Act::Night) Night(ctx, base, s);

    // home
    g_goal = g_part == Act::None && s.open && s.done && !(g_now.flags & kSeenEnd);
    g_home = g_goal ? g_home + dt : g_part == Act::None && s.open ? 0 : g_home;
    if (g_goal) g_dot.show(ctx, base);
    else g_dot.hide(ctx, base);
    if (go == 3) Put(ctx, base, s.hero, kDoors + V3{-2.4f, 0.4f, 0.6f});
    if (go == 3 || (g_goal && s.quiet && s.at.y < 2.0f && std::fabs(s.at.x - kDoors.x) < 3.2f && s.at.z > -781.5f && s.at.z < -777.3f && CellarThere() && !app::photo::On())) {
        Go(Act::Walk);
        moments::SetQuiet(0.35f, 2);
    }
    if (go == 4) Go(Act::Words), moments::ShowYears(), moments::SetQuiet(0, 0.1f);
    if (go == 5) Go(Act::Dark);
    if (go == 6) Go(Act::Dark), g_t = 100;
    if (!Ending()) return;

    if (agent::On() && agent::Knob("momat") > 0 && g_part == Act::Grave) g_t = float(agent::Knob("momat"));  // stands still there
    moments::HoldControls(g_part != Act::Back || g_t < 0.5f);
    moments::OfferSkip(g_part >= Act::Walk && g_part <= Act::Grave);
    if (moments::Skipped()) {
        moments::HideYears(), moments::StopSounds(), moments::SetStick(0, 0), moments::SetBlack(1), moments::SetQuiet(0, 0.2f);
        Go(Act::After);
    }
    switch (g_part) {
        case Act::Walk: {
            Walk(base, s);
            const bool below = g_t > 0.3f && std::fabs(s.at.x - kDoors.x) < 2.5f && s.at.z < -785.9f && s.at.y < -1.3f;  // not from before he was put here
            if (below || g_t > 20) Go(Act::Shut), moments::SetStick(0, 0);
            break;
        }
        case Act::Shut:  // the doors fall shut, and nothing is left
            if (Cue(0, 0)) moments::SetQuiet(0, 0.9f);
            if (Cue(1, 0.82f)) moments::Play(Sound::Door);
            moments::SetBlack(Smooth((g_t - 1.25f) / 0.35f));
            if (g_t > 3.6f) Go(Act::Words), moments::ShowYears(), moments::Play(Sound::Glitch, 0.22f, 2.3f), moments::Play(Sound::Glitch, 0.28f, 4.0f);
            break;
        case Act::Words:
            moments::SetBlack(1);
            if (g_t > moments::YearsTime() + 1.0f) Go(Act::Dark);
            break;
        case Act::Dark: {
            moments::SetBlack(1), moments::SetQuiet(0, 0.1f);
            if (g_time_was < 0) g_time_was = int(X86_MEM32(kTimeOfDay)), SwitchTime(ctx, base, 1);
            Put(ctx, base, s.hero, kGrave);
            static constexpr float kBeats[] = {0.6f, 1.65f, 2.65f, 3.6f, 4.45f, 5.2f, 5.9f, 6.5f, 7.05f, 7.55f};
            for (uint32_t i = 0; i < 10; i++)
                if (g_t < 60 && Cue(i, kBeats[i])) moments::Play(Sound::Heart, 0.55f + 0.05f * float(i), 0, int(i));
            static constexpr struct { float at; Sound s; float gain; int which = -1; } kDark[] = {
                {2.2f, Sound::Creak, 0.6f}, {4.0f, Sound::Creak, 0.9f}, {5.1f, Sound::Crack, 0.6f, 0}, {5.4f, Sound::Soil, 0.5f}, {6.2f, Sound::Crack, 0.8f, 2}, {6.35f, Sound::Soil, 0.8f}, {7.7f, Sound::Crack, 1.0f, 5}, {7.85f, Sound::Soil, 1.0f}};
            for (uint32_t i = 0; i < 8; i++)
                if (g_t < 60 && Cue(10 + i, kDark[i].at)) moments::Play(kDark[i].s, kDark[i].gain, 0, kDark[i].which, true);
            if (g_t > 11.2f) Go(Act::Grave);
            break;
        }
        case Act::Grave: {
            Put(ctx, base, s.hero, kGrave);
            moments::SetBlack(1 - Smooth((g_t - 0.4f) / 2.0f) + Smooth((g_t - kNight) / 0.35f));
            static constexpr struct { float at; Sound s; float gain; } kSounds[] = {
                {3.6f, Sound::Soil, 0.22f}, {5.0f, Sound::Burst, 0.35f}, {7.2f, Sound::Soil, 0.35f}, {9.0f, Sound::Burst, 0.75f}, {11.5f, Sound::Burst, 0.25f}, {12.2f, Sound::Soil, 0.40f}, {13.3f, Sound::Burst, 0.25f},
                {14.6f, Sound::Soil, 0.55f}, {15.9f, Sound::Burst, 0.45f}, {16.6f, Sound::Soil, 0.6f}, {19.9f, Sound::Burst, 0.3f}, {21.0f, Sound::Soil, 0.6f}, {22.2f, Sound::Burst, 0.6f}, {23.2f, Sound::Soil, 0.7f},
                {27.9f, Sound::Burst, 0.7f}, {29.3f, Sound::Burst, 0.3f}, {31.9f, Sound::Burst, 0.3f}, {33.4f, Sound::Soil, 0.7f}, {35.2f, Sound::Soil, 0.75f}, {39.9f, Sound::Burst, 0.3f}, {40.3f, Sound::Soil, 0.7f}, {41.2f, Sound::Burst, 0.5f},
                {43.4f, Sound::Burst, 0.4f}, {45.6f, Sound::Soil, 0.5f}};
            static_assert(std::size(kSounds) + std::size(kStrikes) <= 64);
            for (uint32_t i = 0; i < std::size(kSounds); i++)
                if (Cue(i, kSounds[i].at)) moments::Play(kSounds[i].s, kSounds[i].gain);
            for (uint32_t i = 0; i < std::size(kStrikes); i++)
                if (Cue(uint32_t(std::size(kSounds)) + i, kStrikes[i].at)) moments::Play(kStrikes[i].later < 1.3f ? Sound::Thunder : Sound::Far, 0.45f + 0.35f * kStrikes[i].bright, kStrikes[i].later);
            if (g_t > kNight + 0.8f) moments::StopSounds(), Go(Act::After);
            break;
        }
        case Act::After:
            moments::SetBlack(1);
            if (Cue(0, 0)) {
                g_now.flags |= kSeenEnd;
                Keep();
                if (!g_shown) StoryEnded(true);
                Restore(&ctx, base);
                moments::HoldControls(true);
            }
            if (g_t < 1.6f) Put(ctx, base, s.hero, kBefore);
            if (g_t > 2.6f) Go(Act::Back), moments::SetQuiet(1, 3);
            break;
        case Act::Back:
            moments::SetBlack(1 - Smooth(g_t / 1.8f));
            if (g_t > 1.9f) moments::SetBlack(0), Go(Act::None);
            break;
        default: break;
    }
    g_stage.time = g_t;
    g_stage.hands[0] = g_t - 5.1f, g_stage.hands[1] = g_t - 28.0f;
    g_stage.rise = g_part == Act::Grave ? At(kOpen, g_t) : 0, g_stage.waist = g_part == Act::Grave ? Smooth((g_t - 44.8f) / 2.2f) : 0;
    g_stage.papers = g_t > 44, g_stage.turkish = app::Get().language == app::kTurkish;
    if (g_part == Act::Grave) Lightning();
    else g_stage.flash = 0;
    gpu::suit_damage::Stage(g_part == Act::Grave ? 1.0f : 0, g_part == Act::Grave ? g_stage.flash : 0);
}

// basement.cpp: the doors stay shut now
bool MomentsShutCellar() { return g_part >= Act::Shut; }
bool MomentsShutHouse() { return g_part >= Act::Night; }  // the front door too, from the night on

// suit_damage.cpp: how torn the suit is, whatever the health says; under 0 nothing to say
float MomentsSuit() { return g_part == Act::Dark || g_part == Act::Grave ? 0.92f : g_part == Act::Night && g_dark ? 0.86f : -1.0f; }
float MomentsBlood() { return g_part == Act::Night ? 0.6f : 0; }
// crowd.cpp: it is that night, all of the street's own stands still
bool MomentsNight() { return g_part == Act::Night && g_dark; }

// photo_mode.cpp, round the drawing of the world from this camera
bool MomentsViewOn(uint8_t* base, uint32_t cam) {
    g_view_cam = 0;
    const uint32_t m = X86_MEM32(cam + 0x14);
    const bool lawn = g_part == Act::Walk || g_part == Act::Shut, grave = g_part == Act::Grave || g_part == Act::Dark;
    const float up = g_part == Act::Sky ? Smooth((g_t - 0.4f) / 1.1f) * Smooth((kSkyEnd - g_t) / 0.9f) : 0;
    if (!lawn && !grave && up <= 0) return false;
    g_view_cam = cam;
    std::memcpy(g_view_was, X86_HOST(m), sizeof g_view_was);
    g_view_flags = X86_MEM32(cam + 8), g_view_mode = X86_MEM32(cam + 0x74), g_view_fov = X86_MEM32(cam + 0xC4);
    V3 ahead = Unit(Read(base, m + 0x20), {0, 0, 1}), eye = Read(base, m + 0x30);
    if (up > 0) {  // the head goes up a little: no more than there is to see
        const float pitch = std::asin(std::clamp(ahead.y, -1.0f, 1.0f)), want = pitch + std::clamp(0.13f - pitch, 0.0f, 0.42f) * up;
        const V3 flat = Unit(V3{ahead.x, 0, ahead.z}, {0, 0, 1});
        ahead = flat * std::cos(want) + V3{0, std::sin(want), 0};
    } else {
        const Shot shot = lawn ? LawnShot() : GraveShot();
        eye = shot.eye, ahead = Unit(shot.look - shot.eye);
        X86_MEM32(cam + 0x74) = 0;
        X86_MEMF32(cam + 0xC4) = shot.fov;
    }
    const V3 right = Unit(Cross({0, 1, 0}, ahead), {1, 0, 0});
    Write(base, m, right), Write(base, m + 0x10, Cross(ahead, right)), Write(base, m + 0x20, ahead), Write(base, m + 0x30, eye);
    X86_MEM32(cam + 8) &= ~(1u << 28);
    return true;
}
void MomentsViewOff(uint8_t* base) {
    if (!g_view_cam) return;
    std::memcpy(X86_HOST(X86_MEM32(g_view_cam + 0x14)), g_view_was, sizeof g_view_was);
    X86_MEM32(g_view_cam + 8) = g_view_flags;
    X86_MEM32(g_view_cam + 0x74) = g_view_mode;
    X86_MEM32(g_view_cam + 0xC4) = g_view_fov;
    g_view_cam = 0;
}

// photo_mode.cpp: the game's 2D is not drawn; in play only, a pause keeps its menu
bool MomentsNoUi() { return g_drawn && (Ending() || g_part == Act::Sky || g_part == Act::Night || g_under); }
void MomentsUi(X86Context& ctx, uint8_t* base) { DrawGoal(ctx, base); }

// far_city.cpp: what we draw behind the city or instead of it. false: nothing
bool MomentsStage(uint8_t* base, gpu::far_city::View& v) {
    v.stage = {};
    const bool grave = g_part == Act::Grave || g_part == Act::Dark;
    if (!grave && g_red <= 0) return NightStage();  // the fire is drawn with it: the picture's format
    if (const uint32_t cam = Camera(base), m = cam ? X86_MEM32(cam + 0x14) : 0; m) {
        const V3 eye = grave ? GraveShot().eye : Read(base, m + 0x30);  // the game's own may be in there just now
        g_stage.eye[0] = eye.x, g_stage.eye[1] = eye.y, g_stage.eye[2] = eye.z;
    }
    v.stage = g_stage;
    v.stage.kind = grave ? stage::kGrave : stage::kRedSky;
    v.stage.mix = g_red;
    v.stage.time = grave ? g_t : g_t + 40;
    v.stage.city = !grave;
    const V3 at = kGrave;
    v.stage.to[0] = g_to.x, v.stage.to[1] = g_to.y, v.stage.to[2] = g_to.z;
    if (static double told = 0; agent::On() && agent::Knob("momlens") != told) {
        told = agent::Knob("momlens");
        auto col = [&](int i) { return V3{v.m[i], v.m[4 + i], v.m[8 + i]}; };
        const V3 w = Unit(col(3)), x = col(0) - w * Dot(col(0), w), y = col(1) - w * Dot(col(1), w);
        agent::Out("moments lens %.1f by %.1f", Len(x), Len(y));
    }
    v.stage.at[0] = at.x, v.stage.at[1] = at.y, v.stage.at[2] = at.z;
    return true;
}

// crowd.cpp, round the drawing of a body: the hero's bones as ours, in the grave
bool MomentsAlone() { return g_part == Act::Grave || g_part == Act::Dark || MomentsNight(); }
static uint32_t g_posed = 0, g_bones = 0;
bool MomentsPose(uint8_t* base, uint32_t hero) {
    constexpr uint32_t kRing = 8, kRoom = 100;
    static uint32_t ring = 0, turn = 0, to = 0;
    static float when = -1;
    if (g_part != Act::Grave || !X86_MEM32(hero + 0x14)) return false;
    const uint32_t skeleton = X86_MEM32(hero + 0x118), many = skeleton ? X86_MEM32(skeleton + 0x10) : 0;
    if (!many || many > kRoom) return false;
    if (when != g_t || !to) {  // once a picture; the game's own bones are put back when they have been read
        static Rig rig;
        if (!rig.load(base, hero)) return false;
        if (!ring) ring = mem::AllocContiguousHost(kRing * kRoom * 64, 64);
        if (!ring) return false;
        PoseGrave(rig);
        when = g_t;
        std::vector<uint8_t> was(size_t(rig.n) * 64);
        for (int i = 0; i < rig.n; i++) {
            const uint32_t at = rig.at[i];
            std::memcpy(&was[size_t(i) * 64], X86_HOST(at), 64);
            Write(base, at, rig.r[i].x), Write(base, at + 16, rig.r[i].y), Write(base, at + 32, rig.r[i].z), Write(base, at + 48, rig.p[i]);
        }
        to = ring + turn++ % kRing * kRoom * 64;
        std::memcpy(X86_HOST(to), X86_HOST(X86_MEM32(skeleton + 0xC)), many * 64);
        for (int i = 0; i < rig.n; i++) std::memcpy(X86_HOST(rig.at[i]), &was[size_t(i) * 64], 64);
    }
    g_posed = skeleton, g_bones = X86_MEM32(skeleton + 0xC);
    X86_MEM32(skeleton + 0xC) = to;
    return true;
}
void MomentsUnpose(uint8_t* base) { X86_MEM32(g_posed + 0xC) = g_bones; }

// options_page.cpp, each time the title's list comes: was the end seen in any slot, ever? now: it has just been
bool StoryEnded(bool now) {
    ReadFile();
    const bool was = g_ended;
    for (const Seen& s : g_slots) g_ended |= (s.flags & kSeenEnd) != 0;
    if ((g_ended |= now) && !was) WriteFile();
    return g_ended;
}

X86_EXTERN_FUNC(__imp__sub_00156EC0);
// ai::hero_inode::rumble_and_damage(its node, how far the hero fell). For the game the hero falls all the way through the
// grave's scene, 420 metres up, and lands dead before the house: no fall counts there.
X86_EXTERN_FUNC(__imp__sub_0024D3E0);
X86_FUNC(sub_0024D3E0) {
    if (g_part >= Act::Walk) X86_MEMF32(ctx.esp + 8) = 0;
    __imp__sub_0024D3E0(ctx, base);
}

X86_FUNC(sub_00156EC0) {  // game_settings::save, the slot in ebx
    const uint32_t slot = ctx.ebx;
    const bool before = DeveloperSave(base, true);
    PeterSave(base, true);
    __imp__sub_00156EC0(ctx, base);
    PeterSave(base, false);
    if (before) return void(DeveloperSave(base, false));
    if (slot < 3) g_slot = int(slot), Keep(), EchoSave(int(slot));
}
X86_EXTERN_FUNC(__imp__sub_00157490);
X86_FUNC(sub_00157490) {  // game_settings::load_game, the slot in eax; called again and again until it is there
    const uint32_t slot = ctx.eax;
    PeterGone();  // in the middle of play no state of loading runs
    __imp__sub_00157490(ctx, base);  // it starts a new game first
    DeveloperNewGame();
    if (slot < 3) ReadFile(), g_slot = int(slot), g_now = g_slots[slot], EchoLoad(int(slot));
}
X86_EXTERN_FUNC(__imp__sub_00157850);
X86_FUNC(sub_00157850) {  // game_settings::start_new_game
    DeveloperNewGame();
    g_slot = -1, g_now = {};
    EchoNew();
    __imp__sub_00157850(ctx, base);
}
#endif

bool MomentsRun() { return g_part != Act::None; }
