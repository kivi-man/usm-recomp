// The furniture of Peter's house. What stands there and where is data (furniture_plan.inl, made by tools/furniture_plan.py from the
// plan drawn with the user). Most of it are objects of the game's own rooms, which are never in memory together with this house: they
// are read from the player's own game files (data/packs/amalga_xb.pak) once, on a thread, when the player comes near; so are the
// pictures on the few things made here of flat pieces. Nothing of the game is kept in this executable.
// house.cpp lights each corner as it does its walls and draws one mesh a floor while that floor is drawn; what holds the player
// and the camera (furniture_things.inl) is there too.
//
// A pack: names at +0x30 to its data at u32(+0x1C): (hash, kind 6 for a picture, place, size); a picture is a DDS. Mesh files begin
// "XBXM", 1, 0x16: at +8 how many entries, at +0xC where they are (12 bytes: kind at +3, 1 material 2 mesh; place at +4).
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "gpu/texture.h"
#include "kernel/disc.h"
#include "kernel/memory.h"

#ifdef _WIN32

void AddMesh(X86Context& ctx, uint8_t* base, uint32_t mesh, const float* place);  // house.cpp
void HouseLight(const float* at, const float* n, bool low, float* sky, float* lamp);
uint32_t HouseColour(const float* tint, float sky, float lamp, bool shines, int time);

namespace {

struct Shown {  // a picture
    int pack;
    uint32_t name;
};
struct Take {  // an object: the connected parts of a mesh that are within one of its boxes
    int pack;
    uint32_t mesh;
    int box, boxes, other, shown;  // the section `other` gets the picture `shown`
};
struct Within {
    uint64_t sections;
    float box[6];  // x, y, z of two corners, in the mesh's own axes
};
struct Placed {
    int take, floor, glow;
    float middle[3], first, size[3], turn, at[3], tint[3], uv;  // turned by first, made as large as size, turned, put at u, y, v
};
struct Flat {
    int shown, floor, glow;
    float tint[3], p[4][3], uv[4][2];  // u, v, y
};
struct Shade {  // the soft dark under a thing
    int floor;
    float u0, v0, u1, v1, y, dark, soft;
};
#include "furniture_plan.inl"

constexpr float kX = -1271.10f, kZ = -793.64f;  // the plan's corner in the city: x = kX - u, z = v + kZ
constexpr int kFloors = 3;                      // ground, upper, cellar

struct Corner {
    float x, y, z, u, v;
    uint32_t c;
};
struct Lit {
    float tint[3], sky, lamp;
    bool shines;
};
struct Picture {
    uint32_t w = 0, h = 0, levels = 0;
    bool dxt = false;
    std::vector<uint8_t> data;           // DXT1 with its smaller copies, or A8R8G8B8 in Morton order
    uint32_t header = 0, texture = 0;
};
struct Part {
    int picture;
    bool blend;
    std::vector<Corner> v;
    std::vector<Lit> lit;
    uint32_t at = 0, data = 0, material = 0;
    float ball[5] = {};
};
struct Floor {
    std::vector<Part> parts;
    uint32_t mesh = 0;
    int painted = -1;
};
Floor g_floors[kFloors];
std::vector<Picture> g_pictures;

using Bytes = std::vector<uint8_t>;
uint32_t U32(const Bytes& b, size_t at) {
    uint32_t v = 0;
    if (at + 4 <= b.size()) std::memcpy(&v, b.data() + at, 4);
    return v;
}

// ---- the packs

std::map<std::string, Bytes> Packs() {
    std::map<std::string, Bytes> out;
    std::ifstream file;
    const kernel::Disc* disc = nullptr;
    const kernel::Disc::Entry* entry = nullptr;
    std::error_code ec;
    for (std::filesystem::path dir = app::ExeDir();; dir = dir.parent_path()) {  // beside the executable or above it
        const auto p = dir / "assets" / "data" / "packs" / "amalga_xb.pak";
        if (std::filesystem::is_regular_file(p, ec)) {
            file.open(p, std::ios::binary);
            break;
        }
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
    }
    if (!file.is_open() && (disc = kernel::MountedDisc())) entry = disc->Find("data\\packs\\amalga_xb.pak");
    if (!file.is_open() && !entry) return out;
    auto read = [&](uint64_t at, uint32_t n) {
        Bytes b(n);
        if (entry) {
            if (disc->Read(*entry, at, b.data(), n) != n) b.clear();
        } else {
            file.clear(), file.seekg(std::streamoff(at)), file.read(reinterpret_cast<char*>(b.data()), n);
            if (uint32_t(file.gcount()) != n) b.clear();
        }
        return b;
    };
    const Bytes head = read(0, 0x38);
    const uint32_t n = U32(head, 4), first = U32(head, 0x18);
    if (!n || n > 5000) return out;
    const Bytes table = read(0x38, n * 80);
    for (uint32_t i = 0; i < n && !table.empty(); i++) {
        const char* name = reinterpret_cast<const char*>(table.data()) + i * 80 + 0x30;
        const std::string own(name, strnlen(name, 32));
        for (const char* want : kPacks)
            if (own == want) out[own] = read(uint64_t(first) + U32(table, i * 80 + 8), U32(table, i * 80 + 12));
    }
    return out;
}

// a picture of 256 colours: written out, with smaller copies of our own
Picture Colours(const Bytes& pack, uint32_t w, uint32_t h, size_t colours, size_t dots) {
    Picture p;
    if (!w || !h || w > 1024 || h > 1024 || (w & (w - 1)) || (h & (h - 1)) || colours + 1024 > pack.size() || dots + size_t(w) * h > pack.size()) return p;
    std::vector<uint32_t> px(size_t(w) * h);
    for (size_t i = 0; i < px.size(); i++) {  // red first in the file, blue first in memory
        const uint8_t* c = &pack[colours + pack[dots + i] * 4];
        px[i] = 0xFF000000 | uint32_t(c[0]) << 16 | uint32_t(c[1]) << 8 | c[2];
    }
    for (uint32_t x = w, y = h; p.levels < 15; p.levels++) {
        const size_t from = p.data.size();
        p.data.resize(from + size_t(x) * y * 4);
        for (uint32_t j = 0; j < y; j++)
            for (uint32_t i = 0; i < x; i++) {
                uint32_t at = 0, bit = 0;
                for (uint32_t k = 1; k < std::max(x, y); k <<= 1) {
                    if (k < x) at |= (i & k ? 1u : 0u) << bit++;
                    if (k < y) at |= (j & k ? 1u : 0u) << bit++;
                }
                std::memcpy(&p.data[from + at * 4], &px[size_t(j) * x + i], 4);
            }
        if (x == 1 && y == 1) { p.levels++; break; }
        const uint32_t x2 = std::max(1u, x / 2), y2 = std::max(1u, y / 2);
        std::vector<uint32_t> half(size_t(x2) * y2);
        for (uint32_t j = 0; j < y2; j++)
            for (uint32_t i = 0; i < x2; i++) {
                uint32_t c = 0;
                for (int s = 0; s < 32; s += 8) {
                    uint32_t sum = 0;
                    for (uint32_t k = 0; k < 4; k++) sum += px[size_t(std::min(y - 1, j * 2 + (k >> 1))) * x + std::min(x - 1, i * 2 + (k & 1))] >> s & 0xFF;
                    c |= (sum + 2) / 4 << s;
                }
                half[size_t(j) * x2 + i] = c;
            }
        px.swap(half), x = x2, y = y2;
    }
    p.w = w, p.h = h;
    return p;
}

Picture Read(const Bytes& pack, uint32_t name) {
    Picture p;
    const uint32_t base = U32(pack, 0x1C);
    for (size_t o = 0x30; o + 16 < base && o + 16 < pack.size(); o += 4) {
        if (U32(pack, o) != name || U32(pack, o + 4) != 6) continue;
        const size_t a = size_t(base) + U32(pack, o + 8);
        if (a + 128 > pack.size() || std::memcmp(&pack[a], "DDS ", 4)) continue;
        const uint32_t h = U32(pack, a + 12), w = U32(pack, a + 16), mips = std::max(1u, U32(pack, a + 28));
        if (!w || !h || w > 1024 || h > 1024 || (w & (w - 1)) || (h & (h - 1))) return p;
        if (!std::memcmp(&pack[a + 84], "DXT1", 4)) {
            size_t bytes = 0;
            uint32_t levels = 0;
            for (uint32_t x = w, y = h; levels < mips; levels++, x = std::max(1u, x / 2), y = std::max(1u, y / 2)) {
                const size_t more = size_t(std::max(1u, x / 4)) * std::max(1u, y / 4) * 8;
                if (a + 128 + bytes + more > pack.size()) break;
                bytes += more;
            }
            p.dxt = true, p.levels = std::min(levels, 15u);
            p.data.assign(pack.begin() + ptrdiff_t(a + 128), pack.begin() + ptrdiff_t(a + 128 + bytes));
        } else if (U32(pack, a + 88) == 8) return Colours(pack, w, h, a + 128, a + 128 + 1024);
        else return p;
        p.w = w, p.h = h;
        return p;
    }
    // one picture under several sets of colours: the names are in the file itself
    for (size_t a = 0; a + 256 < pack.size(); a += 4) {
        if (U32(pack, a) != 0x4D534444 || U32(pack, a + 4) != 0x7C) continue;
        const uint32_t h = U32(pack, a + 12), w = U32(pack, a + 16), n = U32(pack, a + 128) & 0xFFFF;
        const size_t d = a + ((128 + 8 + 32 * size_t(n) + 127) & ~size_t(127));
        for (uint32_t i = 0; i < n; i++)
            if (U32(pack, a + 136 + 32 * i) == name) return Colours(pack, w, h, d + i * 1024, d + n * 1024);
    }
    return p;
}
struct Section {
    uint32_t picture = 0;  // its name
    std::vector<Corner> v;
    std::vector<uint32_t> tri;
};
constexpr uint32_t kPlain = 0x0372147E, kBlend = 0x8C7BB8C7;

// a mesh by its name, its sections by number; empty ones where there is nothing to use
std::vector<Section> Sections(const Bytes& d, uint32_t name) {
    std::vector<Section> out;
    std::map<uint32_t, uint32_t> looks;  // the pictures of its file's materials
    for (size_t h = 0; h + 16 < d.size(); h += 4) {
        if (U32(d, h) != 0x4D584258 || U32(d, h + 4) != 0x1601) continue;
        const uint32_t n = U32(d, h + 8), dir = U32(d, h + 12);
        size_t mesh = 0;
        for (uint32_t i = 0; i < n && h + dir + i * 12 + 12 <= d.size(); i++) {
            const size_t at = h + U32(d, h + dir + i * 12 + 4);
            if (d[h + dir + i * 12 + 3] == 2 && U32(d, at) == name) mesh = at;
        }
        if (!mesh) continue;
        for (uint32_t i = 0; i < n; i++) {
            const size_t at = h + U32(d, h + dir + i * 12 + 4);
            if (d[h + dir + i * 12 + 3] == 1) looks[U32(d, at)] = U32(d, at + (U32(d, at + 4) == kPlain || U32(d, at + 4) == kBlend ? 0x1C : 0x60));
        }
        for (uint32_t i = 0; i < std::min(U32(d, mesh + 8), 64u); i++) {
            Section& s = out.emplace_back();
            const size_t at = h + U32(d, h + U32(d, mesh + 0xC) + i * 8 + 4), data = h + U32(d, at + 0x44), ix = h + U32(d, at + 0x30);
            const uint32_t kind = U32(d, at + 0x28), many = U32(d, at + 0x40), n_ix = U32(d, at + 0x2C), count = n_ix ? n_ix : many;
            if (U32(d, at + 0x50) != sizeof(Corner) || many > 60000 || data + many * sizeof(Corner) > d.size() || ix + n_ix * 2 > d.size()) continue;
            s.picture = looks[U32(d, at)];
            s.v.resize(many);
            std::memcpy(s.v.data(), &d[data], many * sizeof(Corner));
            auto add = [&](uint32_t a, uint32_t b, uint32_t c) {
                uint32_t t[3] = {a, b, c};
                for (uint32_t& k : t) {
                    if (n_ix) k = uint32_t(d[ix + k * 2] | d[ix + k * 2 + 1] << 8);
                    if (k >= many) return;
                }
                for (int k = 0; k < 3; k++)
                    if (!std::memcmp(&s.v[t[k]], &s.v[t[(k + 1) % 3]], 12)) return;  // joins two strips
                s.tri.insert(s.tri.end(), t, t + 3);
            };
            if (kind == 5) for (uint32_t k = 0; k + 2 < count; k += 3) add(k, k + 1, k + 2);
            if (kind == 6) for (uint32_t k = 0; k + 2 < count; k++) k & 1 ? add(k, k + 2, k + 1) : add(k, k + 1, k + 2);
            if (kind == 8) for (uint32_t k = 0; k + 3 < count; k += 4) add(k, k + 1, k + 2), add(k, k + 2, k + 3);
        }
        break;
    }
    return out;
}

// the triangles of a section whose connected part is within the box: corners at the same place, to the centimetre, are one
std::vector<uint32_t> Chosen(const Section& s, uint32_t bit, const Take& t) {
    std::vector<uint32_t> up(s.v.size()), out;
    std::map<std::array<int, 3>, uint32_t> places;
    for (uint32_t i = 0; i < up.size(); i++) up[i] = places.try_emplace({int(std::lround(s.v[i].x * 100)), int(std::lround(s.v[i].y * 100)), int(std::lround(s.v[i].z * 100))}, i).first->second;
    auto top = [&](uint32_t i) {
        while (up[i] != i) i = up[i] = up[up[i]];
        return i;
    };
    for (size_t k = 0; k < s.tri.size(); k += 3) up[top(s.tri[k + 1])] = top(s.tri[k]), up[top(s.tri[k + 2])] = top(s.tri[k]);
    std::map<uint32_t, std::array<float, 6>> reach;
    for (uint32_t i : s.tri) {
        auto& r = reach.try_emplace(top(i), std::array<float, 6>{1e9f, 1e9f, 1e9f, -1e9f, -1e9f, -1e9f}).first->second;
        for (size_t a = 0; a < 3; a++) r[a] = std::min(r[a], (&s.v[i].x)[a]), r[a + 3] = std::max(r[a + 3], (&s.v[i].x)[a]);
    }
    for (size_t k = 0; k < s.tri.size(); k += 3) {
        const auto& r = reach[top(s.tri[k])];
        bool in = false;
        for (int b = t.box; b < t.box + t.boxes && !in; b++) {
            in = kWithin[b].sections >> bit & 1;
            for (size_t a = 0; a < 3; a++) in = in && r[a] >= kWithin[b].box[a] - 0.001f && r[a + 3] <= kWithin[b].box[a + 3] + 0.001f;
        }
        if (in) out.insert(out.end(), &s.tri[k], &s.tri[k] + 3);
    }
    return out;
}

// ---- the rooms' things

struct Builder {
    std::map<std::tuple<int, uint32_t>, int> pictures;  // pack, name: which
    std::map<std::string, Bytes> packs = Packs();
    int Which(int pack, uint32_t name) {
        const auto [it, fresh] = pictures.try_emplace({pack, name}, int(g_pictures.size()));
        if (fresh) {
            g_pictures.push_back(Read(packs[kPacks[pack]], name));
            if (g_pictures.back().data.empty()) {
                LOGE("furniture: no picture %08X in %s", name, kPacks[pack]);
                g_pictures.back() = {4, 4, 1, true, {0x18, 0xC6, 0x18, 0xC6, 0, 0, 0, 0}, 0, 0};  // grey
            }
        }
        return it->second;
    }
    Part& Of(int floor, int picture, bool blend) {
        for (Part& p : g_floors[floor].parts)
            if (p.picture == picture && p.blend == blend) return p;
        return g_floors[floor].parts.emplace_back(Part{picture, blend, {}, {}});
    }
};

struct Look {  // corners in the plan (u, y, v), three a triangle, to be lit together
    std::vector<Corner> v;
};
void Add(Part& to, const Look& l, int floor, const float* tint, bool shines) {
    const size_t n = l.v.size();
    std::vector<std::array<float, 3>> face(n / 3);
    std::map<std::array<int, 3>, std::vector<uint32_t>> places;
    std::vector<const std::vector<uint32_t>*> same(n);
    auto key = [&](const Corner& c) { return std::array<int, 3>{int(std::lround(c.x * 200)), int(std::lround(c.y * 200)), int(std::lround(c.z * 200))}; };
    for (size_t t = 0; t < n / 3; t++) {
        const Corner *a = &l.v[t * 3], *b = a + 1, *c = a + 2;
        const float e[3] = {b->x - a->x, b->y - a->y, b->z - a->z}, f[3] = {c->x - a->x, c->y - a->y, c->z - a->z};
        face[t] = {e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
        for (uint32_t k = 0; k < 3; k++) places[key(a[k])].push_back(uint32_t(t));
    }
    auto unit = [](std::array<float, 3> x) {
        const float s = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]) + 1e-9f;
        return std::array<float, 3>{x[0] / s, x[1] / s, x[2] / s};
    };
    std::map<std::array<int, 6>, std::array<float, 2>> known;
    for (size_t i = 0; i < n; i++) {
        const Corner& c = l.v[i];
        const auto own = unit(face[i / 3]);
        std::array<float, 3> sum{};
        for (uint32_t t : places[key(c)]) {  // round where its faces nearly are one
            const auto o = unit(face[t]);
            if (o[0] * own[0] + o[1] * own[1] + o[2] * own[2] < 0.6f) continue;
            for (size_t a = 0; a < 3; a++) sum[a] += face[t][a];
        }
        const auto m = unit(sum);
        const std::array<int, 6> spot{int(std::lround(c.x * 20)), int(std::lround(c.y * 20)), int(std::lround(c.z * 20)), int(std::lround(m[0] * 5)), int(std::lround(m[1] * 5)), int(std::lround(m[2] * 5))};
        const auto [it, fresh] = known.try_emplace(spot);
        if (fresh && !shines) {
            const float at[3] = {c.x, c.y, c.z};
            HouseLight(at, m.data(), floor == 2, &it->second[0], &it->second[1]);
        }
        to.v.push_back({kX - c.x, c.y, c.z + kZ, c.u, c.v, 0xFFFFFFFF});
        to.lit.push_back({{tint[0], tint[1], tint[2]}, it->second[0], it->second[1], shines});
    }
}

uint32_t SectionOf(uint8_t* base, uint32_t mesh, uint32_t i) { return X86_MEM32(X86_MEM32(mesh + 0xC) + i * 8 + 4); }

void MakePictures(uint8_t* base, uint32_t like) {  // like: a picture of the game's in memory
    size_t bytes = 0;
    for (const Picture& p : g_pictures) bytes += (p.data.size() + 127) & ~size_t(127);
    uint32_t data = mem::AllocContiguousHost(uint32_t(bytes), 0x1000), block = mem::AllocSystem(uint32_t(g_pictures.size()) * 0xA0, 16);
    if (!data || !block) return;
    for (Picture& p : g_pictures) {
        std::memcpy(X86_HOST(data), p.data.data(), p.data.size());
        const uint32_t from = X86_MEM32(like + 0x30);
        std::memset(X86_HOST(block), 0, 0xA0);
        std::memcpy(X86_HOST(block), X86_HOST(from), 0x14);
        auto log2 = [](uint32_t v) {
            uint32_t l = 0;
            while (v >> (l + 1)) l++;
            return l;
        };
        X86_MEM32(block + 4) = mem::PhysicalFromVirtual(data);
        X86_MEM32(block + 12) = (X86_MEM32(from + 12) & 0xFF) | (p.dxt ? 0x0Cu : 0x06u) << 8 | p.levels << 16 | log2(p.w) << 20 | log2(p.h) << 24;
        X86_MEM32(block + 16) = 0;
        std::memcpy(X86_HOST(block + 0x20), X86_HOST(like), 0x74);
        X86_MEM32(block + 0x30) = p.w;
        X86_MEM32(block + 0x34) = p.h;
        X86_MEM32(block + 0x50) = block;
        gpu::MarkDirty(block);
        p.header = block, p.texture = block + 0x20;
        data += uint32_t((p.data.size() + 127) & ~size_t(127)), block += 0xA0;
        p.data.clear(), p.data.shrink_to_fit();
    }
}

}  // namespace

// on house.cpp's thread, after the rooms are cut: reads, places and lights it all
void FurnitureMake() {
    const auto start = std::chrono::steady_clock::now();
    Builder b;
    if (b.packs.empty()) {
        LOGE("furniture: the game's packs cannot be read, the house stays empty");
        return;
    }
    std::vector<int> shown;
    for (const Shown& s : kShown) shown.push_back(b.Which(s.pack, s.name));
    std::map<std::pair<int, uint32_t>, std::vector<Section>> meshes;
    std::vector<std::vector<std::vector<uint32_t>>> chosen;  // of each take, of each section
    for (const Take& t : kTakes) {
        const auto [it, fresh] = meshes.try_emplace({t.pack, t.mesh});
        if (fresh) it->second = Sections(b.packs[kPacks[t.pack]], t.mesh);
        auto& c = chosen.emplace_back();
        size_t n = 0;
        for (uint32_t i = 0; i < it->second.size(); i++) c.push_back(Chosen(it->second[i], i, t)), n += c.back().size();
        if (!n) LOGE("furniture: nothing of %08X in %s", t.mesh, kPacks[t.pack]);
    }
    for (const Placed& p : kPlaced) {
        const Take& t = kTakes[p.take];
        const auto& sections = meshes[{t.pack, t.mesh}];
        const float a0 = p.first * 3.14159265f / 180, a1 = p.turn * 3.14159265f / 180, c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
        for (size_t i = 0; i < sections.size(); i++) {
            const auto& tri = chosen[size_t(p.take)][i];
            if (tri.empty()) continue;
            Look l;
            for (uint32_t k : tri) {
                Corner c = sections[i].v[k];
                const float x = p.middle[0] - c.x, z = c.z - p.middle[2], x0 = (x * c0 - z * s0) * p.size[0], z0 = (x * s0 + z * c0) * p.size[2];
                c.y = (c.y - p.middle[1]) * p.size[1] + p.at[1];
                c.x = x0 * c1 - z0 * s1 + p.at[0], c.z = x0 * s1 + z0 * c1 + p.at[2];
                c.u *= p.uv, c.v *= p.uv;
                l.v.push_back(c);
            }
            const bool other = t.other == int(i), blend = other && std::strcmp(kPacks[kShown[t.shown].pack], "CITY_ARENA") == 0;
            Add(b.Of(p.floor, other ? shown[size_t(t.shown)] : b.Which(t.pack, sections[i].picture), blend), l, p.floor, p.tint, p.glow != 0);
        }
    }
    std::map<std::tuple<int, int, int, std::array<int, 3>>, Look> flat;  // lit together where they are alike
    for (const Flat& f : kFlat) {
        Look& l = flat[{f.floor, f.shown, f.glow, {int(f.tint[0] * 100), int(f.tint[1] * 100), int(f.tint[2] * 100)}}];
        for (int k : {0, 1, 2, 0, 2, 3}) l.v.push_back({f.p[k][0], f.p[k][2], f.p[k][1], f.uv[k][0], f.uv[k][1], 0});
        if (const size_t n = l.v.size(); !std::memcmp(&l.v[n - 2], &l.v[n - 1], 12)) l.v.resize(n - 3);
    }
    for (const auto& [k, l] : flat) {
        const float tint[3] = {float(std::get<3>(k)[0]) / 100, float(std::get<3>(k)[1]) / 100, float(std::get<3>(k)[2]) / 100};
        Add(b.Of(std::get<0>(k), shown[size_t(std::get<1>(k))], false), l, std::get<0>(k), tint, std::get<2>(k) != 0);
    }
    // the dark under things: full in the middle, nothing at the rim
    const int white = shown[size_t(std::find_if(std::begin(kShown), std::end(kShown), [](const Shown& s) { return s.name == 0x96B03C9D; }) - std::begin(kShown))];
    for (const Shade& s : kShades) {
        Part& to = b.Of(s.floor, white, true);
        const float in = std::min({0.1f, (s.u1 - s.u0) / 4, (s.v1 - s.v0) / 4});
        const float u[4] = {s.u0 - s.soft, s.u0 + in, s.u1 - in, s.u1 + s.soft}, v[4] = {s.v0 - s.soft, s.v0 + in, s.v1 - in, s.v1 + s.soft};
        for (int i = 0; i < 9; i++) {
            const int x = i % 3, y = i / 3;
            int q[4][2] = {{x, y}, {x, y + 1}, {x + 1, y + 1}, {x + 1, y}};
            if ((x == 0 && y == 0) || (x == 2 && y == 2)) std::rotate(q, q + 1, q + 4);  // parted so that the corner is round
            for (int k : {0, 1, 2, 0, 2, 3}) {
                const bool full = q[k][0] % 3 && q[k][1] % 3;
                to.v.push_back({kX - u[q[k][0]], s.y, v[q[k][1]] + kZ, 0.5f, 0.5f, 0});
                to.lit.push_back({{-1, 0, 0}, full ? s.dark : 0, 0, false});  // red below 0: a shade
            }
        }
    }
    size_t n = 0, parts = 0;
    for (Floor& f : g_floors)
        for (Part& p : f.parts) {
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (const Corner& c : p.v)
                for (int i = 0; i < 3; i++) lo[i] = std::min(lo[i], (&c.x)[i]), hi[i] = std::max(hi[i], (&c.x)[i]);
            for (int i = 0; i < 3; i++) p.ball[i] = (lo[i] + hi[i]) / 2;
            p.ball[3] = 1, p.ball[4] = std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]) / 2 + 0.05f;
            n += p.v.size(), parts++;
        }
    LOGI("furniture: %zu triangles in %zu parts, %zu pictures, %lld ms", n / 3, parts, g_pictures.size(),
         (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

// a floor's furniture: 0 the ground floor, 1 the upper one, 2 the cellar. plain, blended: meshes of the game's whose first section has
// a material of the one kind and of the other
void FurnitureDraw(X86Context& ctx, uint8_t* base, int which, int time, uint32_t plain, uint32_t blended) {
    Floor& f = g_floors[which];
    if (f.parts.empty() || !plain || !blended) return;
    const uint32_t from[2] = {SectionOf(base, plain, 0), SectionOf(base, blended, 0)}, look[2] = {X86_MEM32(from[0] + 4), X86_MEM32(from[1] + 4)};  // +0 the material's name
    if (!look[0] || !look[1]) return;
    if (!g_pictures[0].texture) {
        const uint32_t like = X86_MEM32(look[0] + 0x20);  // +0x1C its name
        if (!like || !X86_MEM32(like + 0x30)) return;
        MakePictures(base, like);
        if (!g_pictures[0].texture) return;
    }
    const uint32_t n = uint32_t(f.parts.size()), first = 0x40 + ((n * 8 + 63) & ~63u);
    if (!f.mesh) {
        size_t bytes = 0;
        for (const Part& p : f.parts) bytes += (p.v.size() * sizeof(Corner) + 63) & ~size_t(63);
        uint32_t data = mem::AllocContiguousHost(uint32_t(bytes), 64);
        const uint32_t mesh = data ? mem::AllocSystem(first + n * 0x100, 64) : 0;
        if (!mesh) return;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (uint32_t i = 0; i < n; i++) {
            Part& p = f.parts[i];
            p.at = mesh + first + i * 0x100, p.data = data, p.material = p.at + 0xC0;
            data += uint32_t((p.v.size() * sizeof(Corner) + 63) & ~size_t(63));
            X86_MEM32(mesh + 0x40 + i * 8 + 4) = p.at;
            X86_MEM32(p.at + 0x80) = 1;  // a vertex buffer: one reference, where it is
            X86_MEM32(p.at + 0x84) = p.data & 0x7FFFFFFF;
            for (const Corner& c : p.v)
                for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], (&c.x)[k]), hi[k] = std::max(hi[k], (&c.x)[k]);
        }
        const float ball[5] = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2, 1, std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]) / 2};
        std::memcpy(X86_HOST(mesh + 0x20), ball, sizeof ball);
        X86_MEM32(mesh + 8) = n;
        X86_MEM32(mesh + 0xC) = mesh + 0x40;
        f.mesh = mesh;
    }
    for (Part& p : f.parts) {
        const uint32_t at = p.at, count = uint32_t(p.v.size());
        if (f.painted != time) {
            for (size_t i = 0; i < p.v.size(); i++) {
                const Lit& l = p.lit[i];
                p.v[i].c = l.tint[0] < 0 ? uint32_t(l.sky * 255) << 24 : HouseColour(l.tint, l.sky, l.lamp, l.shines, time);
            }
            std::memcpy(X86_HOST(p.data), p.v.data(), count * sizeof(Corner));
        }
        std::memcpy(X86_HOST(at), X86_HOST(from[p.blend]), 0x60);
        std::memcpy(X86_HOST(p.material), X86_HOST(look[p.blend]), 0x40);
        X86_MEM32(p.material + 0x20) = g_pictures[size_t(p.picture)].texture;
        X86_MEM32(at + 4) = p.material;
        std::memcpy(X86_HOST(at + 0x10), p.ball, sizeof p.ball);
        X86_MEM32(at + 0x28) = 5;  // triangles, in order
        X86_MEM32(at + 0x2C) = X86_MEM32(at + 0x30) = 0;
        X86_MEM32(at + 0x40) = count;
        X86_MEM32(at + 0x44) = p.data;
        X86_MEM32(at + 0x48) = count * uint32_t(sizeof(Corner));
        X86_MEM32(at + 0x4C) = at + 0x80;
        X86_MEM32(at + 0x50) = sizeof(Corner);
        X86_MEM32(at + 0x5C) = 0;
    }
    f.painted = time;
    constexpr float kHere[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    AddMesh(ctx, base, f.mesh, kHere);
}

#endif
