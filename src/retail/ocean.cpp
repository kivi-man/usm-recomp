// The sea (oceanmesh, drawn by the node of ngl/shaders USOcean2, 0x00018850) is one sheet of triangles hundreds of metres
// long, 3 m under the streets; a mask texture cuts it out where there is land. In its place, at the same point of the frame (after all that
// is solid), gpu/sea.h draws ours; the game's comes with the setting off, without assets/sea_shore.bin and on Android.
//
// The mask is coarse, so piers and quays
// stand over sea, and from some hundred metres the depth buffer could not tell the two apart: they went under. The sea is
// drawn a little farther now, by a fixed step of the 24 bit depth buffer: centimetres close by, more with the square of
// the distance. Not more: at 400 the roofs of the tunnels under the river showed through it. (Ours: DepthBias in gpu/sea.cpp.)
// Agent knob "seaback N": the step (default 100, -1: none).
// Ours: "oldsea 1" the game's instead, "sealevel" and "seastrength" (from their usual -3 and 1), "seaflood 1" over the land too, "sealook N" another
// pair of blues, "seatime T" the waves held at T seconds.
#include "ocean.h"
#include "night.h"

#include <cmath>
#include <cstring>

#include "core/agent.h"
#include "cpu/x86_ops.h"
#include "gpu/sea.h"
#include "xdk/d3d8.h"

X86_EXTERN_FUNC(sub_004039E0);  // D3DDevice_SetRenderState_Simple(ecx: the push buffer's command, edx: its value)
float FrameSeconds();           // frame_wait.cpp

namespace {
gpu::sea::View g_sea;
}

void SeaSet(float level, float strength, bool over_land) { g_sea.level = level, g_sea.strength = strength, g_sea.over = over_land ? 1.0f : 0.0f; }
void SeaCalm() { SeaSet(kSeaLevel, 1, false); }
bool SeaOurs() { return gpu::sea::Chosen() && gpu::sea::Ready(); }
void SeaExpect(bool flood) { gpu::sea::WantFlood(flood || (agent::On() && agent::Knob("seaflood"))); }
bool SeaFlood() { return gpu::sea::FloodReady(); }
void SeaFrame() { g_sea.seconds += FrameSeconds(); }  // each frame the world goes on, so the pause and the photo mode hold it (wide_ui.cpp)

static float g_seen[16];  // world to screen, of the last picture
bool SeaLine(float x, float y, float way[3]) {
    const float *m = g_seen, r[3] = {m[0], m[4], m[8]}, u[3] = {m[1], m[5], m[9]}, w[3] = {m[3], m[7], m[11]};  // its columns: x, y, depth
    auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const float ww = dot(w, w);
    if (ww < 1e-9f) return false;
    const float px = 2 * x * dot(r, w) / ww, py = 2 * y * dot(u, w) / ww;  // the middle of the picture is straight ahead
    const float a[3] = {r[0] - px * w[0], r[1] - px * w[1], r[2] - px * w[2]}, b[3] = {u[0] - py * w[0], u[1] - py * w[1], u[2] - py * w[2]};
    way[0] = a[1] * b[2] - a[2] * b[1], way[1] = a[2] * b[0] - a[0] * b[2], way[2] = a[0] * b[1] - a[1] * b[0];
    const float l = std::sqrt(dot(way, way)) * (dot(way, w) < 0 ? -1.0f : 1.0f);
    if (std::fabs(l) < 1e-12f) return false;
    for (int i = 0; i < 3; i++) way[i] /= l;
    return true;
}

static uint32_t g_late = 0;  // the scene whose water is still to be drawn

static bool Ours(uint8_t* base, bool late = false) {
    if (!gpu::sea::Ready() || (!gpu::sea::Chosen() && g_sea.over < 0.5f)) return false;
    gpu::sea::View v = g_sea;
    std::memcpy(v.m, X86_HOST(X86_MEM32(0x004E5B10) + 0x190), sizeof v.m);  // nglCurScene's world to screen matrix
    v.time = X86_MEM32(0x004BED70) & 3;
    if (agent::On()) {
        v.level += float(agent::Knob("sealevel")), v.strength += float(agent::Knob("seastrength")), v.look = uint32_t(agent::Knob("sealook"));
        if (agent::Knob("seaflood")) v.over = 1;
        if (agent::Knob("seatime")) v.seconds = agent::Knob("seatime");
    }
    // A flood comes after all that is see-through: the coloured light of the signs hangs in the streets and would lie on the water
    if (v.over > 0.5f && !late) return g_late = X86_MEM32(0x004E5B10), true;
    d3d::Sea(v);
    return true;
}

X86_EXTERN_FUNC(__imp__sub_0030BE90);
X86_FUNC(sub_0030BE90) {  // the see-through nodes of a scene, sorted and drawn; 0x0030BE00 did the solid ones
    __imp__sub_0030BE90(ctx, base);
    if (agent::On() && agent::Knob("sealog") > 1) agent::Out("sea: see-through of %08X done, scene %08X, water waits in %08X", X86_MEM32(ctx.esp), X86_MEM32(0x004E5B10), g_late);
    if (g_late && g_late == X86_MEM32(0x004E5B10)) Ours(base, true), g_late = 0;
    NightFire(base, X86_MEM32(0x004E5B10));
}

X86_EXTERN_FUNC(__imp__sub_00018850);
X86_FUNC(sub_00018850) {
    std::memcpy(g_seen, X86_HOST(X86_MEM32(0x004E5B10) + 0x190), sizeof g_seen);
    if (Ours(base)) {
        ctx.esp += 4;  // its return: no arguments
        return;
    }
    const double knob = agent::On() ? agent::Knob("seaback") : 0;
    const float back = knob < 0 ? 0.0f : knob > 0 ? float(knob) : 100.0f;
    auto set = [&](uint32_t method, uint32_t value) {
        const X86Context kept = ctx;
        ctx.esp = (ctx.esp - 0x100) & ~15u;
        X86_MEM32(ctx.esp) = 0;
        ctx.ecx = 0x40000 | method;
        ctx.edx = value;
        sub_004039E0(ctx, base);
        ctx = kept;
    };
    uint32_t bits;
    std::memcpy(&bits, &back, 4);
    set(0x384, 0);     // SET_POLYGON_OFFSET_SCALE_FACTOR
    set(0x388, bits);  // SET_POLYGON_OFFSET_BIAS
    set(0x338, 1);     // SET_POLY_OFFSET_FILL_ENABLE
    __imp__sub_00018850(ctx, base);
    set(0x338, 0);
    set(0x388, 0);
}
