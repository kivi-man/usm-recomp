// Web ropes that stay in the city: a system the game never had, on a key of its own (G; a pad's left stick click).
//
// Tapped: a web is stuck where the player stands (wall, ground, another rope), its other end in a hand; tapped again
// that end is stuck where they are then, and the rope hangs between the two, or falls loose where there is nothing to
// stick to; with a rope in each hand the two become one. Held: the camera comes over the shoulder with a crosshair, and
// the mouse buttons shoot a web from the left or the right hand at what is there: a wall, a rope, an enemy, a car. Z and
// X reel in and let out what the hands hold. A tight rope is walked on, a slacker one is climbed along with both hands,
// a loose one holds by one hand. Enemies on a tight rope are pulled along; cars are braked: one rope snaps, two hold.
//
// A rope is a chain of 32 pieces (Verlet) that hangs, lies on what the game collides with (find_intersection), goes
// round corners and sleeps once it is still. It is drawn as the game's own web line: a copy of its tube
// (web_polytube, 0x0050EA30) with our points, so with its material and its texture; the splats are the game's too.
//
// The player on a rope: what they hold is a point with weight, kept no farther from either end than the rope is long.
// Standing, a small level slab under them is put into the lists the game collides with (basement.cpp's ListFor), so the
// game itself stands, walks, turns and jumps; hanging, their place is set each step and the body is posed
// for the drawing only (rope_pose.inl; RopePose is called round conglomerate::render by crowd.cpp).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "core/agent.h"
#include "core/input.h"
#include "core/log.h"
#include "core/rope_hud.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"

float FrameSeconds();  // frame_wait.cpp
uint32_t SwingTube(uint8_t* base, uint32_t which, uint32_t* hand);  // web_tube.cpp: a swing's line while there is one
#ifdef _WIN32
bool UnmaskedLay(uint8_t* base, uint32_t hero, void* rig);  // unmasked.cpp: Peter's neck, the hands at the mask (rig.inl's Rig)
#else
static bool UnmaskedLay(uint8_t*, uint32_t, void*) { return false; }
#endif

namespace {

constexpr uint32_t kWorld = 0x00507490;      // g_world_ptr: the player at +0x230
constexpr uint32_t kCutScenes = 0x00520860;  // g_cut_scene_player: +0xE1, +0xE2 one plays
constexpr uint32_t kScene = 0x004E5B10;      // nglCurScene
constexpr uint32_t kFrame = 0x004E5E94;      // nglFrame
constexpr uint32_t kHandles = 0x00501730;    // the entities by handle: 0x2800 of (entity, handle)
constexpr uint32_t kThinkers = 0x00507AD8;   // list of ai_core: body +0x64
constexpr uint32_t kCars = 0x0051C210, kPeds = 0x0051C234;  // vectors: begin, end; the entity's handle +0x60, +0x3C

constexpr int kSeg = 32, kIters = 20;
constexpr size_t kMost = 64;
constexpr float kLongest = 250, kSimulated = 170, kShown = 450, kLeastBridge = 1.5f, kTaut = 0.02f, kDamp = 0.985f;
constexpr float kWalkSlack = 0.03f, kHandsSlack = 0.15f, kStretch = 0.003f, kShotSpeed = 140;
constexpr float kMostPull = 0.6f, kLeastReel = 1.5f, kCarBrake = 4, kCarSnap = 1, kHandBrake = 3.2f, kResist = 0.8f;
constexpr float kRadius = 0.07f, kFriction = 0.35f, kStill = 0.0015f;
constexpr int kStillFrames = 45;
constexpr float kRange = 60, kReel = 6, kFoe = 0.75f, kTap = 0.25f, kAimAfter = 0.2f;
constexpr float kGrab = 0.9f, kAgain = 0.35f, kHangJump = 9, kEnd = 0.8f, kWallNear = 2.2f, kSide = 0.3f;
constexpr float kFeet = 0.8f, kHands = 0.78f;  // from the player's middle down to the feet, up to hands on a rope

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

uint32_t Entity(uint8_t* base, uint32_t handle) {
    const uint32_t table = X86_MEM32(kHandles), i = handle & 0x3FFF;
    return handle && table && i < 0x2800 && X86_MEM32(table + i * 8 + 4) == handle ? X86_MEM32(table + i * 8) : 0;
}
uint32_t Handle(uint8_t* base, uint32_t e) {  // 0 if the table does not know it by the one it carries
    const uint32_t h = X86_MEM32(e + 0x1C);
    return Entity(base, h) == e ? h : 0;
}

// ---- the ropes

struct Hold {  // what an end is stuck to, if it can move
    enum Kind { None, OnRope, Enemy, Car } kind = None;
    uint32_t id = 0;  // the rope's, or the entity's handle
    float t = 0;      // along the rope, 0 to 1
    V3 local;         // in the car's axes
    bool body() const { return kind == Enemy || kind == Car; }
};
struct Target {
    V3 at, n;
    Hold hold;
};
enum class Mode { Hand, Bridge, Loose };  // the second end: in a hand, stuck, free
struct Rope {
    uint32_t id = 0;
    V3 p[kSeg + 1], q[kSeg + 1];
    V3 a, b, an;
    Hold ha, hb;
    Mode mode = Mode::Hand;
    int hand = -1;  // 0 left, 1 right
    float len = 0, ground[kSeg + 1];
    int gi = 0, k = -1, still = 0;
    bool loaded = false;
    float load_t = 0;
    V3 load;
    bool flying = false;
    V3 from, to, to_n;
    Hold to_hold;
    float fly = 0, fly_time = 0;
    float strain = 0, out = 0, touching = 0;
    bool strained = false, has_prev = false;
    V3 b_prev;

    bool pinned() const { return mode != Mode::Loose; }
    bool body() const { return ha.body() || hb.body(); }
    float slack() const {
        if (!pinned()) return 1e9f;
        const float d = Len(a - b);
        return d > 1e-3f ? std::max(0.0f, len - d) / d : 1e9f;
    }
    float rest(int i) const {
        if (k < 0 || !loaded) return len / kSeg;
        const float la = load_t * len;
        return i < k ? la / float(k) : (len - la) / float(kSeg - k);
    }
    V3 at(float t, int* piece = nullptr, float* part = nullptr) const {
        float s = std::clamp(t, 0.0f, 1.0f) * len;
        for (int i = 0; i < kSeg; i++) {
            const float r = rest(i);
            if (s <= r || i == kSeg - 1) {
                const float u = r > 1e-6f ? std::clamp(s / r, 0.0f, 1.0f) : 0;
                if (piece) *piece = i, *part = u;
                return Mix(p[i], p[i + 1], u);
            }
            s -= r;
        }
        return p[kSeg];
    }
};
struct Near {
    Rope* rope = nullptr;
    V3 at;
    float t = 0, away = 1e9f;
};

std::vector<std::unique_ptr<Rope>> g_ropes;
uint32_t g_ids = 0;
Rope* g_held[2] = {};

Rope* Find(uint32_t id) {
    for (auto& r : g_ropes)
        if (r->id == id) return r.get();
    return nullptr;
}
Near Closest(Rope& r, V3 p) {
    Near n;
    int bi = 0;
    float bu = 0;
    if (!r.loaded) r.k = -1;
    for (int i = 0; i < kSeg; i++) {
        const V3 d = r.p[i + 1] - r.p[i];
        const float l2 = Dot(d, d), u = l2 > 1e-9f ? std::clamp(Dot(p - r.p[i], d) / l2, 0.0f, 1.0f) : 0;
        const V3 c = r.p[i] + d * u;
        if (const float away = Len(c - p); away < n.away) n.away = away, n.at = c, bi = i, bu = u;
    }
    float s = bu * r.rest(bi);
    for (int i = 0; i < bi; i++) s += r.rest(i);
    n.t = r.len > 1e-6f ? std::clamp(s / r.len, 0.0f, 1.0f) : 0;
    n.rope = &r;
    return n;
}

// ---- the player

enum class On { None, Walk, Two, One };
struct Player {
    On on = On::None;
    uint32_t rope = 0;
    float t = 0, speed = 0, walked = 0;
    V3 x, v;       // what they hold or stand on, and its speed
    int hand = 1;  // of One
    float again = 0, act = 9;
    V3 pos, was, vel, facing{0, 0, 1};
    bool ground = false, wall = false, air = false;
    V3 up{0, 1, 0};
} g_me;

uint32_t g_hero = 0;
V3 g_hands[2];
float g_key_time = 0;
bool g_key = false, g_used = false, g_aiming = false, g_left = false, g_right = false, g_jump = false;
float g_aim = 0;  // how much of the aiming camera is in the picture
V3 g_eye, g_ahead{0, 0, 1};
V3 g_shot;        // where the last web went
constexpr float kShotTime = 0.62f, kTieTime = 0.62f, kJoinTime = 0.6f;
float g_shooting[2] = {};  // time left of the gesture
// for the poses (rope_pose.inl)
float g_tied = 0, g_joined = 0, g_fall = 0, g_since = 0;  // time left of those gestures; how fast they lately fell; time not posed yet
V3 g_tied_at, g_tied_n, g_palm[2];  // the palms as last shown, from the hero's middle
int g_tied_hand = 0, g_reeling = 0;
bool g_posed = false;
float g_acted = 9;  // since a button that is no running
bool g_own_ray = false;
uint32_t g_slab = 0;
bool g_slab_on = false;
V3 g_slab_at;
double g_ray_us = 0;

}  // namespace

X86_EXTERN_FUNC(__imp__sub_00184D80);  // find_intersection
X86_EXTERN_FUNC(__imp__sub_00176B60);  // polytube::render
X86_EXTERN_FUNC(__imp__sub_00068EA0);  // ai::swing_inode::do_web_splat
X86_EXTERN_FUNC(__imp__sub_00128BC0);  // web_sounds_manager::add_web_sound
X86_EXTERN_FUNC(__imp__sub_000C8200);  // physical_interface::set_velocity
X86_EXTERN_FUNC(__imp__sub_000CF940);  // entity_base::update_abs_po
X86_EXTERN_FUNC(__imp__sub_000ADF80);  // an actor's physical_interface

namespace {

struct Hit {
    V3 at, n;
    float d = 0;
};
bool Ray(X86Context& ctx, uint8_t* base, V3 from, V3 to, Hit& hit) {
    const auto kept = ctx;
    const uint32_t s = (ctx.esp - 0x120) & ~15u;
    ctx.esp = s;
    std::memset(X86_HOST(s), 0, 0x90);
    Write(base, s + 0x40, from);
    Write(base, s + 0x50, to);
    X86_MEM32(s) = s + 0x50;
    X86_MEM32(s + 4) = X86_MEM32(0x00515874);
    X86_MEM32(s + 8) = s + 0x60;
    X86_MEM32(s + 0xC) = s + 0x70;
    ctx.ecx = s + 0x40;
    ctx.eax = X86_MEM32(0x00515870);
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    g_own_ray = true;
    __imp__sub_00184D80(ctx, base);
    g_own_ray = false;
    const bool found = ctx.eax & 0xFF;
    ctx = kept;
    if (!found) return false;
    hit.at = Read(base, s + 0x60);
    hit.n = Unit(Read(base, s + 0x70));
    if (Dot(hit.n, to - from) > 0) hit.n = hit.n * -1;
    hit.d = Len(hit.at - from);
    return true;
}

void Splat(X86Context& ctx, uint8_t* base, V3 at, V3 n) {
    const auto kept = ctx;
    ctx.esp = (ctx.esp - 0x40) & ~15u;
    Write(base, ctx.esp, at);
    Write(base, ctx.esp + 12, n);
    X86_MEM32(ctx.esp + 24) = X86_MEM32(0x00515860);
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_00068EA0(ctx, base);
    ctx = kept;
}

void Sound(X86Context& ctx, uint8_t* base) {  // the game's web shot
    uint32_t name = 0;
    for (const char* c = "swing"; *c; c++) name = name * 33 + uint32_t(*c);
    const auto kept = ctx;
    ctx.esp = (ctx.esp - 0x60) & ~15u;
    Write(base, ctx.esp + 0x20, g_me.pos);
    X86_MEM32(ctx.esp) = g_hero;
    X86_MEM32(ctx.esp + 4) = ctx.esp + 0x20;
    X86_MEM32(ctx.esp + 8) = name;
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_00128BC0(ctx, base);
    ctx = kept;
}

// the game works out where a thing is in the city when it is asked for: until then +8 has bit 28
void Fresh(X86Context& ctx, uint8_t* base, uint32_t e, bool all = false) {  // all: with everything on it, as before drawing
    if (!all && !(X86_MEM32(e + 8) >> 28 & 1)) return;
    const auto kept = ctx;
    ctx.esp = (ctx.esp - 0x40) & ~15u;
    X86_MEM32(ctx.esp) = all ? 0 : 1;
    ctx.edx = e;
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_000CF940(ctx, base);
    ctx = kept;
}

void SetVelocity(X86Context& ctx, uint8_t* base, uint32_t who, V3 v) {
    if (X86_MEM32(X86_MEM32(who) + 0x128) != 0x000ADF80) return;
    const auto kept = ctx;
    ctx.esp = (ctx.esp - 0x60) & ~15u;
    const uint32_t s = ctx.esp;
    Write(base, s + 0x20, v);
    ctx.ecx = who;
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_000ADF80(ctx, base);
    if (ctx.eax) {
        ctx.esp = s;
        X86_MEM32(s) = s + 0x20;
        ctx.ecx = 0;
        ctx.esp -= 4;
        X86_MEM32(ctx.esp) = 0;
        __imp__sub_000C8200(ctx, base);
    }
    ctx = kept;
}

void Put(uint8_t* base, uint32_t who, V3 at) {  // its place in the city and in what holds it, the same with nothing
    for (const uint32_t m : {X86_MEM32(who + 0x14), X86_MEM32(who + 0xC)})
        if (m) Write(base, m + 0x30, at);
}

// where what an end is stuck to has it now; false once that is gone
bool Follow(uint8_t* base, const Hold& h, V3& at) {
    if (h.kind == Hold::OnRope) {
        const Rope* r = Find(h.id);
        if (r) at = r->at(h.t);
        return r != nullptr;
    }
    const uint32_t e = Entity(base, h.id), m = e ? X86_MEM32(e + 0x14) : 0;
    if (!m) return false;
    const V3 mid = Read(base, m + 0x30);
    if (h.kind == Hold::Enemy) at = mid + V3{0, 0.3f, 0};
    else at = mid + Read(base, m) * h.local.x + Read(base, m + 0x10) * h.local.y + Read(base, m + 0x20) * h.local.z;
    return true;
}

void Remove(Rope* r) {
    for (Rope*& h : g_held)
        if (h == r) h = nullptr;
    for (auto& x : g_ropes)
        for (Hold* h : {&x->ha, &x->hb})
            if (h->kind == Hold::OnRope && h->id == r->id) *h = {};  // the end stays where it was
    if (g_me.rope == r->id) g_me.on = On::None, g_me.rope = 0;
    std::erase_if(g_ropes, [&](auto& x) { return x.get() == r; });
}
void LetGo(Rope* r) {
    if (r->hand >= 0) g_held[r->hand] = nullptr;
    r->hand = -1;
    if (r->flying) return Remove(r);
    r->mode = Mode::Loose;
    r->still = 0;
}

Rope* Take(int side, V3 at, V3 n, Hold hold) {  // a new rope: this end there, the other in a hand
    if (g_held[side]) side = 1 - side;
    if (g_ropes.size() >= kMost)
        for (auto& r : g_ropes)  // the oldest that nobody uses
            if (r->hand < 0 && !r->loaded) {
                Remove(r.get());
                break;
            }
    auto made = std::make_unique<Rope>();
    Rope* r = made.get();
    r->id = ++g_ids;
    r->a = at, r->an = n, r->ha = hold, r->hand = side, r->b = g_hands[side];
    std::fill(std::begin(r->ground), std::end(r->ground), -1e9f);
    for (int i = 0; i <= kSeg; i++) r->p[i] = r->q[i] = Mix(r->a, r->b, float(i) / kSeg);
    g_held[side] = r;
    g_ropes.push_back(std::move(made));
    return r;
}

Rope* MyRope() { return g_me.on == On::None ? nullptr : Find(g_me.rope); }

void Leave() {
    if (Rope* r = MyRope()) r->loaded = false, r->k = -1, r->still = 0;
    g_me.on = On::None;
    g_me.rope = 0;
    g_slab_on = false;
}

// what a web can be stuck to where the player is
bool Anchor(X86Context& ctx, uint8_t* base, Target& t) {
    if (Rope* r = MyRope()) {
        if (r->hand >= 0) return false;
        t = {r->at(g_me.t), {0, 1, 0}, {Hold::OnRope, r->id, g_me.t, {}}};
        return true;
    }
    if (g_me.air) return false;
    const V3 up = g_me.wall ? g_me.up : V3{0, 1, 0};
    Hit h;
    if (!Ray(ctx, base, g_me.pos, g_me.pos - up * 1.8f, h)) return false;
    t = {h.at + h.n * 0.03f, h.n, {}};
    return true;
}

void Join(X86Context& ctx, uint8_t* base) {
    Rope *l = g_held[0], *r = g_held[1];
    if (l->flying || r->flying) return;
    g_joined = kJoinTime;
    std::vector<V3> chain;
    for (int i = 0; i <= kSeg; i++) chain.push_back(l->p[i]);
    for (int i = kSeg - 1; i >= 0; i--) chain.push_back(r->p[i]);
    std::vector<float> run{0};
    for (size_t i = 1; i < chain.size(); i++) run.push_back(run.back() + Len(chain[i] - chain[i - 1]));
    auto made = std::make_unique<Rope>();
    Rope* n = made.get();
    n->id = ++g_ids;
    n->mode = Mode::Bridge;
    n->a = l->a, n->an = l->an, n->b = r->a, n->ha = l->ha, n->hb = r->ha;
    n->len = std::max(l->len + r->len, Len(n->a - n->b));
    std::fill(std::begin(n->ground), std::end(n->ground), -1e9f);
    size_t j = 0;
    for (int i = 0; i <= kSeg; i++) {
        const float s = run.back() * float(i) / kSeg;
        while (j + 2 < chain.size() && run[j + 1] < s) j++;
        const float piece = run[j + 1] - run[j];
        n->p[i] = n->q[i] = Mix(chain[j], chain[j + 1], piece > 1e-6f ? (s - run[j]) / piece : 0);
    }
    for (auto& x : g_ropes)
        for (Hold* h : {&x->ha, &x->hb}) {
            if (h->kind != Hold::OnRope || n->len < 1e-3f) continue;
            if (h->id == l->id) h->t = h->t * l->len / n->len, h->id = n->id;
            else if (h->id == r->id) h->t = 1 - h->t * r->len / n->len, h->id = n->id;
        }
    Remove(l);
    Remove(r);
    g_ropes.push_back(std::move(made));
    Sound(ctx, base);
}

void Tap(X86Context& ctx, uint8_t* base) {
    if (g_held[0] && g_held[1]) return Join(ctx, base);
    Rope* r = g_held[0] ? g_held[0] : g_held[1];
    if (r && r->flying) return;
    Target t;
    const bool there = Anchor(ctx, base, t);
    if (there) g_tied = kTieTime, g_tied_at = t.at, g_tied_n = t.n, g_tied_hand = r ? r->hand : 0;
    if (r) {
        if (!there) return LetGo(r);
        g_held[r->hand] = nullptr;
        r->hand = -1;
        if (Len(t.at - r->a) < kLeastBridge) return Remove(r);  // the same place: never mind
        r->mode = Mode::Bridge;
        r->b = t.at;
        r->hb = t.hold;
        r->len = std::max(r->len, Len(r->a - r->b));
        r->still = 0;
    } else {
        if (!there) return;
        r = Take(0, t.at, t.n, t.hold);
        r->len = Len(r->a - r->b);
    }
    if (t.hold.kind == Hold::None) Splat(ctx, base, t.at, t.n);
    Sound(ctx, base);
}

// ---- aiming

// where a ray enters a car's box; its middle is a little above the entity's place
bool CarHit(uint8_t* base, uint32_t e, V3 o, V3 d, float& s, V3& local) {
    const uint32_t m = X86_MEM32(e + 0x14);
    const V3 to = o - Read(base, m + 0x30);
    const V3 axis[3] = {Read(base, m), Read(base, m + 0x10), Read(base, m + 0x20)};
    constexpr float low[3] = {-0.95f, 0.1f, -2.3f}, high[3] = {0.95f, 1.35f, 2.3f};
    float in = 0, out = s;
    for (int i = 0; i < 3; i++) {
        const float p = Dot(to, axis[i]), v = Dot(d, axis[i]);
        if (std::fabs(v) < 1e-6f) {
            if (p < low[i] || p > high[i]) return false;
            continue;
        }
        float t0 = (low[i] - p) / v, t1 = (high[i] - p) / v;
        if (t0 > t1) std::swap(t0, t1);
        in = std::max(in, t0), out = std::min(out, t1);
        if (in > out) return false;
    }
    if (in <= 0) return false;
    s = in;
    const V3 at = to + d * in;
    local = {Dot(at, axis[0]), Dot(at, axis[1]), Dot(at, axis[2])};
    return true;
}

template <class F>
void Foes(uint8_t* base, F&& f) {  // everybody who thinks but the player and the people of the street
    const uint32_t head = X86_MEM32(kThinkers), end = head ? X86_MEM32(head + 4) : 0;
    if (!end) return;
    int most = 400;
    for (uint32_t at = X86_MEM32(end); at != end && most--; at = X86_MEM32(at)) {
        const uint32_t core = X86_MEM32(at + 8), body = core ? X86_MEM32(core + 0x64) : 0;
        if (!body || body == g_hero || X86_MEM32(body + 4) >> 11 & 1 || !X86_MEM32(body + 0x14)) continue;
        bool ped = false;
        for (uint32_t p = X86_MEM32(kPeds); p && p < X86_MEM32(kPeds + 4) && !ped; p += 4)
            if (const uint32_t who = X86_MEM32(p)) ped = Entity(base, X86_MEM32(who + 0x3C)) == body;
        if (!ped) f(body);
    }
}

bool Aim(X86Context& ctx, uint8_t* base, Target& t) {
    const V3 chest = g_me.pos + V3{0, 0.5f, 0}, d = g_ahead;
    // from beside the player on: what is between them and the camera is not meant
    const V3 o = g_eye + d * std::max(0.0f, Dot(chest - g_eye, d));
    float reach = kRange + 3;
    bool found = false;
    Hit h;
    if (Ray(ctx, base, o, o + d * reach, h)) {
        reach = h.d;
        t = {h.at + h.n * 0.03f, h.n, {}};
        found = true;
    }
    for (uint32_t at = X86_MEM32(kCars); at && at < X86_MEM32(kCars + 4); at += 4) {
        const uint32_t car = X86_MEM32(at), handle = car ? X86_MEM32(car + 0x60) : 0, e = Entity(base, handle);
        V3 local;
        if (!e || !X86_MEM32(e + 0x14) || !CarHit(base, e, o, d, reach, local)) continue;
        t = {o + d * reach, d * -1, {Hold::Car, handle, 0, local}};
        found = true;
    }
    Foes(base, [&](uint32_t body) {
        const V3 c = Read(base, X86_MEM32(body + 0x14) + 0x30) + V3{0, 0.3f, 0};
        const float s = Dot(c - o, d);
        const uint32_t handle = Handle(base, body);
        if (!handle || s <= 0 || s >= reach || Len(o + d * s - c) > kFoe) return;
        reach = s;
        t = {c, d * -1, {Hold::Enemy, handle, 0, {}}};
        found = true;
    });
    // a rope comes first
    const Rope* mine = MyRope();
    float best = reach;
    for (auto& r : g_ropes) {
        if (r->hand >= 0 || r.get() == mine) continue;
        for (int i = 0; i < kSeg; i++) {
            const V3 ab = r->p[i + 1] - r->p[i], ao = o - r->p[i];
            const float a = Dot(ab, ab), b = Dot(ab, d), c = Dot(ab, ao), e = Dot(d, ao), den = a - b * b;
            float u = den > 1e-9f ? std::clamp((c - b * e) / den, 0.0f, 1.0f) : 0, s = b * u - e;
            if (s < 0) s = 0, u = a > 1e-9f ? std::clamp(c / a, 0.0f, 1.0f) : 0;
            if (s >= best) continue;
            const V3 at = r->p[i] + ab * u;
            if (Len(o + d * s - at) > std::max(0.5f, s * 0.02f)) continue;
            best = s;
            t = {at, {0, 1, 0}, {Hold::OnRope, r->id, Closest(*r, at).t, {}}};
            found = true;
        }
    }
    return found && Len(t.at - chest) <= kRange;
}

void Regrip();

// agent knob "ropeat" 1: a shot goes to the nearest car, 2: to the nearest enemy,
// 3: to the nearest passer-by (whom aiming leaves alone), wherever the camera looks
bool Given(uint8_t* base, Target& t) {
    const int kind = agent::On() ? int(agent::Knob("ropeat")) : 0;
    float best = kRange;
    auto take = [&](uint32_t e, uint32_t handle, V3 local) {
        const uint32_t m = e ? X86_MEM32(e + 0x14) : 0;
        if (!m || !handle) return;
        const V3 at = Read(base, m + 0x30);
        if (const float d = Len(at - g_me.pos); d < best) best = d, t = {at + V3{0, 0.3f, 0}, {0, 1, 0}, {kind == 1 ? Hold::Car : Hold::Enemy, handle, 0, local}};
    };
    if (kind == 1)
        for (uint32_t at = X86_MEM32(kCars); at && at < X86_MEM32(kCars + 4); at += 4)
            if (const uint32_t car = X86_MEM32(at); car && X86_MEMF32(car + 0xD8) > 1) take(Entity(base, X86_MEM32(car + 0x60)), X86_MEM32(car + 0x60), {0, 0.8f, 0});
    if (kind == 2) Foes(base, [&](uint32_t body) { take(body, Handle(base, body), {}); });
    if (kind == 3)
        for (uint32_t at = X86_MEM32(kPeds); at && at < X86_MEM32(kPeds + 4); at += 4)
            if (const uint32_t who = X86_MEM32(at)) take(Entity(base, X86_MEM32(who + 0x3C)), X86_MEM32(who + 0x3C), {});
    return best < kRange;
}

void Shoot(X86Context& ctx, uint8_t* base, int side) {
    if (g_held[side]) return rope_hud::Say(side ? rope_hud::Hint::RightFull : rope_hud::Hint::LeftFull);
    Target t;
    if (!Given(base, t) && !Aim(ctx, base, t)) return;
    const V3 hand = g_hands[side];
    Rope* r = Take(side, hand, t.n, {});
    r->flying = true;
    r->from = hand, r->to = t.at, r->to_n = t.n, r->to_hold = t.hold;
    r->fly_time = std::clamp(Len(t.at - hand) / kShotSpeed, 0.05f, 0.4f);
    g_shot = t.at;
    g_shooting[side] = kShotTime;
    Sound(ctx, base);
    Regrip();
}

// ---- the chain

void Collide(X86Context& ctx, uint8_t* base, Rope& r, int first, int last) {
    float most = 0;
    bool touch = false;
    for (int i = first; i <= last; i++) {
        if (i == r.k) continue;
        V3 &p = r.p[i], &q = r.q[i];
        const V3 way = p - q;
        const float m = Len(way);
        most = std::max(most, m);
        if (m < 1e-3f) continue;
        const V3 d = way * (1 / m);
        Hit h;
        if (!Ray(ctx, base, q, q + d * (m + kRadius), h)) continue;
        touch = true;
        // it goes on along the surface with what is left of its way
        V3 rest = d * (m - std::max(0.0f, h.d - kRadius));
        rest = (rest - h.n * Dot(rest, h.n)) * (1 - kFriction);
        p = h.at + h.n * kRadius + rest;
        q = p - rest;
    }
    r.still = most < kStill ? r.still + 1 : 0;
    r.touching = touch ? 0.5f : std::max(0.0f, r.touching - 1.0f / 60);
    for (int k = 0; k < 4; k++) {  // what is under it: a few at a time
        const int i = r.gi = r.gi % kSeg + 1;
        Hit h;
        r.ground[i] = Ray(ctx, base, r.p[i] + V3{0, 1, 0}, r.p[i] - V3{0, 3, 0}, h) && h.n.y > 0.5f ? h.at.y : -1e9f;
    }
    for (int i = first; i <= last; i++)
        if (i != r.k && r.p[i].y < r.ground[i] + 0.04f && r.p[i].y > r.ground[i] - 1) {
            r.p[i].y = r.ground[i] + 0.04f;
            r.q[i].x = r.p[i].x, r.q[i].z = r.p[i].z, r.q[i].y = std::min(r.q[i].y, r.p[i].y);
        }
}

void Simulate(X86Context& ctx, uint8_t* base, Rope& r, float dt) {
    const bool pin = r.pinned();
    const int last = pin ? kSeg - 1 : kSeg;
    const int k = r.k = r.loaded ? std::clamp(int(std::lround(r.load_t * kSeg)), 1, last) : -1;
    const V3 fall{0, -9.8f * dt * dt, 0};
    for (int i = 1; i <= last; i++) {
        if (i == k) continue;
        const V3 v = (r.p[i] - r.q[i]) * kDamp;
        r.q[i] = r.p[i];
        r.p[i] = r.p[i] + v + fall;
    }
    r.p[0] = r.a;
    if (pin) {
        r.q[kSeg] = r.p[kSeg];
        r.p[kSeg] = r.b;
        if (const float d = Len(r.a - r.b); r.mode == Mode::Hand && d > r.len && !r.body()) r.len = d, r.out = 0;  // paid out
    }
    if (k >= 0) r.q[k] = r.p[k], r.p[k] = r.load;
    // a tight rope is a straight line: so long a chain would not get there in one step
    auto straighten = [&](int i0, int i1) {
        const V3 a = r.p[i0], b = r.p[i1];
        float len = 0;
        for (int i = i0; i < i1; i++) len += r.rest(i);
        const float d = Len(a - b), slack = d > 1e-3f ? (len - d) / d : 1;
        if (slack >= kTaut) return;
        const float w = 0.6f * (1 - std::max(0.0f, slack) / kTaut);
        for (int i = i0 + 1; i < i1; i++) r.p[i] = Mix(r.p[i], Mix(a, b, float(i - i0) / float(i1 - i0)), w);
    };
    if (k >= 0) {
        straighten(0, k);
        if (pin) straighten(k, kSeg);
    } else if (pin) {
        straighten(0, kSeg);
    }
    auto fixed = [&](int i) { return i == 0 || i == k || (pin && i == kSeg); };
    for (int turn = 0; turn < kIters; turn++)
        for (int j = 0; j < kSeg; j++) {
            const int i = turn & 1 ? kSeg - 1 - j : j;
            const V3 d = r.p[i + 1] - r.p[i];
            const float l = Len(d), rest = r.rest(i);
            if (l <= rest || l < 1e-6f) continue;
            const bool fa = fixed(i), fb = fixed(i + 1);
            if (fa && fb) continue;
            const V3 c = d * ((l - rest) / l);
            if (fa) r.p[i + 1] = r.p[i + 1] - c;
            else if (fb) r.p[i] = r.p[i] + c;
            else r.p[i] = r.p[i] + c * 0.5f, r.p[i + 1] = r.p[i + 1] - c * 0.5f;
        }
    Collide(ctx, base, r, 1, last);
    // round a corner it is longer than the straight way: the hand going away pays that out as well
    if (r.mode != Mode::Hand || r.body()) return;
    if (r.has_prev) {
        const V3 end = r.b - r.p[kSeg - 1];
        if (const float l = Len(end); l > 1e-4f) r.out = std::clamp(r.out + Dot(r.b - r.b_prev, end) / l, -0.5f, 5.0f);
    }
    r.b_prev = r.b, r.has_prev = true;
    float total = 0;
    for (int i = 0; i < kSeg; i++) total += Len(r.p[i + 1] - r.p[i]);
    if (total > r.len * 1.01f && r.out > 0 && r.touching > 0) {
        const float pay = std::min(total - r.len, r.out);
        r.len = std::min(kLongest, r.len + pay);
        r.out -= pay;
    }
}

// ---- enemies and cars on a rope

struct Brake {
    uint32_t car;  // the entity
    float hold;
    int ropes;
};
std::vector<Brake> g_brakes;

float CarSpeed(uint8_t* base, uint32_t handle, V3 along) {
    for (uint32_t at = X86_MEM32(kCars); at && at < X86_MEM32(kCars + 4); at += 4)
        if (const uint32_t car = X86_MEM32(at); car && X86_MEM32(car + 0x60) == handle) {
            const uint32_t e = Entity(base, handle);
            return e ? Dot(Read(base, X86_MEM32(e + 0x14) + 0x20), along) * X86_MEMF32(car + 0xD8) : 0;
        }
    return 0;
}

void Pull(X86Context& ctx, uint8_t* base, const Hold& h, V3 way) {  // an enemy, this far
    const uint32_t e = Entity(base, h.id);
    if (!e) return;
    const float l = std::min(Len(way), kMostPull);
    const V3 at = Read(base, X86_MEM32(e + 0x14) + 0x30), d = Unit(way);
    Hit hit;
    float go = l;
    if (Ray(ctx, base, at, at + d * (l + 0.35f), hit)) go = std::max(0.0f, hit.d - 0.35f);
    Put(base, e, at + d * go);
}

struct Load {
    Rope* r;
    uint32_t handle;
    V3 dir;
    float away;
    bool hand;
};
std::vector<Load> g_loads;

void Tension(X86Context& ctx, uint8_t* base, Rope& r) {
    if (!r.pinned() || r.flying) return;
    const Hold a = r.ha, b = r.mode == Mode::Hand ? Hold{} : r.hb;
    const float d = Len(r.a - r.b);
    if (d < 1e-3f) return;
    const float over = d - r.len * (1 + kStretch);
    const V3 n = (r.b - r.a) * (1 / d);
    bool car = false, held = false;
    for (int end = 0; end < 2; end++) {
        const Hold &h = end ? b : a, &other = end ? a : b;
        if (h.kind != Hold::Car) continue;
        car = true;
        if (other.kind == Hold::Enemy || over < -0.02f) continue;  // the car drags an enemy along
        const V3 dir = n * (end ? -1.0f : 1.0f);
        const float away = -CarSpeed(base, h.id, dir);
        const bool hand = !end && r.mode == Mode::Hand;
        if (hand && Dot(V3{g_me.vel.x, 0, g_me.vel.z}, dir) < kResist) continue;  // not held against it: paid out
        if (away <= 0.2f) continue;
        g_loads.push_back({&r, h.id, dir, away, hand});
        if (hand) {
            held = true;
            if (over > 0 && g_me.on == On::None) {
                g_me.pos = g_me.pos - dir * std::min(over, kMostPull);
                Put(base, g_hero, g_me.pos);
            }
        }
    }
    if (over <= 0.01f) return;
    const bool ea = a.kind == Hold::Enemy, eb = b.kind == Hold::Enemy;
    if (!ea && !eb) {
        if (car && !held) r.len = d / (1 + kStretch);
        return;
    }
    const float share = ea && eb ? 0.5f : 1;
    if (ea) Pull(ctx, base, a, n * (over * share));
    if (eb) Pull(ctx, base, b, n * (-over * share));
}

void Brakes(uint8_t* base, float dt) {
    g_brakes.clear();
    std::vector<Rope*> snapped;
    for (const Load& l : g_loads) {
        const uint32_t e = Entity(base, l.handle);
        if (!e) continue;
        const float cosine = -Dot(Read(base, X86_MEM32(e + 0x14) + 0x20), l.dir);
        int ropes = 0;
        for (const Load& o : g_loads) ropes += o.handle == l.handle;
        auto b = std::find_if(g_brakes.begin(), g_brakes.end(), [&](const Brake& x) { return x.car == e; });
        if (b == g_brakes.end()) b = g_brakes.insert(b, {e, 0, ropes});
        b->hold += (l.hand ? kHandBrake : kCarBrake) / std::max(0.3f, cosine);
        l.r->still = 0;
        if (ropes == 1 && !l.hand) {
            l.r->strained = true;
            l.r->strain += dt * std::min(1.0f, l.away / 2);
            if (l.r->strain > kCarSnap) snapped.push_back(l.r);
        }
    }
    g_loads.clear();
    for (auto& r : g_ropes) {
        if (!r->strained) r->strain = std::max(0.0f, r->strain - dt * 0.5f);
        r->strained = false;
    }
    for (Rope* r : snapped) {
        rope_hud::Say(rope_hud::Hint::Snap);
        Remove(r);
    }
}

void Ropes(X86Context& ctx, uint8_t* base, float dt) {
    for (int side = 0; side < 2; side++) {
        Rope* r = g_held[side];
        if (!r) continue;
        r->b = g_hands[side];
        if (r->flying) {
            if (r->to_hold.kind != Hold::None && !Follow(base, r->to_hold, r->to)) r->to_hold = {};
            r->fly += dt / r->fly_time;
            r->a = Mix(r->from, r->to, std::min(1.0f, r->fly));
            if (r->fly >= 1) {
                r->flying = false;
                r->a = r->to, r->an = r->to_n, r->ha = r->to_hold;
                if (r->ha.kind == Hold::None) Splat(ctx, base, r->to, r->to_n);
                else if (r->ha.body()) r->len = Len(r->a - r->b) * 1.05f + 0.3f;  // no tug at once
                else r->len = Len(r->a - r->b) * 1.05f + 0.3f;
            }
        }
        if (Len(r->a - r->b) > kLongest) LetGo(r);
    }
    for (auto& r : g_ropes) {
        if (r->ha.kind != Hold::None && !Follow(base, r->ha, r->a)) r->ha = {};
        if (r->hb.kind != Hold::None && r->mode == Mode::Bridge && !Follow(base, r->hb, r->b)) r->hb = {};
    }
    for (auto& r : g_ropes) {
        const bool used = r->hand >= 0 || r->loaded;
        const float away = std::min({Len(r->a - g_me.pos), Len(r->p[kSeg] - g_me.pos), Len(r->p[kSeg / 2] - g_me.pos)});
        const bool moved = Len(r->a - r->p[0]) > 1e-3f || (r->pinned() && Len(r->b - r->p[kSeg]) > 1e-3f);
        if (used || (away < kSimulated && (r->still <= kStillFrames || moved))) Simulate(ctx, base, *r, dt);
    }
    // a tight rope pulls the rope it is tied to
    for (auto& r : g_ropes) {
        if (!r->pinned() || r->mode == Mode::Hand) continue;
        const float d = Len(r->a - r->b), over = std::min(0.5f, d - r->len * (1 + kStretch));
        if (over <= 0 || d < 1e-3f) continue;
        const float share = r->ha.kind != Hold::None && r->hb.kind != Hold::None ? 0.5f : 1;
        for (int end = 0; end < 2; end++) {
            const Hold& h = end ? r->hb : r->ha;
            Rope* to = h.kind == Hold::OnRope ? Find(h.id) : nullptr;
            if (!to) continue;
            int i;
            float u;
            to->at(h.t, &i, &u);
            auto free = [&](int j) { return j > 0 && j <= kSeg && j != to->k && !(to->pinned() && j == kSeg); };
            const int first = u < 0.5f ? i : i + 1, second = u < 0.5f ? i + 1 : i, j = free(first) ? first : free(second) ? second : -1;
            if (j < 0) continue;
            to->p[j] = to->p[j] + (r->b - r->a) * ((end ? -1.0f : 1.0f) / d * over * share);
            to->still = 0;
        }
    }
    for (auto& r : g_ropes)
        if (r->body()) Tension(ctx, base, *r);
    Brakes(base, dt);
}

// ---- the player on a rope

V3 Tangent(const Rope& r) {
    const int k = std::clamp(r.k >= 0 ? r.k : int(std::lround(g_me.t * kSeg)), 1, kSeg - 1);
    V3 d = r.p[k + 1] - r.p[k - 1];
    d.y = 0;
    if (Dot(d, d) < 1e-6f) d = r.b - r.a, d.y = 0;
    if (Dot(d, d) < 1e-6f) d = g_me.facing, d.y = 0;
    return Unit(d, {0, 0, 1});
}

On Grip(const Rope& r) {
    const float s = r.slack();
    return s < kWalkSlack ? On::Walk : s < kHandsSlack ? On::Two : On::One;
}

bool GrabRope(const Near& n, On on) {
    const bool both = g_held[0] && g_held[1], one = g_held[0] || g_held[1];
    if (both && on != On::Walk) return false;
    if (one && on == On::Two) on = On::One;
    g_me.on = on, g_me.rope = n.rope->id, g_me.t = n.t, g_me.x = n.at, g_me.speed = 0;
    g_me.hand = g_held[1] ? 0 : 1;
    g_me.v = g_me.vel;
    if (const float l = Len(g_me.v); l > 25) g_me.v = g_me.v * (25 / l);
    if (on == On::Walk) g_me.v.y = std::max(g_me.v.y, -4.0f);
    n.rope->loaded = true, n.rope->load_t = n.t, n.rope->load = n.at;
    const V3 along = Tangent(*n.rope);
    g_me.facing = Dot(along, g_me.facing) < 0 ? along * -1 : along;
    if (agent::On()) agent::Out("rope: on %d by %d at t %.2f slack %.3f", n.rope->id, int(on), n.t, n.rope->slack());
    return true;
}

void Regrip() {
    if (g_me.on == On::None || g_me.on == On::Walk) return;
    if (g_held[0] && g_held[1]) {
        Leave();
        g_me.again = kAgain;
    } else if (g_held[0] || g_held[1]) {
        if (g_me.on == On::Two) g_me.on = On::One, g_me.speed = 0;
        g_me.hand = g_held[1] ? 0 : 1;
    }
}

Near Nearest(V3 p, float within) {
    Near best;
    for (auto& r : g_ropes) {
        if (r->hand >= 0) continue;
        if (const Near n = Closest(*r, p); n.away < within && n.away < best.away) best = n;
    }
    return best;
}

void Check(uint8_t* base, const input::Rope& in) {
    g_slab_on = false;
    if (g_me.again > 0 || g_me.wall || g_ropes.empty()) return;
    const V3 feet = g_me.pos - V3{0, kFeet, 0};
    if (g_me.air && g_me.vel.y <= 0.5f) {
        // a tight one below: something to land on is put there before they come
        for (float down = 0; down < 5; down += 0.8f) {
            const Near n = Nearest(feet - V3{0, down, 0}, 1.2f);
            if (!n.rope || !n.rope->pinned() || Grip(*n.rope) != On::Walk) continue;
            if (std::hypot(feet.x - n.at.x, feet.z - n.at.z) > 0.6f || feet.y < n.at.y - 0.35f) continue;
            if (feet.y < n.at.y + 0.2f) {
                GrabRope(n, On::Walk);
                return;
            }
            g_slab_on = true;
            g_slab_at = n.at;
            return;
        }
    }
    if (!g_me.air || in.swing) return;
    if (const Near n = Nearest(g_me.pos + V3{0, kHands, 0}, kGrab); n.rope) GrabRope(n, Grip(*n.rope) == On::Walk ? On::Two : Grip(*n.rope));
    (void)base;
}

float Climb(const Rope& r, int way) {  // uphill and on a slack rope it goes slower
    const int k = std::clamp(r.k >= 0 ? r.k : int(std::lround(g_me.t * kSeg)), 1, kSeg - 1);
    const V3 piece = r.p[std::clamp(k + way * 2, 0, kSeg)] - r.p[k];
    const float up = piece.y / std::max(1e-3f, Len(piece)), slope = up > 0 ? std::max(0.2f, 1 - 1.1f * up) : 1;
    const float u = std::clamp((r.slack() - kWalkSlack) / (kHandsSlack - kWalkSlack), 0.0f, 1.0f);
    return slope * (1 - 0.45f * u);
}

bool ToWall(X86Context& ctx, uint8_t* base, const Rope& r, bool to_b) {
    const V3 chest = g_me.pos + V3{0, 0.4f, 0};
    V3 d = (to_b ? r.b : r.a) - chest;
    d.y = 0;
    if (Dot(d, d) < 1e-6f) return false;
    d = Unit(d);
    Hit h;
    if (!Ray(ctx, base, chest, chest + d * kWallNear, h) || std::fabs(h.n.y) > 0.5f) return false;
    Leave();
    g_me.again = 1;
    g_me.pos = V3{h.at.x, g_me.pos.y, h.at.z} + h.n * 0.45f;
    Put(base, g_hero, g_me.pos);
    SetVelocity(ctx, base, g_hero, d * 5 + V3{0, 2, 0});  // the game takes hold of a wall it is thrown at
    return true;
}

void OnRope(X86Context& ctx, uint8_t* base, const input::Rope& in, bool jump, float dt) {
    Rope* r = MyRope();
    if (!r) return Leave();
    const bool walk = g_me.on == On::Walk;
    const V3 along = Tangent(*r);
    const V3 ahead = Unit(V3{g_ahead.x, 0, g_ahead.z}, {0, 0, 1}), right{ahead.z, 0, -ahead.x};
    const V3 wish = right * in.x + ahead * in.y;
    const float push = std::min(1.0f, Len(wish)), d = push > 0.05f ? Dot(Unit(wish), along) : 0;
    g_me.act = in.act ? 0 : g_me.act + dt;
    g_acted = in.act && !(in.fast && !in.jump && !in.swing && std::fabs(g_me.speed) > 0.5f) ? 0 : g_acted + dt;
    if (walk) {
        // the game walks: how far along the rope it went is how far they are
        const V3 went = g_me.pos - (g_me.x + V3{0, kFeet, 0});
        if (went.y > 0.12f && g_me.act < 0.8f) {  // they jumped, or swing away
            Leave();
            g_me.again = kAgain;
            return;
        }
        if (Len(went) > 4) return Leave();  // put elsewhere
        const float most = (in.fast ? 7.0f : 3.5f) * 1.15f * dt;
        g_me.speed = std::clamp(Dot(went, along), -most, most) / dt;
    } else {
        if (jump) {
            Leave();
            g_me.again = kAgain;
            SetVelocity(ctx, base, g_hero, {g_me.v.x + wish.x * 4, std::max(g_me.v.y, kHangJump), g_me.v.z + wish.z * 4});
            return;
        }
        if (in.swing) {
            Leave();
            g_me.again = kAgain;
            SetVelocity(ctx, base, g_hero, g_me.v);
            return;
        }
        float want = 0;
        if (g_me.on == On::Two && std::fabs(d) >= kSide)
            want = std::copysign(push * (in.fast ? 2.8f : 1.8f) * Climb(*r, d > 0 ? 1 : -1), d);
        g_me.speed = g_me.on == On::One ? 0 : g_me.speed + std::clamp(want - g_me.speed, -8 * dt, 8 * dt);
    }
    const float end = std::min(0.45f, kEnd / std::max(1e-3f, r->len));
    const bool low = g_me.t <= end + 1e-3f, high = g_me.t >= 1 - end - 1e-3f;
    if (g_me.on != On::One && std::fabs(d) >= kSide && ((low && d < 0) || (high && d > 0))) {
        if (ToWall(ctx, base, *r, d > 0)) return;
        if (walk && r->pinned()) {  // on over the end: a roof or a ledge
            const V3 on = g_me.x + V3{0, kFeet + 0.4f, 0} + along * std::copysign(kEnd + 0.4f, d);
            Hit h;
            if (Ray(ctx, base, on, on - V3{0, 2.2f, 0}, h) && h.n.y > 0.7f) {
                Leave();
                g_me.again = 0.6f;
                g_me.pos = h.at + V3{0, kFeet + 0.05f, 0};
                Put(base, g_hero, g_me.pos);
                return;
            }
        }
        g_me.speed = 0;
    }
    if (std::fabs(g_me.speed) > 0.3f) g_me.facing = along * std::copysign(1.0f, g_me.speed);
    else g_me.facing = Dot(along, g_me.facing) < 0 ? along * -1 : along;

    V3& v = g_me.v;
    v.y -= 20 * dt;
    if (walk) {
        const V3 side = Cross(along, {0, 1, 0});
        v = v - side * (Dot(v, side) * std::min(1.0f, 10 * dt));
    } else {
        v = v * (1 - 0.15f * dt);
    }
    if (g_me.on != On::One) {
        v = v - along * Dot(v, along);
        g_me.t = std::clamp(g_me.t + g_me.speed * dt / std::max(1e-3f, r->len), end, 1 - end);
        g_me.walked += g_me.speed * dt;
    }
    const V3 was = g_me.x;
    V3& x = g_me.x;
    x = x + v * dt;
    const float l = r->len * (1 + kStretch), la = g_me.t * l, lb = (1 - g_me.t) * l;
    for (int turn = 0; turn < 6; turn++) {
        V3 to = x - r->a;
        if (const float k = Len(to); k > la) x = x + to * ((la - k) / k);
        if (!r->pinned()) break;
        to = x - r->b;
        if (const float k = Len(to); k > lb) x = x + to * ((lb - k) / k);
    }
    v = (x - was) * (1 / dt);
    if ((walk || std::fabs(g_me.speed) > 0.05f) && v.y > 0) v.y = 0;
    r->load_t = g_me.t, r->load = x;

    const V3 before = g_me.pos;
    g_me.pos = walk ? x + V3{0, kFeet, 0} : x - V3{0, kHands, 0};
    if (walk) {
        g_slab_on = true, g_slab_at = x;
        // rising: a jump begins, which is left to the game
        Put(base, g_hero, g_me.act < 0.8f && before.y > g_me.pos.y ? V3{g_me.pos.x, before.y, g_me.pos.z} : g_me.pos);
        return;
    }
    Hit h;
    if (Ray(ctx, base, g_me.pos + V3{0, 0.3f, 0}, g_me.pos - V3{0, kFeet, 0}, h) && h.n.y > 0.6f) {  // the ground
        Leave();
        g_me.again = kAgain;
        g_me.pos = h.at + V3{0, kFeet + 0.02f, 0};
        Put(base, g_hero, g_me.pos);
        SetVelocity(ctx, base, g_hero, {});
        return;
    }
    const V3 go = g_me.pos - before;
    if (const float m = Len(go); m > 1e-3f && Ray(ctx, base, before, before + go * ((m + 0.4f) / m), h) && std::fabs(h.n.y) < 0.6f) {  // a wall
        Leave();
        g_me.again = 1;
        g_me.pos = h.at + h.n * 0.45f;
        Put(base, g_hero, g_me.pos);
        SetVelocity(ctx, base, g_hero, h.n * -5);
        return;
    }
    // upright, along the rope
    const V3 f = g_me.facing, side = Unit(Cross({0, 1, 0}, f), {1, 0, 0});
    for (const uint32_t m : {X86_MEM32(g_hero + 0x14), X86_MEM32(g_hero + 0xC)})
        if (m) Write(base, m, side), Write(base, m + 0x10, {0, 1, 0}), Write(base, m + 0x20, f);
    Put(base, g_hero, g_me.pos);
    SetVelocity(ctx, base, g_hero, {});
}

// ---- the hero's bones: hash +0x10, whose they are +0x20, their place in the city [+0x14]

#include "rope_pose.inl"
#include "foot_place.inl"

void Hands(X86Context& ctx, uint8_t* base) {
    for (int side = 0; side < 2; side++) {
        g_hands[side] = g_me.pos + V3{0, 0.3f, 0};
        if (const uint32_t b = Bone(base, g_hero, kHandNames[side])) {
            Fresh(ctx, base, b);
            const V3 at = Read(base, X86_MEM32(b + 0x14) + 0x30);
            if (Len(at - g_me.pos) < 3) g_hands[side] = at;
        }
        if (g_posed) g_hands[side] = g_me.pos + g_palm[side];
    }
}

void Reset() {
    Leave();
    g_ropes.clear();
    g_held[0] = g_held[1] = nullptr;
    g_brakes.clear();
    g_loads.clear();
    g_aiming = g_key = false;
    g_aim = 0;
}

}  // namespace

// ---- called from the hooks of the other files

// how far it is from one place to the first solid thing on the way to another; under 0: none
float LookAlong(X86Context& ctx, uint8_t* base, const float* from, const float* to) {
    Hit h;
    return Ray(ctx, base, {from[0], from[1], from[2]}, {to[0], to[1], to[2]}, h) ? h.d : -1.0f;
}

uint32_t RopeList(uint8_t* base, const float* p, uint32_t list) {
    if (!g_slab_on || g_own_ray || Len(V3{p[0], p[1], p[2]} - g_slab_at) > 6) return list;
    if (!g_slab) g_slab = mem::AllocSystem(0x80, 16);
    const uint32_t at = g_slab + 0x20;
    X86_MEM32(g_slab) = list;
    X86_MEM32(g_slab + 4) = at;
    X86_MEM8(at) = 7;
    X86_MEM8(at + 1) = 2;
    Write(base, at + 4, g_slab_at - V3{0, 0.15f, 0});
    Write(base, at + 0x18, {1, 0, 0});
    Write(base, at + 0x24, {0, 1, 0});
    Write(base, at + 0x30, {0, 0, 1});
    Write(base, at + 0x3C, {1, 0.15f, 1});
    return g_slab;
}

float RopeBrake(uint8_t*, uint32_t car, bool& stop) {
    for (const Brake& b : g_brakes)
        if (b.car == car && car) return stop = b.ropes > 1, b.hold;
    return 0;
}

void RopeStep(X86Context& ctx, uint8_t* base) {
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    if (hero != g_hero) Reset(), g_hero = hero, g_feet = {};
    const uint32_t m = hero ? X86_MEM32(hero + 0x14) : 0;
    float dt = std::min(FrameSeconds(), 1.0f / 15);
    if (!m || dt <= 0) return;
    const auto began = std::chrono::steady_clock::now();
    const uint32_t looks = X86_MEM32(hero + 0x8C);
    const bool scene = X86_MEM8(kCutScenes + 0xE1) || X86_MEM8(kCutScenes + 0xE2) || (looks && X86_MEM32(looks + 0x420) != 1);

    g_me.pos = Read(base, m + 0x30);
    g_me.up = Read(base, m + 0x10);
    const V3 moved = g_me.pos - g_me.was;
    g_me.vel = Len(moved) < 4 ? moved * (1 / dt) : V3{};
    if (g_me.on == On::None) {
        const V3 f = Read(base, m + 0x20);
        g_me.facing = Unit(V3{f.x, 0, f.z}, {0, 0, 1});
        g_me.wall = g_me.up.y < 0.7f;
        Hit h;
        g_me.ground = !g_me.wall && Ray(ctx, base, g_me.pos, g_me.pos - V3{0, 1.1f, 0}, h);
        g_me.air = !g_me.wall && !g_me.ground;
    }
    g_me.again = std::max(0.0f, g_me.again - dt);
    for (float* s : {&g_shooting[0], &g_shooting[1], &g_tied, &g_joined}) *s = std::max(0.0f, *s - dt);
    g_since += dt;
    if (g_feet.runs > 0) g_feet.runs--;
    g_fall = std::min(g_me.vel.y, g_fall + 60 * dt);
    Hands(ctx, base);

    const input::Rope in = scene ? input::Rope{} : input::TakeRope();
    if (scene) {
        Leave();
        for (Rope* r : {g_held[0], g_held[1]})
            if (r) LetGo(r);
        g_me.again = 0.5f;
    }
    // the key: a tap, or held to aim
    if (in.held && !g_key) g_key_time = 0, g_used = false;
    if (in.held) {
        g_key_time += dt;
        if (in.left && !g_left) Shoot(ctx, base, 0), g_used = true;
        if (in.right && !g_right) Shoot(ctx, base, 1), g_used = true;
        g_aiming = g_key_time > kAimAfter || g_used;
    } else {
        if (g_key && !g_used && g_key_time < kTap) Tap(ctx, base), Regrip();
        g_aiming = false;
    }
    g_key = in.held, g_left = in.left, g_right = in.right;
    const bool jump = in.jump && !g_jump;
    g_jump = in.jump;
    Target t;
    rope_hud::aim = g_aiming ? Aim(ctx, base, t) ? 2 : 1 : 0;
    rope_hud::beat++;
    g_reeling = int(in.out) - int(in.in);
    if (const float d = float(g_reeling))
        for (Rope* r : g_held)
            if (r && !r->flying) {
                r->len = std::clamp(r->len + d * kReel * dt, r->body() ? kLeastReel : std::min(r->len, Len(r->a - r->b)), kLongest);
                r->still = 0;
            }
    // with a rope in each hand there is none to swing by
    const bool full = g_held[0] && g_held[1], hanging = g_me.on == On::Two || g_me.on == On::One;
    static float told = 0;
    told -= dt;
    if (full && in.swing && told <= 0) rope_hud::Say(rope_hud::Hint::BothFull), told = 1.5f;
    input::RopeBlocks(full, hanging);

    const int steps = dt > 1.0f / 45 ? 2 : 1;
    for (int i = 0; i < steps; i++) {
        const float part = dt / float(steps);
        if (g_me.on == On::None) Check(base, in);
        else if (g_me.on == On::Walk && i) {}  // the game walks once a frame
        else OnRope(ctx, base, in, jump && !i, g_me.on == On::Walk ? dt : part);
        if (!g_ropes.empty()) Ropes(ctx, base, part);
    }
    if (g_ropes.empty()) g_brakes.clear();
    g_me.was = g_me.pos;
    if (g_me.on == On::Walk) g_me.was = g_me.x + V3{0, kFeet, 0};
    g_aim = std::clamp(g_aim + (g_aiming ? dt / 0.18f : -dt / 0.22f), 0.0f, 1.0f);

    g_ray_us += (std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - began).count() - g_ray_us) * 0.05;
    if (agent::On()) {
        // agent knobs: "ropelog" N, each new value: the ropes and the player on them; "ropeclear" N: no ropes
        if (static double done = 0; agent::Knob("ropeclear") != done) done = agent::Knob("ropeclear"), Reset();
        // "ropetie" N: a rope from the player's feet to "ropex" "ropey" "ropez", "ropeslack" longer than the way there
        if (static double done = 0; agent::Knob("ropetie") != done) {
            done = agent::Knob("ropetie");
            const V3 to{float(agent::Knob("ropex")), float(agent::Knob("ropey")), float(agent::Knob("ropez"))};
            Rope* had = g_held[0];
            g_held[0] = nullptr;
            Rope* r = Take(0, g_me.pos - V3{0, kFeet - 0.03f, 0}, {0, 1, 0}, {});
            g_held[0] = had;
            r->hand = -1, r->mode = Mode::Bridge, r->b = to;
            r->len = Len(r->a - r->b) * (1 + float(agent::Knob("ropeslack")));
            for (int i = 0; i <= kSeg; i++) r->p[i] = r->q[i] = Mix(r->a, r->b, float(i) / kSeg);
        }
        if (static double done = 0; agent::Knob("ropelog") != done) {
            done = agent::Knob("ropelog");
            agent::Out("rope: %d ropes, on %d t %.2f speed %.2f, pos %.2f %.2f %.2f up %.2f ground %d wall %d air %d aim %d, %.0f us", int(g_ropes.size()),
                       int(g_me.on), g_me.t, g_me.speed, g_me.pos.x, g_me.pos.y, g_me.pos.z, g_me.up.y, g_me.ground, g_me.wall, g_me.air,
                       int(rope_hud::aim), g_ray_us);
            for (auto& r : g_ropes)
                agent::Out("rope %u: mode %d hand %d len %.2f slack %.3f from %.2f %.2f %.2f (%d) to %.2f %.2f %.2f (%d) middle %.2f %.2f %.2f still %d strain %.2f",
                           r->id, int(r->mode), r->hand, r->len, std::min(99.0f, r->slack()), r->a.x, r->a.y, r->a.z, int(r->ha.kind), r->p[kSeg].x,
                           r->p[kSeg].y, r->p[kSeg].z, int(r->hb.kind), r->p[kSeg / 2].x, r->p[kSeg / 2].y, r->p[kSeg / 2].z, r->still, r->strain);
            for (uint32_t at = X86_MEM32(kCars); at && at < X86_MEM32(kCars + 4); at += 4)
                if (const uint32_t car = X86_MEM32(at))
                    for (auto& r : g_ropes)
                        if (r->ha.kind == Hold::Car && r->ha.id == X86_MEM32(car + 0x60)) agent::Out("rope %u: car at %.2f m/s", r->id, X86_MEMF32(car + 0xD8));
        }
    }
}

bool RopePose(X86Context& ctx, uint8_t* base, uint32_t hero);
void RopeUnpose(uint8_t* base);

// The game's web line with our points: a copy of its first swing's tube whose points (+0x84 to +0x88, about its own
// place) are drawn as they are (+0x79 off: no curve made of them)
void RopeDraw(X86Context& ctx, uint8_t* base) {
    static uint32_t scene = 0, frame = 0;
    const uint32_t tube = SwingTube(base, 0, nullptr);
    if (g_ropes.empty() || !tube || !X86_MEM32(tube + 0xD0) || (scene == X86_MEM32(kScene) && frame == X86_MEM32(kFrame))) return;
    scene = X86_MEM32(kScene), frame = X86_MEM32(kFrame);
    static uint32_t ours = 0;
    if (!ours) ours = mem::AllocSystem(0x200 + 0x40 + (kSeg + 1) * 12, 16);
    const uint32_t po = ours + 0x200, points = po + 0x40;
    if (g_held[0] || g_held[1]) {  // the hands as they are about to be drawn
        if (RopePose(ctx, base, g_hero)) RopeUnpose(base);
        Hands(ctx, base);
    }
    for (auto& r : g_ropes) {
        const V3 mid = r->p[kSeg / 2];
        if (r->hand < 0 && !r->loaded && std::min({Len(r->a - g_me.pos), Len(r->p[kSeg] - g_me.pos), Len(mid - g_me.pos)}) > kShown) continue;
        std::memcpy(X86_HOST(ours), X86_HOST(tube), 0x17C);
        std::memset(X86_HOST(po), 0, 0x40);
        for (uint32_t i = 0; i < 4; i++) X86_MEMF32(po + i * 20) = 1;
        Write(base, po + 0x30, mid);
        int n = 0;
        V3 last{1e9f, 0, 0};
        for (int i = 0; i <= kSeg; i++) {
            // the ends as they are now, not as they were in the last step
            const V3 p = i == kSeg && r->hand >= 0 ? g_hands[r->hand] : r->p[i];
            if (Len(p - last) < 0.02f) continue;
            Write(base, points + uint32_t(n++) * 12, p - mid);
            last = p;
        }
        if (n < 2) continue;
        X86_MEM32(ours + 0xC) = X86_MEM32(ours + 0x14) = po;
        X86_MEM32(ours + 8) &= ~(1u << 28);
        X86_MEM8(ours + 0x79) = 0;
        X86_MEM32(ours + 0x84) = points;
        X86_MEM32(ours + 0x88) = X86_MEM32(ours + 0x8C) = points + uint32_t(n) * 12;
        X86_MEMF32(ours + 0xFC) = -1;
        const auto kept = ctx;
        ctx.esp = (ctx.esp - 0x40) & ~15u;
        X86_MEMF32(ctx.esp) = 1;
        ctx.ecx = ours;
        ctx.esp -= 4;
        X86_MEM32(ctx.esp) = 0;
        __imp__sub_00176B60(ctx, base);
        ctx = kept;
    }
}

static uint8_t g_view_was[64];
static uint32_t g_view_flags, g_view_mode, g_view_fov;

bool RopeViewOn(uint8_t* base, uint32_t cam) {
    const uint32_t m = X86_MEM32(cam + 0x14);
    g_eye = Read(base, m + 0x30);
    g_ahead = Unit(Read(base, m + 0x20), {0, 0, 1});
    const float close = agent::On() ? float(agent::Knob("ropecam")) : 0;  // agent knob: metres off, "ropecamyaw" degrees from behind
    if ((g_aim <= 0 && close <= 0) || !g_hero) return false;
    std::memcpy(g_view_was, X86_HOST(m), sizeof g_view_was);
    g_view_flags = X86_MEM32(cam + 8), g_view_mode = X86_MEM32(cam + 0x74), g_view_fov = X86_MEM32(cam + 0xC4);
    const float k = g_aim * g_aim * (3 - 2 * g_aim);
    const V3 chest = g_me.pos + V3{0, 0.5f, 0}, right = Unit(V3{g_ahead.z, 0, -g_ahead.x}, {1, 0, 0});
    const V3 there = chest + right * 0.7f + V3{0, 0.15f, 0} - g_ahead * 2.4f;
    g_eye = Mix(g_eye, there, k);
    Write(base, m + 0x30, g_eye);
    if (close > 0) {
        const float a = float(agent::Knob("ropecamyaw")) * 0.0174533f;
        const V3 f = g_me.facing, s{f.z, 0, -f.x}, from = Unit(f * -std::cos(a) + s * std::sin(a) + V3{0, 0.12f, 0});
        const V3 z = from * -1, x = Unit(Cross({0, 1, 0}, z));
        Write(base, m, x), Write(base, m + 0x10, Cross(z, x)), Write(base, m + 0x20, z);
        Write(base, m + 0x30, g_me.pos + from * close + V3{0, float(agent::Knob("ropecamup")), 0});
    }
    X86_MEM32(cam + 8) &= ~(1u << 28);
    X86_MEMF32(cam + 0xC4) *= 1 - 0.15f * k;
    return true;
}
void RopeViewOff(uint8_t* base, uint32_t cam) {
    std::memcpy(X86_HOST(X86_MEM32(cam + 0x14)), g_view_was, sizeof g_view_was);
    X86_MEM32(cam + 8) = g_view_flags;
    X86_MEM32(cam + 0x74) = g_view_mode;
    X86_MEM32(cam + 0xC4) = g_view_fov;
}

bool RopePose(X86Context& ctx, uint8_t* base, uint32_t hero) {
    // the game works its bones out anew when it draws them, so the drawing gets ours to read instead (the skeleton
    // [+0x118]: matrices +0xC, how many +0x10), kept until the picture is made
    constexpr uint32_t kRing = 16, kRoom = 100;
    static uint32_t ring = 0, turn = 0, to = 0;
    if (hero != g_hero || !X86_MEM32(hero + 0x14)) return false;
    const uint32_t skeleton = X86_MEM32(hero + 0x118), many = skeleton ? X86_MEM32(skeleton + 0x10) : 0;
    static bool shown = false;  // ours is; g_posed: with the hands on a rope
    if (!many || many > kRoom) return g_posed = shown = false;
    if (g_since <= 0) {  // once more in the same picture, or paused
        if (!shown) return false;
    } else {
        const float dt = std::min(g_since, 0.1f);
        g_since = 0;
        static Rig rig;
        const bool ours = g_me.on != On::None || g_go.shown || g_held[0] || g_held[1] || g_shooting[0] > 0 || g_shooting[1] > 0 || g_tied > 0 || g_joined > 0;
        const bool feet = g_me.on == On::None && FeetShown(base);
        if (ours || feet) Fresh(ctx, base, hero, true);
        if (!ring) ring = mem::AllocContiguousHost(kRing * kRoom * 64, 64);
        g_posed = PoseHero(rig, base, hero, dt) && ring;
        shown = g_posed;
        if (feet && ring && (g_posed || rig.load(base, hero))) {
            const V3 palm[2] = {rig.palm(0), rig.palm(1)};
            if (PlaceFeet(ctx, base, rig, dt)) shown = true;
            for (int k = 0; k < 2; k++) g_palm[k] = g_palm[k] + rig.palm(k) - palm[k];
        }
        if (!shown) return false;
        UnmaskedLay(base, hero, &rig);
        g_kept.resize(size_t(rig.n));
        for (int i = 0; i < rig.n; i++) {
            const uint32_t at = rig.at[i];
            g_kept[size_t(i)].at = at;
            std::memcpy(g_kept[size_t(i)].m, X86_HOST(at), 64);
            Write(base, at, rig.r[i].x), Write(base, at + 16, rig.r[i].y), Write(base, at + 32, rig.r[i].z), Write(base, at + 48, rig.p[i]);
        }
        to = ring + turn++ % kRing * kRoom * 64;
        std::memcpy(X86_HOST(to), X86_HOST(X86_MEM32(skeleton + 0xC)), many * 64);
        for (const Kept& k : g_kept) std::memcpy(X86_HOST(k.at), k.m, 64);
    }
    g_skeleton = skeleton, g_bones_were = X86_MEM32(skeleton + 0xC);
    X86_MEM32(skeleton + 0xC) = to;
    return true;
}
void RopeUnpose(uint8_t* base) { X86_MEM32(g_skeleton + 0xC) = g_bones_were; }
bool RopeHands() { return g_posed || g_me.on != On::None; }  // echo.cpp: the player is drawn on or with a rope

X86_EXTERN_FUNC(__imp__sub_00059210);
X86_FUNC(sub_00059210) {  // ai::run_state::frame_advance: the player stands, walks or runs; its actor +0x18
    if (g_hero && X86_MEM32(ctx.ecx + 0x18) == g_hero) g_feet.runs = 3;
    __imp__sub_00059210(ctx, base);
}
