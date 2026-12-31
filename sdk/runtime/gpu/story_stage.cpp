#include "gpu/story_stage.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <d3dcompiler.h>
#endif

#include "core/log.h"
#include "gpu/newspapers.h"

namespace gpu::story_stage {

namespace {

float Hash(int x, int y) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}
float Noise(float x, float y) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int i = int(fx), j = int(fy);
    float u = x - fx, v = y - fy;
    u = u * u * (3 - 2 * u), v = v * v * (3 - 2 * v);
    const float a = Hash(i, j) + (Hash(i + 1, j) - Hash(i, j)) * u, b = Hash(i, j + 1) + (Hash(i + 1, j + 1) - Hash(i, j + 1)) * u;
    return a + (b - a) * v;
}
float Smooth(float t) { return t = std::clamp(t, 0.0f, 1.0f), t * t * (3 - 2 * t); }

// the earth over the grave, 0 to 1: a long heap with ragged edges
float Heap(float x, float z) {
    const float off = 0.10f * (Noise(x * 5 + 3, z * 5) - 0.5f);
    const float dx = std::max(0.0f, std::fabs(x) - 0.28f) / 0.30f, dz = std::max(0.0f, std::fabs(z - 0.15f) - 0.72f) / 0.34f;
    return Smooth(1.08f - std::hypot(dx, dz) + off);
}

}  // namespace

float Ground(const Params& p, float x, float z) {
    const float far_off = std::hypot(x, z);
    float y = 0.05f * (Noise(x * 0.7f + 9, z * 0.7f) - 0.5f) * Smooth(far_off - 1) + 0.5f * (Noise(x * 0.09f, z * 0.09f + 5) - 0.5f) * Smooth((far_off - 4) / 10);
    const float heap = Heap(x, z);
    y += heap * (0.12f - 0.07f * Smooth((z - 0.45f) / 0.5f)) + heap * 0.05f * (Noise(x * 9, z * 9) - 0.5f) + heap * 0.025f * (Noise(x * 23, z * 23) - 0.5f);
    // it stirs, then opens round the first hand; the second comes where it is open already
    for (int k = 0; k < 2; k++) {
        const float t = p.hands[k], cx = k ? -0.25f : 0.20f, cz = k ? 0.02f : 0.06f, size = k ? 0.5f : 1;
        if (t < -2.2f) continue;
        const float d = std::hypot(x - cx, z - cz);
        const float stir = Smooth((t + 2.2f) / 2) * (1 - Smooth(t * 2));
        y += stir * std::max(0.0f, 1 - d / 0.3f) * (0.045f + 0.02f * std::sin(p.time * 17 + d * 20) * std::sin(p.time * 5.3f));
        const float open = Smooth(t / 0.7f) * size;
        y += open * (0.045f * std::exp(-(d - 0.15f) * (d - 0.15f) / 0.003f) - 0.13f * Smooth((0.13f - d) / 0.08f));
        // the furrows its fingers leave
        if (const float claw = Smooth((t - (k ? 15.0f : 6.5f)) / 2) * size; claw > 0) {
            const float in = Smooth((0.13f - std::fabs(x - cx - 0.02f)) / 0.05f) * Smooth((z - cz - 0.08f) / 0.05f) * Smooth((cz + 0.36f - z) / 0.08f);
            y -= claw * in * (0.012f + 0.014f * std::sin((x - cx) * 230));
        }
    }
    if (p.rise > 0) {  // it heaves over the head, breaks, and falls in round the body
        const float r = 0.12f + 0.20f * Smooth(p.rise * 1.1f), cz = -0.10f - 0.16f * p.rise;
        const float d = std::hypot(x, (z - cz) * 1.05f) + 0.06f * (Noise(x * 8 + 1, z * 8) - 0.5f);
        const float open = Smooth((p.rise - 0.10f) * 4);
        y += (1 - open) * Smooth(p.rise * 9) * 0.10f * std::max(0.0f, 1 - d / 0.26f);
        y += open * (0.07f * std::exp(-(d - r - 0.08f) * (d - r - 0.08f) / 0.007f) - 0.24f * Smooth((r - d) / 0.12f));
    }
    if (p.waist > 0) {
        const float dx = x / 0.32f, dz = (z + 0.27f) / (z > -0.27f ? 0.17f : 0.12f);
        y += p.waist * std::max(0.0f, 0.275f + 0.03f * (Noise(x * 14, z * 14) - 0.5f) - y) * std::exp(-dx * dx * dx * dx - dz * dz);
    }
    return y;
}

#ifdef _WIN32
namespace {

const char kHlsl[] = R"(
cbuffer C : register(b0) { row_major float4x4 m; float3 surf; float mixed; float3 eye; float time; float3 to; float pad; float3 at; float pad2; float4 storm; };
// the continents, 128 x 64, from outlines drawn by hand
static const uint4 land[64] = {
    {0x00000000u,0x00000000u,0x00000000u,0x00000000u},{0x00000000u,0x00000000u,0x00000000u,0x00000000u},
    {0x00000000u,0x003C0000u,0x00000000u,0x00000000u},{0x80000000u,0x01FFFFFFu,0x00000000u,0x00000000u},
    {0x80000000u,0x01FFFF80u,0x00000000u,0x00000030u},{0x00000000u,0x01FFF800u,0x80000000u,0x000000FFu},
    {0x0FC00000u,0x01FFF03Cu,0xF8000000u,0x001FFFFFu},{0xE73FFFC0u,0x003FF1FFu,0xFE001FC0u,0xFFFFFFFFu},
    {0xFFFFFFE0u,0x070FE3F3u,0xFFFFBFF0u,0xFFFFFFFFu},{0xFFFFFFE0u,0x0003C1C1u,0xFFFFFF78u,0xFFFFFFFFu},
    {0x7FFFFFC0u,0x00010070u,0xFFFFFE3Cu,0x1FFFFFFFu},{0xFFFF0180u,0x400003F0u,0xFFFFFF38u,0x0383FFFFu},
    {0xFFFE0000u,0xC00007F7u,0xFFFFFFD8u,0x0183FFFFu},{0xFFFC0000u,0xE0000FF7u,0xFFFFFFFEu,0x0083FFFFu},
    {0xFFF80000u,0x800001FFu,0xFFFFFFFFu,0x0003FFFFu},{0xFFF00000u,0x800003F8u,0xFFFCFFFFu,0x0000FFFFu},
    {0xFFF00000u,0xE00000F8u,0xFFFCC3FFu,0x00047FFFu},{0xFFF00000u,0xE000007Fu,0xFFFDFFA1u,0x00043FFFu},
    {0xFFF00000u,0xE000001Fu,0xFFFFFF00u,0x00023FFFu},{0xFFE00000u,0xC000001Fu,0xFFFFE00Fu,0x000387FFu},
    {0xFFC00000u,0xE000000Fu,0xFFFFF03Fu,0x000087FFu},{0xFF800000u,0xF0000004u,0xFFFFEFFFu,0x000007FFu},
    {0x3E000000u,0xF8000008u,0xFFFFEFFFu,0x000003FFu},{0x3C000000u,0xF8000000u,0xFF1FFFFFu,0x000001FFu},
    {0x3C000000u,0xFC000009u,0xFE1FDFFFu,0x0000007Fu},{0xF0000000u,0xFC000041u,0x3C0FFFFFu,0x0000003Fu},
    {0x80000000u,0xFC000003u,0x1C03FFFFu,0x0000083Eu},{0x00000000u,0xFC000002u,0x0800FFFFu,0x0000087Cu},
    {0x00000000u,0xF80003E4u,0x0803FFFFu,0x00001808u},{0x00000000u,0xF0000FF8u,0x0001FFFFu,0x00000008u},
    {0x00000000u,0x20003FF0u,0x0000FFF8u,0x00000300u},{0x00000000u,0x00003FF0u,0x0000FFF8u,0x00000384u},
    {0x00000000u,0x00007FF8u,0x00007FF8u,0x00008B88u},{0x00000000u,0x0003FFF8u,0x00003FF0u,0x00070810u},
    {0x00000000u,0x0007FFF8u,0x00003FF0u,0x000E0060u},{0x00000000u,0x0007FFF0u,0x00003FE0u,0x00000000u},
    {0x00000000u,0x0007FFE0u,0x00003FE0u,0x0005C000u},{0x00000000u,0x0003FFE0u,0x00033FE0u,0x0007F000u},
    {0x00000000u,0x0003FF80u,0x00031FE0u,0x000FF800u},{0x00000000u,0x0003FF80u,0x00011FE0u,0x001FFE00u},
    {0x00000000u,0x0000FF80u,0x00010FE0u,0x003FFE00u},{0x00000000u,0x00007F80u,0x00000FC0u,0x003FFE00u},
    {0x00000000u,0x00003F80u,0x000007C0u,0x003FFE00u},{0x00000000u,0x00001FC0u,0x000003C0u,0x003FFE00u},
    {0x00000000u,0x00000FC0u,0x00000000u,0x003E0000u},{0x00000000u,0x00000FC0u,0x00000000u,0x60040000u},
    {0x00000000u,0x000003C0u,0x00000000u,0x20000000u},{0x00000000u,0x000001E0u,0x00000000u,0x00000000u},
    {0x00000000u,0x000001E0u,0x00000000u,0x00000000u},{0x00000000u,0x000001E0u,0x00000000u,0x00000000u},
    {0x00000000u,0x000000C0u,0x00000000u,0x00000000u},{0x00000000u,0x00000000u,0x00000000u,0x00000000u},
    {0x00000000u,0x00000000u,0x00000000u,0x00000000u},{0x00000000u,0x00000000u,0x00000000u,0x00000000u},
    {0x00000000u,0x00000000u,0x00000000u,0x00000000u},{0x00000000u,0x00000780u,0xFFFF0000u,0x0007FFFFu},
    {0x00000000u,0x000003F8u,0xFFFFFFF0u,0x00FFFFFFu},{0xC0000000u,0xC00003FFu,0xFFFFFFFFu,0x0FFFFFFFu},
    {0xFFFC0000u,0xFC000FFFu,0xFFFFFFFFu,0x3FFFFFFFu},{0xFFFFFFFCu,0xFFCFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu},
    {0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu},{0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu},
    {0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu},{0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu}};
float hash(float3 p) { p = frac(p * 0.3183099 + 0.1); p *= 17; return frac(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(float3 x) {
    float3 i = floor(x), f = frac(x);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(lerp(hash(i), hash(i + float3(1,0,0)), f.x), lerp(hash(i + float3(0,1,0)), hash(i + float3(1,1,0)), f.x), f.y),
                lerp(lerp(hash(i + float3(0,0,1)), hash(i + float3(1,0,1)), f.x), lerp(hash(i + float3(0,1,1)), hash(i + float3(1,1,1)), f.x), f.y), f.z);
}
float fbm(float3 p) { float a = 0.5, s = 0; for (int i = 0; i < 5; i++) { s += a * noise(p); p = p * 2.03 + 7.1; a *= 0.5; } return s; }
struct F { float4 p : SV_Position; float2 s : TEXCOORD; };
F full(uint i : SV_VertexID) { F o; o.s = float2(i == 1 ? 3 : -1, i == 2 ? -3 : 1); o.p = float4(o.s, 1, 1); return o; }
// the way this pixel looks
float3 look(float2 screen) {
    float2 q = float2(screen.x + 1, 1 - screen.y) * 0.5 * surf.xy;
    float3 x = float3(m._11, m._21, m._31), y = float3(m._12, m._22, m._32), w = float3(m._14, m._24, m._34);
    float3 d = cross(x - q.x * w, y - q.y * w);
    return normalize(dot(d, w) < 0 ? -d : d);
}
float isLand(float2 at) { int2 i = int2((int(floor(at.x)) + 256) % 128, clamp(int(floor(at.y)), 0, 63)); return float(land[i.y][i.x >> 5] >> (i.x & 31) & 1); }
float lands(float3 n) {
    float2 q = float2((atan2(n.x, n.z) / 6.2831853 + 0.5) * 128, acos(clamp(n.y, -1, 1)) / 3.1415927 * 64) - 0.5;
    float2 f = frac(q);
    return lerp(lerp(isLand(q), isLand(q + float2(1, 0)), f.x), lerp(isLand(q + float2(0, 1)), isLand(q + float2(1, 1)), f.x), f.y);
}
// the red sky is drawn as the game's own is: flat colours, hard edges, ink. All widths are in the picture's points
float inside(float far_in, float px) { return saturate(0.5 - far_in / px); }  // far_in < 0 is in
float drawn(float off, float wide, float px) { return saturate((wide * 0.5 - abs(off)) / px + 0.5) * saturate(wide / px); }
float rnd(int a, int b, int c) {  // by whole numbers: the same from both sides of a cell's wall
    uint3 v = uint3(a, b, c) * 1664525u + 1013904223u;
    v.x += v.y * v.z, v.y += v.z * v.x, v.z += v.x * v.y;
    v ^= v >> 16;
    v.x += v.y * v.z;
    return float(v.x >> 8) / 16777216.0;
}
float wool(float3 x) {
    int3 i = int3(floor(x));
    float3 f = frac(x);
    f = f * f * f * (f * (f * 6 - 15) + 10);
    return lerp(lerp(lerp(rnd(i.x, i.y, i.z), rnd(i.x + 1, i.y, i.z), f.x), lerp(rnd(i.x, i.y + 1, i.z), rnd(i.x + 1, i.y + 1, i.z), f.x), f.y),
                lerp(lerp(rnd(i.x, i.y, i.z + 1), rnd(i.x + 1, i.y, i.z + 1), f.x), lerp(rnd(i.x, i.y + 1, i.z + 1), rnd(i.x + 1, i.y + 1, i.z + 1), f.x), f.y), f.z);
}
float wool3(float3 p) { return (wool(p) * 4 + wool(p * 2.03 + 7.1) * 2 + wool(p * 4.1 + 3.7)) / 7; }
static const float3 kInk = float3(0.045, 0.004, 0.012);
// rows of flat-bottomed clouds round the sky. px: a point's angle, pen: the ink's
void clouds(inout float3 c, float3 d, float px, float pen) {
    float round_ = atan2(d.x, d.z) / 6.2831853, high = asin(clamp(d.y, -1, 1));
    int near_row = int(floor((high - 0.05) / 0.125));
    for (int k = min(near_row + 1, 8); k >= max(near_row - 2, 0); k--) {
        float big = 0.16 + 0.034 * k, foot = 0.05 + 0.125 * k;  // half a cloud's length; the row's foot
        int many = int(6.2831853 * cos(foot) / (big * 1.75));
        float room = 6.2831853 * cos(foot) / many;
        float x = (round_ + time * 0.00045 * (1 + 0.25 * (k % 3)) + 0.37 * k) * many;
        for (int j = -1; j <= 1; j++) {
            int cell = int(floor(x)) + j, id = ((cell % many) + many) % many;
            float a = rnd(id, k, 1), b = rnd(id, k, 2), e = rnd(id, k, 3);
            if (e < 0.16) continue;
            float mid = cell + 0.5 + (a - 0.5) * 0.7, lift = foot + (b - 0.5) * 0.07;
            // it keeps off what hangs there, but for the lowest
            float way = 6.2831853 * (mid / many - time * 0.00045 * (1 + 0.25 * (k % 3)) - 0.37 * k);
            float3 at_ = float3(sin(way) * cos(lift), sin(lift), cos(way) * cos(lift));
            float size = k < 1 ? 1 : smoothstep(0.30, 0.52, length(at_ - to));
            float l = big * (0.75 + 0.6 * a) * (0.6 + 0.4 * size), tall = (0.055 + 0.012 * k) * (0.7 + 0.8 * b) * size;
            float2 p = float2((x - mid) * room, high - lift);
            p.y += p.x * (e - 0.55) * 0.16;
            if (size < 0.05 || abs(p.x) > l || p.y > tall * 1.5 || p.y < -tall * 0.4) continue;
            float thin = 1 - p.x * p.x / (l * l), under = p.y + tall * 0.13 * thin;
            float w = min(pen, tall * 0.10), haze = 0.42 * saturate(1 - k * 0.4);
            float3 light = lerp(lerp(float3(0.84, 0.11, 0.05), float3(0.62, 0.045, 0.04), saturate(k / 5.0)), float3(0.98, 0.33, 0.12), haze), mid_ = lerp(lerp(float3(0.50, 0.035, 0.035), float3(0.36, 0.02, 0.03), saturate(k / 5.0)), float3(0.80, 0.16, 0.07), haze),
                   dark = lerp(float3(0.21, 0.010, 0.026), float3(0.55, 0.07, 0.04), haze), line_ = lerp(kInk, dark * 0.5, haze);
            // the long thin foot
            float s = max(p.y - tall * 0.10 * thin, -under);
            c = lerp(c, dark, inside(s, px));
            c = lerp(c, line_, drawn(p.y - tall * 0.10 * thin, w * thin, px) * step(0, under));
            c = lerp(c, mid_, inside(max(p.y - tall * 0.42 * saturate(1 - p.x * p.x / (l * l * 0.30)), -under), px));
            for (int i = 0; i < 8; i++) {
                int n = i & 1 ? 7 - i / 2 : i / 2;  // the middle ones in front
                float t = (n + 0.5) / 4 - 1, u = rnd(id * 7 + n, k, 4), v = rnd(id * 7 + n, k, 5);
                float r = tall * (0.20 + 0.36 * (1 - t * t)) * (0.55 + 0.85 * u);
                if (r < pen * 4) continue;  // beads on a string otherwise
                float2 o = p - float2(l * 0.62 * size * (t + (v - 0.5) * 0.20), tall * (0.06 + 0.42 * (1 - t * t) * v));
                float far_in = max(length(o) - r, -under);
                if (far_in > px * 2) continue;
                // each its own light and shade, with hard edges
                float3 fill = lerp(mid_, light, inside(length(o - r * float2(-0.10, 0.16)) - r * 0.80, max(px, r * 0.26)) * inside(r * 0.80 - length(o - r * float2(0.30, -0.42)), max(px, r * 0.26)));
                fill = lerp(fill, dark, inside(p.y - tall * (0.16 + 0.10 * sin(p.x / tall * 5 + 9 * a)) - o.x * 0.25, max(px, tall * 0.13)));
                c = lerp(c, fill, inside(far_in, px));
                c = lerp(c, line_, drawn(length(o) - r + w * 0.5, w * saturate(0.55 + 1.1 * o.y / r) * (0.75 + 0.5 * u), px) * inside(-under, px));
            }
            c = lerp(c, line_, drawn(under, w * 1.3 * thin, px));
        }
    }
}
// the second Earth: q its place from the middle, 1 at the rim
float3 globe(float2 q, float px, float pen) {
    float2 e = q / max(length(q), 1);
    float3 n = float3(e, sqrt(saturate(1 - dot(e, e))));
    const float tilt = 0.36, lat = 0.42, lon = -1.20;
    float3 g = float3(n.x * cos(tilt) - n.y * sin(tilt), n.x * sin(tilt) + n.y * cos(tilt), n.z);
    g = float3(g.x, g.y * cos(lat) + g.z * sin(lat), g.z * cos(lat) - g.y * sin(lat));
    float turn = lon + time * 0.012;
    float3 w = float3(g.x * cos(turn) + g.z * sin(turn), g.y, g.z * cos(turn) - g.x * sin(turn));
    float slant = px / max(n.z, 0.12);  // a point's size on the ball
    float thin = smoothstep(0.05, 0.30, n.z);  // no ink where all runs together
    // land and sea
    float l = lands(w) + (wool3(w * 8) - 0.5) * 0.55 - 0.5, step_l = max(length(float2(ddx(l), ddy(l))), slant * 1.2);
    float3 o = lerp(float3(0.06, 0.25, 0.56), float3(0.13, 0.43, 0.72), saturate((l + 0.26) / step_l + 0.5));
    float3 earth = lerp(float3(0.16, 0.36, 0.13), float3(0.66, 0.47, 0.20), saturate((wool3(w * 4 + 2) - 0.50) / (slant * 3) + 0.5));
    earth = lerp(earth, float3(0.86, 0.90, 0.94), saturate((abs(w.y) + (wool3(w * 6 + 5) - 0.5) * 0.2 - 0.86) / (slant * 1.5) + 0.5));
    o = lerp(o, earth, saturate(l / step_l + 0.5));
    o = lerp(o, float3(0.02, 0.02, 0.05), drawn(l / step_l, pen * 0.55, 1) * thin);
    // its clouds
    float3 v = w * float3(3.2, 6.5, 3.2) + (wool3(w * 2.4 + 9) - 0.5) * 2.4;
    float f = wool3(v) - 0.60, step_f = max(length(float2(ddx(f), ddy(f))), slant * 0.9);
    o = lerp(o, lerp(float3(0.62, 0.70, 0.80), float3(0.95, 0.95, 0.93), saturate((f - 0.045) / step_f + 0.5)), saturate(f / step_f + 0.5));
    o = lerp(o, float3(0.02, 0.02, 0.05), drawn(f / step_f, pen * 0.5, 1) * thin);
    // the light: flat, then dots, then the ink's strokes
    const float3 sun = normalize(float3(-0.62, 0.52, 0.58)), across = normalize(cross(sun, float3(0, 1, 0))), along = cross(sun, across);
    float lit = dot(n, sun);
    float3 shade = o * float3(0.36, 0.26, 0.36) + float3(0.05, 0.0, 0.015);
    const float gap = 0.046;
    float2 cell = float2(q.x + q.y, q.x - q.y) / (gap * 1.41421);
    float fat = gap * 0.72 * sqrt(saturate((0.52 - lit) / 0.42)), dot_ = length(frac(cell) - 0.5) * gap - fat;
    float fine = smoothstep(3, 5, gap / px);
    o = lerp(o, shade, lerp(smoothstep(0.50, 0.12, lit), saturate(0.5 - dot_ / px) * saturate(fat / px), fine));
    float about = atan2(dot(n, along), dot(n, across)) / 6.2831853 * 96;
    float tip = 0.02 + 0.20 * rnd(int(floor(about)), 3, 6), reach = saturate((tip - lit) / 0.42);
    float stroke_ = abs(frac(about) - 0.5) - 0.5 * reach;
    float wide = 6.2831853 / 96 * max(n.z, 0.15);
    o = lerp(o, float3(0.035, 0.008, 0.035), saturate(0.5 - stroke_ * wide / px) * saturate(reach * wide / px) * smoothstep(2, 4, wide / px * 1.5));
    // what the red sky throws back on its dark side
    o = lerp(o, float3(0.40, 0.03, 0.05), inside(0.955 - length(q - float2(-0.022, 0.018)), px) * inside(lit + 0.12, px));
    return o;
}
float4 sky(F i) : SV_Target {
    float3 d = look(i.s);
    float h = max(d.y, 0), px = 0.5 * (length(ddx(d)) + length(ddy(d)));
    float unit = 2 / max(abs(ddy(i.s.y)), 1e-5) / 720;  // one point of a picture 720 high
    // the backdrop: one glow without steps, from the horizon and from what hangs there into the dark
    float3 c = lerp(float3(0.045, 0.0025, 0.010), float3(0.30, 0.016, 0.020), exp(-h * 2.6));
    c = lerp(c, float3(0.86, 0.17, 0.065), exp(-h * 9.0));
    // the second Earth
    const float r = 0.30;  // the sine of its half width
    float3 side = normalize(cross(float3(0, 1, 0), to)), up = cross(to, side);
    float2 q = float2(dot(d, side), dot(d, up)) / r;
    float far_off = dot(d, to) > 0 ? length(q) : 9, qx = px / r, pen = unit * qx;
    float away = max(acos(clamp(dot(d, to), -1, 1)) - 0.3047, 0);  // the angle from its rim
    c += float3(0.80, 0.135, 0.040) * exp(-away * 6.5) + float3(0.24, 0.014, 0.012) * exp(-away * 2.0);
    c = 1 - exp(-c * 1.25);
    if (far_off < 1.8) {
        if (far_off < 1.06) c = lerp(c, globe(q, qx, unit), inside(far_off - 1, qx));
        float2 e = q / far_off;
        float wide = pen * (3.4 + 1.6 * dot(e, float2(0.77, -0.64)) + 2.2 * (wool(float3(e * 5, 2)) - 0.5));
        c = lerp(c, kInk, drawn(far_off - 1, wide, qx));
    }
    clouds(c, d, px, unit * 1.9 * px);
    // a grain finer than one step of the screen's 8 bits, fixed to the picture: no rings in the glow
    int2 dot_at = int2(i.p.xy);
    c += (rnd(dot_at.x, dot_at.y, 1) + rnd(dot_at.x, dot_at.y, 2) - 1) * 1.2 / 255;
    return float4(c, 1) * mixed;
}
// a stroke of lightning: how near this way is to it, in the sky's angles
float stroke(float2 q, float from, float to_, float shape, float lean) {
    if (q.y < to_ || q.y > from) return 9;
    float x = lean * (from - q.y), k = 7, a = 0.075;
    [unroll] for (int i = 0; i < 5; i++) { x += (noise(float3(q.y * k, shape * 7.3 + i, 2)) - 0.5) * a; k *= 2.1; a *= 0.56; }
    return abs(q.x - x);
}
float4 night(F i) : SV_Target {
    float3 d = look(i.s);
    float h = saturate(d.y);
    float3 c = lerp(float3(0.085, 0.11, 0.16), float3(0.012, 0.018, 0.045), saturate(h * 2.2));
    float3 moon = normalize(float3(-0.42, 0.50, -0.76));
    float near_moon = dot(d, moon);
    float f = fbm(float3(d.xz / (h + 0.2) * 1.3, time * 0.02));
    float cover = smoothstep(0.38, 0.70, f);
    c += float3(0.70, 0.78, 0.92) * (smoothstep(0.99915, 0.99935, near_moon) * 0.9 + pow(saturate(near_moon), 90) * 0.20) * (1 - cover * 0.8);
    c = lerp(c, float3(0.05, 0.062, 0.095) + pow(saturate(near_moon), 24) * 0.16, cover * 0.75 * saturate(h * 6));
    float2 g = floor(d.xz / (h + 0.35) * 160);
    c += step(0.9975, hash(float3(g, 3))) * 0.45 * (1 - cover) * saturate(h * 3);
    if (storm.x > 0) {
        c += float3(0.20, 0.25, 0.42) * storm.x * (0.25 + 1.1 * f) * (0.55 + 0.45 * saturate(1 - h * 1.5));
        float2 q = float2(atan2(-d.x, -d.z) - storm.y, asin(clamp(d.y, -1, 1)));
        float s0 = stroke(q, 0.95, 0.0, storm.z, 0.10);
        float s1 = stroke(q - float2(0.030, 0), 0.55, 0.17, storm.z + 3, 0.62), s2 = stroke(q - float2(0.012, 0), 0.72, 0.38, storm.z + 5, -0.70);
        float near_it = min(s0, min(s1, s2) * 1.7);
        c += (float3(0.95, 0.97, 1.0) * smoothstep(0.0075, 0.0025, near_it) * 1.4 + float3(0.35, 0.45, 0.95) * exp(-near_it * 26) * 0.75) * saturate(storm.x * 1.6);
    }
    return float4(c, 1);
}
ByteAddressBuffer pages : register(t0);
float ink(int page, int2 at) {
    at = clamp(at, 0, int2(1535, 2047));
    uint k = uint(page * 1536 * 2048 + at.y * 1536 + at.x);
    return float(pages.Load(k & ~3u) >> ((k & 3) * 8) & 255) / 255;
}
float page_at(int page, float2 uv) {
    float2 q = uv * float2(1536, 2048) - 0.5, f = frac(q);
    int2 i = int2(floor(q));
    return lerp(lerp(ink(page, i), ink(page, i + int2(1, 0)), f.x), lerp(ink(page, i + int2(0, 1)), ink(page, i + int2(1, 1)), f.x), f.y);
}
struct V { float4 p : SV_Position; float3 n : NORMAL; float4 c : COLOR; float3 w : TEXCOORD; float2 uv : TEXCOORD1; };
V vs(float3 p : POSITION, float3 n : NORMAL, float4 c : COLOR, float2 uv : TEXCOORD) {
    V o;
    float4 s = mul(float4(p + at, 1), m);
    o.p = float4(s.x * 2 / surf.x - s.w, s.w - s.y * 2 / surf.y, s.z * surf.z, s.w);
    o.n = n, o.c = c, o.w = p, o.uv = uv;
    return o;
}
float4 solid(V i, bool front : SV_IsFrontFace) : SV_Target {
    float3 n = normalize(i.n), e = eye - at, v = normalize(e - i.w), moon = normalize(float3(-0.42, 0.60, -0.76));
    float grain = fbm(i.w * 34), big = fbm(i.w * 3 + 4);
    float3 c = i.c.rgb * (0.62 + 0.76 * grain);
    float2 du = ddx(i.uv), dv = ddy(i.uv);
    bool sheet = i.c.a > 0.3 && i.c.a < 0.7;
    if (sheet) {
        int page = int(i.uv.x / 2);
        float2 uv = float2(i.uv.x - page * 2, i.uv.y);
        float a = 0;
        [unroll] for (int k = 0; k < 16; k++) a += page_at(page, uv + du * ((k % 4) / 4.0 - 0.375) + dv * ((k / 4) / 4.0 - 0.375));
        a /= 16;
        // yellowed paper with burnt edges, folded in four, that lay in the wet grass
        float3 q = float3(uv * float2(3, 4), page * 7.3);
        float2 rim = min(uv, 1 - uv) * float2(3, 4), fold = abs(uv - 0.5 + (float2(noise(q.yyz * 3), noise(q.xxz * 3 + 9)) - 0.5) * 0.004) * float2(3, 4);
        float burnt = min(rim.x, rim.y) - 0.085 * (fbm(q * 3.1) - 0.32) - 0.05 * pow(noise(q * 1.1 + 5), 3) * 4;
        clip(burnt);
        float wet = fbm(q * 0.9 + 3), tide = smoothstep(0.030, 0.0, abs(wet - 0.50)) * 0.16 + smoothstep(0.50, 0.53, wet) * 0.17;
        float worn = max(smoothstep(0.045, 0.0, fold.x), smoothstep(0.045, 0.0, fold.y)), cracked = max(smoothstep(0.010, 0.002, fold.x), smoothstep(0.010, 0.002, fold.y)) * step(0.42, fbm(q * 9));
        float mud = smoothstep(0.60, 0.72, fbm(q * 2.3 + 11) - 0.05 + 0.26 * smoothstep(0.30, 0.0, min(rim.x, rim.y)));
        float specks = smoothstep(0.73, 0.77, fbm(q * 7 + 3)) * smoothstep(0.35, 0.6, noise(q * 1.3 + 8));
        float3 paper = float3(0.80, 0.68, 0.46) * (0.80 + 0.36 * fbm(q * 5 + 1)) * (1 - tide) * (1 - 0.16 * worn);
        a = lerp(a, 1, cracked * 0.75);  // no ink is left on the folds
        c = lerp(float3(0.050, 0.043, 0.036), paper, a) * (1 - 0.35 * cracked);
        c = lerp(c, float3(0.17, 0.115, 0.07), saturate(mud * 0.62 + specks * 0.5));
        c = lerp(float3(0.022, 0.015, 0.011), c, smoothstep(0.0, 0.05, burnt)) * lerp(float3(0.66, 0.48, 0.32), 1, smoothstep(0.02, 0.15, burnt));
        if (dot(n, v) < 0) n = -n;
        // each quarter lies a little otherwise
        n = normalize(n + float3(0.10 * sign(uv.x - 0.5) * exp(-fold.x * 2.2), 0, 0.12 * sign(uv.y - 0.5) * exp(-fold.y * 2.2)) + (float3(noise(q * 2.2), 0.5, noise(q * 2.2 + 4)) - 0.5) * 0.22);
    }
    if (i.c.a < 0.5) n = normalize(n + float3(0, 0.8, 0));
    float lit = saturate(dot(n, moon)), back = saturate(dot(n, v) * 0.6 + 0.4);
    // the moon behind, a little of the sky from everywhere: in steps, as the game's own people are
    float s = smoothstep(0.10, 0.16, lit) * 0.55 + smoothstep(0.48, 0.54, lit) * 0.45;
    float3 l = float3(0.20, 0.25, 0.36) * (0.45 + 0.55 * n.y * 0.5 + 0.35) * back * 3.0 + float3(0.62, 0.72, 0.92) * s * (0.75 + 0.5 * big);
    if (sheet) l = float3(0.74, 0.79, 0.88) * (0.55 + 0.75 * lit);
    // lightning, from before him and over his right shoulder
    l += float3(0.95, 1.08, 1.38) * storm.x * (sheet ? 0.35 : 1) * (0.18 + 1.0 * saturate(dot(n, normalize(float3(0.50, 0.62, 0.60)))));
    c *= l;
    float far_off = length(e - i.w);
    float mist = 1 - exp(-max(far_off - 3.0, 0) * 0.075);
    float low = exp(-max(i.w.y, 0) * 1.6) * (0.35 + 0.65 * fbm(float3(i.w.xz * 0.35, time * 0.10)));
    mist = saturate(mist + low * (1 - exp(-max(far_off - 2.2, 0) * 0.10)) * 0.7);
    return float4(lerp(c, float3(0.085, 0.11, 0.16) * (1 + 1.6 * storm.x), sheet ? 0 : mist), 1);
}
)";

struct Constants {
    float m[16], surf[3], mix, eye[3], time, to[3], pad, at[3], pad2, storm[4];
};

struct V3 {
    float x, y, z;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 Unit(V3 a) {
    const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    return l > 1e-6f ? a * (1 / l) : V3{0, 1, 0};
}

constexpr int kSide = 170;  // of the ground: lines a side, near ones close together
float Line(int i) {
    const float u = float(i) / (kSide - 1) * 2 - 1, a = std::fabs(u);
    return std::copysign(2.4f * a + 58 * a * a * a * a * a, u);
}

}  // namespace

// the ground and all that stands and flies there, about the grave's middle
void Drawer::Scene(const Params& p) {
    v_.clear(), i_.clear();
    auto add = [&](V3 at, V3 n, uint32_t rgb, uint8_t kind = 255) {
        v_.push_back({{at.x, at.y, at.z}, {n.x, n.y, n.z}, {uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb), kind}});
        return uint32_t(v_.size() - 1);
    };
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c) { i_.insert(i_.end(), {a, b, c}); };
    auto face = [&](V3 a, V3 b, V3 c, V3 d, uint32_t rgb) {
        const V3 n = Unit(Cross(b - a, c - a));
        const uint32_t i = add(a, n, rgb);
        add(b, n, rgb), add(c, n, rgb), add(d, n, rgb);
        tri(i, i + 1, i + 2), tri(i, i + 2, i + 3);
    };
    auto mixed = [](uint32_t a, uint32_t b, float t) {
        uint32_t c = 0;
        for (int s = 0; s < 24; s += 8) c |= uint32_t(float(a >> s & 255) + (float(b >> s & 255) - float(a >> s & 255)) * t) << s;
        return c;
    };

    static std::vector<float> h;
    h.resize(size_t(kSide * kSide));
    for (int j = 0; j < kSide; j++)
        for (int i = 0; i < kSide; i++) h[size_t(j * kSide + i)] = Ground(p, Line(i), Line(j));
    for (int j = 0; j < kSide; j++)
        for (int i = 0; i < kSide; i++) {
            const float x = Line(i), z = Line(j);
            const int l = std::max(i - 1, 0), r = std::min(i + 1, kSide - 1), b = std::max(j - 1, 0), f = std::min(j + 1, kSide - 1);
            const V3 n = Unit({-(h[size_t(j * kSide + r)] - h[size_t(j * kSide + l)]) / (Line(r) - Line(l)), 1, -(h[size_t(f * kSide + i)] - h[size_t(b * kSide + i)]) / (Line(f) - Line(b))});
            const float y = h[size_t(j * kSide + i)], heap = Heap(x, z), hole = std::fabs(x) < 1 && std::fabs(z) < 1.2f ? std::clamp(-y * 3, 0.0f, 0.8f) : 0;
            const uint32_t earth = mixed(mixed(0x6E4E36, 0x4A3425, Noise(x * 14, z * 14)), 0x100B08, hole);
            add({x, y, z}, n, mixed(mixed(0x2B3D27, 0x3E4A2E, Noise(x * 1.3f, z * 1.3f)), earth, std::max(heap, hole > 0.05f ? 1.0f : 0.0f)));
        }
    for (int j = 0; j + 1 < kSide; j++)
        for (int i = 0; i + 1 < kSide; i++) {
            const uint32_t a = uint32_t(j * kSide + i);
            tri(a, a + 1, a + kSide + 1), tri(a, a + kSide + 1, a + kSide);
        }

    // grass: blades with a tip each, thinner farther off
    for (int k = 0; k < 16000; k++) {
        const float a = Hash(k, 1) * 6.28318f, d = 0.5f + 11 * Hash(k, 2) * Hash(k, 2), x = std::cos(a) * d, z = std::sin(a) * d;
        if (Heap(x, z) > 0.25f || (std::fabs(x) < 0.5f && std::fabs(z + 1.12f) < 0.24f)) continue;
        bool under = false;
        for (const auto& q : kPapers) under |= std::hypot(x - q[0], z - q[1]) < 0.27f;
        if (under) continue;
        if (const float ex = x - p.eye[0] + p.at[0], ez = z - p.eye[2] + p.at[2]; ex * ex + ez * ez < 0.16f) continue;
        const float tall = 0.03f + 0.08f * Hash(k, 3), turn = Hash(k, 4) * 6.28318f, w = 0.003f + 0.0016f * d;
        const V3 foot{x, Ground(p, x, z) - 0.01f, z}, s{std::cos(turn) * w, 0, std::sin(turn) * w};
        const float bent = (Hash(k, 5) - 0.5f) * 0.10f + 0.012f * std::sin(p.time * 1.3f + x * 2);
        const uint32_t c = mixed(0x3E5A34, 0x7A8450, Hash(k, 6));
        const V3 n{std::sin(turn), 0.4f, -std::cos(turn)};
        const uint32_t i = add(foot - s, n, mixed(c, 0, 0.35f), 0);
        add(foot + s, n, mixed(c, 0, 0.35f), 0), add(foot + V3{bent, tall, bent * 0.6f}, n, c, 0);
        tri(i, i + 1, i + 2);
    }

    // stones with a round top: this grave's, without a word on it that can still be read, and others in the mist
    auto stone = [&](float x, float z, float wide, float tall, float thick, float turn, float lean, uint32_t rgb) {
        const float y = Ground(p, x, z) - 0.05f, c = std::cos(turn), s = std::sin(turn);
        auto at = [&](float u, float v, float w) {  // across, up, out of its face
            w += v * lean;
            return V3{x + u * c + w * s, y + v, z - u * s + w * c};
        };
        constexpr int kArc = 14;
        V3 front[kArc + 3], back[kArc + 3];
        int n = 0;
        auto point = [&](float u, float v) { front[n] = at(u, v, thick / 2), back[n] = at(u, v, -thick / 2), n++; };
        point(-wide / 2, 0);
        for (int i = 0; i <= kArc; i++) {
            const float a = 3.14159f * (1 - float(i) / kArc);
            point(std::cos(a) * wide / 2, tall - wide * 0.38f + std::sin(a) * wide * 0.38f);
        }
        point(wide / 2, 0);
        for (int i = 1; i + 1 < n; i++) {
            const V3 out{s, 0, c};
            uint32_t k = add(front[0], out, rgb);
            add(front[i], out, rgb), add(front[i + 1], out, rgb), tri(k, k + 1, k + 2);
            k = add(back[0], out * -1, rgb), add(back[i], out * -1, rgb), add(back[i + 1], out * -1, rgb), tri(k, k + 1, k + 2);
        }
        for (int i = 0; i + 1 < n; i++) face(back[i], back[i + 1], front[i + 1], front[i], rgb);
    };
    // this grave's is tall, on two steps
    stone(0, -1.12f, 0.92f, 1.72f, 0.17f, 0.03f, -0.02f, 0x7E8187);
    auto block = [&](float wide, float deep, float low, float high) {
        const V3 c{0, 0, -1.12f};
        auto at = [&](float u, float v, float w) { return c + V3{u * wide / 2, v, w * deep / 2}; };
        face(at(-1, low, 1), at(1, low, 1), at(1, high, 1), at(-1, high, 1), 0x74777D), face(at(-1, high, 1), at(1, high, 1), at(1, high, -1), at(-1, high, -1), 0x74777D);
        face(at(1, low, 1), at(1, low, -1), at(1, high, -1), at(1, high, 1), 0x74777D), face(at(-1, low, -1), at(-1, low, 1), at(-1, high, 1), at(-1, high, -1), 0x74777D);
    };
    block(1.30f, 0.42f, -0.10f, 0.13f), block(1.12f, 0.30f, 0.13f, 0.25f);
    for (int k = 0; k < 16; k++) {
        const float x = (float(k % 8) - 3.9f) * 2.5f + (Hash(k, 20) - 0.5f) * 0.9f, z = -4.4f - 3.6f * float(k / 8) + (Hash(k, 21) - 0.5f) * 0.8f;
        stone(x, z, 0.6f + 0.25f * Hash(k, 22), 0.7f + 0.5f * Hash(k, 23), 0.13f, (Hash(k, 24) - 0.5f) * 0.5f, (Hash(k, 25) - 0.5f) * 0.25f, 0x74787E);
    }

    // bare trees
    auto limb = [&](auto& self, V3 from, V3 way, float len, float thick, int depth, int seed) -> void {
        const V3 to = from + way * len, a = Unit(Cross(way, {0.3f, 0.2f, 1})), b = Cross(way, a);
        constexpr int kRound = 5;
        for (int i = 0; i < kRound; i++) {
            const float t0 = 6.28318f * float(i) / kRound, t1 = 6.28318f * float(i + 1) / kRound;
            const V3 u = a * std::cos(t0) + b * std::sin(t0), v = a * std::cos(t1) + b * std::sin(t1);
            const uint32_t k = add(from + u * thick, u, 0x2C2622);
            add(from + v * thick, v, 0x2C2622), add(to + v * (thick * 0.66f), v, 0x2C2622), add(to + u * (thick * 0.66f), u, 0x2C2622);
            tri(k, k + 1, k + 2), tri(k, k + 2, k + 3);
        }
        if (depth == 0) return;
        const int many = depth > 3 ? 2 : 3;
        for (int i = 0; i < many; i++) {
            const int s = seed * 7 + i * 13 + 1;
            const float turn = 6.28318f * (float(i) / float(many) + 0.3f * Hash(s, 1)), out = 0.35f + 0.5f * Hash(s, 2);
            const V3 next = Unit(way * std::cos(out) + (a * std::cos(turn) + b * std::sin(turn)) * std::sin(out) + V3{0, 0.12f, 0});
            self(self, to, next, len * (0.62f + 0.2f * Hash(s, 3)), thick * 0.62f, depth - 1, s);
        }
    };
    static constexpr float kTrees[][3] = {{-4.6f, -7.5f, 1}, {5.8f, -11, 1.25f}, {-11.5f, -13, 1.2f}};
    for (int k = 0; k < 3; k++) limb(limb, {kTrees[k][0], Ground(p, kTrees[k][0], kTrees[k][1]) - 0.1f, kTrees[k][1]}, Unit({0.06f * float(k - 1), 1, 0.05f}), 1.9f * kTrees[k][2], 0.20f * kTrees[k][2], 5, k + 3);

    auto lump = [&](V3 mid, float size, float spin, uint32_t rgb) {
        const V3 a{std::cos(spin), std::sin(spin), 0}, b{-std::sin(spin) * 0.8f, std::cos(spin) * 0.8f, 0.6f}, c = Cross(a, b);
        const V3 tip[6] = {mid + a * size, mid - a * (size * 0.8f), mid + b * size, mid - b * size, mid + c * (size * 0.9f), mid - c * size};
        for (int f = 0; f < 8; f++) {
            const V3 u = tip[f & 1], v = tip[2 + (f >> 1 & 1)], w = tip[4 + (f >> 2)];
            V3 n = Unit(Cross(v - u, w - u));
            const V3 out = u + v + w - mid * 3;
            if (n.x * out.x + n.y * out.y + n.z * out.z < 0) n = n * -1;
            const uint32_t i = add(u, n, rgb);
            add(v, n, rgb), add(w, n, rgb), tri(i, i + 1, i + 2);
        }
    };
    auto drop = [&](V3 mid, float size) {
        if (mid.y > Ground(p, mid.x, mid.z)) lump(mid, size, 0, 0x4A3425);
    };
    auto clod = [&](int k, float x0, float y0, float z0, float about, float hard, float t) {
        if (t <= 0) return;
        const float turn = Hash(k, 31) * 6.28318f, speed = 0.12f + 0.75f * hard * Hash(k, 32) * Hash(k, 33), up = hard * (0.25f + Hash(k, 34));
        x0 += std::cos(turn) * about, z0 += std::sin(turn) * about;
        const float land = (up + std::sqrt(up * up + 2 * 9.8f * std::max(0.02f, y0 - 0.05f))) / 9.8f, now = std::min(t, land), slide = 0.05f * (1 - std::exp(-std::max(0.0f, t - land) * 6));
        const float x = x0 + std::cos(turn) * (speed * now + slide), z = z0 + std::sin(turn) * (speed * now + slide);
        const float ground = Ground(p, x, z), size = 0.006f + 0.019f * Hash(k, 35) * Hash(k, 36);
        lump({x, t < land ? std::max(ground, y0 + up * now - 4.9f * now * now) : ground + size * 0.4f, z}, size, now * (4 + 9 * Hash(k, 37)) + turn, mixed(0x94704E, 0x5E4430, Hash(k, 38)));
    };
    // clods: thrown up as hands, head and body come, or coming off him; and mud that drips from the head and the shoulders
    int k = 0;
    for (const Burst& e : kBursts)
        for (int j = 0; j < e.many; j++) clod(k++, e.x, e.y, e.z, e.about, e.up, p.time - e.at - 0.25f * Hash(k, 30));
    if (p.rise > 0.3f)
        for (int j = 0; j < 27; j++) {
            const float each = 1.1f + 1.7f * Hash(j, 50), t = std::fmod(p.time + each * Hash(j, 51), each);
            const float* from = p.drip[j % 3];
            drop({from[0] + (Hash(j, 52) - 0.5f) * 0.16f, from[1] - 0.03f - 4.9f * t * t, from[2] + (Hash(j, 53) - 0.5f) * 0.16f}, 0.0035f + 0.004f * Hash(j, 54));
        }

    // the newspapers: damp sheets on the grass, a corner stirring
    for (int q = 0; p.papers && q < 3; q++) {
        constexpr int kX = 12, kZ = 16;
        constexpr float kWide = 0.31f, kDeep = kWide * 4 / 3;
        const float c = std::cos(kPapers[q][2]), sn = std::sin(kPapers[q][2]);
        const uint32_t first = uint32_t(v_.size());
        auto at = [&](float u, float v) {
            const float lx = (u - 0.5f) * kWide, lz = (v - 0.5f) * kDeep, x = kPapers[q][0] + lx * c + lz * sn, z = kPapers[q][1] - lx * sn + lz * c;
            const float corner = Smooth(((q == 1 ? 1 - u : u) + v - 1.55f) / 0.45f);
            return V3{x, 0.030f + 0.012f * float(q) + 0.007f * Noise(u * 3 + float(q) * 9, v * 4) + 0.05f * (Noise(x * 0.7f + 9, z * 0.7f) - 0.5f) * Smooth(std::hypot(x, z) - 1)
                             + corner * (0.017f + 0.007f * std::sin(p.time * 3.1f + float(q)) * std::sin(p.time * 1.3f)), z};
        };
        for (int j = 0; j <= kZ; j++)
            for (int i = 0; i <= kX; i++) {
                const float u = float(i) / kX, v = float(j) / kZ;
                const V3 n = Unit(Cross(at(u, v + 0.02f) - at(u, v - 0.02f), at(u + 0.02f, v) - at(u - 0.02f, v)));
                Vertex w{};
                const V3 o = at(u, v);
                w = {{o.x, o.y, o.z}, {n.x, n.y, n.z}, {200, 200, 200, 128}, {1 - u + float(q) * 2, v}};
                v_.push_back(w);
            }
        for (uint32_t j = 0; j < kZ; j++)
            for (uint32_t i = 0; i < kX; i++) {
                const uint32_t o = first + j * (kX + 1) + i;
                tri(o, o + 1, o + kX + 2), tri(o, o + kX + 2, o + kX + 1);
            }
    }
}

// the three front pages (gpu/newspapers.h), made beside the game while he is still on his way out, then a buffer on the card
bool Drawer::Pages(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, bool turkish) {
    if (pages_[turkish]) return true;
    if (!made_.valid()) made_turkish_ = turkish, made_ = std::async(std::launch::async, newspapers::Make, turkish);
    if (made_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    const std::vector<uint8_t> made = made_.get();
    if (made_turkish_ != turkish) return false;
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = made.size();
    bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    const D3D12_HEAP_PROPERTIES near_{D3D12_HEAP_TYPE_UPLOAD}, card{D3D12_HEAP_TYPE_DEFAULT};
    Ptr<ID3D12Resource> on;
    void* to = nullptr;
    pages_up_.Reset();
    if (FAILED(dev->CreateCommittedResource(&near_, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&pages_up_))) ||
        FAILED(dev->CreateCommittedResource(&card, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&on))) || FAILED(pages_up_->Map(0, nullptr, &to)))
        return false;
    std::memcpy(to, made.data(), made.size());
    pages_up_->Unmap(0, nullptr);
    cl->CopyBufferRegion(on.Get(), 0, pages_up_.Get(), 0, made.size());
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {on.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    cl->ResourceBarrier(1, &b);
    pages_[turkish] = on;
    return true;
}

void Drawer::Prepare(ID3D12Device* dev, DXGI_FORMAT rt) {
    if (rt == rt_) return;
    rt_ = rt;
    if (!root_) {
        D3D12_ROOT_PARAMETER rp[2] = {};
        rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rp[0].Constants = {0, 0, sizeof(Constants) / 4};
        D3D12_ROOT_SIGNATURE_DESC rd{2, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        Ptr<ID3DBlob> rs, err;
        if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &rs, &err)) ||
            FAILED(dev->CreateRootSignature(0, rs->GetBufferPointer(), rs->GetBufferSize(), IID_PPV_ARGS(&root_))))
            return;
    }
    auto compile = [](const char* entry, const char* profile) {
        Ptr<ID3DBlob> code, err;
        if (FAILED(D3DCompile(kHlsl, sizeof kHlsl - 1, nullptr, nullptr, nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)))
            LOGE("story stage: %s: %s", entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
        return code;
    };
    const auto full = compile("full", "vs_5_1"), vs = compile("vs", "vs_5_1"), sky = compile("sky", "ps_5_1"), night = compile("night", "ps_5_1"), solid = compile("solid", "ps_5_1");
    if (!full || !vs || !sky || !night || !solid) return;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root_.Get();
    d.VS = {full->GetBufferPointer(), full->GetBufferSize()};
    d.PS = {sky->GetBufferPointer(), sky->GetBufferSize()};
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.DepthStencilState.DepthEnable = TRUE;
    // the game's own sky, drawn before, is in the depth buffer: over it, and as far as can be for what comes after
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = rt;
    d.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
    d.SampleDesc.Count = 1;
    auto& b = d.BlendState.RenderTarget[0];
    b.RenderTargetWriteMask = 7;  // the title keeps its own alpha there
    b.BlendEnable = TRUE;
    b.SrcBlend = b.SrcBlendAlpha = D3D12_BLEND_ONE;
    b.DestBlend = b.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    b.BlendOp = b.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&sky_));
    b.BlendEnable = FALSE;
    d.PS = {night->GetBufferPointer(), night->GetBufferSize()};
    dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&night_));
    const D3D12_INPUT_ELEMENT_DESC in[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0}, {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12}, {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 24}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 28}};
    d.InputLayout = {in, 4};
    d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    d.PS = {solid->GetBufferPointer(), solid->GetBufferSize()};
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&solid_));
}

void Drawer::Draw(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, const Params& p, const float m[16], const float surf[3], DXGI_FORMAT rt) {
    Prepare(dev, rt);
    if (p.kind == kNone || !sky_ || !night_ || !solid_) return;
    Constants c{};
    std::memcpy(c.m, m, sizeof c.m);
    std::memcpy(c.surf, surf, sizeof c.surf);
    std::memcpy(c.eye, p.eye, sizeof c.eye);
    std::memcpy(c.to, p.to, sizeof c.to);
    std::memcpy(c.at, p.at, sizeof c.at);
    c.mix = std::clamp(p.mix, 0.0f, 1.0f), c.time = p.time;
    c.storm[0] = p.flash, c.storm[1] = p.bolt[0], c.storm[2] = p.bolt[1];
    cl->SetGraphicsRootSignature(root_.Get());
    cl->SetGraphicsRoot32BitConstants(0, sizeof c / 4, &c, 0);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cl->SetPipelineState(p.kind == kRedSky ? sky_.Get() : night_.Get());
    cl->DrawInstanced(3, 1, 0, 0);
    if (p.kind != kGrave) return;
    const int f = frame_++ % kFrames;
    if (!buffer_[f]) {
        D3D12_RESOURCE_DESC bd{};
        bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bd.Width = kRoom;
        bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1;
        bd.SampleDesc.Count = 1;
        bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES upload{D3D12_HEAP_TYPE_UPLOAD};
        if (FAILED(dev->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer_[f]))) ||
            FAILED(buffer_[f]->Map(0, nullptr, reinterpret_cast<void**>(&to_[f])))) {
            buffer_[f].Reset();
            return;
        }
    }
    const bool ready = Pages(dev, cl, p.turkish);  // begun with the scene, long before they are to be seen
    Params now = p;
    now.papers &= ready;
    Scene(now);
    const uint32_t vb = uint32_t(v_.size() * sizeof(Vertex)), ib = uint32_t(i_.size() * 4);
    if (vb + ib > kRoom) {
        LOGE("story stage: %u bytes are too many", vb + ib);
        return;
    }
    std::memcpy(to_[f], v_.data(), vb);
    std::memcpy(to_[f] + vb, i_.data(), ib);
    const auto at = buffer_[f]->GetGPUVirtualAddress();
    const D3D12_VERTEX_BUFFER_VIEW vv{at, vb, sizeof(Vertex)};
    const D3D12_INDEX_BUFFER_VIEW iv{at + vb, ib, DXGI_FORMAT_R32_UINT};
    cl->IASetVertexBuffers(0, 1, &vv);
    cl->IASetIndexBuffer(&iv);
    cl->SetPipelineState(solid_.Get());
    cl->SetGraphicsRootShaderResourceView(1, ready ? pages_[p.turkish]->GetGPUVirtualAddress() : at);
    cl->DrawIndexedInstanced(uint32_t(i_.size()), 1, 0, 0, 0);
}
#endif

}  // namespace gpu::story_stage
