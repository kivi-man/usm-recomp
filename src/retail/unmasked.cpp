// Spider-Man without his mask (gpu/unmasked.h draws it): when it is off, and the hands that take it off.
//
// The player takes it off and puts it on again in Peter's cellar and wherever out of doors nobody sees him; peter.cpp has the key, the
// words on the screen and who sees him. Out there he puts it on by himself when somebody comes, when he is long in the air or something
// begins near him, and has it on at once when he swings or climbs, and with anything that takes him out of play: a cut scene, a mission of the
// story, our story moments, a loaded game, another costume. It is never kept: the game starts with the mask on.
//
// For other code: MaskIsOff(), MaskOff(bool) at once, and MaskHold(bool): off wherever he is until let go, for a scene.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/agent.h"
#include "core/input.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "gpu/unmasked.h"
#include "kernel/memory.h"

#ifdef _WIN32
#include <windows.h>

float FrameSeconds();                          // frame_wait.cpp
int CellarZone();                              // basement.cpp: 0 in the city, 1 on the ways down, 2 in the room
bool HouseIn();                                // house.cpp: in the house, the cellar too
bool PeterSeen();                              // peter.cpp: somebody sees him
float PeterStands();                           // the same: how upright he waits in his own clothes, 0 to 1
bool CityBusy(uint8_t* base, const float at[3], float near_by);  // story_moments.cpp
bool RopeHands();                              // web_ropes.cpp: he is on a rope
bool StoryMission(uint8_t* base);              // the same
bool MomentsRun();                             // story_moments.cpp: one of our scenes

namespace {

constexpr uint32_t kWorld = 0x00507490, kCutScenes = 0x00520860, kFrame = 0x004E5E94;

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

constexpr float kRaise = 0.30f, kSlide = 0.34f, kLower = 0.36f, kAll_ = kRaise + kSlide + kLower;  // the hands, seconds
constexpr float kChange = kRaise + kSlide * 0.42f;  // they are over the face then

bool g_off = false, g_hold = false;
float g_t = -1;          // seconds in the hands' movement, under 0 none
float g_clock = 0;
bool g_to = false;       // where it leads
float g_unseen = 0;      // seconds: his suit is not to be seen
constexpr float kQuit = 0.09f;
float g_quit = 0;        // seconds left in which hands that were cut short let the game's arms have it, 0 none
float g_want = 0;        // seconds the player's wish still waits for a quiet moment
float g_quiet = 0;       // seconds he has stood or walked with his hands free
float g_acts = 9, g_hurt = 9;  // seconds since he last struck, jumped or shot a web, and since he was hit
float g_shows = 0;       // seconds the mask has been missed on the ground without a quiet moment
uint32_t g_hero = 0;

void Tell() { gpu::unmasked::Set(g_off || g_hold); }
void Now(bool off, const char* why) {
    if (g_off != off) {
        LOGI("mask: %s, %s", off ? "off" : "on", why);
        if (agent::On()) agent::Out("mask %s, %s", off ? "off" : "on", why);
    }
    g_off = off, g_t = -1, g_quit = 0;
    Tell();
}
void Begin(bool off) { g_to = off, g_t = 0, g_quit = 0, g_want = 0, g_shows = 0; }
// something else needs his arms: the mask is on or off at once, the hands go within a few pictures. One that was not yet
// touched stays where it is
void Quit(const char* why) {
    if (g_t < 0 || g_quit > 0) return;
    const float t = g_t;
    if (!g_to) Now(false, why);
    if (agent::On()) agent::Out("mask hands end, %s, the mask is %s", why, g_off ? "off" : "on");
    g_t = t, g_quit = kQuit;
}
// what his body does, whoever he is. The controller of the player has a block of 0x34 bytes for each button as the game has it
// mapped, how far it is down at +0x30 (jump), +0x64 (web), +0x98, +0xCC and +0x100 (blows, grabs)
void Body(uint8_t* base, uint32_t ai, uint32_t po, uint32_t life, float dt) {
    static V3 last{};
    static float health = 0, speed = 0;
    const V3 at = Read(base, po + 0x30);
    const float now = dt > 0 ? Len(at - last) / dt : 0, is = life ? X86_MEMF32(life + 0x200) : 0;
    last = at;
    speed = now > 60 ? 0 : speed + (now - speed) * std::min(1.0f, dt * 12);
    bool acts = false;
    for (const uint32_t b : {0x30u, 0x64u, 0x98u, 0xCCu, 0x100u}) acts |= X86_MEMF32(ai + b) > 0.2f;
    g_acts = acts ? 0 : g_acts + dt;
    g_hurt = is < health - 0.01f ? 0 : g_hurt + dt;
    health = is;
    const bool ground = X86_MEM32(ai + 0xC) == 1 && X86_MEMF32(po + 0x14) > 0.9f && !RopeHands();
    g_quiet = ground && g_acts > 0.6f && g_hurt > 0.8f && speed < (g_t >= 0 ? 4.5f : 3.5f) ? g_quiet + dt : 0;
}

// in the game's time, so he does not blink in the pause and in the photo mode: every 2 to 6 seconds, at times twice
void Blink(float dt) {
    constexpr float kShut = 0.08f, kStay = 0.03f, kOpen = 0.15f;
    static float t = -3;  // from the start of the next one
    static uint32_t dice = 12345;
    if (t < 0 && t + dt >= 0 && agent::On() && agent::Knob("blinklog") > 0) agent::Out("blink %.3f", double(GetTickCount64()) / 1000);
    t += dt;
    if (t > kShut + kStay + kOpen) {
        dice = dice * 1664525u + 1013904223u;
        const float r = float(dice >> 16) / 65536;
        t = r < 0.15f ? -0.08f : -2 - 4 * (r - 0.15f) / 0.85f;
    }
    gpu::unmasked::Lids(std::clamp(std::min(t / kShut, (kShut + kStay + kOpen - t) / kOpen), 0.0f, 1.0f));
}

}  // namespace

void MaskOff(bool off) { Now(off && gpu::unmasked::Available(), "asked"); }
bool MaskIsOff() { return g_off || g_hold; }
void MaskHold(bool off) { g_hold = off && gpu::unmasked::Available(), Tell(); }

// wide_ui.cpp, each step of the game in play, before its own
void UnmaskedFrame(X86Context&, uint8_t* base) {
    const float dt = std::clamp(FrameSeconds(), 0.0f, 0.1f);
    Blink(dt);
    g_clock += dt;
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0, po = hero ? X86_MEM32(hero + 0x14) : 0;
    const uint32_t ai = hero ? X86_MEM32(hero + 0x8C) : 0;
    if (po && ai && X86_MEM32(ai + 0x420) != 1) Body(base, ai, po, X86_MEM32(hero + 0x68), dt);
    if (!po || !ai || X86_MEM32(ai + 0x420) != 1 || (g_hero && hero != g_hero)) {
        g_hero = hero;
        return Now(false, "another hero");
    }
    g_hero = hero;
    Body(base, ai, po, X86_MEM32(hero + 0x68), dt);
    const V3 at = Read(base, po + 0x30);
    if (X86_MEM8(kCutScenes + 0xE1) || X86_MEM8(kCutScenes + 0xE2)) return Now(false, "a cut scene");
    if (MomentsRun()) return Now(false, "a story moment");
    if (StoryMission(base)) return Now(false, "a mission");
    const uint32_t life = X86_MEM32(hero + 0x68);  // his damage_interface: health +0x200, its least +0x204
    if (life && X86_MEMF32(life + 0x200) <= X86_MEMF32(life + 0x204)) return Now(false, "he is dead");
    g_unseen = gpu::unmasked::SuitNear() ? 0 : g_unseen + dt;  // the black suit shares a small model of the classic one, seen from afar
    if (g_unseen > 1) return Now(false, "another costume");
    const uint32_t mode = X86_MEM32(ai + 0xC);  // 2 he crawls, 3 swings, 5 falls, 6 and 7 jumps
    if (mode == 3 || mode == 2 || RopeHands()) {
        g_want = 0;
        if (g_t >= 0) Quit("he swings or climbs");
        if (g_off) {  // no hands: they are busy
            const float t = g_t, q = g_quit;
            Now(false, "he swings or climbs");
            g_t = t, g_quit = q;
        }
    }
    const int zone = CellarZone();

    // the hands are for one who stands or walks quietly; they never go against a jump, a blow, a web or being hit
    if (g_t >= 0 && g_quiet <= 0) Quit(mode != 1 ? "he is in the air" : g_hurt <= 0.8f ? "he is hit" : g_acts <= 0.6f ? "he acts" : "he runs");
    g_want = std::max(0.0f, g_want - dt);
    if (g_quit > 0) {
        if ((g_quit -= dt) <= 0) g_quit = 0, g_t = -1;
    } else if (g_t >= 0) {
        const float was = g_t, held = agent::On() ? float(agent::Knob("maskat")) : 0;  // agent knob: the hands stay at that second
        g_t = held > 0 ? held : g_t + dt;
        if (was < kChange && g_t >= kChange) {
            const float t = g_t;
            Now(g_to, "by hand");
            g_t = t;
        }
        if (g_t > kAll_) g_t = -1;
    } else if (g_off) {
        const char* why = HouseIn() && !zone ? "in the rooms" : zone ? nullptr : PeterSeen() ? "somebody sees him" : CityBusy(base, &at.x, 20) ? "something begins" : nullptr;
        // in the air it waits for the ground: who only saw him jump may have looked away by then. On the ground, with no quiet
        // moment for it, it is there without the hands, in a fight at once
        g_shows = why && mode == 1 ? g_shows + dt : 0;
        if (why && g_quiet > 0.25f) {
            if (agent::On()) agent::Out("mask hands, %s", why);
            Begin(false);
        } else if (g_shows > 1.5f || (g_shows > 0 && g_hurt < 0.3f)) {
            Now(false, why);
        } else if (g_want > 0 && g_quiet > 0.1f) {
            Begin(false);
        }
    } else if (g_want > 0 && g_quiet > 0.1f) {
        Begin(true);
    }
}
// peter.cpp has the key and the words
bool MaskMay() { return g_t < 0 && g_unseen == 0 && gpu::unmasked::Available() && gpu::unmasked::SuitNear(); }
void MaskTurn() { g_want = 0.8f; }  // as soon as his hands are free
bool MaskHandsFree() { return g_acts > 0.6f && g_hurt > 0.8f; }  // to change clothes
void UnmaskedPaused() {}
// the title and every load
void UnmaskedGone() { g_hold = false, g_hero = 0, g_unseen = 0, Now(false, "loading"); }

// ---- the hands

// The masked Spider-Man's neck leans 57 degrees forwards, Peter's 27: with the same body his face is 5.5 cm further back, and his
// neck and head turn about other points. The skeleton stays the suit's (0xEEF8A4B7), so its two bones are put where these two
// models, bent at their own joints, come out right.
struct Rest {
    M3 r;
    V3 p;
};
constexpr Rest kRest[3] = {{{{0, -0.99155f, 0.12974f}, {-1, 0, 0}, {0, -0.12974f, -0.99155f}}, {0, 0.27911f, 0.0131f}},     // the chest
                           {{{0, -0.53931f, -0.84211f}, {-1, 0, 0}, {0, 0.84211f, -0.53931f}}, {0, 0.49789f, -0.01658f}},   // the neck
                           {{{0, -0.95227f, -0.30524f}, {-1, 0, 0}, {0, 0.30524f, -0.95227f}}, {0, 0.55593f, 0.07405f}}};  // the head
constexpr V3 kNeck{0, 0.4834f, -0.0194f}, kHead{0, 0.5788f, 0.0303f};  // Peter's own
constexpr V3 kBack{0, 0.012f, -0.055f};                               // from the mask's face to his
V3 Turned(const Rig& g, int part, int rest, V3 v) { return Apply(g.r[g.of(part)], Inside(v, kRest[rest].r)); }

// how far the head has gone from the mask's place to his
float Gone() {
    if (g_t < 0) return MaskIsOff() ? 1.0f : 0.0f;
    const float rest = g_quit > 0 ? g_quit / kQuit : 1;
    return rest * (g_to ? Smooth(g_t / kChange) : 1 - Smooth((g_t - kChange) / (kAll_ - kChange)));
}
void Joints(Rig& g) {
    V3 &neck = g.p[g.of(Neck)], &head = g.p[g.of(Head)];
    if (MaskIsOff()) {
        const V3 n = g.pos(Spine2) + Turned(g, Spine2, 0, kNeck - kRest[0].p), h = n + Turned(g, Neck, 1, kHead - kNeck);
        neck = n + Turned(g, Neck, 1, kRest[1].p - kNeck);
        head = h + Turned(g, Head, 2, kRest[2].p - kHead);
    } else {
        neck = neck + Turned(g, Neck, 1, kBack) * (0.4f * Gone());
        head = head + Turned(g, Head, 2, kBack) * Gone();
    }
}

// from the jaw up over the face to the crown and off, or the other way; laid over the game's animation
static void Hands(Rig& g, V3 facing) {
    const Rig was = g;
    const Axes body = Level(facing);
    const float w = Smooth(g_t / kRaise) * (1 - Smooth((g_t - kRaise - kSlide) / kLower)) * (g_quit > 0 ? g_quit / kQuit : 1);
    float s = Smooth((g_t - kRaise * 0.8f) / (kSlide + kRaise * 0.2f));
    if (!g_to) s = 1 - s;
    for (const int part : {Neck, Head}) {  // the head comes to meet them
        const int i = g.of(part);
        const M3 m = g.r[i];
        const float by = part == Neck ? 0.14f : 0.34f;
        g.put(i, {Rot(m.x, body.s, by), Rot(m.y, body.s, by), Rot(m.z, body.s, by)});
    }
    g.finish();
    const M3 head = g.r[g.of(Head)];
    const V3 up = head.x * -1, left = head.y, ahead = head.z * -1, middle = g.pos(Head) + Turned(g, Head, 2, kBack) * (Gone() - 0.2f);
    for (int k = 0; k < 2; k++) {
        const V3 out = k ? left * -1 : left;
        // where the palm is: along the jaw, over the eyes, over the hair
        const float high = Lerp(0.035f, 0.24f, s), over = std::sin(3.14159f * s), fore = 0.075f - 0.035f * s * s + 0.022f * over, side = 0.082f - 0.022f * over;
        const V3 palm = middle + up * high + ahead * fore + out * side;
        const V3 fingers = Unit(up * (0.95f - 0.35f * s) - out * (0.2f + 0.35f * over) + ahead * (0.12f - 0.75f * s * s));
        const V3 looks = Unit(ahead * (-0.55f - 0.3f * over) - out * 0.75f - up * (0.5f * s * s));
        g.arm(k, palm - fingers * 0.07f - looks * 0.015f, Unit(body.out(k) * 0.85f - body.u * 0.55f + body.f * 0.25f));
        g.hand(k, fingers, looks);
        g.fingers(k, 0.22f, 0.18f, 0.2f);
    }
    g.mix(was, w);
}

// Peter in his own clothes waits upright: the game has only Spider-Man's crouch for him. by: how much of it, 0 to 1
static void Upright(uint8_t* base, uint32_t hero, Rig& g, float by, float t) {
    const Rig was = g;
    const uint32_t po = X86_MEM32(hero + 0x14);
    const V3 at = Read(base, po + 0x30);
    const Axes way = Level(Read(base, po + 0x20));
    const float sole = 0.035f, ground = std::min(g.pos(Toe, 0).y, g.pos(Toe, 1).y) - sole;
    const float breath = std::sin(t * 1.7f), give = std::sin(t * 0.41f) * 0.7f + std::sin(t * 0.73f + 1) * 0.3f, glance = Smooth(std::sin(t * 0.29f) * 3 - 1.6f) - Smooth(std::sin(t * 0.23f + 2) * 3 - 1.7f);
    const float legs = Len(g.t[g.of(Calf)]) + Len(g.t[g.of(Foot)]), ankle = sole - g.t[g.of(Toe)].x;
    const V3 under{at.x, ground, at.z};
    const V3 hips = under + way.s * (0.02f * give) + way.u * (ankle + legs * 0.972f) - way.f * 0.02f;
    const Axes pelvis = way.turned(0.02f, 0.025f * give, 0), top = way.turned(0.07f + 0.008f * breath, -0.015f * give, 0.05f * glance), head = way.turned(0.06f, 0.02f * give, 0.45f * glance);
    g.trunk(hips, pelvis, top, head, 0.01f + 0.015f * breath, 0.01f + 0.015f * breath);
    for (int k = 0; k < 2; k++) {
        const float out = k ? 1.0f : -1.0f, turn = out * 0.24f;
        g.step(k, under + way.s * (out * 0.12f) + way.f * (k ? 0.05f : 0.13f), way.f * std::cos(turn) + way.s * std::sin(turn), 0, way.f + way.s * (out * 0.15f));
        const float reach = Len(g.t[g.of(Fore, k)]) + Len(g.t[g.of(Hand, k)]);
        const V3 wrist = g.pos(Upper, k) - way.u * (reach * 0.955f) + top.s * (out * 0.09f) + top.f * (0.07f + 0.01f * give);
        g.arm(k, wrist, Unit(top.s * (out * 0.5f) - top.f * 0.85f));
        g.relaxed(k);
    }
    g.mix(was, by);
}

// web_ropes.cpp: the same laid over a pose of its own (its Rig is this one: rig.inl)
bool UnmaskedLay(uint8_t* base, uint32_t hero, void* rig) {
    const float stands = PeterStands();
    if (g_t < 0 && !MaskIsOff() && stands <= 0) return false;
    Rig& g = *static_cast<Rig*>(rig);
    if (stands > 0) return g.bake(), Upright(base, hero, g, stands, g_clock), true;
    if (g_t >= 0) Hands(g, Read(base, X86_MEM32(hero + 0x14) + 0x20)), g.finish();
    Joints(g);
    return true;
}

static uint32_t g_posed = 0, g_bones = 0;
// crowd.cpp, round the drawing of the hero: his bones as ours for it
bool UnmaskedPose(uint8_t* base, uint32_t hero) {
    constexpr uint32_t kRing = 8, kRoom = 100;
    static uint32_t ring = 0, turn = 0, to = 0, drawn = 0;
    const float stands = PeterStands();
    if ((g_t < 0 && !MaskIsOff() && stands <= 0) || !X86_MEM32(hero + 0x14)) return false;
    const uint32_t skeleton = X86_MEM32(hero + 0x118), many = skeleton ? X86_MEM32(skeleton + 0x10) : 0;
    if (!many || many > kRoom) return false;
    if (drawn != X86_MEM32(kFrame) || !to) {  // once a picture; the game's own bones are put back when ours have been read
        static Rig rig;
        if (!rig.load(base, hero)) return false;
        if (!ring) ring = mem::AllocContiguousHost(kRing * kRoom * 64, 64);
        if (!ring) return false;
        if (g_t >= 0) Hands(rig, Read(base, X86_MEM32(hero + 0x14) + 0x20));
        if (stands > 0) Upright(base, hero, rig, stands, g_clock);
        else if (!agent::On() || agent::Knob("masknojoint") == 0) Joints(rig);  // agent knob: 1 the suit's own joints
        drawn = X86_MEM32(kFrame);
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
void UnmaskedUnpose(uint8_t* base) { X86_MEM32(g_posed + 0xC) = g_bones; }

#endif
