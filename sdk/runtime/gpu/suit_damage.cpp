#include "gpu/suit_damage.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "app/app.h"
#include "core/log.h"

namespace gpu::suit_damage {

namespace {

// ---------------------------------------------------------------- the state

std::atomic<float> g_mud{0}, g_flash{0};
std::atomic<float> g_level{0}, g_flow{0}, g_blood{0}, g_time{0};
Constants g_constants;

float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// ---------------------------------------------------------------- the mesh

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(V3 a) { return std::sqrt(Dot(a, a)); }
V3 Unit(V3 a) {
    const float l = Length(a);
    return l > 0 ? a * (1 / l) : a;
}

// a vertex as the game has it: position, normal (11:11:10), texture, bones, weights
struct Vertex32 {
    V3 p;
    uint32_t normal;
    float u, v;
    uint32_t bones, weights;
};
static_assert(sizeof(Vertex32) == 32);

// the sections: how many vertices and indices, and the first vertex, to know them by
struct Section {
    uint32_t vertices, indices;
    V3 first;
};
constexpr Section kSections[4] = {{1900, 5498, {-0.024312f, 0.288272f, -0.085295f}},
                                  {2170, 5374, {-0.078598f, 0.749222f, 0.141350f}},
                                  {257, 656, {-0.788923f, 0.394408f, 0.008783f}},
                                  {64, 149, {0.077879f, 0.646219f, 0.164530f}}};
constexpr int kLensSection = 3;

// everything below is in metres with the feet at 0: the mesh is 1.92 units tall, the sizes were set on a man of 1.80
constexpr float kMetres = 0.938f, kFeet = 1.1252f;
V3 ToBind(V3 v) { return {v.x * kMetres, (v.y + kFeet) * kMetres, v.z * kMetres}; }
V3 ToMesh(V3 v) { return {v.x / kMetres, v.y / kMetres - kFeet, v.z / kMetres}; }
constexpr float kHips = 1.055f;                           // y of the hips
constexpr float kHands = 0.62f, kArms = 0.21f;            // |x| where the hands begin, and the arms
constexpr float kCrown = 1.731f, kNape = 1.632f, kEars = 0.028f;  // hair: above the crown, or above the nape behind the ears

V3 Unpack(uint32_t u) {
    const int x = int(u << 21) >> 21, y = int(u << 10) >> 21, z = int(u) >> 22;
    return {std::max(float(x) / 1023, -1.0f), std::max(float(y) / 1023, -1.0f), std::max(float(z) / 511, -1.0f)};
}
uint32_t Pack(V3 n) {
    const auto c = [](float v, float k) { return int(std::lround(std::clamp(v, -1.0f, 1.0f) * k)); };
    return (uint32_t(c(n.x, 1023)) & 0x7FF) | (uint32_t(c(n.y, 1023)) & 0x7FF) << 11 | (uint32_t(c(n.z, 511)) & 0x3FF) << 22;
}

std::vector<Vertex32> g_mesh[4];
bool g_built = false;
bool g_clockwise = false;  // the mesh's front faces: the cross product of a triangle's sides points into the body

// a piece of ours, with the level its triangles are seen from
struct Piece {
    std::vector<Vertex32> vertices;
    std::vector<std::pair<float, uint32_t>> ends;  // from this level on, up to this vertex
};
Piece g_cloth[3];

// the same numbers as in the browser game (mulberry32)
struct Random {
    uint32_t a;
    float operator()() {
        a += 0x6D2B79F5;
        uint32_t t = (a ^ (a >> 15)) * (1 | a);
        t = (t + (t ^ (t >> 7)) * (61 | t)) ^ t;
        return float(double(t ^ (t >> 14)) / 4294967296.0);
    }
};
float Fract(float x) { return x - std::floor(x); }
float Mix(float a, float b, float t) { return a + (b - a) * t; }
// as SuitTear has them in the shader, so the cloth sits on the edge
constexpr float kSize = 1.6f;  // times the browser game's: this one is seen from farther off, in darker light (SD_SIZE)
float TearLength(float seed) { return kSize * Mix(0.011f, 0.024f, Fract(seed * 7.31f)); }
float TearWidth(float seed) { return kSize * Mix(0.0022f, 0.006f, Fract(seed * 13.7f)); }
float TearType(float seed) { return Fract(seed * 3.17f); }

struct Site {
    V3 c, n, t, b;
    float seed = 0, angle = 0, from = 0;
    bool hair = false, bleeds = false;
    int section = 0;
    uint32_t vertex = 0;
};
std::vector<Site> g_sites;

void PickSites() {
    constexpr float kSpacing = 0.085f;
    constexpr size_t kMost = 120;
    Random random{20261113};
    std::vector<std::pair<int, uint32_t>> order;
    for (int s = 0; s < kLensSection; s++)
        for (uint32_t i = 0; i < g_mesh[s].size(); i++) order.push_back({s, i});
    for (size_t i = order.size() - 1; i > 0; i--) std::swap(order[i], order[size_t(random() * float(i + 1)) % (i + 1)]);
    const V3 lens{g_constants.centre[0], g_constants.centre[1], g_constants.centre[2]};
    for (const auto& [section, i] : order) {
        if (g_sites.size() >= kMost) break;
        const Vertex32& v = g_mesh[section][i];
        const V3 p = ToBind(v.p);
        const float side = std::fabs(p.x);
        if (side > kHands || p.y < 0.1f) continue;                                      // hands, soles
        if (side < 0.24f && p.y > kHips - 0.2f && p.y < kHips + 0.1f) continue;         // the hips stay whole
        if (p.z > 0 && Length({side - lens.x, p.y - lens.y, p.z - lens.z}) < 0.095f) continue;
        if (std::any_of(g_sites.begin(), g_sites.end(), [&](const Site& s) { return Length(s.c - p) < kSpacing; })) continue;
        Site s;
        s.c = p;
        s.n = Unit(Unpack(v.normal));
        // up: where the blood does not run. The arms hang down in the game, so there it runs to the hand
        const bool arm = side > kArms, flat = !arm && std::fabs(s.n.y) > 0.8f;
        const V3 up = arm ? V3{p.x > 0 ? -1.0f : 1.0f, 0, 0} : flat ? V3{0, 0, 1} : V3{0, 1, 0};
        s.b = Unit(up - s.n * Dot(up, s.n));
        s.t = Cross(s.b, s.n);
        s.seed = random();
        s.hair = side < 0.13f && (p.y > kCrown || (p.y > kNape && p.z < kEars));
        s.angle = (random() - 0.5f) * 3.14159265f;
        s.bleeds = !flat && random() < 0.45f && !(side < 0.24f && p.y >= kHips + 0.1f && p.y < kHips + 0.28f);
        s.section = section;
        s.vertex = i;
        g_sites.push_back(s);
    }
    for (size_t k = 0; k < g_sites.size(); k++) {
        Site& s = g_sites[k];
        s.from = 0.04f + 0.84f * float(k) / float(std::max<size_t>(1, g_sites.size() - 1));
        const float row[4][4] = {{s.c.x, s.c.y, s.c.z, s.from}, {s.n.x, s.n.y, s.n.z, s.seed}, {s.t.x, s.t.y, s.t.z, s.angle},
                                 {s.b.x, s.b.y, s.b.z, s.bleeds ? 1.0f : 0.0f}};
        std::memcpy(g_constants.site[k], row, sizeof row);
    }
    g_constants.lens[3] = float(g_sites.size());
}

// what a vertex of the cloth is, in its u (SuitCloth): 8 for each step
enum Cloth : int { kOutside = 0, kInside = 1, kHair = 2 };

// a triangle with its two sides as two front faces
void Triangle(std::vector<Vertex32>& out, const Vertex32& like, const V3 (&p)[3], V3 outward, bool hair, V3 light, const bool (&tip)[3]) {
    for (int face = 0; face < 2; face++) {
        int order[3] = {0, 1, 2};
        V3 n = Unit(Cross(p[1] - p[0], p[2] - p[0]));
        const bool out_side = face == 0;
        if ((Dot(n, outward) > 0) != out_side) {
            std::swap(order[1], order[2]);
            n = n * -1;
        }
        if (g_clockwise) std::swap(order[1], order[2]);
        for (const int k : order) {
            Vertex32 v = like;
            v.p = ToMesh(p[k]);
            v.normal = Pack(hair ? light : n);
            if (hair)
                v.u = 8.0f * kHair + (tip[k] ? 2.0f : 0.0f), v.v = 0;
            else
                v.u += 8.0f * (out_side ? kOutside : kInside);
            out.push_back(v);
        }
    }
}

// pointed pieces of cloth bent out from the holes' edges, and tufts of hair out of those on the head
void MakeCloth() {
    Random random{977};
    constexpr int kFaces[3][3] = {{0, 1, 3}, {0, 3, 2}, {2, 3, 4}};
    for (const Site& s : g_sites) {  // in the order they open
        std::vector<Vertex32>& out = g_cloth[s.section].vertices;
        const Vertex32& like = g_mesh[s.section][s.vertex];
        const float ca = std::cos(s.angle), sa = std::sin(s.angle);
        const V3 along = s.t * ca + s.b * sa, across = s.t * -sa + s.b * ca;
        const auto at = [&](float a, float c, float h) { return s.c + along * a + across * c + s.n * h; };
        const float type = TearType(s.seed), length = TearLength(s.seed);
        const float width = type < 0.28f ? TearWidth(s.seed) * 0.55f : type < 0.78f ? TearWidth(s.seed) : length * 0.3f;
        const int count = random() < 0.45f ? 2 : 1;
        for (int k = 0; k < count; k++) {
            const float side = k == 0 ? 1.0f : -1.0f, size = k == 0 ? 1.0f : 0.65f;
            const float a0 = (-0.6f + random() * 0.25f) * length * size, a1 = (0.25f + random() * 0.3f) * length * size;
            const float lift = length * (0.45f + random() * 0.35f) * size, away = length * (0.25f + random() * 0.35f) * size;
            const float end = Mix(a0, a1, 0.3f + random() * 0.4f);
            const V3 p[5] = {at(a0, side * width * 0.85f, -0.0012f), at(a1, side * width * 0.85f, -0.0012f),
                             at(Mix(a0, end, 0.45f), side * (width + away * 0.4f), lift * 0.62f),
                             at(Mix(a1, end, 0.45f), side * (width + away * 0.4f), lift * 0.62f), at(end, side * (width + away), lift)};
            for (const auto& f : kFaces)
                Triangle(out, like, {p[f[0]], p[f[1]], p[f[2]]}, across * side + s.n * 0.3f, false, {}, {false, false, false});
        }
        if (s.hair) {
            const int tufts = 6 + int(random() * 4);
            for (int k = 0; k < tufts; k++) {
                const float a = (random() - 0.5f) * 1.5f * length, c = (random() - 0.5f) * width;
                const float l = 0.028f + random() * 0.03f, half = 0.0022f + random() * 0.002f;
                const float da = (random() - 0.5f) * 0.9f, dc = (random() - 0.5f) * 0.9f;
                const V3 root = at(a, c, -0.003f), dir = Unit(s.n + along * da + across * dc);
                const V3 turned = Cross(dir, s.n), wide = Dot(turned, turned) > 1e-4f ? Unit(Cross(dir, along)) : across;
                const V3 middle = root + dir * (l * 0.55f) + V3{0, -l * 0.08f, 0};
                const V3 p[5] = {root - wide * half, root + wide * half, middle - wide * (half * 0.7f), middle + wide * (half * 0.7f),
                                 root + dir * l + V3{0, -l * 0.32f, 0}};
                for (const auto& f : kFaces)
                    Triangle(out, like, {p[f[0]], p[f[1]], p[f[2]]}, s.n, true, Unit(dir * 0.6f + s.n * 0.4f), {f[0] > 3, f[1] > 3, f[2] > 3});
            }
        }
        g_cloth[s.section].ends.push_back({s.from + 0.06f, uint32_t(out.size())});
    }
}

// ---------------------------------------------------------------- Peter's face: tools/suit_face.py writes it

struct FacePart {
    std::vector<Vertex32> vertices;  // normals packed; bones and weights are the lens's
    Picture picture;
};
std::vector<FacePart> g_face;

void ReadFace() {
    namespace fs = std::filesystem;
    fs::path p = app::ExeDir();
    for (int up = 0; up < 4 && !fs::exists(p / "assets" / "suit_face.bin"); up++) p = p.parent_path();
    std::ifstream f(p / "assets" / "suit_face.bin", std::ios::binary);
    const auto read = [&](void* to, size_t n) { return bool(f.read(static_cast<char*>(to), std::streamsize(n))); };
    char mark[4];
    uint32_t parts = 0;
    float lens[14];  // centre, frame, the eye in it; the mesh's units
    if (!read(mark, 4) || std::memcmp(mark, "SFC1", 4) != 0 || !read(lens, sizeof lens) || !read(&parts, 4) || parts > 8) {
        LOGI("suit damage: no assets/suit_face.bin, the lens will not break");
        return;
    }
    for (uint32_t i = 0; i < parts; i++) {
        FacePart part;
        uint32_t head[3];  // vertices, picture's width and height
        if (!read(head, sizeof head) || head[0] > 100000 || head[1] > 4096 || head[2] > 4096) return g_face.clear();
        std::vector<float> v(size_t(head[0]) * 8);  // position, normal, texture
        part.picture = {head[1], head[2], std::vector<uint8_t>(size_t(head[1]) * head[2] * 4)};
        if (!read(v.data(), v.size() * 4) || !read(part.picture.rgba.data(), part.picture.rgba.size())) return g_face.clear();
        for (size_t k = 0; k < head[0]; k++) {
            const float* q = &v[k * 8];
            part.vertices.push_back({{q[0], q[1], q[2]}, Pack({q[3], q[4], q[5]}), q[6], q[7], 0, 0});
        }
        g_face.push_back(std::move(part));
    }
    const V3 c = ToBind({lens[0], lens[1], lens[2]});
    const float centre[4] = {c.x, c.y, c.z};
    std::memcpy(g_constants.centre, centre, sizeof centre);
    std::memcpy(g_constants.x, lens + 3, 12);
    std::memcpy(g_constants.y, lens + 6, 12);
    std::memcpy(g_constants.n, lens + 9, 12);
    g_constants.eye[0] = lens[12] * kMetres;
    g_constants.eye[1] = lens[13] * kMetres;
}

// ---------------------------------------------------------------- finding the draws

const uint8_t* At(const Assembled& a, int r, uint32_t i) {
    const VertexElement& e = a.elements[size_t(r)];
    const VertexBuffer& b = a.buffers[e.buffer];
    return b.src + e.offset + size_t(i) * b.stride;
}

constexpr uint16_t kRegs = 0x1F;  // position, normal, texture, bones, weights

int FindSection(const Assembled& a) {
    if (a.regs != kRegs || !a.vertices.empty() || !a.strip) return -1;
    for (int s = 0; s < 4; s++) {
        if (a.vertex_count != kSections[s].vertices || a.index_count != kSections[s].indices) continue;
        V3 p;
        std::memcpy(&p, At(a, 0, 0), sizeof p);
        if (Length(p - kSections[s].first) < 1e-4f) return s;
    }
    return -1;
}

void Take(const Assembled& a, int section) {
    std::vector<Vertex32>& m = g_mesh[section];
    m.resize(a.vertex_count);
    for (uint32_t i = 0; i < a.vertex_count; i++) {
        std::memcpy(&m[i].p, At(a, 0, i), 12);
        std::memcpy(&m[i].normal, At(a, 1, i), 4);
        std::memcpy(&m[i].u, At(a, 2, i), 8);
        std::memcpy(&m[i].bones, At(a, 3, i), 4);
        std::memcpy(&m[i].weights, At(a, 4, i), 4);
    }
    if (section == 0 && a.index16) {  // which way round the front faces go, by most of them
        const uint16_t* x = static_cast<const uint16_t*>(a.index_src);
        int turn = 0;
        for (uint32_t i = 0; i + 2 < a.index_count; i++) {
            const uint32_t k[3] = {uint32_t(x[i] + a.base_vertex), uint32_t(x[i + 1] + a.base_vertex), uint32_t(x[i + 2] + a.base_vertex)};
            if (k[0] == k[1] || k[1] == k[2] || k[0] == k[2] || std::max({k[0], k[1], k[2]}) >= m.size()) continue;
            const float d = Dot(Cross(m[k[1]].p - m[k[0]].p, m[k[2]].p - m[k[0]].p), Unpack(m[k[0]].normal));
            turn += (d > 0) == !(i & 1) ? 1 : -1;
        }
        g_clockwise = turn < 0;
    }
    if (std::any_of(std::begin(g_mesh), std::end(g_mesh), [](const auto& v) { return v.empty(); })) return;
    ReadFace();
    PickSites();
    MakeCloth();
    for (FacePart& f : g_face)
        for (Vertex32& v : f.vertices) v.bones = g_mesh[kLensSection][0].bones, v.weights = g_mesh[kLensSection][0].weights;
    g_built = true;
    LOGI("suit damage: %zu tears, %zu parts of the face", g_sites.size(), g_face.size());
}

bool AsDraw(const Assembled& a, const Vertex32* v, uint32_t count, Assembled& out) {
    if (!count) return false;
    out = {};
    out.regs = a.regs;
    out.decode = a.decode;
    out.vertex_count = out.draw_count = count;
    static constexpr uint32_t kOffset[5] = {0, 12, 16, 24, 28};
    for (uint32_t r = 0; r < 5; r++) {
        out.elements[r] = {a.elements[r].format, uint8_t(r), 0};
        out.buffers[r] = {reinterpret_cast<const uint8_t*>(v) + kOffset[r], count * 32 - kOffset[r], 32};
    }
    out.buffer_count = 5;
    return true;
}

// ---------------------------------------------------------------- HLSL

const char* kPixel = R"(
cbuffer SuitDamage : register(b2) {
    float4 sd_dmg;    // level, flow, time, blood
    float4 sd_lens;   // right crack, left crack, left hole, sites
    float4 sd_c, sd_x, sd_y, sd_n, sd_eye;
    float4 sd_mud;    // wet earth, lightning
    float4 sd_site[512];
};
#define SD_SIZE 1.6
static float sd_flat = 0;  // 1 where the suit's shine must not be: skin, blood, ink
static float sd_lit = 0;   // how much of the comic shading's black is kept off: skin and blood are to be seen in the shade
float sd_hash(float3 p) { p = frac(p * 0.3183099 + 0.1); p *= 17.0; return frac(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float sd_hash1(float n) { return frac(sin(n * 127.1) * 43758.5453); }
float sd_noise(float3 x) {
    float3 i = floor(x), f = frac(x);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(lerp(sd_hash(i), sd_hash(i + float3(1, 0, 0)), f.x), lerp(sd_hash(i + float3(0, 1, 0)), sd_hash(i + float3(1, 1, 0)), f.x), f.y),
                lerp(lerp(sd_hash(i + float3(0, 0, 1)), sd_hash(i + float3(1, 0, 1)), f.x), lerp(sd_hash(i + float3(0, 1, 1)), sd_hash(i + float3(1, 1, 1)), f.x), f.y), f.z);
}
// q: metres from the tear's middle, x across, y up; negative inside the hole. Three claw marks, one slit or a ragged hole
float sd_tear(float2 q, float seed, float angle, float3 bp, float open, out float2 r) {
    float ca = cos(angle), sa = sin(angle);
    r = float2(ca * q.x + sa * q.y, ca * q.y - sa * q.x);
    float len = lerp(0.011, 0.024, frac(seed * 7.31)) * (0.4 + 0.6 * open);
    float wid = lerp(0.0022, 0.006, frac(seed * 13.7)) * open;
    float type = frac(seed * 3.17);
    float jag = (sd_noise(bp * 170) - 0.5) * 0.0022 + (abs(frac(r.x * 190) - 0.5) - 0.25) * 0.0016;
    float bend = (sd_noise(float3(r.x * 45, seed * 31, 0)) - 0.5) * 0.006;
    float f = 1;
    if (type < 0.28) {
        [unroll] for (int i = -1; i <= 1; i++) {
            float2 p = r - float2(i * 0.004 * sin(seed * 40), i * 0.0085);
            float l = len * (1 - 0.22 * abs(i)), t = clamp(p.x / l, -1, 1);
            f = min(f, max(abs(p.y + bend) - wid * 0.55 * pow(max(1 - t * t, 1e-6), 0.6), abs(p.x) - l));
        }
    } else if (type < 0.78) {
        float t = clamp(r.x / len, -1, 1);
        f = max(abs(r.y + bend) - wid * pow(max(1 - t * t, 1e-6), 0.6), abs(r.x) - len);
    } else {
        float a = atan2(r.y, r.x + (abs(r.x) < 1e-7 ? 1e-7 : 0));
        f = length(r * float2(1, 1.5)) - len * 0.55 * (0.75 + 0.5 * sd_noise(float3(a * 2.5, seed * 17, 1)));
    }
    return f + jag * open;
}
float2 sd_lens_q(float3 bp) { float3 d = bp - sd_c.xyz; return float2(dot(d, sd_x.xyz), dot(d, sd_y.xyz)); }
// the broken lens's hole round the eye: a polygon of broken glass
float sd_lens_hole(float2 q, float amount) {
    if (amount <= 0) return 1;
    float2 e = q - sd_eye.xy;
    float a = atan2(e.y, e.x) / 6.2831853 * 9, sec = floor(a + 0.5);
    float R = 0.0215 * (0.7 + 0.5 * sd_hash1(sec * 3.7 + 1));
    return length(e) * cos((a - sec) * 6.2831853 / 9) - R * (0.25 + 0.75 * amount);
}
float3 sd_bind(float3 v) { return float3(v.x, v.y + 1.1252, v.z) * 0.938; }
// how far the look moves over the surface, in metres of the bind pose, for each metre it goes in
float3 sd_slide(float3 bp, float4 pos) {
    float3 p = float3(pos.xy * pomset.zw * pomview.xy - pomview.zw, 1) * pos.w;
    float3 px = ddx(p), py = ddy(p), n = cross(px, py), bx = ddx(bp), by = ddy(bp);
    float area = dot(n, n);
    if (area < 1e-20 || pomview.x == 0) return 0;
    float len = sqrt(area);
    n /= len;
    float3 v = normalize(p);
    float nv = dot(n, v);
    if (nv < 0) n = -n, nv = -nv, len = -len;
    float3 vt = v - n * nv;
    return (dot(cross(vt, py), n) * bx + dot(cross(px, vt), n) * by) / len / max(nv, 0.3);
}
float4 sd_body(float4 suit, VOut i) {
    float3 bp = sd_bind(i.sd_p), bn = normalize(i.sd_n);
    float px = max(length(fwidth(bp)) * 0.7, 1e-5) / SD_SIZE;  // from here lengths are of tears SD_SIZE times smaller
    float3 slide = sd_slide(bp, i.pos) * 0.0035;
    if (sd_lens.z > 0 && bp.x > 0 && abs(dot(bp - sd_c.xyz, sd_n.xyz)) < 0.04 && sd_lens_hole(sd_lens_q(bp), sd_lens.z) < -0.0012) discard;
    float best = 1, wet = 0, bead = 0;
    int hole = -1;
    float3 col = suit.rgb;
    int count = int(sd_lens.w);
    [loop] for (int k = 0; k < count; k++) {
        float4 c = sd_site[k * 4], n = sd_site[k * 4 + 1];
        if (sd_dmg.x <= c.w) break;  // they come in the order they open
        float3 d = bp - c.xyz;
        if (any(abs(d) > 0.16) || abs(dot(d, n.xyz)) > 0.04 || dot(bn, n.xyz) < 0.2) continue;
        float4 t = sd_site[k * 4 + 2], b = sd_site[k * 4 + 3];
        float2 q = float2(dot(d, t.xyz), dot(d, b.xyz)) / SD_SIZE;
        if (abs(q.x) > 0.045 || q.y > 0.045 || q.y < (b.w > 0.5 ? -0.12 : -0.045)) continue;
        float open = smoothstep(c.w, c.w + 0.07, sd_dmg.x);
        float2 r;
        float f = sd_tear(q, n.w, t.w, bp / SD_SIZE, open, r);
        if (f < best) best = f, hole = k;
        if (b.w > 0.5 && sd_dmg.w > 0) {
            float amt = sd_dmg.w * open;
            wet = max(wet, 1 - smoothstep(0, (0.004 + 0.006 * sd_noise(bp * 70)) * amt + px, f));
            float yy = -q.y;
            [loop] for (int j = 0; j < 3; j++) {
                float x0 = (sd_hash1(n.w * 91 + j * 5.1) - 0.5) * 0.022;
                float L = amt * (0.03 + 0.085 * sd_hash1(n.w * 57 + j * 2.3));
                float dx = q.x - x0 - (sd_noise(float3(q.y * 45, j * 3 + n.w * 20, 0)) - 0.5) * 0.006;
                float wd = lerp(0.0026, 0.0012, clamp(yy / max(L, 1e-4), 0, 1));
                wet = max(wet, (1 - smoothstep(wd - px, wd + px, abs(dx))) * step(0, yy) * step(yy, L));
                wet = max(wet, 1 - smoothstep(0.003 - px, 0.003 + px, length(float2(dx, yy - L))));
                float ph = frac(sd_dmg.z * 0.3 + j * 0.37 + n.w * 3);
                bead = max(bead, (1 - smoothstep(0.0022, 0.0032 + px, length(float2(dx, yy - ph * L)))) * step(0.004, L));
            }
        }
    }
    float3 dry = float3(0.2, 0.012, 0.03), fresh = float3(0.45, 0.01, 0.04);
    col = lerp(col, lerp(dry, fresh, sd_dmg.y), wet * 0.94);
    col = lerp(col, float3(0.95, 0.12, 0.16), bead * sd_dmg.y * 0.9);
    sd_flat = max(wet * 0.6, bead * sd_dmg.y);
    sd_lit = wet * 0.6;
    if (hole >= 0) {
        float ink = 1 - smoothstep(0.0007, 0.0007 + px, best);
        float lip = 1 - smoothstep(0.0008, 0.0032, best);
        float2 g = float2(ddx(best), -ddy(best));  // the edge turned to the light is lighter, the other darker
        col *= 1 + lip * 0.4 * dot(g / max(length(g), 1e-7), float2(-0.6, 0.8));
        col = lerp(col, 0, ink);
        float4 c = sd_site[hole * 4], n = sd_site[hole * 4 + 1], t = sd_site[hole * 4 + 2], b = sd_site[hole * 4 + 3];
        float3 sp = bp + slide, d = sp - c.xyz;
        float2 tr;
        float f = sd_tear(float2(dot(d, t.xyz), dot(d, b.xyz)) / SD_SIZE, n.w, t.w, sp / SD_SIZE, smoothstep(c.w, c.w + 0.07, sd_dmg.x), tr);
        float hair = abs(sp.x) < 0.13 ? max(step(1.731, sp.y), step(1.632, sp.y) * step(sp.z, 0.028)) : 0;
        float3 skin = lerp(float3(0.98, 0.76, 0.60), float3(0.23, 0.145, 0.09) * (0.8 + 0.5 * sd_noise(float3(tr.x * 900, tr.y * 60, 0))), hair);
        skin *= lerp(0.45, 1, smoothstep(0.0005, -0.0025, f));  // the cloth's shadow
        if (b.w > 0.5) {
            float cut = 1 - smoothstep(0.0005, 0.0016, abs(tr.y + (sd_noise(sp * 120) - 0.5) * 0.002));
            float smear = smoothstep(0.35, 0.75, sd_noise(sp * 95) + 0.5 * sd_dmg.w);
            skin = lerp(skin, lerp(float3(0.29, 0.03, 0.06), float3(0.63, 0.08, 0.125), sd_dmg.y), max(cut, smear * 0.85) * (1 - hair * 0.5));
        } else {
            skin = lerp(skin, float3(0.66, 0.27, 0.235), (1 - smoothstep(0.0003, 0.0009, abs(tr.y - 0.0012))) * 0.7 * (1 - hair));
        }
        float inside = 1 - smoothstep(-px * 0.5, px * 0.5, best);
        col = lerp(col, skin, inside);
        sd_flat = max(sd_flat, max(inside, ink));
        sd_lit = max(sd_lit, inside * 0.75);
    }
    if (sd_mud.x > 0) {  // on what looks up, and down from there in strings
        float round_it = abs(bp.x) > 0.17 ? bp.x : atan2(bp.x, bp.z + 0.02) * 0.11;
        float strings = sd_noise(float3(round_it * 62, bp.y * 5 + sd_dmg.z * 0.10, 3)), lumps = sd_noise(bp * 13) * 0.6 + sd_noise(bp * 37) * 0.4;
        float high = smoothstep(1.05, 1.75, bp.y) * 0.14;
        float much = lumps * 0.50 + strings * 0.42 + saturate(bn.y + 0.15) * 0.34 + high, need = lerp(1.35, 0.80, sd_mud.x);
        float m = smoothstep(need, need + 0.05, much), rim = m * (1 - smoothstep(need + 0.05, need + 0.12, much));
        float3 wet_earth = lerp(float3(0.20, 0.125, 0.07), float3(0.42, 0.29, 0.17), saturate((much - need) * 2.2 + sd_noise(bp * 90) * 0.35));
        wet_earth += smoothstep(0.80, 0.92, sd_noise(bp * float3(120, 45, 120) + float3(0, sd_dmg.z * 0.8, 0))) * 0.22;
        col = lerp(col, wet_earth * (1 - rim * 0.55), m);
        sd_flat = max(sd_flat, m * 0.8), sd_lit = max(sd_lit, m * 0.5);
    }
    col *= 1 + sd_mud.y * 0.55;
    sd_lit = max(sd_lit, saturate(sd_mud.y) * 0.75);
    return float4(col, suit.a);
}
float4 sd_glass(float4 lens, VOut i) {
    float3 bp = sd_bind(i.sd_p);
    bool left = bp.x > 0;
    float2 q = sd_lens_q(left ? bp : float3(-bp.x, bp.yz));
    float px = max(length(fwidth(q)), 1e-5), crack = left ? sd_lens.y : sd_lens.x, broken = left ? sd_lens.z : 0;
    float2 e = q - (left ? sd_eye.xy : float2(0.006, -0.026));
    float hf = sd_lens_hole(q, broken);
    if (hf < 0) discard;
    if (crack <= 0) return lens;
    float sd0 = left ? 2 : 9, r = length(e), a = atan2(e.y, e.x), nR = 11;
    // rays from the blow, chords between some of them, the pieces of glass each a little different
    float a01 = a / 6.2831853 * nR + (sd_noise(float3(r * 55, sd0, 0)) - 0.5) * 0.6, rid = floor(a01 + 0.5), sec = floor(a01);
    float ray = (0.018 + 0.07 * sd_hash1(rid * 5.3 + sd0)) * crack, w = 0.00045 + 0.0004 * sd_hash1(rid * 2.1 + sd0);
    float ln = (1 - smoothstep(w, w + px, abs(a01 - rid) * r * 6.2831853 / nR)) * step(r, ray);
    float rr = r * cos((frac(a01) - 0.5) * 6.2831853 / nR);
    float R1 = 0.013 * (0.75 + 0.5 * sd_hash1(sec * 7.7 + sd0)), R2 = 0.03 * (0.8 + 0.4 * sd_hash1(sec * 3.1 + sd0));
    float on1 = step(0.3, sd_hash1(sec * 1.7 + sd0)) * smoothstep(0.3, 0.6, crack), on2 = step(0.5, sd_hash1(sec * 4.9 + sd0)) * smoothstep(0.6, 0.95, crack);
    ln = max(ln, (1 - smoothstep(0.0004, 0.0004 + px, abs(rr - R1))) * on1);
    ln = max(ln, (1 - smoothstep(0.0004, 0.0004 + px, abs(rr - R2))) * on2);
    float cell = sec * 3 + step(R1, rr) * on1 + step(R2, rr) * on2;
    float3 col = lens.rgb * (1 + (sd_hash1(cell * 9.1 + sd0) - 0.5) * 0.3 * crack * (1 - smoothstep(0.03, 0.06, r) * 0.6));
    float hole = step(0.001, broken);
    float edge = hole * (1 - smoothstep(0.0009, 0.0009 + px, hf));
    col = lerp(col, col * 1.25 + 0.05, hole * (1 - smoothstep(0.0022, 0.0022 + px, hf)));
    col *= (1 - 0.94 * ln) * (1 - 0.95 * edge);
    sd_flat = max(ln, edge);
    return float4(col, lens.a);
}
float4 sd_cloth(Texture2D tex, SamplerState smp, float2 uv) {
    float what = round(uv.x / 8);
    sd_flat = 1;
    if (uv.x > 15) return float4(lerp(float3(0.27, 0.17, 0.105), float3(0.48, 0.32, 0.2), saturate((uv.x - 16) * 0.5)), 1);
    float4 c = tex.SampleLevel(smp, float2(uv.x - what * 8, uv.y), 3);
    return float4(c.rgb * (what > 0.5 ? 0.55 : 1), 1);
}
float4 sd_face(float4 c, VOut i) {
    float hf = sd_lens_hole(sd_lens_q(sd_bind(i.sd_p)), sd_lens.z);
    if (hf > 0.012 || c.a < 0.5) discard;
    sd_flat = 1;
    sd_lit = 0.6;
    return float4(min(c.rgb * 1.3, 1) * lerp(1, 0.4, smoothstep(-0.003, 0.009, hf)), 1);
}
)";

void After(std::string& s, const std::string& what, const std::string& add) {
    if (size_t p = s.find(what); p != std::string::npos) s.insert(p + what.size(), add);
}
// after the line that begins with what
void AfterLine(std::string& s, const std::string& what, const std::string& add) {
    if (size_t p = s.find(what); p != std::string::npos)
        if (size_t e = s.find('\n', p); e != std::string::npos) s.insert(e + 1, add);
}
void Passed(std::string& s) { After(s, "    float fogamt : TEXCOORD4;\n", "    float3 sd_p : TEXCOORD6;\n    float3 sd_n : TEXCOORD7;\n"); }

}  // namespace

std::string Vertex(std::string s) {
    Passed(s);
    if (size_t p = s.rfind("    return o;"); p != std::string::npos) s.insert(p, "    o.sd_p = i.v0.xyz;\n    o.sd_n = i.v1.xyz;\n");
    return s;
}

std::string Pixel(std::string s, Part part) {
    Passed(s);
    if (size_t p = s.find("float4 main(VOut i"); p != std::string::npos) s.insert(p, kPixel);
    const char* how = part == kBody ? "t0 = sd_body(t0, i);\n" : part == kLens ? "t0 = sd_glass(t0, i);\n"
                    : part == kCloth ? "t0 = sd_cloth(tex0, smp0, i.tc0.xy);\n" : "t0 = sd_face(t0, i);\n";
    AfterLine(s, "float4 t0 = tex0.", how);
    AfterLine(s, "float4 t1 = tex1.", "t1 = float4(t1.rgb * (1 - sd_flat), lerp(t1.a, 1, sd_lit));\n");
    return s;
}

void Set(float level, float flow, float blood, float time) { g_level = level, g_flow = flow, g_blood = blood, g_time = time; }

void Stage(float mud, float flash) { g_mud = mud, g_flash = flash; }
bool Staged() { return g_mud > 0; }

const Constants& Uniforms() {
    Constants& c = g_constants;
    const float l = g_level;
    c.damage[0] = l;
    c.damage[1] = Smooth(0, 0.35f, g_flow);
    c.damage[2] = g_time;
    c.damage[3] = g_blood;
    c.mud[0] = g_mud, c.mud[1] = g_flash;
    c.lens[0] = Smooth(0.4f, 0.62f, l);
    c.lens[1] = Smooth(0.5f, 0.7f, l);
    c.lens[2] = g_face.empty() ? 0 : Smooth(0.76f, 0.88f, l);
    return c;
}

Part Identify(const Assembled& a, int& section) {
    static int warm = 40;  // draws of a whole suit with the shaders of a torn one, so that they are made by then
    if (g_level <= 0.001f && g_built && !warm) return kNone;
    section = FindSection(a);
    if (section < 0) return kNone;
    if (!g_built && g_mesh[section].empty()) Take(a, section);
    if (!g_built) return kNone;
    if (warm) warm--;
    return section == kLensSection ? kLens : kBody;
}

bool Cloth(const Assembled& a, int section, Assembled& out) {
    if (section >= kLensSection) return false;
    uint32_t count = 0;
    for (const auto& [from, end] : g_cloth[section].ends)
        if (g_level >= from) count = end;
    return AsDraw(a, g_cloth[section].vertices.data(), count, out);
}

size_t FaceParts() { return g_level > 0.76f ? g_face.size() : 0; }
const Picture& FacePicture(size_t part) { return g_face[part].picture; }
bool Face(const Assembled& a, size_t part, Assembled& out) {
    return AsDraw(a, g_face[part].vertices.data(), uint32_t(g_face[part].vertices.size()), out);
}

}  // namespace gpu::suit_damage
