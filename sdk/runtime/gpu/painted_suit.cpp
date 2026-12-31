#include "gpu/painted_suit.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "app/app.h"
#include "core/log.h"

namespace gpu::painted_suit {

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr size_t kHead = 4 + 64 + 16 + 8;  // SUT2, name, model, numbers of sections and pictures

fs::path Folder() { return app::ExeDir() / "assets" / "suits"; }
fs::path Path(const std::string& id) { return Folder() / fs::path(std::u8string(id.begin(), id.end()) + u8".suit"); }

struct Reader {
    const std::vector<uint8_t>& d;
    size_t at = 0;
    bool ok = true;
    bool Bytes(void* to, size_t n) {
        if (!ok || n > d.size() - at) return ok = false;
        std::memcpy(to, d.data() + at, n);
        at += n;
        return true;
    }
    uint32_t U32() {
        uint32_t v = 0;
        Bytes(&v, 4);
        return v;
    }
};

bool Read(const fs::path& path, Suit& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < kHead || std::memcmp(d.data(), "SUT2", 4)) return false;
    Reader r{d, kHead - 8};
    const uint32_t sections = r.U32(), pictures = r.U32();
    if (sections > 64 || !pictures || pictures > 16) return false;
    out.sections.resize(sections);
    out.pictures.resize(pictures);
    std::vector<uint32_t> bytes(pictures);
    for (Section& s : out.sections) {
        s.vertices = r.U32(), s.indices = r.U32();
        r.Bytes(s.first, 12);
        s.picture = r.U32();
        const uint32_t v = r.U32(), i = r.U32();
        s.finish = r.U32();
        if (!r.ok || !v || v > 65536 || !i || i > 1000000 || i % 3 || s.picture >= pictures || s.finish >= pictures) return false;
        s.vertex.resize(size_t(v) * 32);
        s.index.resize(i);
    }
    for (uint32_t i = 0; i < pictures; i++) {
        ui_pack::Picture& p = out.pictures[i];
        p.width = r.U32(), p.height = r.U32(), p.levels = r.U32(), bytes[i] = r.U32();
        if (!r.ok || !p.width || !p.height || p.width > 8192 || p.height > 8192 || (p.width | p.height) & 3 || !p.levels || p.levels > 14) return false;
        size_t need = 0;
        for (uint32_t l = 0; l < p.levels; l++)
            need += size_t((std::max(p.width >> l, 1u) + 3) / 4) * ((std::max(p.height >> l, 1u) + 3) / 4) * 16;
        if (need != bytes[i]) return false;
    }
    for (Section& s : out.sections) {
        r.Bytes(s.vertex.data(), s.vertex.size());
        r.Bytes(s.index.data(), s.index.size() * 2);
        if (s.index.size() & 1) r.at += 2;
        if (!r.ok || r.at > d.size() || *std::max_element(s.index.begin(), s.index.end()) >= s.vertex.size() / 32) return false;
    }
    for (uint32_t i = 0; i < pictures; i++) {
        out.pictures[i].data.resize(bytes[i]);
        r.Bytes(out.pictures[i].data.data(), bytes[i]);
    }
    return r.ok;
}

const uint8_t* First(const Assembled& a, int r) {
    const VertexElement& e = a.elements[size_t(r)];
    return a.buffers[e.buffer].src + e.offset;
}

std::mutex g_preview_lock;
std::optional<std::string> g_preview, g_stage;
std::atomic<uint32_t> g_previews{0};

void Replace(std::string& s, const std::string& what, const std::string& with) {
    if (size_t p = s.find(what); p != std::string::npos) s.replace(p, what.size(), with);
}

void Passed(std::string& s) { Replace(s, "    float fogamt : TEXCOORD4;\n", "    float fogamt : TEXCOORD4;\n    float2 ps_uv : TEXCOORD5;\n"); }

}  // namespace

std::vector<Entry> List() {
    static std::mutex m;
    static std::vector<Entry> list;
    static Clock::time_point looked;
    std::lock_guard lock(m);
    if (looked != Clock::time_point{} && Clock::now() - looked < std::chrono::seconds(1)) return list;
    looked = Clock::now();
    list.clear();
    std::error_code ec;
    for (fs::directory_iterator it(Folder(), ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".suit") continue;
        char head[kHead] = {};
        std::ifstream f(it->path(), std::ios::binary);
        if (!f.read(head, sizeof head) || std::memcmp(head, "SUT2", 4)) continue;
        head[4 + 63] = 0;
        const std::u8string id = it->path().stem().u8string();
        const std::string model(head + 68, strnlen(head + 68, 16));
        list.push_back({std::string(id.begin(), id.end()), head + 4, model});
    }
    std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    return list;
}

bool Available() { return !List().empty(); }

bool Icon(const std::string& id, std::vector<uint8_t>& bgra) {
    constexpr std::streamoff kBytes = kIcon * kIcon * 4;
    std::ifstream f(Path(id), std::ios::binary);
    char mark[4] = {};
    if (!f.seekg(-kBytes - 4, std::ios::end) || !f.read(mark, 4) || std::memcmp(mark, "ICON", 4)) return false;
    bgra.resize(size_t(kBytes));
    return bool(f.read(reinterpret_cast<char*>(bgra.data()), kBytes));
}

void Preview(const char* id) {
    std::lock_guard lock(g_preview_lock);
    if (id) g_preview = id;
    else g_preview.reset();
    g_previews++;
}

bool Stage(const char* id) {
    std::error_code ec;
    if (id && *id && !fs::exists(Path(id), ec)) return false;
    std::lock_guard lock(g_preview_lock);
    if (id) g_stage = id;
    else g_stage.reset();
    g_previews++;
    return true;
}

const Suit* Worn(uint32_t& generation) {
    static std::unique_ptr<Suit> suit;
    static std::string id;
    static fs::file_time_type written;
    static Clock::time_point looked;
    static uint32_t made = 0, previews = 0;
    if (Clock::now() - looked > std::chrono::milliseconds(500) || previews != g_previews) {
        looked = Clock::now(), previews = g_previews;
        std::string now;
        {
            std::lock_guard lock(app::UiLock());
            now = app::Get().painted_suit;
        }
        {
            std::lock_guard lock(g_preview_lock);
            if (g_preview) now = *g_preview;
            else if (g_stage) now = *g_stage;
        }
        if (now.find_first_of("/\\:") != std::string::npos) now.clear();
        std::error_code ec;
        fs::file_time_type t{};
        if (!now.empty()) t = fs::last_write_time(Path(now), ec);
        if (ec) t = {};  // taken out of the game
        if (now != id || t != written) {
            id = now, written = t;
            made++;
            suit.reset();
            if (!id.empty()) {
                auto next = std::make_unique<Suit>();
                if (Read(Path(id), *next)) suit = std::move(next);
                LOGR("painted suit: %s %s", id.c_str(), suit ? "worn" : "cannot be read");
            }
        }
    }
    generation = made;
    return suit.get();
}

const Section* Find(const Suit& suit, const Assembled& a) {
    if (a.regs != 0x1F || !a.vertices.empty() || !a.index_count) return nullptr;  // position, normal, texture, bones, weights
    for (const Section& s : suit.sections) {
        if (a.vertex_count != s.vertices || a.index_count != s.indices) continue;
        float p[3];
        std::memcpy(p, First(a, 0), sizeof p);
        if (std::abs(p[0] - s.first[0]) + std::abs(p[1] - s.first[1]) + std::abs(p[2] - s.first[2]) < 1e-4f) return &s;
    }
    return nullptr;
}

static std::atomic<const Suit*> g_other{nullptr};
static std::atomic<float> g_other_beyond{0};
static std::atomic<int64_t> g_other_drawn{0};
static int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

void OtherBeyond(float metres) { g_other_beyond = metres; }
bool OtherReady(const char* id) {
    static bool asked = false;
    if (!std::exchange(asked, true))
        std::thread([path = Path(id)] {
            auto s = std::make_unique<Suit>();
            if (Read(path, *s)) g_other = s.release();  // there for good
        }).detach();
    return g_other.load() && Now() - g_other_drawn < 1000;
}
const Suit* Other(const Assembled& a, float away) {
    const Suit* s = g_other;
    if (!s || !Find(*s, a)) return nullptr;
    g_other_drawn = Now();
    const float beyond = g_other_beyond;
    return beyond > 0 && away >= beyond ? s : nullptr;
}

void Swap(const Section& s, Assembled& a) {
    static constexpr uint32_t kOffset[5] = {0, 12, 16, 24, 28};
    const uint32_t bytes = uint32_t(s.vertex.size());
    for (uint32_t r = 0; r < 5; r++) {
        a.elements[r].buffer = uint8_t(r), a.elements[r].offset = 0;
        a.buffers[r] = {s.vertex.data() + kOffset[r], bytes - kOffset[r], 32};
    }
    a.buffer_count = 5;
    a.vertex_count = bytes / 32;
    a.index_src = s.index.data();
    a.index16 = true;
    a.index_count = uint32_t(s.index.size());
    a.base_vertex = 0;
    a.topology = Topology::Triangles;
    a.strip = false;
}

std::string Vertex(std::string s) {
    Passed(s);
    if (size_t p = s.rfind("    return o;"); p != std::string::npos) s.insert(p, "    o.ps_uv = i.v2.xy;\n");
    return s;
}

// tex2: the finish (suitfile.py), tex3: the soft and the ink shading side by side, read as the game reads its own in tex1. The light
// spots are those of the painter's view (web/shaders.js, VIEW_F), from the normal the round shading is read with
std::string Pixel(std::string s) {
    Passed(s);
    const size_t p = s.find("float4 t0 = tex0."), e = p == std::string::npos ? p : s.find('\n', p);
    if (e == std::string::npos) return s;
    s.insert(e + 1, "t0 = tex0.Sample(smp0, i.ps_uv);\nfloat4 ps_f = tex2.Sample(smp0, i.ps_uv); float3 ps_c = t0.rgb;\n");
    Replace(s, "alphatest(outc.a);\n",
            "if (all(t0.rgb == ps_c)) {\n"  // not where the torn suit changed it
            "    float2 ps_n = float2(tc1.x * 2 - 1, 1 - tc1.y * 2);\n"
            "    float3 ps_m = float3(ps_n, sqrt(saturate(1 - dot(ps_n, ps_n))));\n"
            "    float2 ps_b = clamp(tc1.xy, 0.02, 0.98) * float2(0.5, 1);\n"
            "    float4 ps_t = lerp(tex3.Sample(smp1, ps_b), tex3.Sample(smp1, ps_b + float2(0.5, 0)), ps_f.b > 0 ? saturate(ps_f.a / ps_f.b) : 0);\n"
            "    outc.rgb = lerp(outc.rgb, 2 * v0.rgb * ps_c * ps_t.a + ps_t.rgb, ps_f.b);\n"
            "    float ps_s = smoothstep(0.80, 0.86, dot(ps_m, normalize(float3(-0.35, 0.55, 0.75)))) +\n"
            "                 0.45 * smoothstep(0.62, 0.68, dot(ps_m, normalize(float3(0.75, 0.1, 0.55))));\n"
            "    outc.rgb = lerp(outc.rgb, outc.rgb * 0.82 + (0.25 + 0.75 * ps_c) * ps_s * 0.75, ps_f.r);\n"
            "    outc.rgb = lerp(saturate(outc.rgb), ps_c, ps_f.g);\n"
            "}\n"
            "alphatest(outc.a);\n");
    return s;
}

}  // namespace gpu::painted_suit
