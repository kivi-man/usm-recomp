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
// mouse up looks up; the pause menu's invert options flip them as they flip the stick. While the mouse turns it,
// game_axis::update reports the stick's axes as not idle, or lookaround would hand the camera back to the follow
// camera, which placed it again.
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

bool Turn(uint8_t* base, uint32_t self, uint32_t po, uint32_t target, float mx, float my) {
    g_base = base;
    // the original's early outs: the camera's owner holds it, or lookaround is off
    uint32_t owner = X86_MEM32(self + 4);
    if (!Guest(owner) || X86_MEM8(owner + 0x1CC) || !X86_MEM8(self + 0x0C)) return false;
    // the pivot: the target, raised in mode 1 as the original raises it
    int mode = 1;
    if (uint32_t info = X86_MEM32(target + 0x54); Guest(info))
        if (uint32_t m = X86_MEM32(info + 0x8C); Guest(m) && int32_t(X86_MEM32(m + 0x0C)) >= 0) mode = int(X86_MEM32(m + 0x0C));
    float raise = mode == 1 ? F(target + 0x18) * F(0x00488AD0) : 0.0f;
    V3 aim = Get(target) + Get(target + 0x30) * raise;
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
    // the pause menu's invert options: 1.0 normal, the constant the original picks when inverted
    uint32_t game = X86_MEM32(0x00507844), opts = Guest(game) ? X86_MEM32(game + 0xC0) : 0;
    bool inv_x = Guest(opts) && X86_MEM8(opts + 0x3D4), inv_y = Guest(opts) && X86_MEM8(opts + 0x3D5);
    float sx = inv_x ? F(0x0048893C) : F(0x0048890C), sy = inv_y ? F(0x0048893C) : F(0x0048890C);
    // yaw: the stick's x is the mouse's right
    // the facing turns with the position, as the original's own turn does: left behind, the view slid off the target
    // and the turning centre (which follows the facing) drifted, so the camera spiralled out while it turned
    if (mx != 0) {
        float a = -(sx * mx * kRadPerCount);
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
            float a = -(sy * my * kRadPerCount);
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

}  // namespace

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
    if (active && Guest(self) && Guest(po) && Guest(target)) {
        float tx = hold ? g_pending_x * 0.6f : mx, ty = hold ? g_pending_y * 0.6f : my;
        if (std::fabs(tx) < 0.05f) tx = 0;
        if (std::fabs(ty) < 0.05f) ty = 0;
        if (Turn(base, self, po, target, tx, ty)) {
            if (hold) g_pending_x -= tx, g_pending_y -= ty;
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
    float bx = Guest(po) ? F(po) : 0, bz = Guest(po) ? F(po + 8) : 0;
    (void)bx, (void)bz;
    __imp__sub_000B2570(ctx, base);
    if (agent::Knob("camlog") > 0 && Guest(po))
        LOGI("camlog: turning %d%d%d out (%.3f %.3f %.3f) target (%.3f %.3f %.3f) facing (%.3f %.3f %.3f) w %.3f",
             g_turning != 0, g_turn_x, g_turn_y, F(po), F(po + 4), F(po + 8), F(target), F(target + 4), F(target + 8),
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
