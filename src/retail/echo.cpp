// Miles. Now and then, far off between the buildings, somebody else swings through the city: the player's own way of long
// ago, in the user's own Miles suit. Nothing says so anywhere: no text, no dot on the map, no line in a menu or the log.
//
// Kept while Spider-Man goes about the open city: his way (keys where a curve through them would be more than some cm off),
// which animations the game starts and how fast they run, the numbers its swing blends by, and his webs; echo_track.inl
// packs a minute of it into some 2 KB. Not in missions, races, calls for help, scenes, rooms or on ropes, and nothing one
// would remember: first swings, first moments in a new part of the city, long falls, being hit, standing about.
// It lives beside the program, a file for each save slot (moves-1.dat).
//
// Shown: a second animation player of the game's own gets what the hero's got then, so all of his 69 bones move as they
// did, and the hero's body is drawn once more with them (as crowd.cpp draws its people); painted_suit.h gives him the suit.
// He is only a picture: nothing meets him, no sound. The animation player (nal_anim_controller) is the hero's at [+0x74]:
// actor +4, skeleton +8, animations by name +0xC, usm_anim_player +0x14, the pose +0x40.
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "app/app.h"
#include "app/photo.h"
#include "core/agent.h"
#include "cpu/x86_ops.h"
#include "gpu/painted_suit.h"
#include "kernel/memory.h"

#ifdef _WIN32

float FrameSeconds();     // frame_wait.cpp
const float* FarView();   // far_city.cpp: the last picture's world to screen (640 x 480) matrix
bool MomentsRun();        // story_moments.cpp
int CellarZone();         // basement.cpp
bool HouseIn();           // house.cpp
bool RopeHands();         // web_ropes.cpp: on a rope of ours, or one in the hands
uint32_t SwingTube(uint8_t* base, uint32_t which, uint32_t* hand);  // web_tube.cpp: a swing's line while there is one

X86_EXTERN_FUNC(__imp__sub_00092850);  // nal_anim_controller::frame_advance(seconds, unseen, ?)
X86_EXTERN_FUNC(__imp__sub_00094320);  // play_base(animation, from, blend, ?, ?, handle)
X86_EXTERN_FUNC(__imp__sub_00095120);  // play_layer: 7
X86_EXTERN_FUNC(__imp__sub_000927A0);  // kill_domain(domain)
X86_EXTERN_FUNC(__imp__sub_000927C0);  // kill_domain(domain, blend)
X86_EXTERN_FUNC(__imp__sub_00092600);  // base time(t)
X86_EXTERN_FUNC(__imp__sub_00092630);  // layer time(priority, t)
X86_EXTERN_FUNC(__imp__sub_000926F0);  // base speed(s)
X86_EXTERN_FUNC(__imp__sub_00092710);  // layer speed(priority, s)
X86_EXTERN_FUNC(__imp__sub_000927D0);  // reset()
X86_EXTERN_FUNC(__imp__sub_000947B0);  // whether the base's animation makes its sounds and marks
X86_EXTERN_FUNC(__imp__sub_000947D0);  // and a layer's
X86_EXTERN_FUNC(__imp__sub_00098B70);  // als::state_machine::get_param(system, key)
X86_EXTERN_FUNC(__imp__sub_000AA2A0);  // usm_anim_player::usm_anim_player(player), the skeleton in ecx
X86_EXTERN_FUNC(__imp__sub_000AA900);  // its advance(seconds)
X86_EXTERN_FUNC(__imp__sub_000AAA90);  // its pose(&pose)
X86_EXTERN_FUNC(__imp__sub_00091560);  // an animation by its name's hash: the table in ecx, the actor in eax, &hash in edx
X86_EXTERN_FUNC(__imp__sub_00119A80);  // the actor's resources before the others'
X86_EXTERN_FUNC(__imp__sub_00119B00);
X86_EXTERN_FUNC(__imp__sub_000CF940);  // entity_base::update_abs_po
X86_EXTERN_FUNC(__imp__sub_000E0240);  // conglomerate::render
X86_EXTERN_FUNC(__imp__sub_00176B60);  // polytube::render
X86_EXTERN_FUNC(__imp__sub_00184D80);  // find_intersection
X86_EXTERN_FUNC(__imp__sub_002F9640);

namespace {

namespace suit = gpu::painted_suit;

// ---- the rules, all in one place

constexpr float kOld = 30 * 60;             // seconds played since then before it may be shown
constexpr uint32_t kOldSwings = 300;        // and swings
constexpr float kFirst = 40 * 60;           // seconds played before the first
constexpr float kLeastGap = 14 * 60, kMostGap = 50 * 60;  // between two; mostly nearer the least
constexpr float kNear = 62, kFar = 145;     // metres from the player a piece may be
constexpr float kGo = 80, kGone = 42;       // nearer than that he goes as soon as nothing sees him; at once
constexpr float kLeast = 5, kMost = 20;     // seconds he is about
constexpr float kLostSight = 330;           // farther than that nobody sees him
constexpr const char* kSuit = "Kostumum_3"; // assets/suits: the user's Miles

constexpr uint32_t kFirstSwings = 20;       // not kept
constexpr float kNew = 20;                  // seconds a part of the city is new
constexpr float kPart = 300;                // metres it is wide
constexpr float kFall = 60;                 // metres without a web
constexpr float kStands = 6;                // seconds without going anywhere
constexpr float kLongest = 60, kShortest = 9;  // seconds of a take
constexpr size_t kRoom = 600 << 10;         // bytes a slot; the dullest go first

constexpr uint32_t kWorld = 0x00507490, kSwingers = 0x0050E9A0, kSwinger = 0x9C;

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
uint32_t Bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
float Real(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }

#include "rig.inl"
#include "echo_track.inl"

double Knob(const char* name) { return agent::On() ? agent::Knob(name) : 0; }
float Knob(const char* name, float other) { const double v = Knob(name); return v > 0 ? float(v) : other; }
std::mt19937 g_dice{std::random_device{}()};
float Chance() { return std::uniform_real_distribution<float>(0, 1)(g_dice); }

// ---- calls into the game: with a stack of its own, all registers kept

template <class F> uint32_t Calling(X86Context& ctx, uint8_t* base, F f, std::initializer_list<uint32_t> args, uint32_t ecx = 0, uint32_t eax = 0, uint32_t edx = 0) {
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    uint32_t at = ctx.esp + 4;
    for (const uint32_t a : args) X86_MEM32(at) = a, at += 4;
    X86_MEM32(ctx.esp) = 0;
    ctx.ecx = ecx, ctx.eax = eax, ctx.edx = edx;
    f(ctx, base);
    const uint32_t r = ctx.eax;
    ctx = kept;
    return r;
}
uint32_t Virtual(X86Context& ctx, uint8_t* base, uint32_t self, uint32_t slot, std::initializer_list<uint32_t> args) {
    const uint32_t target = X86_MEM32(X86_MEM32(self) + slot);
    return Calling(ctx, base, [&](X86Context& c, uint8_t* b) { x86_icall(c, b, target); }, args, self);
}
bool Blocked(X86Context& ctx, uint8_t* base, V3 from, V3 to) {
    const X86Context kept = ctx;
    const uint32_t s = (ctx.esp - 0x120) & ~15u;
    std::memset(X86_HOST(s), 0, 0x90);
    Write(base, s + 0x40, from), Write(base, s + 0x50, to);
    X86_MEM32(s) = s + 0x50, X86_MEM32(s + 4) = X86_MEM32(0x00515874), X86_MEM32(s + 8) = s + 0x60, X86_MEM32(s + 0xC) = s + 0x70;
    ctx.ecx = s + 0x40, ctx.eax = X86_MEM32(0x00515870);
    ctx.esp = s - 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_00184D80(ctx, base);
    const bool found = ctx.eax & 0xFF;
    ctx = kept;
    return found;
}

// ---- what is kept, and its file: a mark, then records (what kind, how long, a check sum, the bytes), only ever added to;
// what is not whole at its end is not read

struct Take {
    uint32_t id = 0, swings = 0;    // how many there had been
    float played = 0, seconds = 0;  // how long it had been
    float fun = 0;
    bool used = false;
    std::vector<uint8_t> bytes;
    Track path;
};
struct Store {
    double played = 0;
    uint32_t swings = 0, next = 1;
    double due = 0;                      // played seconds; 0: none set yet
    std::map<uint32_t, float> parts;     // of the city that have been seen: when first, of played seconds
    std::vector<Take> takes;
};
Store g_store;
int g_slot = -1, g_want = -1;  // the save slot it belongs to; -1: not saved yet, it lives in memory
bool g_change = false;         // g_want is to be read
constexpr char kMagic[] = "USMV2\n\0";
enum : uint8_t { kTake = 1, kUsed, kClock, kSeenPart };

std::filesystem::path File(int slot) {
    return app::ExeDir() / ("moves-" + std::to_string(slot + 1) + (app::Instance() > 1 ? "-" + std::to_string(app::Instance()) : std::string()) + ".dat");
}
uint32_t Sum(const uint8_t* p, size_t n) {
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = c >> 1 ^ (0xEDB88320u & (0 - (c & 1)));
    }
    return ~c;
}
struct Bytes {
    std::vector<uint8_t> d;
    void u32(uint32_t v) { for (int i = 0; i < 4; i++) d.push_back(uint8_t(v >> i * 8)); }
    void f32(float v) { u32(Bits(v)); }
};
Bytes Record(uint8_t kind, const Bytes& b) {
    Bytes r;
    r.d.push_back(kind), r.u32(uint32_t(b.d.size())), r.u32(Sum(b.d.data(), b.d.size()));
    r.d.insert(r.d.end(), b.d.begin(), b.d.end());
    return r;
}
Bytes Of(const Take& t) {
    Bytes b;
    b.u32(t.id), b.u32(t.swings), b.f32(t.played), b.f32(t.seconds), b.f32(t.fun);
    b.d.insert(b.d.end(), t.bytes.begin(), t.bytes.end());
    return Record(kTake, b);
}
Bytes OfClock() {
    Bytes b;
    b.f32(float(g_store.played)), b.u32(g_store.swings), b.f32(float(g_store.due)), b.u32(g_store.next);
    return Record(kClock, b);
}
Bytes OfPart(uint32_t part, float when) {
    Bytes b;
    b.u32(part), b.f32(when);
    return Record(kSeenPart, b);
}
void Rewrite() {
    if (g_slot < 0) return;
    const auto path = File(g_slot);
    auto part = path;
    part += ".part";
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        f.write(kMagic, 8);
        auto put = [&](const Bytes& b) { f.write(reinterpret_cast<const char*>(b.d.data()), std::streamsize(b.d.size())); };
        put(OfClock());
        for (auto& [p, when] : g_store.parts) put(OfPart(p, when));
        for (const Take& t : g_store.takes)
            if (!t.used) put(Of(t));
        if (!f.flush()) return;
    }
    std::error_code ec;
    std::filesystem::rename(part, path, ec);
}
void Add(const Bytes& b) {
    if (g_slot < 0) return;
    std::error_code ec;
    if (!std::filesystem::exists(File(g_slot), ec)) return Rewrite();  // everything, this too
    std::ofstream f(File(g_slot), std::ios::binary | std::ios::app);
    f.write(reinterpret_cast<const char*>(b.d.data()), std::streamsize(b.d.size()));
}
bool PathOf(Take& t) {
    Clip c;
    if (!Unpack(t.bytes, c)) return false;
    t.path = std::move(c.path);
    return true;
}
void ReadStore(int slot) {
    g_store = {};
    std::ifstream f(File(slot), std::ios::binary);
    if (!f) return;
    const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();  // or a new one cannot take its place
    size_t at = 8;
    bool whole = d.size() >= 8 && !std::memcmp(d.data(), kMagic, 8);
    auto u32 = [&](size_t p) { uint32_t v; std::memcpy(&v, &d[p], 4); return v; };
    while (whole && at < d.size()) {
        const size_t p = at + 9;
        if (p > d.size() || u32(at + 1) > d.size() - p || Sum(d.data() + p, u32(at + 1)) != u32(at + 5)) { whole = false; break; }
        const uint32_t n = u32(at + 1);
        const uint8_t kind = d[at];
        at = p + n;
        if (kind == kTake && n > 20) {
            Take t;
            t.id = u32(p), t.swings = u32(p + 4), t.played = Real(u32(p + 8)), t.seconds = Real(u32(p + 12)), t.fun = Real(u32(p + 16));
            t.bytes.assign(d.begin() + std::ptrdiff_t(p) + 20, d.begin() + std::ptrdiff_t(at));
            if (PathOf(t)) g_store.next = std::max(g_store.next, t.id + 1), g_store.takes.push_back(std::move(t));
        } else if (kind == kUsed && n == 4) {
            const uint32_t id = u32(p);
            std::erase_if(g_store.takes, [&](const Take& t) { return t.id == id; });
        } else if (kind == kClock && n == 16) {
            g_store.played = Real(u32(p)), g_store.swings = u32(p + 4), g_store.due = Real(u32(p + 8)), g_store.next = std::max(g_store.next, u32(p + 12));
        } else if (kind == kSeenPart && n == 8) g_store.parts.emplace(u32(p), Real(u32(p + 4)));
    }
    if (!whole) {  // what is added now must not come after the broken end
        g_slot = slot;
        Rewrite();
    }
}
size_t Size() {
    size_t n = 0;
    for (const Take& t : g_store.takes) n += t.bytes.size() + 29;
    return n;
}
void MakeRoom() {
    const size_t room = size_t(Knob("echoroom", float(kRoom)));
    if (Size() <= room) return;
    std::erase_if(g_store.takes, [](const Take& t) { return t.used; });
    while (Size() > room * 9 / 10 && !g_store.takes.empty())
        g_store.takes.erase(std::min_element(g_store.takes.begin(), g_store.takes.end(), [](const Take& a, const Take& b) { return a.fun < b.fun; }));
    Rewrite();
}

// ---- the hero's animation player, and ours

uint32_t g_ctrl = 0;      // the hero's; only to compare: it goes with him, and he with a load or a change to Venom
uint32_t g_whose = 0;     // that hero's handle
uint32_t g_ghost = 0;     // ours: room for the player, a handle at +0x80, a hash at +0x90
bool g_ghosting = false;  // ours is worked out now
bool g_posing = false;    // the hero's is
float g_clock = 0;        // seconds the hero's has run
std::vector<std::pair<uint32_t, float>> g_params;  // what it asked the swing for in this picture
const Clip* g_play = nullptr;                      // what ours plays
float g_play_at = 0;
bool g_lost = false;  // it needs an animation that is not there

uint32_t ParamKey(uint8_t* base, uint32_t machine, uint32_t system, uint32_t key) {  // which of the system's machines, which number
    uint32_t which = 0;
    if (machine != system + 0x18)
        for (uint32_t p = X86_MEM32(system + 0xC), i = 1; p && p < X86_MEM32(system + 0x10); p += 4, i++)
            if (X86_MEM32(p) == machine) which = i;
    return which << 16 | (key & 0xFFFF);
}
bool MakeGhost(X86Context& ctx, uint8_t* base) {
    if (g_ghost) return true;
    if (!g_ctrl) return false;
    const uint32_t skel = X86_MEM32(g_ctrl + 8);
    static uint32_t room = 0;
    if (!room) room = mem::AllocSystem(0x100, 16);
    std::memset(X86_HOST(room), 0, 0x100);
    std::memcpy(X86_HOST(room), X86_HOST(g_ctrl), 0x14);
    std::memcpy(X86_HOST(room + 0x54), X86_HOST(g_ctrl + 0x54), 0x1C);
    X86_MEM32(room + 0x58) = X86_MEM32(room + 0x60) = room;
    Calling(ctx, base, __imp__sub_000AA2A0, {room + 0x14}, skel);
    X86_MEM32(room + 0x40) = Virtual(ctx, base, skel, 0x28, {});
    g_ghost = room;
    return true;
}
void Tell(X86Context& ctx, uint8_t* base, const Event& e) {  // ours, what the hero's was told
    uint32_t a[7];
    std::memcpy(a, e.a, sizeof a);
    if (e.op <= kLayer) {
        const uint32_t hero = X86_MEM32(g_ctrl + 4), res = X86_MEM32(hero + 0xBC);
        X86_MEM32(g_ghost + 0x90) = a[0];
        if (res) Calling(ctx, base, __imp__sub_00119A80, {res});
        a[0] = Calling(ctx, base, __imp__sub_00091560, {}, X86_MEM32(g_ctrl + 0xC), hero, g_ghost + 0x90);
        if (res) Calling(ctx, base, __imp__sub_00119B00, {});
        if (!a[0]) { g_lost = true; return; }
        const int last = kArgs[e.op] - 1;
        X86_MEM32(g_ghost + 0x80) = a[last], X86_MEM32(g_ghost + 0x84) = hero;
        a[last] = g_ghost + 0x80;
    }
    if (e.op == kSpeed) a[0] = Bits(float(int32_t(a[0])) / 256);
    g_ghosting = true;
    switch (e.op) {
        case kBase: Calling(ctx, base, __imp__sub_00094320, {a[0], a[1], a[2], a[3], a[4], a[5]}, g_ghost); break;
        case kLayer: Calling(ctx, base, __imp__sub_00095120, {a[0], a[1], a[2], a[3], a[4], a[5], a[6]}, g_ghost); break;
        case kSpeed: Calling(ctx, base, __imp__sub_000926F0, {a[0]}, g_ghost); break;
        case kEndDomain: Calling(ctx, base, __imp__sub_000927A0, {a[0]}, g_ghost); break;
        case kEndDomainIn: Calling(ctx, base, __imp__sub_000927C0, {a[0], a[1]}, g_ghost); break;
        case kBaseTime: Calling(ctx, base, __imp__sub_00092600, {a[0]}, g_ghost); break;
        case kLayerTime: Calling(ctx, base, __imp__sub_00092630, {a[0], a[1]}, g_ghost); break;
        case kLayerSpeed: Calling(ctx, base, __imp__sub_00092710, {a[0], a[1]}, g_ghost); break;
        default: Calling(ctx, base, __imp__sub_000927D0, {}, g_ghost);
    }
    g_ghosting = false;
}

struct Player {  // a clip played by ours, whatever the length of the pictures
    Clip clip;
    float t = 0;
    size_t next = 0;
    std::vector<float> bones;  // each about his middle

    void start(X86Context& ctx, uint8_t* base, float from) {  // with the last animation that began some time before
        Calling(ctx, base, __imp__sub_000927D0, {}, g_ghost);
        next = 0, g_lost = false;
        for (size_t i = 0; i < clip.events.size(); i++)
            if (clip.events[i].op == kBase && float(clip.events[i].t) * kTick <= std::max(0.0f, from - 1.5f)) next = i;
        t = clip.events.empty() ? 0 : float(clip.events[next].t) * kTick;
        go(ctx, base, from);
    }
    void go(X86Context& ctx, uint8_t* base, float to) {
        g_play = &clip;
        while (!g_lost) {
            const float then = next < clip.events.size() ? float(clip.events[next].t) * kTick : 1e9f;
            if (then <= t + 1e-4f && then < to - 1e-4f) { Tell(ctx, base, clip.events[next++]); continue; }
            const float step = std::min({then, to, t + 1 / 20.0f}) - t;
            if (step <= 1e-5f) break;
            g_play_at = t + step;
            g_ghosting = true;
            Calling(ctx, base, __imp__sub_000AA900, {Bits(step)}, g_ghost + 0x14);
            g_ghosting = false;
            t += step;
        }
        g_play = nullptr;
    }
    void pose(X86Context& ctx, uint8_t* base, uint32_t many) {
        static uint32_t out = 0;
        if (!out) out = mem::AllocSystem(200 * 64, 16);
        const uint32_t at = g_ghost + 0x40;
        g_play = &clip, g_play_at = t, g_ghosting = true;
        Calling(ctx, base, __imp__sub_000AAA90, {at}, g_ghost + 0x14);
        Virtual(ctx, base, X86_MEM32(X86_MEM32(at)), 0x18, {X86_MEM32(at), out});
        g_ghosting = false, g_play = nullptr;
        bones.resize(size_t(many) * 16);
        std::memcpy(bones.data(), X86_HOST(out), size_t(many) * 64);
    }
    void place(float* m) const {  // where he is, as a matrix
        float q[4];
        clip.turn.read(t, q);
        const M3 r = ToM3(Even({q[0], q[1], q[2], q[3]}));
        const V3 p = clip.at(t);
        const float all[16] = {r.x.x, r.x.y, r.x.z, 0, r.y.x, r.y.y, r.y.z, 0, r.z.x, r.z.y, r.z.z, 0, p.x, p.y, p.z, 1};
        std::memcpy(m, all, 64);
    }
};

void Mul(const float* a, const float* b, float* to) {  // both only turn, size and move; to is neither
    for (int r = 0; r < 4; r++) {
        for (int k = 0; k < 3; k++) to[r * 4 + k] = a[r * 4] * b[k] + a[r * 4 + 1] * b[4 + k] + a[r * 4 + 2] * b[8 + k] + (r == 3 ? b[12 + k] : 0);
        to[r * 4 + 3] = r == 3 ? 1.0f : 0.0f;
    }
}
void About(const float* a, const float* b, float* to) {  // a in b's axes
    const V3 x{b[0], b[1], b[2]}, y{b[4], b[5], b[6]}, z{b[8], b[9], b[10]}, p{b[12], b[13], b[14]};
    for (int r = 0; r < 4; r++) {
        const V3 v = r == 3 ? V3{a[12], a[13], a[14]} - p : V3{a[r * 4], a[r * 4 + 1], a[r * 4 + 2]};
        to[r * 4] = Dot(v, x), to[r * 4 + 1] = Dot(v, y), to[r * 4 + 2] = Dot(v, z), to[r * 4 + 3] = r == 3 ? 1.0f : 0.0f;
    }
}

// the hero's bones: which matrix of the skeleton's each is, and which of the pose's, that are all about his middle
struct Bone1 {
    int own = 0, about = 0;
};
struct Body {
    uint32_t hero = 0, many = 0;
    std::vector<Bone1> list;
    int hand[2] = {-1, -1};
    bool look(uint8_t* base, uint32_t e) {
        const uint32_t skeleton = X86_MEM32(e + 0x118), own = skeleton ? X86_MEM32(skeleton + 0xC) : 0, n = X86_MEM16(e + 0xCC), from = X86_MEM32(e + 0xC8);
        many = skeleton ? X86_MEM32(skeleton + 0x10) : 0;
        list.clear(), hero = 0, hand[0] = hand[1] = -1;
        if (!own || !many || many > 150 || !from || n > 200) return false;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t b = X86_MEM32(from + i * 4), slot = b ? (X86_MEM32(b + 0x14) - own) / 64 : many, about = b ? X86_MEM8(b + 0x42) : 0;
            if (slot >= many || !about || about > X86_MEM16(e + 0xE4)) continue;
            for (int h = 0; h < 2; h++)
                if (X86_MEM32(b + 0x10) == kHandNames[h]) hand[h] = int(slot);
            list.push_back({int(slot), int(about) - 1});
        }
        if (list.empty()) return false;
        hero = e;
        return true;
    }
} g_body;

// where all of the skeleton's matrices are with the bones so and the body there; what is no bone keeps its place about the body
void Whole(uint8_t* base, const std::vector<float>& bones, const float* place, std::vector<float>& to) {
    const uint32_t own = X86_MEM32(X86_MEM32(g_body.hero + 0x118) + 0xC);
    float was[16], one[16], about[16];
    std::memcpy(was, X86_HOST(X86_MEM32(g_body.hero + 0x14)), 64);
    to.resize(size_t(g_body.many) * 16);
    std::vector<uint8_t> has(g_body.many);
    for (const Bone1& b : g_body.list) has[size_t(b.own)] = 1;
    for (uint32_t i = 0; i < g_body.many; i++) {
        if (has[i]) continue;
        std::memcpy(one, X86_HOST(own + i * 64), 64);
        About(one, was, about), Mul(about, place, &to[i * 16]);
    }
    for (const Bone1& b : g_body.list) Mul(&bones[size_t(b.about) * 16], place, &to[size_t(b.own) * 16]);
}

// ---- keeping

struct Taking {
    bool on = false;
    float from = 0;       // g_clock then
    float played = 0, fun = 0;
    uint32_t swings = 0;
    Seen path, turn;
    std::map<uint32_t, Seen> params;
    std::vector<Event> events;
    std::vector<Web> webs;
    int32_t speed = 0;
    std::vector<std::vector<float>> bones;  // to compare with, for the tests
    std::vector<std::array<float, 16>> places;
} g_take;
bool g_may = false;       // the hero may be kept now
int g_web[2] = {-1, -1};  // of g_take.webs, while it is there
bool g_had_web[2] = {};
float g_top = 0;          // how high since the last web
float g_health = 0, g_still = 0, g_moving = 0, g_flush = 0;
V3 g_was, g_stood;
bool g_away = false;      // drawn otherwise than its animations say
size_t g_bytes = 0;
float g_kept = 0;
double g_pack_ms = 0;

void Compare(X86Context& ctx, uint8_t* base, const Taking& k, const Clip& clip);

void End(X86Context& ctx, uint8_t* base, float drop) {  // the take so far, without its last seconds
    if (!std::exchange(g_take.on, false)) return;
    Taking k = std::move(g_take);
    g_take = {}, g_web[0] = g_web[1] = -1;
    const float whole = k.path.t.empty() ? 0 : k.path.t.back(), until = whole - drop;
    if (until < Knob("echoshort", kShortest)) return;
    const auto began = std::chrono::steady_clock::now();
    auto cut = [&](Seen& s, size_t wide) {
        const size_t n = size_t(std::upper_bound(s.t.begin(), s.t.end(), until) - s.t.begin());
        s.t.resize(n), s.v.resize(n * wide);
    };
    const uint32_t ticks = uint32_t(until / kTick);
    Clip c;
    c.lasts = ticks;
    cut(k.path, 3), cut(k.turn, 4);
    Fit(c.path, k.path, 0.04f, 0.12f, 0.75f);
    Fit(c.turn, k.turn, 1 / 256.0f, 0.03f, 1.0f);
    for (auto& [key, s] : k.params) {
        cut(s, 1);
        if (s.t.empty()) continue;
        const auto [lo, hi] = std::minmax_element(s.v.begin(), s.v.end());
        const float range = std::max(*hi - *lo, std::max(std::fabs(*hi), std::fabs(*lo)) * 0.05f);
        Track t;
        Fit(t, s, std::max(range / 250, 1e-5f), std::max(range * 0.015f, 1e-4f), 10);
        c.keys.push_back(key), c.values.push_back(std::move(t));
    }
    for (const Event& e : k.events) if (e.t < ticks) c.events.push_back(e);
    for (Web w : k.webs) if (w.t < ticks) w.lasts = std::min(w.lasts, ticks - w.t), c.webs.push_back(w);
    Take t;
    t.bytes = Packed(c);
    t.id = g_store.next++, t.swings = k.swings, t.played = k.played, t.seconds = until;
    float far_off = 0;
    for (float at = 1; at < until; at += 1) far_off += Len(c.at(at) - c.at(at - 1));
    t.fun = (far_off / 20 + 2 * float(c.webs.size())) / until;
    g_bytes += t.bytes.size() + 29, g_kept += until;
    const bool good = PathOf(t);
    g_pack_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    if (agent::On())
        agent::Out("echo kept %u: %.1f s in %u bytes, path %d turn %d numbers %d events %d webs %d fun %.2f, %.2f ms; %.0f KB an hour, %u kept, %u KB in all", t.id, t.seconds, uint32_t(t.bytes.size()),
                   c.path.keys(), c.turn.keys(), int(c.keys.size()), int(c.events.size()), int(c.webs.size()), t.fun, g_pack_ms, double(g_bytes) / g_kept * 3.6, uint32_t(g_store.takes.size() + 1), uint32_t(Size() >> 10));
    if (!good) return;
    if (Knob("echocheck")) {
        Clip back;
        if (Unpack(t.bytes, back)) Compare(ctx, base, k, back);
    }
    const Bytes b = Of(t), clock = OfClock();
    g_store.takes.push_back(std::move(t));
    Add(b), Add(clock);
    MakeRoom();
}

void Note(uint8_t op, uint8_t* base, const X86Context& ctx) {  // the hero's player is told something
    if (!g_may) return;
    Event e;
    e.op = op;
    for (int i = 0; i < kArgs[op]; i++) e.a[i] = X86_MEM32(ctx.esp + 4 + uint32_t(i) * 4);
    if (op <= kLayer) {
        uint32_t& handle = e.a[kArgs[op] - 1];
        if (!e.a[0] || !handle) return;
        e.a[0] = X86_MEM32(e.a[0] + 8), handle = X86_MEM32(handle);
    }
    if (op == kBase && !g_take.on) {  // it begins with an animation that begins
        if (g_store.swings < uint32_t(Knob("echofirst", float(kFirstSwings))) || g_still > 1) return;
        g_take = {};
        g_take.on = true, g_take.from = g_clock, g_take.played = float(g_store.played), g_take.swings = g_store.swings;
        g_web[0] = g_web[1] = -1;
    }
    if (!g_take.on) return;
    e.t = uint32_t(std::lround((g_clock - g_take.from) / kTick));
    if (op == kBase) g_take.speed = 256;  // as the game begins one
    if (op == kSpeed) {
        const int32_t s = int32_t(std::lround(Real(e.a[0]) * 256));
        if (std::abs(s - g_take.speed) <= std::abs(g_take.speed) / 20) return;
        e.a[0] = uint32_t(g_take.speed = s);
    }
    g_take.events.push_back(e);
}

void Sample(X86Context& ctx, uint8_t* base, uint32_t hero, float dt) {  // the picture that has just been
    const uint32_t m = X86_MEM32(hero + 0x14);
    const V3 at = Read(base, m + 0x30);
    const M3 r{Read(base, m), Read(base, m + 0x10), Read(base, m + 0x20)};
    const uint32_t body = X86_MEM32(hero + 0x68);
    const float health = body ? X86_MEMF32(body + 0x200) : 0;
    const float moved = Len(at - g_was);
    const bool jumped = moved > 8 && moved > dt * 90;
    g_was = at;
    // webs
    bool any = false;
    for (uint32_t i = 0; i < 2; i++) {
        uint32_t hand = 0;
        const uint32_t s = kSwingers + i * kSwinger, tube = SwingTube(base, i, &hand);
        const bool there = hand && tube && (X86_MEM32(tube + 4) >> 9 & 1);
        const V3 to = Read(base, s + 0x54);
        any |= there;
        if (there && !g_had_web[i]) g_store.swings++;
        g_had_web[i] = there;
        if (!g_take.on) continue;
        const uint32_t now = uint32_t(std::lround((g_clock - g_take.from) / kTick));
        if (there && g_web[i] >= 0) {
            Web& w = g_take.webs[size_t(g_web[i])];
            if (w.lasts = now - w.t; Len(V3{float(w.to[0]), float(w.to[1]), float(w.to[2])} * 0.1f - to) > 0.5f) g_web[i] = -1;
        }
        if (there && g_web[i] < 0 && Len(to - at) < 200) {
            g_web[i] = int(g_take.webs.size());
            g_take.webs.push_back({hand == kHandNames[1], now, 1, {int32_t(std::lround(to.x * 10)), int32_t(std::lround(to.y * 10)), int32_t(std::lround(to.z * 10))}});
        }
        if (!there) g_web[i] = -1;
    }
    // nothing one would remember
    if (any || at.y > g_top) g_top = at.y;
    const float down = g_top - at.y;
    if (moved < 0.03f && dt > 0) g_moving = 0;
    else if ((g_moving += dt) > 0.3f) g_top = down < 3 ? at.y : g_top;
    if (moved * 4 < dt) g_top = at.y;  // under a quarter of a metre a second: on something
    if (Len(at - g_stood) > 1.5f) g_stood = at, g_still = 0;
    else g_still += dt;
    const uint32_t part = uint32_t(int(at.x / kPart) + 100) << 16 | uint32_t(int(at.z / kPart) + 100);
    auto [seen, fresh] = g_store.parts.emplace(part, float(g_store.played));
    if (fresh) Add(OfPart(part, seen->second));
    const float fresh_for = Knob("echonew", kNew);
    const bool strange = fresh_for >= 1 && float(g_store.played) - seen->second < fresh_for;
    float drop = -1;
    const char* why = "";
    if (!g_may) drop = 1, why = "busy";
    if (jumped) drop = 0.5f, why = "jumped";
    if (g_away) drop = 0.5f, why = "drawn otherwise";
    if (strange) drop = 0, why = "a new part of the city";
    if (g_still > kStands) drop = kStands - 1, why = "stands";
    if (down > kFall) drop = 6, why = "a long fall";
    if (health < g_health - 0.5f) drop = 5, why = "hit";
    if (at.y < -0.6f) drop = 8, why = "water";
    g_health = health, g_away = false;
    if (g_take.on && drop >= 0) {
        if (agent::On()) agent::Out("echo take ends at %.1f s: %s", g_clock - g_take.from, why);
        End(ctx, base, drop);
    }
    if (drop >= 0) g_may = false;  // until the next picture that has nothing of it
    if (!g_take.on) return;
    Taking& k = g_take;
    const float t = g_clock - k.from;
    if (!k.path.t.empty() && t <= k.path.t.back()) return;
    Quat q = ToQuat(r);
    if (const size_t n = k.turn.v.size(); n && q.w * k.turn.v[n - 4] + q.x * k.turn.v[n - 3] + q.y * k.turn.v[n - 2] + q.z * k.turn.v[n - 1] < 0) q = {-q.w, -q.x, -q.y, -q.z};
    k.path.t.push_back(t), k.turn.t.push_back(t);
    for (const float v : {at.x, at.y, at.z}) k.path.v.push_back(v);
    for (const float v : {q.w, q.x, q.y, q.z}) k.turn.v.push_back(v);
    for (auto& [key, v] : g_params) {
        Seen& s = k.params[key];
        if (!s.t.empty() && s.t.back() >= t) continue;
        if (!s.t.empty() && t - s.t.back() > 0.1f) {  // not asked for in between: it stays until the next swing
            const float held = s.v.back();
            s.t.push_back(t - 0.01f), s.v.push_back(held);
        }
        s.t.push_back(t), s.v.push_back(v);
    }
    if (Knob("echocheck")) {
        const uint32_t many = X86_MEM16(hero + 0xE4);
        auto& b = k.bones.emplace_back(size_t(many) * 16);
        std::memcpy(b.data(), X86_HOST(X86_MEM32(hero + 0xE0)), b.size() * 4);
        std::memcpy(k.places.emplace_back().data(), X86_HOST(m), 64);
    }
    if (t >= Knob("echolong", kLongest)) End(ctx, base, 0);
}

V3 PlaceOf(const std::array<float, 16>& m) { return {m[12], m[13], m[14]}; }
// the test: the take from its bytes, played at two rates, against what was there
void Compare(X86Context& ctx, uint8_t* base, const Taking& k, const Clip& clip) {
    if (k.bones.empty() || !MakeGhost(ctx, base)) return;
    for (const int parts : {1, 2, 5}) {  // as it was; at twice and five times the pictures a second
        Player p;
        p.clip = clip;
        const auto began = std::chrono::steady_clock::now();
        p.start(ctx, base, 0);
        double sum = 0, off = 0;
        float worst = 0, when = 0, far_off = 0;
        int n = 0, many = 0, steps = 0, bad = 0;
        for (size_t i = 1; i < k.path.t.size() && i < k.bones.size(); i++, steps++) {
            const float was = k.path.t[i - 1], t = k.path.t[i];
            for (int j = 1; j <= parts; j++) p.go(ctx, base, was + (t - was) * float(j) / float(parts));
            p.pose(ctx, base, uint32_t(k.bones[0].size() / 16));
            if (t < 0.5f) continue;
            float place[16];
            std::vector<float> a, b;
            p.place(place);
            Whole(base, k.bones[i], k.places[i].data(), a), Whole(base, p.bones, place, b);
            const float path = Len(V3{place[12], place[13], place[14]} - V3{k.places[i][12], k.places[i][13], k.places[i][14]});
            off += path, far_off = std::max(far_off, path), n++;
            float most = 0;
            for (const Bone1& one : g_body.list) {
                const float* x = &a[size_t(one.own) * 16 + 12];
                const float* y = &b[size_t(one.own) * 16 + 12];
                const float d = Len(V3{x[0], x[1], x[2]} - V3{y[0], y[1], y[2]});
                sum += d, many++, most = std::max(most, d);
            }
            if (most > worst) worst = most, when = t;
            bad += most > 0.25f;
            if (parts == 1 && Knob("echocheck") > 1 && most > 0.25f) {
                std::string line;
                char b2[80];
                for (size_t j = 0; j < clip.keys.size(); j++) {
                    float v = 0, w = 0;
                    clip.values[j].read(t, &v);
                    const Seen& q = k.params.at(clip.keys[j]);
                    for (size_t x = 0; x < q.t.size(); x++) if (q.t[x] <= t + 1e-4f) w = q.v[x];
                    std::snprintf(b2, sizeof b2, " %X %.3f/%.3f", clip.keys[j], w, v), line += b2;
                }
                float wide[2] = {};
                for (const Bone1& one : g_body.list)
                    for (int side = 0; side < 2; side++) {
                        const float* x = &(side ? b : a)[size_t(one.own) * 16 + 12];
                        wide[side] = std::max(wide[side], Len(V3{x[0], x[1], x[2]} - PlaceOf(k.places[i])));
                    }
                agent::Out("echo off %.2f at %.2f:%s; from the middle %.2f, ours %.2f", most, t, line.c_str(), wide[0], wide[1]);
            }
        }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - began).count();
        agent::Out("echo check in %d: %d pictures; way off %.3f m, most %.3f; bones off %.3f m, most %.3f at %.2f s, over 0.25 m in %d; lost %d, %.0f us a picture", parts, n, off / std::max(n, 1), far_off,
                   sum / std::max(many, 1), worst, when, bad, g_lost, us / std::max(steps, 1));
    }
    Calling(ctx, base, __imp__sub_000927D0, {}, g_ghost);
}

// ---- showing

struct Sight {
    bool on = false;
    uint32_t id = 0;
    Player p;
    float seen = 0, about = 0, lasts = 0;  // seconds in the picture; since he came; he is to be there
    float hidden = 0;                      // since he was last seen
    int look = 0;
    bool there = true;                     // seen when last looked
    float nearest = 1e9f;
    float test[3] = {};                    // moved by, for the tests
} g_sight;
float g_search = 0;
uint32_t g_ring = 0;
double g_cost = 0;

struct Eye {
    V3 at;
    const float* m;
    bool sees(V3 p, float edge) const {  // in the picture, or no more than so much of it beside it
        const float w = p.x * m[3] + p.y * m[7] + p.z * m[11] + m[15];
        if (w < 1) return false;
        const float x = (p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12]) / w, y = (p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13]) / w;
        return x > -640 * edge && x < 640 * (1 + edge) && y > -480 * edge && y < 480 * (1 + edge);
    }
};
bool Hidden(X86Context& ctx, uint8_t* base, const Eye& eye, V3 p, float edge) {
    if (!eye.sees(p, edge) || Len(p - eye.at) > kLostSight) return true;
    return Blocked(ctx, base, eye.at, p + V3{0, 0.9f, 0}) && Blocked(ctx, base, eye.at, p - V3{0, 0.7f, 0});
}

void Gone(X86Context* ctx, uint8_t* base, const char* why) {
    if (!std::exchange(g_sight.on, false)) return;
    suit::OtherBeyond(0);
    if (ctx && g_ghost) Calling(*ctx, base, __imp__sub_000927D0, {}, g_ghost);
    const bool counts = g_sight.seen > 1;
    if (counts) {
        const float x = Chance();
        g_store.due = g_store.played + (kLeastGap + (kMostGap - kLeastGap) * x * x) * Knob("echotime", 1);
        for (Take& t : g_store.takes) if (t.id == g_sight.id && !Knob("echokeep")) t.used = true;
        Bytes b;
        b.u32(g_sight.id);
        if (!Knob("echokeep")) Add(Record(kUsed, b));
    } else g_store.due = g_store.played + (60 + 120 * Chance()) * Knob("echotime", 1);
    Add(OfClock());
    if (agent::On()) agent::Out("echo gone: %s; about %.1f s, seen %.1f, nearest %.0f m, hidden %d, next in %.0f s, %.0f us a picture", why, g_sight.about, g_sight.seen, g_sight.nearest, !g_sight.there, g_store.due - g_store.played, g_cost);
}

void Show(X86Context& ctx, uint8_t* base, const Take& t, float from) {
    Sight s;
    if (!MakeGhost(ctx, base) || !Unpack(t.bytes, s.p.clip)) return;
    const auto began = std::chrono::steady_clock::now();
    s.p.start(ctx, base, from);
    if (g_lost) {
        if (agent::On()) agent::Out("echo %u: an animation is not there", t.id);
        return;
    }
    s.on = true, s.id = t.id, s.lasts = kLeast + 3 + (kMost - kLeast - 5) * Chance();
    g_sight = std::move(s);
    if (agent::On()) agent::Out("echo shown: %u from %.1f s of %.1f, kept %.0f s ago, %.1f ms", t.id, from, t.seconds, g_store.played - t.played, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
}

void Search(X86Context& ctx, uint8_t* base, const Eye& eye, V3 at, V3 speed) {
    const float old = kOld * Knob("echotime", 1), swings = float(kOldSwings) * Knob("echotime", 1);
    std::vector<std::pair<float, const Take*>> may;
    for (const Take& t : g_store.takes) {
        const float age = float(g_store.played) - t.played;
        if (t.used || age < old || float(g_store.swings - t.swings) < swings || t.seconds < kLeast + 4) continue;
        may.push_back({std::pow(std::max(Chance(), 1e-6f), 1 / age), &t});  // the older the likelier
    }
    std::sort(may.begin(), may.end(), [](auto& a, auto& b) { return a.first > b.first; });
    int looked = 0;
    for (size_t i = 0; i < may.size() && i < 24 && looked < 4; i++) {
        const Track& path = may[i].second->path;
        const int n = int(may[i].second->seconds * 2);
        std::vector<V3> p(static_cast<size_t>(n));
        for (int k = 0; k < n; k++) {
            float v[4];
            path.read(float(k) / 2, v);
            p[size_t(k)] = {v[0], v[1], v[2]};
        }
        auto fits = [&](int k, float later) {  // not near the player now, nor where they are going
            const V3 next = at + speed * std::min(later, 3.0f);
            return Len(p[size_t(k)] - at) > kNear && Len(p[size_t(k)] - next) > kNear && Len(p[size_t(k)] - at) < kFar;
        };
        const int first = 3 + int(Chance() * 8);
        for (int k = first; k + 14 < n && looked < 4; k += 5) {
            bool good = true;
            for (int j = 0; j < 14 && good; j += 2) good = fits(k + j, float(j) / 2);
            if (!good) continue;
            looked++;
            // comes from where nothing sees him to where he is seen for a while
            if (!Hidden(ctx, base, eye, p[size_t(k)], 0.1f)) continue;
            int seen = 0;
            for (int j = 2; j < 14; j += 2) seen += !Hidden(ctx, base, eye, p[size_t(k + j)], -0.03f);
            if (agent::On() && Knob("echolog") > 0) agent::Out("echo looks at %u from %.1f: %d seen, %.0f m away", may[i].second->id, float(k) / 2, seen, Len(p[size_t(k)] - at));
            if (seen < 3) continue;
            return Show(ctx, base, *may[i].second, float(k) / 2);
        }
    }
}

void Follow(X86Context& ctx, uint8_t* base, const Eye& eye, V3 at, float dt) {
    const auto began = std::chrono::steady_clock::now();
    Sight& s = g_sight;
    s.p.go(ctx, base, s.p.t + dt);
    s.p.pose(ctx, base, X86_MEM16(g_body.hero + 0xE4));
    const V3 p = s.p.clip.at(s.p.t) + V3{s.test[0], s.test[1], s.test[2]};
    const float d = Len(p - at);
    s.nearest = std::min(s.nearest, d), s.about += dt;
    if (++s.look % 3 == 0) s.there = !Hidden(ctx, base, eye, p, 0.05f);
    if (s.there) s.seen += dt, s.hidden = 0;
    else s.hidden += dt;
    g_cost += (std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - began).count() - g_cost) * 0.05;
    if (agent::On() && Knob("echolog") > 1 && s.look % 5 == 0) {
        const float w = p.x * eye.m[3] + p.y * eye.m[7] + p.z * eye.m[11] + eye.m[15];
        agent::Out("echo at %.1f %.1f %.1f, t %.2f, %.0f m away, seen now %d for %.1f, on the screen %.0f %.0f", p.x, p.y, p.z, s.p.t, d, s.there, s.seen, (p.x * eye.m[0] + p.y * eye.m[4] + p.z * eye.m[8] + eye.m[12]) / w,
                   (p.x * eye.m[1] + p.y * eye.m[5] + p.z * eye.m[9] + eye.m[13]) / w);
    }
    if (Knob("echostay")) {
        if (s.p.t > s.p.clip.seconds() - 0.1f) Gone(&ctx, base, "its end");
        return;
    }
    if (g_lost) return Gone(&ctx, base, "an animation is not there");
    if (d < kGone) return Gone(&ctx, base, "the player is near");
    if (s.p.t > s.p.clip.seconds() - 0.1f) return Gone(&ctx, base, "its end");
    if (s.there) return;
    if (d < kGo && (s.seen > 1.5f || d < kNear - 6)) return Gone(&ctx, base, "the player comes, unseen");
    if (s.about > s.lasts) return Gone(&ctx, base, "out of sight");
    if (s.hidden > 6) return Gone(&ctx, base, "out of sight for long");
}

bool g_drawing = false;  // his body is put into the picture
float g_moved = 0;

bool Same(uint8_t* base, uint32_t hero) { return g_ctrl && X86_MEM32(hero + 0x74) == g_ctrl && X86_MEM32(hero + 0x1C) == g_whose; }  // the one all this is about
bool Mine(uint32_t c) { return g_ctrl && c == g_ctrl && !g_ghosting; }

}  // namespace

// ---- from the other files

// story_moments.cpp, at each step of the game in play, before its own: free: Spider-Man in the open city and nothing goes on
void EchoFrame(X86Context& ctx, uint8_t* base, uint32_t hero, uint32_t cam, bool quiet) {
    if (std::exchange(g_change, false)) {
        g_slot = g_want;
        if (g_slot >= 0) ReadStore(g_slot);
        else g_store = {};
        g_health = g_flush = 0;
    }
    const float dt = std::clamp(FrameSeconds(), 0.0f, 0.1f);
    const uint32_t m = hero ? X86_MEM32(hero + 0x14) : 0;
    if (!m || !Same(base, hero)) return;
    if (g_body.hero != hero && !g_body.look(base, hero)) return;
    if (g_still < 60) g_store.played += dt;
    const V3 before = g_was, at = Read(base, m + 0x30);
    const bool roams = quiet && !MomentsRun() && !CellarZone() && !HouseIn() && !app::photo::On();
    g_away |= RopeHands();
    if (!roams) g_may = false;
    const auto began = std::chrono::steady_clock::now();
    Sample(ctx, base, hero, dt);
    g_may = roams;
    if ((g_flush += dt) > 120) g_flush = 0, Add(OfClock());
    if (static double done = 0; agent::On() && Knob("echoask") != done) {
        // agent knob "echoask", each new value: 1 how much there is, 2 the last take is shown wherever the player is, 3 he goes, 4 the take ends here, 5 a sighting is due now
        done = Knob("echoask");
        const int what = int(done) % 10;
        if (what == 1) {
            float seconds = 0;
            for (const Take& t : g_store.takes) {
                float p[4];
                t.path.read(t.seconds / 2, p);
                if (seconds += t.seconds; Knob("echolog") > 0) agent::Out("echo take %u: %.0f s, middle %.0f %.0f %.0f, fun %.2f, kept %.0f s and %u swings ago", t.id, t.seconds, p[0], p[1], p[2], t.fun, g_store.played - t.played, g_store.swings - t.swings);
            }
            agent::Out("echo has %u takes, %.0f s, %u KB, slot %d, played %.0f s, %u swings, due %.0f, parts %u, taking %d, suit ready %d, keeping costs %.1f us", uint32_t(g_store.takes.size()), seconds,
                       uint32_t(Size() >> 10), g_slot, g_store.played, g_store.swings, g_store.due, uint32_t(g_store.parts.size()), g_take.on, suit::OtherReady(kSuit), g_moved);
        }
        if (what == 2 && !g_store.takes.empty()) {
            Gone(&ctx, base, "asked");
            const float from = Knob("echofrom", 0.5f);
            Show(ctx, base, g_store.takes.back(), from);
            if (const float ahead = float(Knob("echoahead")); ahead > 0 && g_sight.on) {  // that far before the camera instead
                const V3 to = at + Unit(Read(base, X86_MEM32(cam + 0x14) + 0x20)) * ahead - g_sight.p.clip.at(from);
                g_sight.test[0] = to.x, g_sight.test[1] = to.y + float(Knob("echoup")), g_sight.test[2] = to.z;
            }
        }
        if (what == 3) Gone(&ctx, base, "asked");
        if (what == 4) End(ctx, base, 0);
        if (what == 5) g_store.due = g_store.played;
    }
    if (g_store.due <= 0) g_store.due = kFirst * Knob("echotime", 1) + 300 * Chance() * Knob("echotime", 1);
    const V3 speed = dt > 1e-4f && Len(at - before) < 8 ? (at - before) * (1 / dt) : V3{};
    const Eye eye{Read(base, X86_MEM32(cam + 0x14) + 0x30), FarView()};
    const bool shows = roams || (Knob("echostay") > 0);
    if (g_sight.on) {
        if (!shows) Gone(&ctx, base, "something goes on");
        else Follow(ctx, base, eye, at, dt);
        if (const float pin = float(Knob("echopin")); pin > 0 && g_sight.on) {  // always that far before the camera, to look at him
            const uint32_t view = X86_MEM32(cam + 0x14);
            const V3 to = eye.at + Unit(Read(base, view + 0x20)) * pin + Unit(Read(base, view)) * float(Knob("echoside")) + V3{0, float(Knob("echoup")), 0} - g_sight.p.clip.at(g_sight.p.t);
            g_sight.test[0] = to.x, g_sight.test[1] = to.y, g_sight.test[2] = to.z;
        }
    } else if (shows && g_store.played >= g_store.due && (g_search += dt) > 0.4f) {
        g_search = 0;
        // his suit is read when it is time, and the hero must be in the clothes it is made for
        if (suit::OtherReady(kSuit)) Search(ctx, base, eye, at, speed);
    }
    if (agent::On()) g_moved += (std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - began).count() - g_moved) * 0.02f;
}
void EchoGone() {  // story_moments.cpp: the title, or a load
    if (!g_ctrl) return;
    g_take = {}, g_may = false, g_web[0] = g_web[1] = -1;
    Gone(nullptr, nullptr, "a load");
    Add(OfClock());
    g_ctrl = g_ghost = 0, g_body = {};
}
void EchoNew() { g_want = -1, g_change = true; }
void EchoLoad(int slot) { g_want = slot, g_change = true; }
void EchoSave(int slot) {
    if (g_change || slot == g_slot) return Add(OfClock());
    g_slot = slot;
    Rewrite();
}

// crowd.cpp, after the hero has been drawn: Miles with him. posed: the hero was drawn otherwise than its animations say
void EchoDraw(X86Context& ctx, uint8_t* base, uint32_t e, bool posed) {
    g_away |= posed;
    if (!g_sight.on || e != g_body.hero || !Same(base, e) || g_sight.p.bones.empty() || (app::photo::On() && !Knob("echostay")) || MomentsRun() || !suit::OtherReady(kSuit)) return;
    constexpr uint32_t kTurns = 6, kBlock = 152 * 64;
    static uint32_t turn = 0, frame = 0;
    if (!g_ring) g_ring = mem::AllocContiguousHost(kTurns * kBlock, 64);
    const uint32_t bones = X86_MEM32(e + 0x118);
    if (!g_ring || !bones || X86_MEM32(bones + 0x10) != g_body.many) return;
    static std::vector<float> all;
    float place[16];
    g_sight.p.place(place);
    for (int i = 0; i < 3; i++) place[12 + i] += g_sight.test[i];
    if (frame != X86_MEM32(0x004E5E94)) frame = X86_MEM32(0x004E5E94), turn++;  // nglFrame
    Calling(ctx, base, __imp__sub_000CF940, {0}, 0, 0, e);  // the hero's own bones where they belong, before they are read
    Whole(base, g_sight.p.bones, place, all);
    const uint32_t to = g_ring + turn % kTurns * kBlock, own = X86_MEM32(bones + 0xC);
    std::memcpy(X86_HOST(to), place, 64);
    std::memcpy(X86_HOST(to + 64), all.data(), all.size() * 4);
    float root[16], was[16], about[16], hero[16];
    std::memcpy(hero, X86_HOST(X86_MEM32(e + 0x14)), 64), std::memcpy(was, X86_HOST(bones + 0x20), 64);
    About(was, hero, about), Mul(about, place, root);
    const uint32_t matrix = X86_MEM32(e + 0x14), from = X86_MEM32(e + 0xC), f1 = X86_MEM32(e + 4), f2 = X86_MEM32(e + 8);
    static std::vector<uint8_t> kept;
    kept.assign(X86_HOST(own), X86_HOST(own) + g_body.many * 64);
    std::memcpy(X86_HOST(bones + 0x20), root, 64);
    X86_MEM32(e + 0x14) = X86_MEM32(e + 0xC) = to;
    X86_MEM32(bones + 0xC) = to + 64;
    X86_MEM32(e + 4) = f1 | 0x200;
    X86_MEM32(e + 8) = f2 & ~(1u << 28);
    suit::OtherBeyond(Knob("echonear", 24));
    g_drawing = true;
    Calling(ctx, base, __imp__sub_000E0240, {Bits(1.0f)}, e);
    g_drawing = false;
    std::memcpy(X86_HOST(own), kept.data(), kept.size());
    std::memcpy(X86_HOST(bones + 0x20), was, 64);
    X86_MEM32(e + 0x14) = matrix, X86_MEM32(e + 0xC) = from, X86_MEM32(bones + 0xC) = own, X86_MEM32(e + 4) = f1, X86_MEM32(e + 8) = f2;
    // his webs: the game's line with other points (web_ropes.cpp, RopeDraw)
    const uint32_t tube = SwingTube(base, 0, nullptr), now = uint32_t(g_sight.p.t / kTick);
    if (!tube || !X86_MEM32(tube + 0xD0)) return;
    static uint32_t ours = 0;
    if (!ours) ours = mem::AllocSystem(0x300, 16);
    for (const Web& w : g_sight.p.clip.webs) {
        if (w.t > now || now >= w.t + w.lasts || g_body.hand[w.hand & 1] < 0) continue;
        const float* h = &all[size_t(g_body.hand[w.hand & 1]) * 16 + 12];
        const V3 hand{h[0], h[1], h[2]}, end = V3{float(w.to[0]), float(w.to[1]), float(w.to[2])} * 0.1f + V3{g_sight.test[0], g_sight.test[1], g_sight.test[2]};
        const V3 tip = Mix(hand, end, std::min(1.0f, float(now - w.t + 2) * kTick / 0.12f)), mid = Mix(hand, tip, 0.5f);
        const uint32_t po = ours + 0x200, points = po + 0x40;
        std::memcpy(X86_HOST(ours), X86_HOST(tube), 0x17C);
        std::memset(X86_HOST(po), 0, 0x40);
        for (uint32_t i = 0; i < 4; i++) X86_MEMF32(po + i * 20) = 1;
        Write(base, po + 0x30, mid);
        for (uint32_t i = 0; i < 5; i++) Write(base, points + i * 12, Mix(hand, tip, float(i) / 4) - mid);
        X86_MEM32(ours + 4) |= 0x200;
        X86_MEM32(ours + 0xC) = X86_MEM32(ours + 0x14) = po;
        X86_MEM32(ours + 8) &= ~(1u << 28);
        X86_MEM8(ours + 0x79) = 0;
        X86_MEM32(ours + 0x84) = points, X86_MEM32(ours + 0x88) = X86_MEM32(ours + 0x8C) = points + 5 * 12;
        X86_MEMF32(ours + 0xFC) = -1;
        Calling(ctx, base, __imp__sub_00176B60, {Bits(1.0f)}, ours);
    }
}

// ---- the game's hooks

#define ALSO(at, op) X86_FUNC(sub_##at) { if (Mine(ctx.ecx)) Note(op, base, ctx); __imp__sub_##at(ctx, base); }
ALSO(00094320, kBase)
ALSO(00095120, kLayer)
ALSO(000927A0, kEndDomain)
ALSO(000927C0, kEndDomainIn)
ALSO(00092600, kBaseTime)
ALSO(00092630, kLayerTime)
ALSO(000926F0, kSpeed)
ALSO(00092710, kLayerSpeed)
ALSO(000927D0, kReset)

X86_FUNC(sub_002F9640) {  // which model of a mesh (eax) for how far it is: the hero has none from 30 m on
    if (!g_drawing) return __imp__sub_002F9640(ctx, base);
    ctx.esp += 4;  // the first
}
X86_FUNC(sub_000947B0) {
    __imp__sub_000947B0(ctx, base);
    if (g_ghosting) ctx.eax &= ~0xFFu;
}
X86_FUNC(sub_000947D0) {
    __imp__sub_000947D0(ctx, base);
    if (g_ghosting) ctx.eax &= ~0xFFu;
}
X86_FUNC(sub_00098B70) {  // this in ecx; gives a float
    if ((!g_ghosting && !g_posing) || X86_MEM32(ctx.esp) == 0x0009CA2C) return __imp__sub_00098B70(ctx, base);  // there the game throws it away
    const uint32_t key = ParamKey(base, ctx.ecx, X86_MEM32(ctx.esp + 4), X86_MEM32(ctx.esp + 8));
    if (g_ghosting) {
        float v = 0;
        if (g_play)
            for (size_t i = 0; i < g_play->keys.size(); i++) if (g_play->keys[i] == key) g_play->values[i].read(g_play_at, &v);
        ctx.esp += 12;
        x87_push(ctx, v);
        return;
    }
    __imp__sub_00098B70(ctx, base);
    const float v = float(X87_ST(0));
    for (auto& p : g_params) if (p.first == key) return void(p.second = v);
    g_params.push_back({key, v});
}
X86_FUNC(sub_00092850) {  // this in ecx
    const uint32_t self = ctx.ecx, world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    if (!hero || X86_MEM32(self + 4) != hero || self != X86_MEM32(hero + 0x74)) return __imp__sub_00092850(ctx, base);
    if (!Same(base, hero)) g_ctrl = self, g_whose = X86_MEM32(hero + 0x1C), g_ghost = 0, g_body = {}, g_take = {}, g_sight.on = false, suit::OtherBeyond(0);
    const float dt = X86_MEMF32(ctx.esp + 4);
    g_posing = true, g_params.clear();
    __imp__sub_00092850(ctx, base);
    g_posing = false;
    g_clock += dt;
    if (g_clock > 4096 && !g_take.on) g_clock = 0;  // or its small steps are lost
}

#endif
