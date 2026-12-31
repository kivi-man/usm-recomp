#include "gpu/unmasked.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"

namespace gpu::unmasked {

namespace {

using Clock = std::chrono::steady_clock;

struct Vertex32 {  // as the game has it
    float p[3];
    uint32_t normal;
    float uv[2];
    uint8_t bones[4], weights[4];
};
static_assert(sizeof(Vertex32) == 32);
constexpr uint32_t kOffset[5] = {0, 12, 16, 24, 28};

struct Shut {
    uint32_t vertex;
    float p[3];
};
struct Piece {
    Head head;
    std::vector<Vertex32> vertex, shown;
    std::vector<uint16_t> index;
    std::vector<Shut> lids;  // where the lids, lashes and eyes are when shut
};
std::vector<Piece> g_pieces;
std::vector<ui_pack::Picture> g_pictures;
std::vector<uint8_t> g_bc7;

bool Read() {
    namespace fs = std::filesystem;
    std::ifstream f(app::ExeDir() / "assets" / "peter_head.bin", std::ios::binary);
    const auto read = [&](void* to, size_t n) { return bool(f.read(static_cast<char*>(to), std::streamsize(n))); };
    char mark[4];
    uint32_t many[2];
    if (!read(mark, 4) || std::memcmp(mark, "PHD1", 4) || !read(many, 8) || !many[0] || many[0] > 16 || many[1] > 32) return false;
    for (uint32_t i = 0; i < many[0]; i++) {
        uint32_t n[12];
        if (!read(n, sizeof n) || !n[0] || n[0] > 20000 || !n[1] || n[1] > 100000 || n[1] % 3 || n[2] >= many[1] || n[3] >= many[1] || n[9] > n[0]) return false;
        Piece p;
        p.head.picture = n[2], p.head.sphere = n[3], p.head.outline = n[4] != 0, p.head.mode = n[5];
        std::memcpy(p.head.tint, n + 6, 12);
        p.vertex.resize(n[0]), p.index.resize((n[1] + 1) & ~1u), p.lids.resize(n[9]);
        if (!read(p.vertex.data(), p.vertex.size() * 32) || !read(p.index.data(), p.index.size() * 2)) return false;
        if (!p.lids.empty() && !read(p.lids.data(), p.lids.size() * sizeof(Shut))) return false;
        p.index.resize(n[1]);
        for (const uint16_t x : p.index)
            if (x >= n[0]) return false;
        for (const Vertex32& v : p.vertex)
            for (const uint8_t b : v.bones)
                if (b > 2) return false;
        for (const Shut& s : p.lids)
            if (s.vertex >= n[0]) return false;
        p.shown = p.vertex;
        g_pieces.push_back(std::move(p));
    }
    for (uint32_t i = 0; i < many[1]; i++) {
        uint32_t n[5];  // width, height, levels, format, bytes
        if (!read(n, sizeof n) || !n[0] || !n[1] || n[0] > 8192 || n[1] > 8192 || !n[2] || n[2] > 14 || n[3] > 1) return false;
        size_t need = 0;
        for (uint32_t l = 0; l < n[2]; l++) {
            const size_t w = std::max(n[0] >> l, 1u), h = std::max(n[1] >> l, 1u);
            need += n[3] ? (w + 3) / 4 * ((h + 3) / 4) * 16 : w * h * 4;
        }
        if (need != n[4]) return false;
        ui_pack::Picture p;
        p.width = n[0], p.height = n[1], p.levels = n[2];
        p.data.resize(n[4]);
        if (!read(p.data.data(), p.data.size())) return false;
        g_pictures.push_back(std::move(p));
        g_bc7.push_back(uint8_t(n[3]));
    }
    return true;
}

std::atomic<bool> g_want{false};
std::atomic<int64_t> g_seen{-1000000}, g_near{-1000000}, g_bare{-1000000};  // ms
bool g_off = false;
int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

// ---- the normal suit's draws, near to far: how many vertices and indices, the first vertex
constexpr uint8_t kNear[3] = {0, 1, 2}, kFar[3] = {7, 8, 9};
struct Section {
    uint32_t vertices, indices;
    float first[3];
    Part part;
    const uint8_t* bones;
};
constexpr Section kSections[] = {{2170, 5374, {-0.078598f, 0.749222f, 0.141350f}, Part::Collar, kNear},
                                 {64, 149, {0.077879f, 0.646219f, 0.164530f}, Part::Lens, nullptr},
                                 {524, 1404, {-0.02259f, 0.49299f, 0.06316f}, Part::Collar, kNear},
                                 {217, 551, {-0.82362f, 0.39441f, -0.05783f}, Part::Cloth, nullptr},
                                 {18, 33, {0.0091f, 0.62889f, 0.20358f}, Part::Lens, nullptr},
                                 {248, 741, {-0.80079f, 0.37304f, 0.00149f}, Part::Collar, kFar}};

const uint8_t* At(const Assembled& a, int r, uint32_t i) {
    const VertexElement& e = a.elements[size_t(r)];
    const VertexBuffer& b = a.buffers[e.buffer];
    return b.src + e.offset + size_t(i) * b.stride;
}

// how far over the collar a point of the bind pose is: low at the throat, where the mask's chin hangs close over it, up behind
// the ears. Nothing else of the body is as high. tools/peter_head.py has the same line
float Above(const float* p) {
    static constexpr float kLine[4][2] = {{-0.025f, 0.562f}, {0.005f, 0.535f}, {0.02f, 0.518f}, {0.042f, 0.4855f}};
    const float z = std::clamp(p[2], kLine[0][0], kLine[3][0]);
    int i = 0;
    while (i < 2 && z > kLine[i + 1][0]) i++;
    const float t = (z - kLine[i][0]) / (kLine[i + 1][0] - kLine[i][0]);
    return p[1] - (kLine[i][1] + (kLine[i + 1][1] - kLine[i][1]) * t);
}

struct Shape {
    std::vector<Vertex32> vertex;
    std::vector<uint16_t> index;
};

Vertex32 Between(const Vertex32& a, const Vertex32& b, float t) {
    Vertex32 v = t < 0.5f ? a : b;
    for (int i = 0; i < 3; i++) v.p[i] = a.p[i] + (b.p[i] - a.p[i]) * t;
    for (int i = 0; i < 2; i++) v.uv[i] = a.uv[i] + (b.uv[i] - a.uv[i]) * t;
    return v;
}

void Make(const Assembled& a, Shape& out) {
    std::vector<Vertex32> v(a.vertex_count);
    for (uint32_t i = 0; i < a.vertex_count; i++) {
        uint8_t* to = reinterpret_cast<uint8_t*>(&v[i]);
        static constexpr uint32_t kBytes[5] = {12, 4, 8, 4, 4};
        for (int r = 0; r < 5; r++) std::memcpy(to + kOffset[r], At(a, r, i), kBytes[r]);
    }
    const uint16_t* x = static_cast<const uint16_t*>(a.index_src);
    std::vector<int> put(v.size(), -1);
    auto keep = [&](uint32_t i) {
        if (put[i] < 0) put[i] = int(out.vertex.size()), out.vertex.push_back(v[i]);
        return uint16_t(put[i]);
    };
    const uint32_t step = a.strip ? 1 : 3;
    for (uint32_t i = 0; i + 2 < a.index_count; i += step) {
        uint32_t k[3];
        for (uint32_t j = 0; j < 3; j++) k[j] = uint32_t(int(x[i + j]) + a.base_vertex);
        if (std::max({k[0], k[1], k[2]}) >= v.size() || k[0] == k[1] || k[1] == k[2] || k[0] == k[2]) continue;
        if (a.strip && (i & 1)) std::swap(k[1], k[2]);
        float d[3];
        int above = 0;
        for (int j = 0; j < 3; j++) above += (d[j] = Above(v[k[j]].p)) > 0;
        if (above == 3) continue;
        std::vector<uint16_t> ring;
        for (int j = 0; j < 3; j++) {
            const int n = (j + 1) % 3;
            if (d[j] <= 0) ring.push_back(keep(k[j]));
            if ((d[j] > 0) != (d[n] > 0)) ring.push_back(uint16_t(out.vertex.size())), out.vertex.push_back(Between(v[k[j]], v[k[n]], d[j] / (d[j] - d[n])));
        }
        for (size_t j = 1; j + 1 < ring.size(); j++) out.index.insert(out.index.end(), {ring[0], ring[j], ring[j + 1]});
    }
}

void Give(const std::vector<Vertex32>& v, Assembled& a) {
    const uint32_t bytes = uint32_t(v.size() * 32);
    const uint8_t* src = reinterpret_cast<const uint8_t*>(v.data());
    for (uint32_t r = 0; r < 5; r++) {
        a.elements[r].buffer = uint8_t(r), a.elements[r].offset = 0;
        a.buffers[r] = {src + kOffset[r], bytes - kOffset[r], 32};
    }
    a.buffer_count = 5;
    a.vertex_count = a.draw_count = uint32_t(v.size());
    a.base_vertex = 0;
    a.topology = Topology::Triangles;
    a.strip = false;
}

std::atomic<float> g_shut{0};

void Blink() {
    static float was = 0;
    float shut = g_shut;
    if (agent::On() && agent::Knob("unmasklid") != 0) shut = std::clamp(float(agent::Knob("unmasklid")), 0.0f, 1.0f);  // agent knob: -1 open
    if (shut == was) return;
    was = shut;
    for (Piece& p : g_pieces)
        for (const Shut& s : p.lids)
            for (int i = 0; i < 3; i++) p.shown[s.vertex].p[i] = p.vertex[s.vertex].p[i] + (s.p[i] - p.vertex[s.vertex].p[i]) * shut;
}

}  // namespace

bool Available() {
    static const bool there = [] {
        const bool ok = Read();
        if (!ok) g_pieces.clear();
        LOGI("unmasked: %s", ok ? "Peter's head is there" : "no assets/peter_head.bin, the mask stays on");
        return ok;
    }();
    return there;
}

void Set(bool off) { g_want = off; }
void Lids(float shut) { g_shut = shut; }
bool SuitNear() { return SuitSeen() && Now() - g_near < 500; }
bool SuitSeen() { return Now() - g_seen < 500 && Now() - g_bare > 1000; }
void Bare() { g_bare = Now(); }
bool Off() { return g_off; }

void Frame() {
    g_off = g_want && Available() && Now() - g_bare > 1000;
    if (g_off) Blink();
}

Match Find(const Assembled& a) {
    if (a.regs != 0x1F || !a.vertices.empty() || !a.index_count || !a.index16 || a.topology != Topology::Triangles) return {};
    for (const Section& s : kSections) {
        if (a.vertex_count != s.vertices || a.index_count != s.indices) continue;
        float p[3];
        std::memcpy(p, At(a, 0, 0), sizeof p);
        if (std::fabs(p[0] - s.first[0]) + std::fabs(p[1] - s.first[1]) + std::fabs(p[2] - s.first[2]) > 1e-3f) continue;
        if (s.part == Part::Collar) g_seen = Now();
        if (&s == kSections) g_near = Now();
        return {s.part, s.bones};
    }
    return {};
}

bool Cut(Assembled& a, uint64_t own) {
    static std::unordered_map<uint64_t, Shape> shapes;
    if (shapes.size() > 64) shapes.clear();
    const uint64_t key = (own << 32) ^ (uint64_t(a.vertex_count) << 12) ^ a.index_count;
    auto [it, fresh] = shapes.try_emplace(key);
    if (fresh) Make(a, it->second);
    if (it->second.index.empty()) return false;
    Give(it->second.vertex, a);
    a.index_src = it->second.index.data();
    a.index16 = true;
    a.index_count = uint32_t(it->second.index.size());
    return true;
}

void CutLoose(Assembled& a) {
    static std::vector<Vertex32> left;
    left.clear();
    const Vertex32* v = reinterpret_cast<const Vertex32*>(a.buffers[0].src);
    for (uint32_t i = 0; i + 2 < a.draw_count; i += 3)
        if (std::max({Above(v[i].p), Above(v[i + 1].p), Above(v[i + 2].p)}) <= 0) left.insert(left.end(), v + i, v + i + 3);
    if (left.empty()) return void(a.draw_count = 0);
    Give(left, a);
}

size_t Heads() { return g_pieces.size(); }
const Head& HeadAt(size_t i) { return g_pieces[i].head; }
size_t Pictures() { return g_pictures.size(); }
const ui_pack::Picture& PictureAt(size_t i, bool& bc7) {
    bc7 = g_bc7[i] != 0;
    return g_pictures[i];
}

void HeadDraw(const Assembled& a, size_t i, const uint8_t* bones, Assembled& out) {
    static std::vector<Vertex32> v;
    const Piece& p = g_pieces[i];
    v = p.shown;
    for (Vertex32& x : v)
        for (uint8_t& b : x.bones) b = bones[b];
    out = {};
    out.regs = a.regs;
    out.decode = a.decode;
    out.elements = a.elements;
    Give(v, out);
    out.index_src = p.index.data();
    out.index16 = true;
    out.index_count = uint32_t(p.index.size());
}

// The game's comic shading is 2 * light * picture * sphere.a + sphere.rgb; which of the two halves of the sphere count is the
// material's (mode: 1 the first, 2 the second), and its tint is in the light: (1 - t) * sun + t, t half the tint. The cloth's
// tint is .7059, both halves count
std::string Pixel(std::string s, const Head& h) {
    const auto after = [&](const char* line, const std::string& add) {
        if (size_t p = s.find(line); p != std::string::npos)
            if (size_t e = s.find('\n', p); e != std::string::npos) s.insert(e + 1, add);
    };
    char b[256];
    const auto k = [&](int i) { return (1 - 0.5f * h.tint[i]) / (1 - 0.5f * 0.7059f); };
    const auto c = [&](int i) { return 0.5f * h.tint[i] - 0.5f * 0.7059f * k(i); };
    std::snprintf(b, sizeof b, "v0.rgb = saturate(v0.rgb * float3(%.5f, %.5f, %.5f) + float3(%.5f, %.5f, %.5f));\n", k(0), k(1), k(2), c(0), c(1), c(2));
    after("float4 t0 = tex0.", b);
    after("float4 t1 = tex1.", std::string("t1 = float4(") + (h.mode & 2 ? "t1.rgb" : "0, 0, 0") + ", " + (h.mode & 1 ? "t1.a" : "1") + ");\n");
    return s;
}

}  // namespace gpu::unmasked
