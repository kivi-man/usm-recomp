// The developers' debug menu, as a page of ours in the look of the pause menu's options ("Developer", options_page.cpp). The retail
// game has none of its rows, only what they called; protos/FINDINGS.md lists the original's pages and what is left.
// F4 in play opens it and F4, Esc or B go back to play, with the setting developer_menu (off by default). The page hangs on
// the pause menu, so the key walks there: start, then A on its options line. What a row does while the game stands still is
// done at once; the rest is asked for here, the pause menu closes, and DeveloperFrame does it in play.
//
// What of the game is used:
//   0x005073B0 may not be hurt, 0x005073B1 the strongest blows: the bytes game::set_god_mode (0x000BD560) writes
//   mission_manager [0x00507A78]: +0x3C a script to be started, +0x40 the one that runs (or waits close by), +0x50 it
//     is to go, +0x54 how far that is; +0x80 a mission is forced: +0x84 its district (0 the city's own table), +0x88 its
//     name, +0xA8 its variant, +0xC8 which of its instances; +0xD0 the next hero's name (32 characters), +0xF0 0: change to them, -1 idle
//   the options [0x0051812C]: +0x39 no HUD, +0x99 everything of the extras is open
//
// A forced mission writes the scripts' variables that say how far the story is, and the game saves by itself. So before
// the first such row the variables and the settings block are kept, and until a game is loaded or begun what is saved
// is that: the player's save stays as it was before (DeveloperSave, called round game_settings::save). "Back to your own
// story" ends the mission and puts them back into the game too, with the scripts' g_enable_... switches ([0x005077DC],
// not in the saves), or the city's script would start the same mission again.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/agent.h"
#include "core/input.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"

extern bool g_developer_menu;  // game_info.cpp

enum class PageKey { None, Opening, Open };
static PageKey g_key = PageKey::None;
bool DeveloperOpening() { return g_key == PageKey::Opening; }  // the pause menu goes on to our page
void DeveloperOpened() { g_key = PageKey::Open; }

#ifdef _WIN32
#include <windows.h>
bool PhotoModePlace(float* at);             // photo_mode.cpp: where its camera was last
void MomentsAsk(int part);                  // story_moments.cpp
bool MomentsRun();
const char* PeterSuit();                    // peter.cpp: Spider-Man's costume while he is Peter
extern std::atomic<uint64_t> g_developer_key;  // game_info.cpp
void MomentsPut(X86Context& ctx, uint8_t* base, uint32_t who, const float* at);
std::string GameLetters(const std::string& utf8, bool turkish);  // subtitles.cpp
extern bool g_subtitle_string;              // wide_ui.cpp
X86_EXTERN_FUNC(sub_00307070);              // nglListAddString
X86_EXTERN_FUNC(__imp__sub_00013D00);       // us_lighting_switch_time_of_day

namespace {

constexpr uint32_t kWorld = 0x00507490, kMissions = 0x00507A78, kGame = 0x00507844, kOptions = 0x0051812C, kCutScenes = 0x00520860;
constexpr uint64_t kKeyWait = 3000;  // ms for the pause menu to come and give way
uint64_t g_key_until = 0;
constexpr uint32_t kTimeOfDay = 0x004BED70, kUnhurt = 0x005073B0, kStrong = 0x005073B1, kVariables = 0x005077D8;

struct Place {
    const char* name;
    float at[3];
};
constexpr Place kPlaces[] = {
    {"The Parkers' roof, Queens", {-1280, 17.8f, -788}},
    {"The Parkers' street, Queens", {-1268, 1, -775}},
    {"The Parkers' house, Queens", {-1273.6f, 1.6f, -790.7f}},
    {"Central Park", {103, -6.8f, -254.6f}},
    {"Daily Bugle", {128, 106, 353}},
    {"University (ESU)", {237, 6, -1222.5f}},
    {"Midtown", {97, 10, 210}},
};

struct Mission {
    const char *name, *shown;
    bool venom = false;
};
constexpr Mission kStory[] = {  // in the order of the story
    {"s01_fathers_pride", "1 Father's pride"},
    {"s02_workout", "2 The workout"},
    {"v01_feeding_time", "3 Feeding time (Venom)", true},
    {"v02_wolverine", "4 Wolverine (Venom)", true},
    {"s03_rhino_rampage_enc", "5 Rhino's rampage"},
    {"s04_rhino_beatdown", "6 The fight with Rhino"},
    {"v03_throw_down", "7 Throw down (Venom)", true},
    {"s05_sky_chase", "8 The chase in the sky"},
    {"s06_skyscraper_battle", "9 The fight on the skyscraper"},
    {"s07_gg_vs_spidey", "10 The Green Goblin"},
    {"s08_class_trip", "11 The class trip"},
    {"v07_electro_chase", "15 The chase after Electro (Venom)", true},
    {"v08_electro_finale", "16 The fight with Electro (Venom)", true},
    {"v09_great_escape", "17 The great escape (Venom)", true},
    {"v10_Beetle_Battle", "18 The fight with the Beetle (Venom)", true},
    {"s10_spidey_vs_sable", "19 Silver Sable"},
    {"s11_defend_sable", "20 At Silver Sable's side"},
    {"s13_final_battle", "22 The last battle"},
    {"v12_Venvscar", "23 Venom's last fight", true},
};
constexpr const char* kMoments[] = {"The flood", "The red sky", "Down the cellar", "The grave", "The night at the house"};
constexpr int kMomentParts[] = {7, 2, 3, 6, 8};
constexpr const char* kTimes[] = {"Day", "Night", "Rain", "Sunset"};
constexpr float kSpeeds[] = {1, 0.5f, 0.25f, 0.1f};
constexpr const char* kSpeedNames[] = {"Normal", "Half", "A quarter", "A tenth"};
constexpr const char* kPowers[] = {"OFF", "Cannot be hurt", "Strongest blows", "Both"};

enum Row { kNoRow, kWarp, kStory_, kOwn, kHero, kMoment, kPower, kHealth, kTime, kSpeed, kCamera, kBring, kNoHud, kWhere, kExtras, kDlcLine };

int g_place = 0, g_mission = 0, g_moment = 0, g_power = 0, g_speed = 0;
bool g_play = false;  // not paused
bool g_no_hud = false, g_where = false, g_extras = false, g_dlc_line = false;
bool g_power_set = false, g_hud_set = false, g_extras_set = false;  // written, so to be put back

// asked for on the page, done in play
struct Asked {
    int mission = -1, moment = -1;
    bool warp = false, own = false, hero = false, venom = false;
    float at[3] = {};
} g_asked;
float g_waited = 0;
uint32_t g_back = 0;        // frames until the hero is put where the other stood
float g_stood[3];

// the save before the first row that changes the story
bool g_touched = false;
std::vector<uint8_t> g_vars, g_block;
std::vector<std::pair<uint32_t, uint32_t>> g_enables;  // where, what
int g_was_kind = 1;
constexpr uint32_t kBlockAt = 0x368, kBlockSize = 0x158;

uint32_t Hero(uint8_t* base) {
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    return hero && X86_MEM32(hero + 0x14) && X86_MEM32(hero + 0x8C) ? hero : 0;
}
int HeroKind(uint8_t* base) {  // 1 Spider-Man, 2 Venom, 3 Peter Parker
    const uint32_t hero = Hero(base);
    return hero ? int(X86_MEM32(X86_MEM32(hero + 0x8C) + 0x420)) : 0;
}
void Where(uint8_t* base, uint32_t hero, float* at) { std::memcpy(at, X86_HOST(X86_MEM32(hero + 0x14) + 0x30), 12); }

template <class F> void Calling(X86Context& ctx, F f) {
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

void Touch(uint8_t* base) {
    if (g_touched) return;
    const uint32_t v = X86_MEM32(kVariables), game = X86_MEM32(kGame), gs = game ? X86_MEM32(game + 0xC0) : 0;
    if (!v || !gs) return;
    const uint8_t *data = X86_HOST(X86_MEM32(v + 4)), *block = X86_HOST(gs + kBlockAt);
    g_vars.assign(data, data + X86_MEM32(v));
    g_block.assign(block, block + kBlockSize);
    g_enables.clear();
    const uint32_t t = X86_MEM32(kVariables + 4), list = t ? X86_MEM32(t + 0xC) : 0, n = t ? X86_MEM32(t + 0x10) : 0;
    for (uint32_t i = 0; list && i < n && i < 3000; i++) {
        const uint32_t s = X86_MEM32(list + i * 8), at = X86_MEM32(list + i * 8 + 4);
        if (s && at && !std::strncmp(reinterpret_cast<const char*>(X86_HOST(s)), "g_enable_", 9)) g_enables.push_back({at, X86_MEM32(at)});
    }
    g_was_kind = HeroKind(base);
    g_touched = true;
    LOGI("developer: the story may change; saves keep it as it is now");
}

void PutBack(uint8_t* base) {
    const uint32_t v = X86_MEM32(kVariables), gs = X86_MEM32(X86_MEM32(kGame) + 0xC0);
    if (!g_touched || !v || X86_MEM32(v) != g_vars.size()) return;
    std::memcpy(X86_HOST(X86_MEM32(v + 4)), g_vars.data(), g_vars.size());
    std::memcpy(X86_HOST(gs + kBlockAt), g_block.data(), kBlockSize);
    for (const auto& [at, value] : g_enables) X86_MEM32(at) = value;
}

// the script that is there told to go; true: none is there
bool NoMission(uint8_t* base, uint32_t mm) {
    if (!X86_MEM32(mm + 0x40)) return !X86_MEM32(mm + 0x3C);
    if (!X86_MEM8(mm + 0x50)) X86_MEM32(mm + 0x54) = 0, X86_MEM8(mm + 0x50) = 1;
    return false;
}
void ChangeHero(uint8_t* base, uint32_t mm, bool venom) {
    const std::string name = venom ? "venom" : PeterSuit();
    std::memset(X86_HOST(mm + 0xD0), 0, 32);
    std::memcpy(X86_HOST(mm + 0xD0), name.c_str(), name.size());
    if (const uint32_t hero = Hero(base)) Where(base, hero, g_stood), g_back = 1;
    X86_MEM32(mm + 0xF0) = 0;
    LOGI("developer: to %s", name.c_str());
}
void Force(uint8_t* base, uint32_t mm, const Mission& m) {
    X86_MEM32(mm + 0x84) = 0;
    std::memset(X86_HOST(mm + 0x88), 0, 0x44);  // the name, the variant, the instance
    std::memcpy(X86_HOST(mm + 0x88), m.name, std::min<size_t>(std::strlen(m.name), 31));
    X86_MEM8(mm + 0x80) = 1;
    LOGI("developer: mission %s", m.name);
}

bool InStory(uint8_t* base) {  // a mission of the story runs, or waits close by: s07_..., v09_...
    const uint32_t mm = X86_MEM32(kMissions), script = mm ? X86_MEM32(mm + 0x40) : 0, name = script ? X86_MEM32(script + 8) : 0;
    return name && (X86_MEM8(name) == 's' || X86_MEM8(name) == 'v') && X86_MEM8(name + 1) >= '0' && X86_MEM8(name + 1) <= '9';
}

std::string At(uint8_t* base) {
    const uint32_t hero = Hero(base);
    if (!hero) return "";
    float p[3];
    Where(base, hero, p);
    char s[64];
    std::snprintf(s, sizeof s, "%.0f  %.0f  %.0f", p[0], p[1], p[2]);
    return s;
}

struct Built {
    std::vector<app::PageLine> lines;
    std::vector<int> rows;
};
Built Build(uint8_t* base) {
    using P = app::PageLine;
    Built b;
    auto add = [&](int row, P::Kind kind, const char* label, const std::string& value, const char* help, bool warn = false) {
        b.lines.push_back({kind, app::MenuText(label), value, help ? app::MenuText(help) : "", 0, warn});
        b.rows.push_back(row);
    };
    auto T = [](const char* s) { return app::MenuText(s); };
    auto on = [&](bool v) { return T(v ? "ON" : "OFF"); };
    if (g_touched) add(kNoRow, P::kNote, "Another story runs: your save stays as it was before.", "", nullptr);
    add(kWarp, P::kChoice, "Go to", T(kPlaces[g_place].name), "Left and right choose the place, select goes there.");
    float at[3];
    if (PhotoModePlace(at)) add(kBring, P::kAction, "Go to the free camera", "", "Puts you where the free camera was last.");
    add(kCamera, P::kAction, "Free camera", "", "The photo mode with a camera that flies as far as 600 metres. The game stands still.");
    add(kPower, P::kChoice, "Invulnerable", T(kPowers[g_power]), "Nothing hurts you, or your blows are the strongest, or both.");
    add(kHealth, P::kAction, "Full health", "", "Your health is full again.");
    add(kTime, P::kChoice, "Time of day", T(kTimes[X86_MEM32(kTimeOfDay) & 3]), "The city's light and weather. A mission may change it again.");
    add(kSpeed, P::kChoice, "Speed of the game", T(kSpeedNames[g_speed]), "Slow motion, until you set it back or leave the game.");
    const char* const kKept = "While it runs, saving keeps your story as it was before. What you win here is not saved.";
    add(kStory_, P::kChoice, "Start mission", T(kStory[g_mission].shown), "Left and right choose, select starts it. While it runs, saving keeps your story as it was before.");
    if (g_touched) add(kOwn, P::kAction, "Back to your own story", "", "Ends the mission and puts the story back to where it was before you started one here.");
    const int kind = HeroKind(base);
    if (kind == 1 || kind == 2) add(kHero, P::kAction, kind == 1 ? "Change to Venom" : "Change to Spider-Man", "", kKept);
    if (kind == 1 && !g_touched && !InStory(base)) add(kMoment, P::kChoice, "Our own scenes", T(kMoments[g_moment]), "Left and right choose, select starts it. The added scenes of this version; they do not count as seen.");
    add(kExtras, P::kToggle, "All extras open", on(g_extras), "Every costume, cover and picture of the extras, until you turn it off. Not saved.");
    add(kDlcLine, P::kToggle, "DLC line on the title", on(g_dlc_line), "The title's list shows it before its time, until you leave the game. Not saved.");
    add(kNoHud, P::kToggle, "Hide the display", on(g_no_hud), "No map, no health and no messages while you play.");
    add(kWhere, P::kToggle, "Show your position", on(g_where), "Your place in the city in metres: east, height, north.");
    return b;
}

int Turn(int i, int d, int n) { return (i + d + n) % n; }

}  // namespace

bool DeveloperOn() { return g_developer_menu || (agent::On() && agent::Knob("developer") > 0); }

// EXIT GAME starts the program anew for the title: the switch goes with it as a variable of the environment
bool DeveloperDlcLine() {
    if (static bool asked = false; !std::exchange(asked, true)) g_dlc_line |= std::getenv("USM_DLC_LINE") != nullptr;
    return g_dlc_line || (agent::On() && agent::Knob("dlcline") > 0);
}

std::vector<app::PageLine> DeveloperLines(uint8_t* base) { return Build(base).lines; }

// a button on a line: -1 left, 1 right, 0 select. 0 nothing more, 1 the pause menu is to close, 2 the free camera
int DeveloperStep(X86Context& ctx, uint8_t* base, int line, int d) {
    const Built b = Build(base);
    if (line < 0 || line >= int(b.rows.size())) return 0;
    switch (b.rows[size_t(line)]) {
        case kWarp:
            if (d) return g_place = Turn(g_place, d, int(std::size(kPlaces))), 0;
            std::memcpy(g_asked.at, kPlaces[g_place].at, 12), g_asked.warp = true;
            return 1;
        case kBring:
            if (d || !PhotoModePlace(g_asked.at)) return 0;
            return g_asked.warp = true, 1;
        case kCamera: return d ? 0 : 2;
        case kPower: return g_power = Turn(g_power, d ? d : 1, 4), 0;
        case kHealth:
            if (const uint32_t hero = Hero(base), body = hero && !d ? X86_MEM32(hero + 0x68) : 0; body) X86_MEM32(body + 0x200) = X86_MEM32(body + 0x208);
            return 0;
        case kTime: return SwitchTime(ctx, base, uint32_t(Turn(int(X86_MEM32(kTimeOfDay) & 3), d ? d : 1, 4))), 0;
        case kSpeed: return g_speed = Turn(g_speed, d ? d : 1, int(std::size(kSpeeds))), 0;
        case kStory_:
            if (d) return g_mission = Turn(g_mission, d, int(std::size(kStory))), 0;
            return g_asked.mission = g_mission, g_waited = 0, 1;
        case kOwn: return d ? 0 : (g_asked.own = true, g_waited = 0, 1);
        case kHero:
            if (d) return 0;
            return g_asked.hero = true, g_asked.venom = HeroKind(base) == 1, g_waited = 0, 1;
        case kMoment:
            if (d) return g_moment = Turn(g_moment, d, int(std::size(kMoments))), 0;
            return g_asked.moment = g_moment, 1;
        case kExtras: return g_extras = !g_extras, 0;
        case kDlcLine:
            g_dlc_line = !g_dlc_line;
#ifdef _WIN32
            SetEnvironmentVariableA("USM_DLC_LINE", g_dlc_line ? "1" : nullptr);
#endif
            return 0;
        case kNoHud: return g_no_hud = !g_no_hud, 0;
        case kWhere: return g_where = !g_where, 0;
        default: return 0;
    }
}

// how fast the game's time goes (frame_wait.cpp)
void DeveloperReopen() { g_key = PageKey::Opening, g_key_until = GetTickCount64() + kKeyWait; }

// F4 went down just now. One from a film or a load, where nobody asks, is too old by the time play goes on
static bool KeyPressed() {
    if (static double pressed = 0; agent::On() && agent::Knob("devkey") != pressed) return pressed = agent::Knob("devkey"), DeveloperOn();
    const uint64_t at = g_developer_key.exchange(0);
    return at && GetTickCount64() - at < 250 && DeveloperOn();
}
static void KeyFrame(uint8_t* base, bool playing) {
    const bool pressed = KeyPressed();
    if (g_key == PageKey::Opening) {
        if (GetTickCount64() > g_key_until) g_key = PageKey::None;
    } else if (playing) {
        g_key = PageKey::None;
        // start would skip a cut scene
        if (!pressed || !Hero(base) || MomentsRun() || X86_MEM8(kCutScenes + 0xE1) || X86_MEM8(kCutScenes + 0xE2)) return;
        DeveloperReopen();
        input::InjectPress(input::kMenuStart);
    } else if (pressed && g_key == PageKey::Open) {
        input::InjectPress(input::kMenuStart);
    }
}

float DeveloperSpeed() { return DeveloperOn() && g_play ? kSpeeds[g_speed] : 1; }

static void Switches(uint8_t* base, bool play) {
    g_play = play;
    const bool on = DeveloperOn();
    const int power = on ? g_power : 0;
    if (power || g_power_set) X86_MEM8(kUnhurt) = power & 1, X86_MEM8(kStrong) = uint8_t(power >> 1), g_power_set = power != 0;
    const uint32_t options = X86_MEM32(kOptions);
    if (!options) return;
    const bool no_hud = on && g_no_hud && play, extras = on && g_extras;
    if (no_hud || g_hud_set) X86_MEM8(options + 0x39) = no_hud, g_hud_set = no_hud;
    if (extras || g_extras_set) X86_MEM8(options + 0x99) = extras, g_extras_set = extras;
}

// each step of the game in play, before its own (wide_ui.cpp)
void DeveloperFrame(X86Context& ctx, uint8_t* base) {
    KeyFrame(base, true);
    Switches(base, true);
    const uint32_t hero = Hero(base), mm = X86_MEM32(kMissions);
    if (!hero || !mm) return;
    if (g_back && X86_MEM32(mm + 0xF0) == ~0u) {  // the other hero is there
        MomentsPut(ctx, base, hero, g_stood);
        g_back = 0;
    }
    if (agent::On()) {  // agent knob "devgo", each new value: that mission of the list, 1 to 19; 99 back to the own story
        static double done = 0;
        if (agent::Knob("devgo") != done) {
            done = agent::Knob("devgo"), g_waited = 0;
            if (done == 99) g_asked.own = true;
            else if (done >= 1 && done <= double(std::size(kStory))) g_asked.mission = int(done) - 1;
        }
    }
    if (g_asked.warp) g_asked.warp = false, MomentsPut(ctx, base, hero, g_asked.at);
    if (g_asked.moment >= 0) MomentsAsk(kMomentParts[std::exchange(g_asked.moment, -1)]);
    if (g_asked.mission < 0 && !g_asked.hero && !g_asked.own) return;
    // not under a cut scene: a mission sent away then takes from it what it still shows, and the game falls
    if (X86_MEM8(kCutScenes + 0xE1) || X86_MEM8(kCutScenes + 0xE2)) return;

    if (!g_asked.own) Touch(base);
    if (++g_waited > 60 * 30) {
        LOGI("developer: it did not come to it");
        g_asked = {};
        return;
    }
    PutBack(base);  // before the mission goes, or the city begins it again at once
    if (X86_MEM32(mm + 0xF0) != ~0u || !NoMission(base, mm)) return;
    if (g_asked.own) {
        g_touched = false;
        LOGI("developer: the story is where it was");
        if (const bool venom = g_was_kind == 2; HeroKind(base) != g_was_kind && g_was_kind != 3) ChangeHero(base, mm, venom);
        g_asked.own = false;
        return;
    }
    const int kind = HeroKind(base);
    const bool venom = g_asked.mission >= 0 ? kStory[g_asked.mission].venom : g_asked.venom;
    if (kind != (venom ? 2 : 1)) return ChangeHero(base, mm, venom);
    if (g_asked.mission >= 0) Force(base, mm, kStory[g_asked.mission]);
    g_asked.mission = -1, g_asked.hero = false;
}
void DeveloperPaused(uint8_t* base) { KeyFrame(base, false), Switches(base, false); }
void DeveloperGone() { g_key = PageKey::None, g_play = false, g_asked = {}, g_back = 0; }

// round game_settings::save: what is written is the story as it was before we changed it
bool DeveloperSave(uint8_t* base, bool before) {
    static std::vector<uint8_t> vars, block;
    if (!g_touched) return false;
    const uint32_t v = X86_MEM32(kVariables), gs = X86_MEM32(X86_MEM32(kGame) + 0xC0);
    if (!v || X86_MEM32(v) != g_vars.size()) return false;
    uint8_t *data = X86_HOST(X86_MEM32(v + 4)), *set = X86_HOST(gs + kBlockAt);
    if (before) {
        vars.assign(data, data + g_vars.size()), block.assign(set, set + kBlockSize);
        std::memcpy(data, g_vars.data(), g_vars.size()), std::memcpy(set, g_block.data(), kBlockSize);
        LOGI("developer: saved as it was before");
    } else {
        std::memcpy(data, vars.data(), vars.size()), std::memcpy(set, block.data(), kBlockSize);
    }
    return true;
}
void DeveloperNewGame() { g_touched = false; }

// terrain::lock_district_pack_slot(terrain, ids, how many): which of the slots of the city's parts a mission's things may
// have, by how far each is from the hero. A mission that changes the hero (Silver Sable's, to Peter) asks while there is
// none when it is begun from here: no slot now, and the script asks again in the next frame.
X86_EXTERN_FUNC(__imp__sub_0013A570);
X86_FUNC(sub_0013A570) {
    if (Hero(base)) return __imp__sub_0013A570(ctx, base);
    ctx.eax = ~0u;
    ctx.esp += 4 + 12;
}

void DeveloperUi(X86Context& ctx, uint8_t* base) {  // photo_mode.cpp, after the game's 2D
    const uint32_t font = X86_MEM32(0x004E1FE4);
    if (!g_where || !g_play || !DeveloperOn() || !font) return;
    static uint32_t text = 0;
    if (!text) text = mem::AllocSystem(64);
    const std::string s = At(base);
    if (s.empty()) return;
    std::memcpy(X86_HOST(text), s.c_str(), s.size() + 1);
    const auto bits = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
    g_subtitle_string = true;
    Calling(ctx, [&] {
        const uint32_t a[] = {0, font, text, bits(300), bits(20), bits(0), 0xFFE6D03F, bits(0.8f), bits(0.8f)};
        for (uint32_t i = 0; i < 9; i++) X86_MEM32(ctx.esp + i * 4) = a[i];
        sub_00307070(ctx, base);
    });
    g_subtitle_string = false;
}
#else
bool DeveloperOn() { return false; }
std::vector<app::PageLine> DeveloperLines(uint8_t*) { return {}; }
int DeveloperStep(X86Context&, uint8_t*, int, int) { return 0; }
float DeveloperSpeed() { return 1; }
void DeveloperReopen() {}
void DeveloperFrame(X86Context&, uint8_t*) {}
void DeveloperPaused(uint8_t*) {}
void DeveloperGone() {}
void DeveloperUi(X86Context&, uint8_t*) {}
#endif
