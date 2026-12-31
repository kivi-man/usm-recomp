// Peter Parker in his own clothes. The house belongs to him, the cellar to Spider-Man, and nobody may see the one become the other.
//
// - The front door and the door on the cellar's stair open to Peter alone from outside, to anybody from inside (house.cpp asks HeroKind);
//   the garden doors to him and to Spider-Man. To Venom all of it is shut.
// - Clothes: in the cellar, or out of doors standing where nobody sees it. Peter is the game's own second person (the pack
//   PETER_PARKER, hero kind 3, the one of Silver Sable's mission): the mission manager's hero switch (+0xD0 the name, +0xF0 0 begins)
//   takes the one away and brings the other four steps later, in the same place, under half a second of black. The game itself leaves Peter
//   no webs; climbing and blows are turned off here by the same switches of its (loco_allow_...).
// - The mask alone: the same places; unmasked.cpp does it. It goes back on when somebody comes to see him, when he swings, climbs or fights.
// - One key (the mask's, the black button): short the mask, held the clothes.
// - A mission, an event he takes on, death or a load make him Spider-Man again, in the costume he had. The save has the costume's name
//   ([game_settings +0x480]) and never gets Peter's.
//
// Unseen: nobody of the street (the game's people and ours, drivers, whoever can be hurt) near enough, turned to him and with nothing between.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "app/app.h"
#include "app/story_moments.h"
#include "core/agent.h"
#include "core/input.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"

#ifdef _WIN32
#include "gpu/unmasked.h"

namespace app::photo { bool On(); }
float FrameSeconds();                          // frame_wait.cpp
void MomentsPut(X86Context& ctx, uint8_t* base, uint32_t who, const float* at);  // story_moments.cpp
bool MomentsRun();                             // the same: one of our scenes
bool CityBusy(uint8_t* base, const float at[3], float near_by);  // the same: something of the game's runs, or waits so near
bool StoryMission(uint8_t* base);              // basement.cpp
int CellarZone();                              // the same: 0 not there, 1 on the ways down, 2 in the room
bool CellarThere();                            // the same: its district is loaded
bool CellarPorch();                            // the same: before the garden doors
bool HouseIn();                                // house.cpp: in the house, the cellar too
bool HouseReady();                             // the same: the rooms can be walked into
bool HousePorch();                             // the same: before the front door
bool HouseStairTop();                          // the same: before the door on the cellar's stair
float LookAlong(X86Context& ctx, uint8_t* base, const float* from, const float* to);  // web_ropes.cpp
bool RopeHands();                              // the same: he is on a rope
void CrowdEyes(uint8_t* base, float near_by, std::vector<float>& to);  // crowd.cpp: heads and ways they look, six numbers each
void OtherEyes(std::vector<float>& to);        // suit_damage.cpp: the same of all who can be hurt
bool MaskMay();                                // unmasked.cpp: this suit has a mask to take off, and it is not on its way
void MaskTurn();                               // the same: off or on, by hand
bool MaskHandsFree();                          // the same: no blow, no web, not just hit
bool MaskIsOff();
extern bool g_subtitle_string;                 // wide_ui.cpp
std::string GameLetters(const std::string& utf8, bool turkish);  // subtitles.cpp
void StringSize(X86Context& ctx, uint8_t* base, uint32_t font, uint32_t text, uint32_t sx, uint32_t sy, float& w, float& h);  // wide_ui.cpp
X86_EXTERN_FUNC(sub_00307070);                 // nglListAddString
X86_EXTERN_FUNC(sub_00118B20);                 // string_hash of the text in eax, to [edi]
X86_EXTERN_FUNC(sub_0027CCB0);                 // ai::param_block: where the value of a hash is

namespace {

constexpr uint32_t kWorld = 0x00507490, kMissions = 0x00507A78, kGame = 0x00507844, kCutScenes = 0x00520860;
constexpr uint32_t kFonts = 0x004E1FE4;        // 1 the comic one, 3 the buttons'
constexpr float kFade = 0.22f, kLight = 0.12f;  // seconds: it gets dark; the new one stands before it gets light
constexpr float kSight = 26;                   // metres
constexpr const char* kPeter = "peter_parker";
constexpr const char* kCostumes[] = {"ultimate_spiderman", "arachno_man_costume", "peter_parker_costume", "peter_hooded_costume", "usm_blacksuit_costume", "usm_wrestling_costume"};
constexpr float kFront[3] = {-1268.5f, 1.1f, -790.99f}, kYard[3] = {-1293.0f, 1.2f, -778.2f};

bool g_ours = false;       // Peter is there by us, not by a mission
std::string g_was = kCostumes[0];  // what Spider-Man wore
int g_step = 0;            // of a change: 0 none, 1 it gets dark, 2 they change, 3 light again
float g_t = 0;
bool g_to_peter = false, g_forced = false, g_dead = false;
uint32_t g_switched = 0;   // the hero whose switches are done
uint32_t g_hero = 0;
// whom the game took away last, and where from
struct Left {
    bool there = false, ours = false, house = false;
    int kind = 0;
    float health = 1;  // of 1
    float at[16];
} g_left;

struct Watch {
    bool unseen = false, seen = false;  // neither while it is not known yet
    float for_ = 0, last = 1;  // seconds it has been otherwise; since it was asked
    int eyes = 0;
} g_watch;

// the pause menu's pages of unlockables take the city's districts out of memory, ours too, and with no rooms there he is put before
// the doors. Back in, in the dark, when they stand again
struct Back {
    bool wanted = false;
    float t = 0, ready = 0, at[3];
} g_back;

float g_upright = 0;       // PeterStands
float g_still = 0, g_shown = 0, g_said = 0, g_strange = 0;
int g_say = 0;             // what the last press got for an answer
float g_at[3];
enum Line { kNone, kClothes, kMask, kSeen, kHouseShut, kStairShut, kVenomShut };
Line g_lines[2] = {};
bool g_peter = false;

uint32_t Hero(uint8_t* base) {
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    return hero && X86_MEM32(hero + 0x14) && X86_MEM32(hero + 0x8C) ? hero : 0;
}
int Kind(uint8_t* base, uint32_t hero) { return hero ? int(X86_MEM32(X86_MEM32(hero + 0x8C) + 0x420)) : 0; }
// what the controller does with him: 2 he crawls, 3 swings, 5 falls, 6 and 7 jumps
uint32_t Mode(uint8_t* base, uint32_t hero) { return X86_MEM32(X86_MEM32(hero + 0x8C) + 0xC); }
char* Name(uint8_t* base) {  // the costume, as the save will have it
    const uint32_t game = X86_MEM32(kGame), settings = game ? X86_MEM32(game + 0xC0) : 0;
    return settings ? reinterpret_cast<char*>(X86_HOST(settings + 0x480)) : nullptr;
}
bool Scene(uint8_t* base) { return X86_MEM8(kCutScenes + 0xE1) || X86_MEM8(kCutScenes + 0xE2); }

template <class F> void Calling(X86Context& ctx, F f) {  // with a stack of its own, all registers kept
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    f();
    ctx = kept;
}
// one of the switches of the hero's mind ("loco_allow_swing"): where its value is, 0 if there is none
uint32_t Switch(X86Context& ctx, uint8_t* base, uint32_t hero, const char* name) {
    static uint32_t mem = 0;
    if (!mem) mem = mem::AllocSystem(64, 16);
    uint32_t at = 0;
    Calling(ctx, [&] {
        const uint32_t s = ctx.esp;
        ctx.ecx = hero;
        ctx.esp -= 4, X86_MEM32(ctx.esp) = 0;
        x86_icall(ctx, base, X86_MEM32(X86_MEM32(hero) + 0x48));  // its ai_core
        const uint32_t core = ctx.eax, block = core ? X86_MEM32(core + 0x54) : 0;
        if (!block) return;
        std::strncpy(reinterpret_cast<char*>(X86_HOST(mem)), name, 47);
        ctx.esp = s - 4, X86_MEM32(ctx.esp) = 0;
        ctx.eax = mem, ctx.edi = mem + 48;
        sub_00118B20(ctx, base);
        ctx.esp = s, X86_MEM32(s) = X86_MEM32(mem + 48);
        ctx.esp -= 4, X86_MEM32(ctx.esp) = 0;
        ctx.edi = block;
        sub_0027CCB0(ctx, base);
        at = ctx.eax;
    });
    return at;
}

// nobody sees the hero, or somebody: asked ten times a second, and believed when it has been so for a while
void Look(X86Context& ctx, uint8_t* base, const float* at, float dt) {
    Watch& w = g_watch;
    static float since = 0;
    if (w.last > 0.5f) w.unseen = w.seen = false, w.for_ = 0, since = 1;  // it has not been asked lately
    w.last = 0;
    since += dt;
    if (since < 0.1f) return;
    static std::vector<float> eyes;
    eyes.clear();
    CrowdEyes(base, kSight, eyes);
    OtherEyes(eyes);
    int n = 0;
    for (size_t i = 0; i + 5 < eyes.size() && !n; i += 6) {
        const float* e = &eyes[i];
        const float d[3] = {at[0] - e[0], at[1] + 0.3f - e[1], at[2] - e[2]}, far_off = std::hypot(d[0], d[1], d[2]);
        if (far_off > kSight || far_off < 0.3f) continue;
        const float flat = std::hypot(d[0], d[2]), way = std::hypot(e[3], e[5]);
        // a good 75 degrees to either side; whoever is close hears him too
        if (far_off > 3.5f && flat > 0.5f && way > 0.1f && (d[0] * e[3] + d[2] * e[5]) / (flat * way) < 0.25f) continue;
        for (const float up : {0.7f, -0.2f}) {  // his head, his middle
            const float to[3] = {at[0], at[1] + up, at[2]};
            const float free = LookAlong(ctx, base, e, to), all = std::hypot(to[0] - e[0], to[1] - e[1], to[2] - e[2]);
            if (free < 0 || free > all - 0.6f) {
                n++;
                break;
            }
        }
    }
    w.eyes = n;
    static bool before = false;
    if (std::exchange(before, n != 0) != (n != 0)) w.for_ = 0;
    if (n ? w.seen : w.unseen) w.for_ = 0;
    else if (w.for_ += std::min(since, 0.2f); w.for_ > (n ? 0.3f : 0.7f)) w.unseen = n == 0, w.seen = n != 0, w.for_ = 0;
    since = 0;
}

void Change(bool to_peter, bool forced, const char* why) {
    if (g_step) return;
    g_to_peter = to_peter, g_forced = forced;
    g_step = 1, g_t = 0;
    LOGI("peter: %s, %s", to_peter ? "into his clothes" : "Spider-Man again", why);
    if (agent::On()) agent::Out("clothes %s, %s", to_peter ? "peter" : "suit", why);
}

// true while a change is under way
bool Changing(uint8_t* base, uint32_t hero, float dt) {
    const uint32_t mm = X86_MEM32(kMissions);
    g_t += dt;
    if (g_step == 1) {
        app::moments::HoldControls(true), app::moments::SetStick(0, 0);
        app::moments::SetBlack(std::min(1.0f, g_t / kFade));
        if (g_t < kFade || !hero) return true;
        if (Scene(base) || X86_MEM32(mm + 0xF0) != ~0u) {  // the game does something of its own: it may do that, we wait
            if (g_t > 1) app::moments::SetBlack(0), app::moments::HoldControls(false), g_step = 0;
            return true;
        }
        if (g_to_peter) {
            if (const char* n = Name(base); n && *n) g_was = std::string(n).substr(0, 31);
        }
        const std::string to = g_to_peter ? kPeter : g_was;
        std::memset(X86_HOST(mm + 0xD0), 0, 32);
        std::memcpy(X86_HOST(mm + 0xD0), to.c_str(), std::min<size_t>(to.size(), 31));
        X86_MEM32(mm + 0xF0) = 0;
        g_step = 2, g_t = 0;
    } else if (g_step == 2) {
        if (g_t > 5) app::moments::SetBlack(0), app::moments::HoldControls(false), g_step = 0;
        if (X86_MEM32(mm + 0xF0) != ~0u || !hero) return true;
        g_ours = g_to_peter;
        g_step = 3, g_t = 0;
        const uint32_t p = X86_MEM32(hero + 0x14), life = X86_MEM32(hero + 0x68);
        // other clothes heal nobody
        if (life && !g_dead) X86_MEMF32(life + 0x200) = X86_MEMF32(life + 0x204) + g_left.health * (X86_MEMF32(life + 0x208) - X86_MEMF32(life + 0x204));
        LOGI("peter: kind %d, %s at %.2f %.2f %.2f", Kind(base, hero), Name(base), X86_MEMF32(p + 0x30), X86_MEMF32(p + 0x34), X86_MEMF32(p + 0x38));
        if (agent::On()) agent::Out("hero kind %d %s at %.2f %.2f %.2f, was %.2f %.2f %.2f", Kind(base, hero), Name(base), X86_MEMF32(p + 0x30), X86_MEMF32(p + 0x34), X86_MEMF32(p + 0x38), g_left.at[12], g_left.at[13], g_left.at[14]);
    } else {
        app::moments::SetBlack(std::clamp(1 - (g_t - kLight) / kFade, 0.0f, 1.0f));
        if (g_t > kLight) app::moments::HoldControls(false);
        if (g_t > kFade + kLight) app::moments::SetBlack(0), g_step = 0, g_shown = 0;
    }
    return true;
}

}  // namespace

// for the doors: 0 nobody there now, 1 Spider-Man in whatever he wears, 2 Venom, 3 Peter
int HeroKind(uint8_t* base) { return Kind(base, Hero(base)); }
bool PeterUnseen() { return g_watch.unseen && g_watch.last < 0.5f; }
bool PeterSeen() { return g_watch.seen && g_watch.eyes && g_watch.last < 0.5f; }
float PeterStands() { return g_upright * g_upright * (3 - 2 * g_upright); }
bool PeterChanges() { return g_step != 0; }
const char* PeterSuit() { return g_ours ? g_was.c_str() : kCostumes[0]; }  // developer.cpp

// wide_ui.cpp, each step of the game in play, before its own
void PeterFrame(X86Context& ctx, uint8_t* base) {
    const float dt = std::clamp(FrameSeconds(), 0.0f, 0.1f);
    g_watch.last += dt;
    g_lines[0] = g_lines[1] = kNone;
    const uint32_t hero = Hero(base);
    if (hero) g_hero = hero;
    const int kind = Kind(base, hero);
    // a mission's Peter is the game's own in all
    const bool waits = kind == 3 && (g_ours || g_step) && g_still > 0.12f && Mode(base, hero) == 1;
    g_upright = kind != 3 ? 0 : g_step ? float(waits) : std::clamp(g_upright + (waits ? dt / 0.35f : -dt / 0.16f), 0.0f, 1.0f);
    if (g_step && Changing(base, hero, dt)) return;
    if (!hero) return;
    if (g_back.wanted && (StoryMission(base) || X86_MEM32(X86_MEM32(kMissions) + 0xF0) != ~0u)) g_back.wanted = false;
    if (g_back.wanted) {
        Back& b = g_back;
        b.t += dt, b.ready = CellarThere() && HouseReady() ? b.ready + dt : 0;
        app::moments::HoldControls(true), app::moments::SetStick(0, 0), app::moments::SetBlack(1);
        if (b.ready < 0.25f && b.t < 5) return;
        if (b.ready > 0) MomentsPut(ctx, base, hero, b.at);
        LOGI("peter: %s", b.ready > 0 ? "back in the house, after the costume" : "the house did not come back, he stays outside");
        b.wanted = false;
        g_step = 3, g_t = 0;  // light again
        return;
    }
    g_peter = kind == 3;
    if (kind != 3) g_ours = false, g_dead = false;
    // a mission begun as Peter notes his name and gives it back to Spider-Man after it: the costume's again
    if (char* n = Name(base); kind == 1 && n && !g_step && X86_MEM32(X86_MEM32(kMissions) + 0xF0) == ~0u && !std::strcmp(n, kPeter)) std::memset(n, 0, 32), std::memcpy(n, g_was.c_str(), g_was.size());
    const uint32_t mm = X86_MEM32(kMissions), po = X86_MEM32(hero + 0x14), mode = Mode(base, hero);
    float at[3];
    std::memcpy(at, X86_HOST(po + 0x30), sizeof at);
    const float speed = dt > 0 ? std::hypot(at[0] - g_at[0], at[1] - g_at[1], at[2] - g_at[2]) / dt : 0;
    std::memcpy(g_at, at, sizeof g_at);
    g_still = speed > 0.25f ? 0 : g_still + dt;
    if (agent::On()) {
        static double said = 0, shown = 0;
        // agent knob "heroswitches", each new value: what the game lets the hero do
        if (agent::Knob("heroswitches") != said) {
            said = agent::Knob("heroswitches");
            for (const char* n : {"loco_allow_swing", "loco_allow_web_zip", "loco_allow_crawl", "loco_allow_wallrun", "loco_allow_jump", "loco_allow_super_jump", "loco_allow_dodge", "loco_allow_kick", "loco_allow_punch",
                                  "loco_allow_grab", "loco_allow_web_splat", "loco_allow_web_tie"})
                if (const uint32_t s = Switch(ctx, base, hero, n)) agent::Out("switch %s %d", n, int(X86_MEM32(s)));
        }
        // "herosuit", each new value: 1 to 6 that costume, 7 Venom, by the mission manager's own change
        static double suit = 0;
        if (const double k = agent::Knob("herosuit"); k != suit) {
            suit = k;
            if (const int i = int(k) % 10; i >= 1 && i <= 7) {
                std::memset(X86_HOST(X86_MEM32(kMissions) + 0xD0), 0, 32);
                std::strcpy(reinterpret_cast<char*>(X86_HOST(X86_MEM32(kMissions) + 0xD0)), i == 7 ? "venom" : kCostumes[i - 1]);
                X86_MEM32(X86_MEM32(kMissions) + 0xF0) = 0;
            }
        }
        // "peterlog" 1: twice a second who he is and who sees him
        if (agent::Knob("peterlog") > 0 && (shown += dt) > 0.5) {
            shown = 0;
            agent::Out("peter %s kind %d ours %d mode %u unseen %d asked %d eyes %d busy %d mission %d mask %d zone %d in %d still %.1f at %.1f %.1f %.1f life %.0f", Name(base), kind, g_ours, mode, g_watch.unseen, g_watch.last < 0.5f, g_watch.eyes,
                       CityBusy(base, at, 0), StoryMission(base), MaskIsOff(), CellarZone(), HouseIn(), g_still, at[0], at[1], at[2], X86_MEM32(hero + 0x68) ? X86_MEMF32(X86_MEM32(hero + 0x68) + 0x200) : -1);
        }
    }
    const bool scene = Scene(base), mission = StoryMission(base), changing = X86_MEM32(mm + 0xF0) != ~0u;
    const uint32_t life = X86_MEM32(hero + 0x68);
    const bool dead = life && X86_MEMF32(life + 0x200) <= X86_MEMF32(life + 0x204);
    if (scene || changing || MomentsRun()) return;

    if (kind == 3 && !mission) {
        if (!g_ours) {  // one a mission left behind, or a load from before: not for long
            if (const char* n = Name(base); n && g_strange == 0)
                for (const char* c : kCostumes)
                    if (!std::strcmp(n, c)) g_was = c;
            if ((g_strange += dt) > 1.5f) g_strange = 0, Change(false, true, "nobody's Peter");
            return;
        }
        g_strange = 0;
        if (g_switched != hero) {
            g_switched = hero;
            int bit = 1;
            for (const char* n : {"loco_allow_crawl", "loco_allow_wallrun", "loco_allow_dodge", "loco_allow_kick", "loco_allow_punch", "loco_allow_grab"})
                if (const int b = bit; bit *= 2, agent::On() && int(agent::Knob("peterkeep")) & b) continue;
                else if (const uint32_t s = Switch(ctx, base, hero, n)) X86_MEM32(s) = 0;
        }
        g_dead |= dead;
        if (g_dead) return dead ? void() : Change(false, true, "he died");
        if (CityBusy(base, at, 0)) return Change(false, true, "something runs");
    } else if (kind != 3 || !g_ours) {
        g_switched = 0;
    }
    if (kind == 3 && mission) {  // its own Peter stays; ours goes, the game makes the change where the mission asks for one
        if (g_ours) Change(false, true, "a mission");
        return;
    }
    if (mission || dead || app::photo::On()) return;

    // before a door that is not for him
    const bool front = HousePorch(), garden = CellarPorch();
    if (kind == 2) {
        if (front || garden) g_lines[0] = kVenomShut;
        return;
    }
    if (kind == 1 && front) g_lines[0] = kHouseShut;
    if (kind == 1 && HouseStairTop()) g_lines[0] = kStairShut;

    // where it may be done: the cellar; outdoors on his feet, nothing going on, nobody looking
    const int zone = CellarZone();
    const bool rooms = HouseIn() && !zone, room = zone == 2, stands = mode != 2 && mode != 3 && mode != 5 && mode != 6 && mode != 7 && X86_MEMF32(po + 0x14) > 0.95f && !RopeHands();
    const bool calm = kind == 3 || g_still > 0.4f;
    const bool outside = !rooms && !zone && stands && !front && !garden;
    if (MaskIsOff() && !zone) Look(ctx, base, at, dt);  // unmasked.cpp asks for it
    if (rooms || (!room && !(outside && calm && !CityBusy(base, at, 25)))) return void(g_shown = 0);
    if (outside && !(MaskIsOff())) Look(ctx, base, at, dt);
    const bool unseen = room || PeterUnseen(), mask = kind == 1 && MaskMay();

    g_said = std::max(0.0f, g_said - dt);
    const int key = input::TakeMaskKey();
    if (key && !unseen && (key == 2 || mask || kind == 3)) g_said = 1.8f;
    if (unseen) {
        g_said = 0;
        if (key == 2 && stands && MaskHandsFree()) return Change(kind != 3, false, "by hand");
        if (key == 1 && mask && stands) MaskTurn();
    }
    // the words: in the cellar for a while after coming in or a change, then whenever he stands still. Outdoors only for one who
    // has stopped, and not for ever
    g_shown = unseen && (room || g_still > 1.5f) ? g_shown + dt : 0;
    if (g_said > 0) g_lines[0] = kSeen;
    else if (unseen && stands && (room ? g_shown < 7 || g_still > 2 : g_shown > 0 && g_shown < 6)) {
        g_lines[0] = kClothes;
        if (mask) g_lines[1] = kMask;
    }
}
void PeterPaused() { g_lines[0] = g_lines[1] = kNone; }
// story_moments.cpp: one of our scenes is asked for, and he is not Spider-Man yet
bool PeterDresses(uint8_t* base) {
    if (g_ours && !g_step && HeroKind(base) == 3) Change(false, true, "a scene");
    return g_ours || g_step;
}
// house.cpp, basement.cpp: the rooms went from under him, with no mission there; at: where he was
void PeterLost(const float* at) {
    if (g_back.wanted) return;
    g_back.wanted = true, g_back.t = g_back.ready = 0;
    std::memcpy(g_back.at, at, 12);
}
// the title and every load: whoever comes then is the save's
void PeterGone() {
    if (g_back.wanted) g_back.wanted = false, app::moments::SetBlack(0), app::moments::HoldControls(false);
    g_lines[0] = g_lines[1] = kNone;
    if (g_step) app::moments::SetBlack(0), app::moments::HoldControls(false);
    g_step = 0, g_ours = false, g_dead = false, g_left.there = false, g_watch = {}, g_switched = 0, g_strange = 0;
}

// story_moments.cpp, round game_settings::save: what is written is the costume, not Peter
void PeterSave(uint8_t* base, bool before) {
    static bool hidden = false;
    char* n = Name(base);
    if (!n) return;
    if (before) {
        hidden = !std::strcmp(n, kPeter) && (g_ours || !StoryMission(base));
        if (hidden) std::memset(n, 0, 32), std::memcpy(n, g_was.c_str(), g_was.size());
    } else if (hidden) {
        std::memset(n, 0, 32), std::memcpy(n, kPeter, std::strlen(kPeter));
    }
}

// world_dynamics_system::remove_player(world): where he stood
X86_EXTERN_FUNC(__imp__sub_00111040);
X86_FUNC(sub_00111040) {
    if (const uint32_t hero = Hero(base)) {
        g_left.there = true, g_left.kind = Kind(base, hero), g_left.ours = g_left.kind == 3 && g_ours;
        std::memcpy(g_left.at, X86_HOST(X86_MEM32(hero + 0x14)), 64);
        g_left.house = HouseIn() || CellarZone();
        const uint32_t life = X86_MEM32(hero + 0x68);
        const float range = life ? X86_MEMF32(life + 0x208) - X86_MEMF32(life + 0x204) : 0;
        g_left.health = range > 0 ? std::clamp((X86_MEMF32(life + 0x200) - X86_MEMF32(life + 0x204)) / range, 0.05f, 1.0f) : 1;
    }
    __imp__sub_00111040(ctx, base);
}

// costume_page.cpp, before the game puts a hero into the world (it takes the place from who stands there, else from the start of the
// city). A thing in his place, 0 for the game's own way; name: who is asked for, perhaps somebody else after it
uint32_t PeterPlace(uint8_t* base, std::string& name) {
    LOGI("peter: %s comes, %s in the settings, %d left (%d), %d", name.c_str(), Name(base) ? Name(base) : "", g_left.kind, g_left.ours, int(X86_MEM32(X86_MEM32(kMissions) + 0xF0)));
    if (!g_left.there) return 0;
    g_left.there = false;
    const bool costume = std::any_of(std::begin(kCostumes), std::end(kCostumes), [&](const char* c) { return name == c; });
    const bool page = X86_MEM32(X86_MEM32(kMissions) + 0xF0) == ~0u;  // not the mission manager's change
    if (page && g_left.ours && costume) g_was = name, name = kPeter;  // chosen in the pause menu: for when he dresses again
    if (!(g_left.ours || g_left.kind == 1) || !(costume || name == kPeter)) return 0;
    // the game changes him for a mission, or we have to: out of the house, whose doors may stay shut meanwhile
    if (!page && g_left.house && (g_step == 0 || g_forced)) std::memcpy(g_left.at + 12, g_left.kind == 1 || CellarZone() ? kYard : kFront, 12);
    if (page && g_left.house && !g_back.wanted && !StoryMission(base)) g_back.wanted = true, g_back.t = g_back.ready = 0, std::memcpy(g_back.at, g_left.at + 12, 12);
    static uint32_t mem = 0;
    if (!mem) mem = mem::AllocSystem(0x100, 16);
    std::memset(X86_HOST(mem), 0, 0x100);
    X86_MEM32(mem + 0x14) = mem + 0x40;
    std::memcpy(X86_HOST(mem + 0x40), g_left.at, 64);
    return mem;
}
// the same, after it: the game puts him a metre higher
void PeterPlaced(X86Context& ctx, uint8_t* base) {
    if (const uint32_t hero = Hero(base)) MomentsPut(ctx, base, hero, g_left.at + 12);
}

// photo_mode.cpp, over the game's 2D: a picture of the button and what it does, on the 640x480 grid
void PeterUi(X86Context& ctx, uint8_t* base) {
    const uint32_t font = X86_MEM32(kFonts + 4), buttons = X86_MEM32(kFonts + 12);
    if (!g_lines[0] || !font || !buttons || g_step) return;
    static uint32_t mem = 0;
    if (!mem) mem = mem::AllocSystem(256);
    const uint32_t picture = mem + 224;
    const bool tr = app::Get().language == app::kTurkish, off = MaskIsOff();
    std::memcpy(X86_HOST(picture), "(", 2);  // the black button there
    const auto bits = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
    const X86Context kept = ctx;
    const auto put = [&](uint32_t with, uint32_t text, float x, float y, float scale, uint32_t colour) {
        ctx.esp = (kept.esp - 0x100) & ~15u;
        const uint32_t a[] = {0, with, text, bits(x), bits(y), bits(0), colour, bits(scale), bits(scale)};
        for (uint32_t i = 0; i < 9; i++) X86_MEM32(ctx.esp + i * 4) = a[i];
        sub_00307070(ctx, base);
        ctx = kept;
    };
    g_subtitle_string = true;
    float y = g_lines[1] ? 372.0f : 392.0f;
    for (const Line l : g_lines) {
        if (!l) break;
        const char* t = "";
        switch (l) {
            case kClothes: t = g_peter ? (tr ? "Kostümü giy (basılı tut)" : "Put on the suit (hold)") : tr ? "Üstünü değiştir (basılı tut)" : "Change clothes (hold)"; break;
            case kMask: t = off ? (tr ? "Maskeyi tak" : "Put on mask") : tr ? "Maskeyi çıkar" : "Take off mask"; break;
            case kSeen: t = tr ? "Burada seni görüyorlar" : "Somebody can see you here"; break;
            case kHouseShut: t = tr ? "Eve kostümle girilmez. Bodrumda üstünü değiştir" : "Not in the suit. Change in the cellar first"; break;
            case kStairShut: t = tr ? "Yukarı kostümle çıkılmaz. Önce üstünü değiştir" : "Not upstairs in the suit. Change first"; break;
            case kVenomShut: t = tr ? "Burası Venom'a kapalı" : "Venom stays outside"; break;
            default: break;
        }
        const bool key = l == kClothes || l == kMask;
        const std::string s = GameLetters(t, tr);
        std::memset(X86_HOST(mem), 0, 200);
        std::memcpy(X86_HOST(mem), s.c_str(), std::min<size_t>(s.size(), 199));
        constexpr float kText = 0.85f, kButton = 0.95f;
        float w = 0, h = 0, bw = 0, bh = 0;
        StringSize(ctx, base, font, mem, bits(kText), bits(kText), w, h);
        if (key) StringSize(ctx, base, buttons, picture, bits(kButton), bits(kButton), bw, bh), bw += 6;
        const float x = 320 - (bw + w) / 2;
        if (key) put(buttons, picture, x, y + (h - bh) / 2, kButton, 0xFFFFFFFF);
        for (int i = 0; i < 8; i++) put(font, mem, x + bw + 1.5f * std::cos(float(i) * 0.7854f), y + 1.3f * std::sin(float(i) * 0.7854f), kText, 0xFF000000);
        put(font, mem, x + bw, y, kText, 0xFFF2F2F2);
        y += 22;
    }
    g_subtitle_string = false;
}
#else
int HeroKind(uint8_t* base) {
    const uint32_t world = X86_MEM32(0x00507490), hero = world ? X86_MEM32(world + 0x230) : 0, ai = hero ? X86_MEM32(hero + 0x8C) : 0;
    return ai ? int(X86_MEM32(ai + 0x420)) : 0;
}
void PeterFrame(X86Context&, uint8_t*) {}
void PeterPaused() {}
void PeterLost(const float*) {}
void PeterGone() {}
uint32_t PeterPlace(uint8_t*, std::string&) { return 0; }
void PeterPlaced(X86Context&, uint8_t*) {}
#endif
