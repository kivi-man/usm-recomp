#include "gpu/sea.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#ifdef _WIN32
#include <d3dcompiler.h>
#endif

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"
#include "gpu/far_city.h"

namespace gpu::sea {

#ifndef _WIN32
bool Available() { return false; }
bool Chosen() { return false; }
bool Ready() { return false; }
void WantFlood(bool) {}
bool FloodReady() { return false; }
#else
namespace {

struct Header { char magic[4]; uint32_t width, height, mask_width, mask_height; float x, z, step, reach; };

std::vector<uint8_t> g_file;
std::atomic<bool> g_want{false}, g_flood{false};  // a flood is wanted; its shaders are there
std::atomic<int> g_state{0};  // 0 not asked for, 1 reading, 2 there, 3 none

std::filesystem::path File() {
    if (const char* e = std::getenv("USM_SEA_SHORE")) return e;  // another one, to try it
    return far_city::Beside("sea_shore.bin");
}

void Read() {
    std::ifstream f(File(), std::ios::binary | std::ios::ate);
    const auto n = f ? std::streamoff(f.tellg()) : 0;
    if (n > std::streamoff(sizeof(Header))) {
        g_file.resize(size_t(n));
        f.seekg(0);
        f.read(reinterpret_cast<char*>(g_file.data()), n);
    }
    Header h{};
    if (f && g_file.size() > sizeof h) std::memcpy(&h, g_file.data(), sizeof h);
    const bool good = !std::memcmp(h.magic, "SEA1", 4) && h.width <= 16384 && h.height <= 16384 && h.mask_width <= 4096 && h.mask_height <= 4096 &&
                      g_file.size() == sizeof h + size_t(h.width) * h.height + size_t(h.mask_width) * h.mask_height;
    if (!good) g_file.clear();
    LOGI("sea: %s", good ? "read" : "no assets/sea_shore.bin");
    g_state = good ? 2 : 3;
}

// the grid round the camera: rings, each a strip of kAround steps, closer together near by
constexpr uint32_t kAround = 256, kRings = 200;

const char kHlsl[] = R"(
#define WAVES 12
cbuffer C : register(b0) {
    row_major float4x4 m;
    float3 surf; float tall;
    float3 eye; float level;
    float strength, over, reach, rain;
    float4 map;                       // left x, first z, metres across and down
    float4 wave[WAVES];               // the way it runs times 2 pi / length, where it is now, height in metres
    float4 tone[WAVES];               // its part in the drawing, 2 pi / length
    float4 slow;                      // where the slow changes are now
    float4 sun;                       // the way to the light, how strong
    float4 more;                      // the rings from the shores, 0 to 1
    float4 deep, mid, light, ink, foam, sky, glint;
};
Texture2D<float> shore : register(t0);
Texture2D<float> water : register(t1);
SamplerState smp : register(s0);
static const float kEdge = 0.02;      // the game draws its sheet wherever its mask is not quite empty

struct V { float4 p : SV_Position; float3 w : TEXCOORD0; };

// the crests wander a little instead of standing in ranks, and there are rough and calm patches
float2 bend(float2 p) { return p + 3.5 * float2(sin(p.y * 0.043 + slow.x) + sin(p.y * 0.0131 - slow.y), sin(p.x * 0.037 - slow.x) + sin(p.x * 0.0117 + slow.y)); }
float gust(float2 p) { return 1 + 0.22 * (sin(p.x * 0.0173 + p.y * 0.0092 + slow.z) + sin(p.y * 0.0211 - p.x * 0.0127 - slow.w)); }

V vs(uint n : SV_VertexID, uint ring : SV_InstanceID) {
    float r = ring + (n & 1), a = (n >> 1) * (6.2831853 / 256);
    r = r == 0 ? 0 : 0.5 * exp(r * (log(16000.0) / 200));
    float2 p = eye.xz + r * float2(sin(a), cos(a));
    float2 q = bend(p);
    float y = 0, gap = r * 0.0496;
    for (int i = 0; i < WAVES; i++) {
        float seen = 1 - smoothstep(0.5, 1.1, gap * tone[i].y);
        if (seen <= 0) break;     // the longest come first
        y += wave[i].w * (exp(sin(dot(wave[i].xy, q) + wave[i].z) - 1) - 0.4658) * seen;
    }
    float3 w = float3(p.x, level + y * strength * gust(p), p.y);
    float4 s = mul(float4(w, 1), m);
    V o;
    o.p = float4(s.x * 2 / surf.x - s.w, s.w - s.y * 2 / surf.y, s.z * surf.z, s.w);
    o.w = w;
    return o;
}

float3 water_at(V i) {
    float2 p = i.w.xz, uv = float2(map.x - p.x, p.y - map.y) / map.zw;
    float2 px = ddx(p), py = ddy(p);
    float foot = sqrt(max(dot(px, px), dot(py, py)));   // metres a pixel covers, along the view
    if (over < 0.5 && water.SampleLevel(smp, uv, 0) < kEdge) discard;

    // the drawing is made of waves of about the same size on the screen near and far, so the lines neither crowd nor thin out
    float2 q = bend(p), g = 0;
    float f = 0, power = 0.02, count = 0;
    for (int n = 0; n < WAVES; n++) {
        float2 k = wave[n].xy;
        float a = tone[n].x, pixels = 6.2831853 / (tone[n].y * foot), seen = smoothstep(9, 30, pixels);
        if (seen <= 0) break;
        float at = dot(k, q) + wave[n].z, e = exp(sin(at) - 1);
        a *= seen * (1 - 0.8 * smoothstep(250, 1100, pixels));  // those larger than the picture say little close by
        f += a * (e - 0.4658), g += k * (a * e * cos(at)), power += a * a * 0.115, count += seen;
    }
    float norm = rsqrt(power), rough = lerp(1, gust(p), 0.6) * lerp(0.35, 1, saturate(strength));
    f *= norm * rough, g *= norm * rough;
    float seen = smoothstep(0.3, 3, count);
    float step1 = max(length(float2(dot(g, px), dot(g, py))), 0.004);  // how much f changes from pixel to pixel

    float3 v = eye - i.w;
    float far = length(v);
    v /= far;
    float graze = pow(1 - saturate(v.y), 5);
    float murk = over > 0.5 ? sin(q.x * 0.031 + 2 * sin(q.y * 0.017)) + sin(q.y * 0.047 - q.x * 0.013 + 1.7 * sin(q.x * 0.023)) + 0.35 * f : 0;

    // the light's road on the water: crests in it take its colour, more of them towards its middle
    float2 to = normalize(-v.xz + 1e-5), sw = normalize(sun.xz);
    float road = pow(saturate(dot(to, sw)), 26) * sun.w * saturate(1.15 - 1.6 * abs(saturate(v.y) - sun.y));

    float crest = 0.95, low = -0.7;
    float lit = smoothstep(-0.7, 0.7, (f - crest) / step1), dark = smoothstep(-0.7, 0.7, (low - f) / step1);
    float3 c = lerp(mid.rgb, deep.rgb, dark * seen);
    c = lerp(c, light.rgb, lit * seen);

    if (over > 0.5) {  // what it has torn up: brown fields in it with an edge of their own, and boards and beams that drift
        float mud = smoothstep(-0.02, 0.02, (murk - 0.75) / max(1, foot * 0.4));
        c = lerp(c, c * float3(1.12, 0.94, 0.72) + float3(0.022, 0.012, 0.0), mud * (1 - smoothstep(300, 1500, far)));
        for (int o = 0; o < 2; o++) {
            float2 cell = (p + float2(slow.x, slow.y) * 0.6) / (o ? 5.3 : 11.0) + o * float2(0.37, 0.61), id = floor(cell);
            float3 h = frac(sin(float3(dot(id, float2(127.1, 311.7)), dot(id, float2(269.5, 183.3)), dot(id, float2(419.2, 371.9))) + o * 17.0) * 43758.5453);
            float turn = h.x * 6.28 + 0.12 * sin(slow.x * 3 + h.y * 6);
            float2 at = (cell - id - 0.3 - 0.4 * h.yx) * (o ? 5.3 : 11.0), b = abs(float2(at.x * cos(turn) + at.y * sin(turn), at.y * cos(turn) - at.x * sin(turn)));
            float2 half_ = o ? float2(0.5 + h.y, 0.10) : float2(1.2 + 1.6 * h.y, 0.22 + 0.9 * step(0.8, h.x));
            float out_ = max(b.x - half_.x, b.y - half_.y), aa = max(foot, 0.03);
            float there = step(h.z, murk > 0.3 ? 0.42 : 0.12) * saturate(min(half_.y / aa * 1.5, 1));
            c = lerp(c, light.rgb, there * saturate(0.5 - (out_ - 0.22) / aa) * 0.6);
            c = lerp(c, float3(0.055, 0.045, 0.040) * (1 + h.x), there * saturate(0.5 - out_ / aa));
        }
    }

    // contour lines, as wide on the screen near and far, thinner towards the distance
    float wide = tall / 1080 * lerp(1.25, 0.45, smoothstep(25, 420, far));
    float l1 = 1 - smoothstep(wide - 0.6, wide + 0.6, abs(f - crest) / step1);
    float l2 = 1 - smoothstep(wide * 0.7 - 0.6, wide * 0.7 + 0.6, abs(f - low) / step1);
    float keep = seen * (1 - smoothstep(0.25, 0.7, step1)) * (1 - 0.75 * smoothstep(150, 900, far));
    c = lerp(c, lerp(mid.rgb, ink.rgb, 0.4), l2 * keep * 0.8);
    c = lerp(c, ink.rgb, l1 * keep);

    // drops: rings that open and go
    if (rain > 0 && far < 70) {
        float ring = 0;
        for (int o = 0; o < 3; o++) {
            float2 cell = p / 1.7 + o * float2(0.37, 0.61), id = floor(cell);
            float3 h = frac(sin(float3(dot(id, float2(127.1, 311.7)), dot(id, float2(269.5, 183.3)), dot(id, float2(419.2, 371.9))) + o * 17.0) * 43758.5453);
            float t = frac(rain * 0.9 + h.z), d = length(cell - id - 0.3 - 0.4 * h.xy) * 1.7;
            float w = max(0.012, foot * 0.7);
            ring = max(ring, (1 - smoothstep(w * 0.5, w * 1.5, abs(d - t * 0.42))) * (1 - t) * min(1, 0.03 / foot));
        }
        c = lerp(c, ink.rgb, ring * (1 - smoothstep(35, 70, far)));
    }

    // towards the horizon the water takes the sky's colour
    c = lerp(c, sky.rgb, saturate(graze * 0.75 + smoothstep(250, 2500, far) * 0.35) * sky.a);
    float gl = smoothstep(-0.7, 0.7, (f - (1.9 - 2.3 * road)) / step1) * smoothstep(0.02, 0.2, road);
    c = lerp(c, glint.rgb, lerp(road * 0.45, gl, seen) * glint.a);

    // round everything that stands in it: foam, a line that breathes with the swell and rings that leave it
    if (over < 0.5) {
        float d = shore.SampleLevel(smp, uv, 0) * reach;
        if (d < 6 && all(uv == saturate(uv))) {
            float aa = max(foot, 0.02) * 0.75, wob = sin(q.x * 0.71 + q.y * 0.59 + slow.x * 5) + 0.7 * sin(q.x * 0.37 - q.y * 0.43 - slow.y * 7) + 0.4 * sin(q.y * 1.67 + q.x * 1.31 - slow.x * 9);
            float edge = 0.40 + 0.10 * wob + 0.04 * f;
            float line_ = max(0.07, foot * 0.8 * wide);
            float ringat = frac(more.x + 0.12 * sin(q.x * 0.11 + q.y * 0.13)), r = 0.7 + ringat * 2.6;
            float near = 1 - smoothstep(r + line_ * 0.5 - aa, r + line_ * 0.5 + aa, d), in_ = 1 - smoothstep(r - line_ * 0.5 - aa, r - line_ * 0.5 + aa, d);
            float broken = smoothstep(-0.25, 0.05, f + 0.6 - 1.4 * ringat);
            c = lerp(c, ink.rgb, saturate(near - in_) * broken * (1 - ringat) * (1 - smoothstep(0.5, 1.6, foot)));
            c = lerp(c, light.rgb, (1 - smoothstep(edge + 0.45 - aa, edge + 0.45 + aa, d)) * 0.8);
            c = lerp(c, foam.rgb, 1 - smoothstep(edge - aa, edge + aa, d));
        }
    }
    return c;
}
float4 ps(V i) : SV_Target { return float4(water_at(i), 1); }

// ---- a flood. Where it meets walls is not on any map but in the depth buffer, and that need not be read: the same sheet is
// drawn a little nearer than it is, so that it shows on the walls just over the water, and then a little farther away, so that it leaves
// open a strip before them. Layer 0 the wet wall, 1 foam on the wall and under all the water, 2 a paler strip, 3 the water, 4 only its depth
struct O { float4 c : SV_Target; float z : SV_Depth; };
O layers(V i, uint layer) {
    float3 v = i.w - eye;
    float far = length(v), foot = max(length(ddx(i.w.xz)), 0.001);
    v /= far;
    float2 p = i.w.xz;
    float wob = sin(p.x * 0.9 + p.y * 0.7 + slow.x * 4) + 0.7 * sin(p.x * 0.41 - p.y * 0.53 - slow.y * 6) + 0.5 * sin(p.y * 1.9 + p.x * 1.4 - slow.x * 7);
    float up = max(-v.y, 0.05), along = max(length(v.xz), 0.25), fine = far * 0.0011;  // about a pixel's height
    float by = 0;  // metres along the view
    if (layer == 0) by = -(1.5 + 0.25 * wob) / up;
    if (layer == 1) by = -max(0.42 + 0.13 * wob, fine * 2.0) / up;
    if (layer == 2) by = max(0.9 + 0.35 * wob, fine * 2.0) / along;
    if (layer == 3) by = max(2.3 + 0.7 * wob, fine * 4.0) / along;
    float4 s = mul(float4(i.w + v * max(by, 1 - far), 1), m);
    O o;
    o.z = saturate(s.z * surf.z / s.w + 100.0 / 16777216);
    o.c = layer == 0 ? float4(deep.rgb * 0.25, 0.70) : layer == 1 ? float4(foam.rgb, 1) : layer == 2 ? float4(lerp(light.rgb, foam.rgb, 0.30), 1) : float4(layer == 3 ? water_at(i) : 0, 1);
    return o;
}
O ps0(V i) { return layers(i, 0); }
O ps1(V i) { return layers(i, 1); }
O ps2(V i) { return layers(i, 2); }
O ps3(V i) { return layers(i, 3); }
O ps4(V i) { return layers(i, 4); }
)";

struct Constants {
    float m[16];
    float surf[3], tall;
    float eye[3], level;
    float strength, over, reach, rain;
    float map[4];
    float wave[kWaves][4];
    float tone[kWaves][4];
    float slow[4];
    float sun[4];
    float more[4];
    float blues[7][4];  // deep, mid, light, ink, foam, sky, glint
};
static_assert(sizeof(Constants) <= Drawer::kConstants);

// deep, mid, light, the contour, foam, the sky low down (and how much of it), the light's road (and how strong), by day, night, rain, sunset
constexpr float kBlues[3][4][7][4] = {
    {{{.055f, .245f, .435f}, {.085f, .335f, .545f}, {.145f, .445f, .660f}, {.520f, .800f, .940f}, {.850f, .950f, .985f}, {.520f, .720f, .870f, .80f}, {.880f, .970f, 1.0f, .55f}},
     {{.018f, .050f, .125f}, {.030f, .085f, .190f}, {.050f, .135f, .275f}, {.180f, .400f, .660f}, {.360f, .560f, .760f}, {.060f, .130f, .260f, .80f}, {.620f, .800f, .950f, .60f}},
     {{.070f, .095f, .190f}, {.100f, .135f, .250f}, {.145f, .190f, .325f}, {.370f, .460f, .660f}, {.560f, .620f, .760f}, {.215f, .175f, .310f, .85f}, {.500f, .560f, .700f, .00f}},
     {{.110f, .120f, .300f}, {.180f, .170f, .380f}, {.290f, .240f, .460f}, {.500f, .540f, .840f}, {.960f, .800f, .680f}, {.720f, .430f, .270f, .75f}, {1.00f, .760f, .360f, .90f}}},
    {{{.030f, .130f, .400f}, {.050f, .200f, .520f}, {.080f, .300f, .660f}, {.250f, .780f, .930f}, {.820f, .960f, .990f}, {.520f, .720f, .870f, .80f}, {.880f, .970f, 1.0f, .55f}},
     {{.012f, .028f, .120f}, {.020f, .050f, .190f}, {.035f, .085f, .280f}, {.090f, .420f, .620f}, {.300f, .560f, .740f}, {.060f, .130f, .260f, .80f}, {.620f, .800f, .950f, .60f}},
     {{.050f, .070f, .200f}, {.075f, .105f, .270f}, {.110f, .155f, .350f}, {.260f, .500f, .680f}, {.540f, .620f, .760f}, {.215f, .175f, .310f, .85f}, {.500f, .560f, .700f, .00f}},
     {{.090f, .080f, .300f}, {.140f, .125f, .390f}, {.230f, .190f, .490f}, {.360f, .600f, .860f}, {.960f, .800f, .680f}, {.720f, .430f, .270f, .75f}, {1.00f, .760f, .360f, .90f}}},
    {{{.160f, .430f, .600f}, {.220f, .520f, .690f}, {.330f, .640f, .790f}, {.040f, .200f, .400f}, {.880f, .960f, .985f}, {.560f, .760f, .890f, .80f}, {.920f, .980f, 1.0f, .55f}},
     {{.050f, .130f, .230f}, {.070f, .175f, .300f}, {.110f, .240f, .390f}, {.010f, .035f, .100f}, {.360f, .560f, .760f}, {.060f, .130f, .260f, .80f}, {.620f, .800f, .950f, .60f}},
     {{.140f, .190f, .310f}, {.180f, .235f, .370f}, {.240f, .300f, .450f}, {.050f, .070f, .160f}, {.560f, .620f, .760f}, {.215f, .175f, .310f, .85f}, {.500f, .560f, .700f, .00f}},
     {{.260f, .260f, .470f}, {.340f, .310f, .530f}, {.460f, .390f, .600f}, {.080f, .070f, .250f}, {.960f, .800f, .680f}, {.720f, .430f, .270f, .75f}, {1.00f, .760f, .360f, .90f}}}};
// a flood's: dirty and cold, whatever the hour
constexpr float kFlood[4][7][4] = {
    {{.060f, .092f, .100f}, {.092f, .130f, .136f}, {.145f, .190f, .190f}, {.330f, .400f, .390f}, {.720f, .770f, .740f}, {.300f, .365f, .390f, .70f}, {.500f, .600f, .620f, .12f}},
    {{.010f, .020f, .030f}, {.016f, .031f, .044f}, {.030f, .052f, .068f}, {.090f, .140f, .170f}, {.200f, .270f, .310f}, {.040f, .070f, .100f, .70f}, {.350f, .450f, .520f, .25f}},
    {{.048f, .060f, .080f}, {.070f, .085f, .110f}, {.105f, .125f, .155f}, {.210f, .245f, .300f}, {.420f, .455f, .510f}, {.170f, .165f, .230f, .75f}, {.400f, .450f, .520f, .00f}},
    {{.060f, .070f, .090f}, {.090f, .098f, .120f}, {.140f, .140f, .160f}, {.310f, .310f, .340f}, {.570f, .540f, .520f}, {.330f, .270f, .260f, .70f}, {.600f, .520f, .420f, .25f}}};
// the way to the sun or moon as the game's skies have them (x, height, z), and how strong
constexpr float kSun[4][4] = {{0.05f, 0.60f, 0.80f, 0.28f}, {0.97f, 0.20f, 0.22f, 0.6f}, {1, 0.3f, 0, 0}, {0.97f, 0.10f, 0.22f, 1}};
// length in metres, degrees from +x towards +z, height in metres: a river's swell with the wind along it
constexpr float kWave[kWaves][3] = {{97, 78, .060f}, {61, 95, .060f}, {38.3f, 66, .070f}, {25.7f, 88, .070f}, {17.1f, 60, .055f}, {12.7f, 102, .045f},
                                    {9.1f, 81, .036f}, {6.7f, 55, .026f}, {4.9f, 98, .019f}, {3.7f, 70, .013f}, {2.6f, 112, .008f}, {1.9f, 62, .005f}};

float Eye(const float m[16], float out[3]) {  // where the camera is: the one place whose x, y and w on the screen are all 0
    double a[3][4];
    for (int r = 0; r < 3; r++) {
        const int c = r == 2 ? 3 : r;
        for (int i = 0; i < 3; i++) a[r][i] = m[i * 4 + c];
        a[r][3] = -double(m[12 + c]);
    }
    auto det = [&](int x, int y, int z) {
        return a[0][x] * (a[1][y] * a[2][z] - a[1][z] * a[2][y]) - a[0][y] * (a[1][x] * a[2][z] - a[1][z] * a[2][x]) + a[0][z] * (a[1][x] * a[2][y] - a[1][y] * a[2][x]);
    };
    const double d = det(0, 1, 2);
    if (std::fabs(d) < 1e-9) return 0;
    out[0] = float(det(3, 1, 2) / d), out[1] = float(det(0, 3, 2) / d), out[2] = float(det(0, 1, 3) / d);
    return 1;
}

}  // namespace

bool Available() {
    static const bool there = std::filesystem::exists(File());
    return there;
}

bool Chosen() { return app::Get().new_water && !(agent::On() && agent::Knob("oldsea")); }
void WantFlood(bool on) { g_want = on; }
bool FloodReady() { return g_flood && Ready(); }

bool Ready() {
    if (!Chosen() && !g_want) return false;
    if (int none = 0; g_state.compare_exchange_strong(none, 1)) std::thread(Read).detach();
    return g_state == 2;
}

bool Drawer::Create(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, std::vector<Ptr<ID3D12Resource>>& garbage) {
    Header h;
    if (g_file.size() < sizeof h) return false;
    std::memcpy(&h, g_file.data(), sizeof h);
    map_[0] = h.x, map_[1] = h.z, map_[2] = float(h.width) * h.step, map_[3] = float(h.height) * h.step, reach_ = h.reach;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap_)))) return false;
    auto slot = heap_->GetCPUDescriptorHandleForHeapStart();
    const uint8_t* from = g_file.data() + sizeof h;
    const uint32_t sizes[2][2] = {{h.width, h.height}, {h.mask_width, h.mask_height}};
    D3D12_HEAP_PROPERTIES upload{D3D12_HEAP_TYPE_UPLOAD}, local{D3D12_HEAP_TYPE_DEFAULT};
    for (int i = 0; i < 2; i++) {
        const auto [w, tall] = sizes[i];
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = w, d.Height = tall;
        d.DepthOrArraySize = d.MipLevels = 1;
        d.Format = DXGI_FORMAT_R8_UNORM;
        d.SampleDesc.Count = 1;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
        UINT64 bytes = 0;
        dev->GetCopyableFootprints(&d, 0, 1, 0, &fp, nullptr, nullptr, &bytes);
        D3D12_RESOURCE_DESC b{};
        b.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        b.Width = bytes;
        b.Height = b.DepthOrArraySize = b.MipLevels = 1;
        b.SampleDesc.Count = 1;
        b.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Ptr<ID3D12Resource> up;
        uint8_t* to = nullptr;
        if (FAILED(dev->CreateCommittedResource(&local, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&maps_[i]))) ||
            FAILED(dev->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &b, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&up))) ||
            FAILED(up->Map(0, nullptr, reinterpret_cast<void**>(&to))))
            return false;
        for (uint32_t y = 0; y < tall; y++, from += w) std::memcpy(to + size_t(y) * fp.Footprint.RowPitch, from, w);
        D3D12_TEXTURE_COPY_LOCATION a{maps_[i].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, s{up.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
        s.PlacedFootprint = fp;
        cl->CopyTextureRegion(&a, 0, 0, 0, &s, nullptr);
        D3D12_RESOURCE_BARRIER r{};
        r.Transition = {maps_[i].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        cl->ResourceBarrier(1, &r);
        garbage.push_back(up);
        dev->CreateShaderResourceView(maps_[i].Get(), nullptr, slot);
        slot.ptr += dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    std::vector<uint8_t>().swap(g_file);
    return true;
}

namespace {
// agent mode: the shader from a file, to try one without a build
std::string Text() {
    std::string hlsl(kHlsl, sizeof kHlsl - 1);
    if (const char* e = agent::On() ? std::getenv("USM_SEA_HLSL") : nullptr)
        if (std::ifstream f(e); f) hlsl.assign(std::istreambuf_iterator<char>(f), {});
    return hlsl;
}
Microsoft::WRL::ComPtr<ID3DBlob> Compile(const std::string& hlsl, const char* entry, const char* profile) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, err;
    if (FAILED(D3DCompile(hlsl.data(), hlsl.size(), nullptr, nullptr, nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)))
        LOGE("sea: %s: %s", entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
    return code;
}
D3D12_GRAPHICS_PIPELINE_STATE_DESC Pipeline(ID3D12RootSignature* root, ID3DBlob* vs, ID3DBlob* ps, DXGI_FORMAT rt) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root;
    d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.RasterizerState.DepthBias = 100;  // far piers and quays stay above it, as the game's sheet (src/retail/ocean.cpp)
    d.DepthStencilState.DepthEnable = TRUE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = rt;
    d.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
    d.SampleDesc.Count = 1;
    d.BlendState.RenderTarget[0].RenderTargetWriteMask = 7;  // the title keeps its own alpha there
    return d;
}
}  // namespace

void Drawer::Prepare(ID3D12Device* dev, DXGI_FORMAT rt) {
    if (rt == rt_) {
        if (g_want) PrepareFlood(dev);
        return;
    }
    rt_ = rt;
    pso_.Reset();
    if (!root_) {
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0};
        D3D12_ROOT_PARAMETER rp[2] = {};
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rp[1].DescriptorTable = {1, &range};
        rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sd{};
        sd.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sd.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rd{2, rp, 1, &sd, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        Ptr<ID3DBlob> rs, err;
        if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &rs, &err)) ||
            FAILED(dev->CreateRootSignature(0, rs->GetBufferPointer(), rs->GetBufferSize(), IID_PPV_ARGS(&root_))))
            return;
    }
    const std::string hlsl = Text();
    const auto vs = Compile(hlsl, "vs", "vs_5_1"), ps = Compile(hlsl, "ps", "ps_5_1");
    if (!vs || !ps) return;
    const auto d = Pipeline(root_.Get(), vs.Get(), ps.Get(), rt);
    dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso_));
}

void Drawer::PrepareFlood(ID3D12Device* dev) {
    if (flood_ && flood_->rt == rt_) {
        g_flood = flood_->state == 2;
        return;
    }
    if (!root_ || (flood_ && flood_->state == 1)) return;
    g_flood = false;
    if (flood_)
        for (auto& l : flood_->layer) old_.push_back(l);
    flood_ = std::make_shared<Flood>();
    flood_->rt = rt_, flood_->state = 1;
    std::thread([to = flood_, dev = Ptr<ID3D12Device>(dev), root = root_] {
        const std::string hlsl = Text();
        const auto vs = Compile(hlsl, "vs", "vs_5_1");
        bool good = vs != nullptr;
        for (int i = 0; i < kLayers && good; i++) {
            const char name[] = {'p', 's', char('0' + i), 0};
            const auto ps = Compile(hlsl, name, "ps_5_1");
            if (!ps) { good = false; break; }
            auto d = Pipeline(root.Get(), vs.Get(), ps.Get(), to->rt);
            d.RasterizerState.DepthBias = 0;
            auto& b = d.BlendState.RenderTarget[0];
            if (i == 0) {
                b.BlendEnable = TRUE;
                b.SrcBlend = D3D12_BLEND_SRC_ALPHA, b.DestBlend = D3D12_BLEND_INV_SRC_ALPHA, b.BlendOp = D3D12_BLEND_OP_ADD;
                b.SrcBlendAlpha = D3D12_BLEND_ZERO, b.DestBlendAlpha = D3D12_BLEND_ONE, b.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            }
            if (i == kLayers - 1) b.RenderTargetWriteMask = 0;
            else d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            good = SUCCEEDED(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&to->layer[i])));
        }
        LOGI("sea: a flood %s", good ? "is ready" : "cannot be drawn");
        to->state = good ? 2 : 3;
    }).detach();
}

bool Drawer::Draw(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, const View& v, const float surf[3], float tall, DXGI_FORMAT rt, uint8_t* constants,
                  D3D12_GPU_VIRTUAL_ADDRESS at, std::vector<Ptr<ID3D12Resource>>& garbage) {
    if (!tried_) tried_ = true, ok_ = Create(dev, cl, garbage);
    if (agent::On()) {
        static double again = 0;  // knob "seashader": each new value compiles it anew
        if (const double k = agent::Knob("seashader"); k != again) {
            again = k, old_.push_back(pso_), rt_ = DXGI_FORMAT_UNKNOWN;
            if (flood_ && flood_->state != 1) flood_->rt = DXGI_FORMAT_UNKNOWN;
        }
    }
    Prepare(dev, rt);
    const bool flood = v.over > 0.5f && flood_ && flood_->state == 2 && flood_->rt == rt;
    if (!ok_ || !pso_) return false;
    Constants c{};
    std::memcpy(c.m, v.m, sizeof c.m);
    std::memcpy(c.surf, surf, sizeof c.surf);
    c.tall = tall;
    if (!Eye(v.m, c.eye)) return false;
    c.level = v.level, c.strength = v.strength, c.over = v.over, c.reach = reach_;
    std::memcpy(c.map, map_, sizeof c.map);
    // where everything is now, worked out here so that hours of play lose no exactness
    constexpr double kTurn = 6.283185307179586;
    auto turn = [&](double per_second) { return float(std::fmod(v.seconds * per_second, kTurn)); };
    for (int i = 0; i < kWaves; i++) {
        const double k = kTurn / kWave[i][0], a = kWave[i][1] * kTurn / 360;
        c.wave[i][0] = float(k * std::cos(a)), c.wave[i][1] = float(k * std::sin(a));
        c.wave[i][2] = turn(-0.8 * std::sqrt(9.81 * k)) + float(i) * 2.4f;  // deep water's speed, a little slower
        c.wave[i][3] = kWave[i][2];
        c.tone[i][0] = std::pow(kWave[i][2], 0.4f), c.tone[i][1] = float(k);
    }
    c.slow[0] = turn(0.11), c.slow[1] = turn(0.07), c.slow[2] = turn(0.05), c.slow[3] = turn(0.083);
    c.more[0] = float(std::fmod(v.seconds / 5.5, 1.0));
    c.rain = v.time == 2 ? float(std::fmod(v.seconds, 1000.0)) + 1 : 0;
    std::memcpy(c.sun, kSun[v.time & 3], sizeof c.sun);
    std::memcpy(c.blues, flood ? kFlood[v.time & 3] : kBlues[std::min(v.look, 2u)][v.time & 3], sizeof c.blues);
    std::memcpy(constants, &c, sizeof c);
    ID3D12DescriptorHeap* heaps[] = {heap_.Get()};
    cl->SetDescriptorHeaps(1, heaps);
    cl->SetGraphicsRootSignature(root_.Get());
    cl->SetGraphicsRootConstantBufferView(0, at);
    cl->SetGraphicsRootDescriptorTable(1, heap_->GetGPUDescriptorHandleForHeapStart());
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    for (int i = 0; i < (flood ? kLayers : 1); i++) {
        cl->SetPipelineState(flood ? flood_->layer[i].Get() : pso_.Get());
        cl->DrawInstanced(kAround * 2 + 2, kRings, 0, 0);
    }
    return true;
}
#endif

}  // namespace gpu::sea
