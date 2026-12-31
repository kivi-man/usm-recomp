// usm-recomp: the mouse turns the game's camera directly, not through the right stick.
//
// camera_mode_lookaround::frame_advance (0x000B2570, thiscall, ret 0x0C: dt, camera po, target info) is the camera
// mode the right stick drives in free roam. Its camera state is the po's position (+0x00): the stick's smoothed x and
// y, times dt and a turn speed, rotate that position about the target point, first about the po's up (+0x18) for
// yaw, then about normalize(facing (+0x0C) x up) for pitch (0x000AF700), with Rodrigues' formula. The facing follows
// from the position afterwards (0x000AE930), and the original clamps and collides the result.
//
// Here the mouse's counts rotate the same position the same way, just before the original runs, so the original
// still adds its own stick turn, keeps the camera out of walls and looks at the target. Mouse right turns right,
// mouse up looks up; only the mouse's own invert settings (input::TakeMouseLook) flip them. While the mouse turns it,
// game_axis::update reports the stick's axes as not idle, or lookaround would hand the camera back to the follow
// camera, which placed it again.
//
// A wall shortens the camera's distance (camera_mode_precollide::frame_advance, 0x000B1920, around the other modes), and
// the turn starts from that shortened place: neither the mouse nor the console's stick ever got the distance back until
// the follow camera placed the camera again. Reach below lets it out again, to the distance the follow camera last wanted.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "core/agent.h"
#include "core/input.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

namespace {

constexpr float kRadPerCount = 0.0025f;  // at mouse_sensitivity 100: about 115 degrees an inch of an 800 dpi mouse
constexpr float kMaxElevation = 0.94f;    // cos of the angle to up (or down) a mouse pitch stops at, about 20 degrees

struct V3 {
    float x, y, z;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V3 a) { return std::sqrt(Dot(a, a)); }

uint8_t* g_base = nullptr;  // the guest memory, set before each turn

float F(uint32_t va) {
    uint8_t* base = g_base;
    float f;
    uint32_t u = X86_MEM32(va);
    std::memcpy(&f, &u, 4);
    return f;
}
void SetF(uint32_t va, float f) {
    uint8_t* base = g_base;
    uint32_t u;
    std::memcpy(&u, &f, 4);
    X86_MEM32(va) = u;
}
V3 Get(uint32_t va) { return {F(va), F(va + 4), F(va + 8)}; }
void Set(uint32_t va, V3 v) {
    SetF(va, v.x);
    SetF(va + 4, v.y);
    SetF(va + 8, v.z);
}

// v about the unit axis k by angle a (the original's own formula)
V3 Rotate(V3 v, V3 k, float a) {
    float c = std::cos(a), s = std::sin(a);
    return v * c + Cross(k, v) * s + k * (Dot(k, v) * (1 - c));
}

bool Guest(uint32_t va) { return va >= 0x10000 && va < 0xF0000000; }  // the stack is near 0xD0000000

// what the target does, as the original reads it: 1 on foot and in the air, 2 and 7 on walls...
int Mode(uint8_t* base, uint32_t target) {
    if (uint32_t info = X86_MEM32(target + 0x54); Guest(info))
        if (uint32_t m = X86_MEM32(info + 0x8C); Guest(m) && int32_t(X86_MEM32(m + 0x0C)) >= 0) return int(X86_MEM32(m + 0x0C));
    return 1;
}

// the point the camera turns about: the target, raised in mode 1 as the original raises it
V3 Aim(uint8_t* base, uint32_t target) {
    return Get(target) + Get(target + 0x30) * (Mode(base, target) == 1 ? F(target + 0x18) * F(0x00488AD0) : 0.0f);
}

bool Turn(uint8_t* base, uint32_t self, uint32_t po, uint32_t target, float mx, float my) {
    g_base = base;
    // the original's early outs: the camera's owner holds it, or lookaround is off
    uint32_t owner = X86_MEM32(self + 4);
    if (!Guest(owner) || X86_MEM8(owner + 0x1CC) || !X86_MEM8(self + 0x0C)) return false;
    V3 aim = Aim(base, target);
    V3 pos = Get(po), up = Get(po + 0x18), facing = Get(po + 0x0C);
    // the centre the original turns about (0x000B2914..0x000B2A18): between the target and the point the camera
    // looks at as far away as the target, by the weight at 0x00501728. Turning about the target itself instead swung
    // the view across the target each turn (the camera wobbled about Spider-Man).
    float reach = Len(aim - pos), w = F(0x00501728);
    if (!std::isfinite(w)) w = 0;
    V3 pivot = aim + (pos + facing * reach - aim) * w;
    V3 d = pos - pivot;
    float dist = Len(d), ulen = Len(up);
    if (!(dist > 1e-3f) || !(ulen > 1e-3f) || !std::isfinite(dist)) return false;
    up = up * (1 / ulen);
    // the pause menu's invert options (game +0xC0, +0x3D4 and +0x3D5) are the stick's alone: they come back with the
    // save, so the mouse was inverted at each start whatever its own settings said
    // yaw: the stick's x is the mouse's right
    // the facing turns with the position, as the original's own turn does: left behind, the view slid off the target
    // and the turning centre (which follows the facing) drifted, so the camera spiralled out while it turned
    if (mx != 0) {
        float a = -(mx * kRadPerCount);
        d = Rotate(d, up, a);
        facing = Rotate(facing, up, a);
    }
    // pitch: mouse up looks up, as PC games do (the camera goes down behind the target; the same sign the stick
    // turns the camera down with when pushed up)
    if (my != 0) {
        V3 axis = Cross(facing, up);  // 0x000AF700 on the po
        float alen = Len(axis);
        if (alen > 1e-4f) {
            axis = axis * (1 / alen);
            float a = -(my * kRadPerCount);
            V3 p = Rotate(d, axis, a);
            float e0 = std::fabs(Dot(d, up)) / dist, e1 = std::fabs(Dot(p, up)) / dist;
            if (e1 < kMaxElevation || e1 < e0) {  // no further than near straight up or down
                d = p;
                facing = Rotate(facing, axis, a);
            }
        }
    }
    Set(po, pivot + d);
    Set(po + 0x0C, facing);
    return true;
}

// the distance the camera goes back to after a wall
struct {
    uint32_t self = 0, entity = 0;  // whose it is: another camera mode or target drops it
    float want = 0;                 // what the follow camera last asked for, before any wall; 0: not known
    float speed = 0;                // m/s outwards
    V3 left{};                      // where the lookaround left the camera about its aim, before the walls
    float tilt = 0;                 // what the walls took of its angle up or down, still to give back (radians)
    float turned = 0;               // what the mouse or the stick changed of that angle in the last frame
    float given = 0;                // what Reach gave back in this one
    float hold = 0;                 // seconds until it tries again after it was stopped
    float goal = 0;                 // for the log
    V3 aim{};
} g_reach;

float Rise(V3 v) { return std::asin(std::clamp(v.y / std::max(Len(v), 1e-4f), -1.0f, 1.0f)); }  // the angle above level
// v raised by the angle a, and what goes with it (the facing) about the same axis
V3 Raise(V3 v, V3 by, float a) {
    const V3 axis = Cross(by, {0, 1, 0});
    const float len = Len(axis);
    return len > 1e-3f ? Rotate(v, axis * (1 / len), a) : v;
}
// takes from a what b already did in the same direction
float Less(float a, float b) { return a * b > 0 ? std::copysign(std::max(0.0f, std::fabs(a) - std::fabs(b)), a) : a; }

}  // namespace

X86_EXTERN_FUNC(__imp__sub_000AEC10);
X86_EXTERN_FUNC(__imp__sub_000AEDE0);

// the original's line check with its two filters: true if something is between from and to, and where it stops
static bool Blocked(X86Context& ctx, uint8_t* base, V3 from, V3 to, uint32_t filter1, uint32_t filter2, V3& found) {
    const X86Context kept = ctx;
    ctx.esp -= 64;
    const uint32_t at = ctx.esp + 32;
    Set(at, from);
    Set(ctx.esp, to);
    SetF(ctx.esp + 12, 0.1f);  // kept clear along the line, and from the wall
    SetF(ctx.esp + 16, 0.25f);
    ctx.esi = at, ctx.eax = filter1, ctx.ecx = filter2;
    ctx.esp -= 4;  // the return address
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_000AEC10(ctx, base);
    const bool hit = ctx.eax & 0xFF;
    found = Get(at);
    ctx = kept;
    return hit;
}

// the original's last step (0x000B1AA4): a ball of 0.25 m about the camera, pushed out of what it touches; how far
static float Pushed(X86Context& ctx, uint8_t* base, V3 at) {
    const X86Context kept = ctx;
    ctx.esp -= 64;
    const uint32_t place = ctx.esp + 32;
    Set(place, at);
    SetF(ctx.esp, 0.25f);
    ctx.edi = place;
    ctx.esp -= 4;  // the return address
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_000AEDE0(ctx, base);
    const float moved = Len(Get(place) - at);
    ctx = kept;
    return moved;
}

// Before the lookaround's frame: lets the camera out towards the wanted distance, as far as the walls leave room. The
// original's own limits (the floor, precollide) still come after. True while it is on its way.
static bool Reach(X86Context& ctx, uint8_t* base, uint32_t po, uint32_t target, V3 before, float dt) {
    auto& r = g_reach;
    const V3 aim = Aim(base, target), step = Get(target + 0x24) * dt;  // the original adds the target's own movement
    const V3 off = Get(po) + step - aim, facing = Get(po + 0x0C);
    const float dist = Len(off);
    // no farther than the follow camera itself lets it be now
    const float far_limit = F(target + 0x20), want = far_limit > 1 ? std::min(r.want, far_limit) : r.want;
    r.goal = dist;
    // stopped by something the checks below do not see: try again in a moment, not each frame
    if (r.speed > 0 && dist < Len(r.left) - 0.02f) r.speed = 0, r.hold = 0.1f;
    r.hold -= dt;
    if (!(want > dist + 0.01f)) r.tilt = 0;
    if (!(dist > 0.2f) || !(want > dist + 0.01f) || !(dt > 0) || r.hold > 0) return r.speed = 0, false;
    // with the angle the walls took as well, else (no way there) straight out
    for (int with = std::fabs(r.tilt) > 0.01f; with >= 0; with--) {
        const V3 dir = off * (1 / dist), end = with ? Raise(dir, dir, r.tilt) : dir;
        // precollide makes three checks: from the target to the camera (0x000B1A95), which says how much room there is...
        V3 found;
        float goal = want;
        if (Blocked(ctx, base, Get(target), aim + end * want, 0x004CB710, 0x004CB70C, found)) goal = std::min(want, Dot(found - aim, end));
        if (!(goal > dist + 0.01f)) continue;
        // a critically damped spring, worked out exactly so that every frame rate gives the same way: 95% in 0.4 s
        const float w = 12, e = dist - goal, k = r.speed + w * e, fade = std::exp(-w * dt);
        const float next = std::min(goal + (e + k * dt) * fade, goal);
        const float tilt = with ? r.tilt * std::clamp((next - dist) / (goal - dist), 0.0f, 1.0f) : 0;
        const V3 to = aim + Raise(dir, dir, tilt) * next;
        // ...from the camera's last place to its new one (0x000B19BA), and the ball. Turned on against a wall it stays where
        // it is: stepping out there was undone every few frames, and the picture shook.
        if (Blocked(ctx, base, before, to, 0x004CB708, 0x004CB704, found) || Pushed(ctx, base, to) > 0.01f) continue;
        if (with && Blocked(ctx, base, Get(target), to, 0x004CB710, 0x004CB70C, found)) continue;
        r.goal = goal;
        r.speed = (r.speed - w * k * dt) * fade;
        r.tilt -= tilt, r.given = tilt;
        Set(po, to - step);
        Set(po + 0x0C, Raise(facing, dir, tilt));
        return true;
    }
    return r.speed = 0, false;
}

float FrameSeconds();    // frame_wait.cpp
// basement.cpp: the camera of a small room, turned by the stick (-1 to 1) and the mouse (radians); false elsewhere
bool RoomCamera(uint8_t* base, uint32_t po, uint32_t target, float stick_x, float stick_y, float mouse_x, float mouse_y);

uint32_t g_turning = 0;  // the lookaround camera the mouse turns in this frame_advance, else 0
bool g_turn_x = false, g_turn_y = false;  // which of its axes the mouse moves
float g_pending_x = 0, g_pending_y = 0;  // counts taken but not yet turned
std::chrono::steady_clock::time_point g_last_move;

X86_EXTERN_FUNC(__imp__sub_000B2570);
X86_FUNC(sub_000B2570) {  // camera_mode_lookaround::frame_advance
    using clock = std::chrono::steady_clock;
    g_base = base;
    float mx, my;
    uint32_t self = ctx.ecx, po = X86_MEM32(ctx.esp + 8), target = X86_MEM32(ctx.esp + 12);
    auto now = clock::now();
    // debug: "set caminvert N" sets the pause menu's invert options: 1 none, 2 left and right, 3 up and down, 4 both
    if (const int v = int(agent::Knob("caminvert")); v > 0) {
        const uint32_t options = X86_MEM32(X86_MEM32(0x00507844) + 0xC0);
        X86_MEM8(options + 0x3D4) = v == 2 || v == 4, X86_MEM8(options + 0x3D5) = v >= 3;
    }
    bool hold = agent::Knob("camhold") >= 0;  // debug: "set camhold -1" turns as first written (no hold, no spread)
    if (input::TakeMouseLook(mx, my)) {
        g_pending_x += mx, g_pending_y += my;
        g_last_move = now;
    } else if (now - g_last_move > std::chrono::milliseconds(400)) {
        g_pending_x = g_pending_y = 0;
    }
    // A mouse's counts come in uneven lumps a frame (its reports and the game's frames do not line up), and some
    // frames get none while it still moves: a frame turns 60% of what is pending, the rest follows over the next
    // frames, so the turn is smooth. The axes stay active for 250 ms after the last count: an idle frame in the middle
    // of a turn handed the camera to the follow camera for that frame (it jumped back and forth).
    bool active = hold ? now - g_last_move < std::chrono::milliseconds(250) : (mx != 0 || my != 0);
    float turned_x = 0, turned_y = 0;
    const V3 before = Guest(po) ? Get(po) : V3{};
    if (active && Guest(self) && Guest(po) && Guest(target)) {
        const float part = 1 - std::pow(0.4f, FrameSeconds() * 30);  // 60% a frame of 1/30 s
        float tx = hold ? g_pending_x * part : mx, ty = hold ? g_pending_y * part : my;
        const float least = 0.05f * FrameSeconds() * 30;
        if (std::fabs(tx) < least) tx = 0;
        if (std::fabs(ty) < least) ty = 0;
        if (Turn(base, self, po, target, tx, ty)) {
            if (hold) g_pending_x -= tx, g_pending_y -= ty;
            turned_x = tx, turned_y = ty;
            g_turning = self;
            // only the axis the mouse moves, as a stick pushed one way leaves the other idle
            static clock::time_point last_x, last_y;
            if (tx != 0) last_x = now;
            if (ty != 0) last_y = now;
            g_turn_x = now - last_x < std::chrono::milliseconds(250);
            g_turn_y = now - last_y < std::chrono::milliseconds(250);
            if (!hold) g_turn_x = g_turn_y = true;
            LOG_FIRST(1, "camera: the mouse turns the lookaround camera %08X", self);
        }
    }
    // the way back out after a wall, for the mouse and the stick alike
    static bool room = false;  // a small room has its own camera
    const bool known = Guest(self) && Guest(po) && Guest(target) && Guest(X86_MEM32(self + 4));
    const uint32_t owner = known ? X86_MEM32(self + 4) : 0;
    const float dt = std::clamp(F(ctx.esp + 4), 0.0f, 0.1f);
    if (known) {
        const V3 aim = Aim(base, target), moved = aim - g_reach.aim - Get(target + 0x24) * dt;
        if (g_reach.self != self || g_reach.entity != X86_MEM32(target + 0x54) || !(Len(moved) < 3) || room) g_reach = {self, X86_MEM32(target + 0x54)};
        // what the walls did to the angle since the last frame: not what the player pushed into them, and the player's own
        // turn the same way counts as given back
        const V3 was = before - g_reach.aim;
        if (g_reach.want > 0 && Len(was - g_reach.left) > 0.02f) g_reach.tilt += Less(Rise(g_reach.left) - Rise(was), g_reach.turned);
        g_reach.tilt = std::clamp(Less(g_reach.tilt, g_reach.turned), -1.0f, 1.0f);
        g_reach.given = 0;
        g_reach.aim = aim;
        const int mode = Mode(base, target);
        // Not known yet, and the mouse keeps the follow camera from saying it: the distance now, or the least that camera
        // keeps from this target (0x000B4AF3; on walls it keeps none) if that is more.
        if (g_reach.want <= 0) {
            const float least = F(target + 0x1C), most = F(target + 0x20), now_at = Len(before + Get(target + 0x24) * dt - aim);
            if (most > 1 && most < 30) {
                g_reach.want = std::min(now_at, most);
                if (least > 1 && least < most && mode != 2 && mode != 7 && mode != 9 && mode != 14) g_reach.want = std::max(g_reach.want, least);
            }
        }
        const bool ours = !X86_MEM8(owner + 0x1CC) && X86_MEM8(self + 0x0C) && (g_turning || X86_MEM8(owner + 0x1DC));
        if (ours && g_reach.want > 0 && agent::Knob("camreach") >= 0) {
            // Left alone and standing, the lookaround does nothing at all: its axes count as moved until the camera is
            // out, so the original's own limits hold on the way. A target that moves gets the follow camera, as ever.
            const bool out = Reach(ctx, base, po, target, before, dt);
            if (out && !g_turning && Len(Get(target + 0x24)) < 0.01f && mode != 3 && mode != 5 && mode != 6 && mode != 13)
                g_turning = self, g_turn_x = g_turn_y = true;
        } else {
            g_reach.speed = 0;
        }
    }
    __imp__sub_000B2570(ctx, base);
    if (known) {
        g_reach.left = Get(po) - Aim(base, target);
        g_reach.turned = Rise(g_reach.left) - Rise(before + Get(target + 0x24) * dt - Aim(base, target)) - g_reach.given;
        if (!X86_MEM8(owner + 0x1DC)) g_reach.want = Len(g_reach.left), g_reach.tilt = 0;  // the follow camera placed it: the game's own
    }
    if (Guest(self) && Guest(po) && Guest(target)) {
        // the axes hold the stick as it is pushed: the original applies the pause menu's invert options after it read them (0x000B293A)
        const uint32_t options = X86_MEM32(X86_MEM32(0x00507844) + 0xC0);
        const float flip_x = X86_MEM8(options + 0x3D4) ? -1.0f : 1.0f, flip_y = X86_MEM8(options + 0x3D5) ? -1.0f : 1.0f;
        room = RoomCamera(base, po, target, F(self + 0x20) * flip_x, F(self + 0x50) * flip_y, turned_x * kRadPerCount, turned_y * kRadPerCount);
    }
    if (agent::Knob("camlog") > 0 && Guest(po))
        LOGI("camlog: dist %.3f want %.3f goal %.3f turning %d%d%d out (%.3f %.3f %.3f) target (%.3f %.3f %.3f) facing (%.3f %.3f %.3f) w %.3f",
             Len(g_reach.left), g_reach.want, g_reach.goal, g_turning != 0, g_turn_x, g_turn_y, F(po), F(po + 4), F(po + 8), F(target), F(target + 4), F(target + 8),
             F(po + 0xC), F(po + 0x10), F(po + 0x14), F(0x00501728));
    g_turning = 0;
}

// game_axis::update (0x001031B0, this in esi): the stick's axis is idle (+0x2D) inside the dead zone. Idle on both
// axes, lookaround lets the follow camera place the camera again, which undid the mouse's turn; while the mouse turns
// it, its two axes (+0x10 and +0x40) are not idle, so lookaround keeps the camera, collides it and aims it at the
// target as it does after a stick turn (with the stick's own turn at zero).
X86_EXTERN_FUNC(__imp__sub_001031B0);
X86_FUNC(sub_001031B0) {
    uint32_t axis = ctx.esi;
    __imp__sub_001031B0(ctx, base);
    if (g_turning && ((g_turn_x && axis == g_turning + 0x10) || (g_turn_y && axis == g_turning + 0x40)))
        X86_MEM8(axis + 0x2D) = 0;
}
