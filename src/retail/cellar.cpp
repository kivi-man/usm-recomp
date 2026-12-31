// The room under Peter's house, made while the game runs out of the game's own basement (district 1008, FM_INT_C), which stays
// where it is, some metres deeper, for the story's cut scenes. Its meshes are read once from the game's memory: every connected
// part is moved, turned, copied or left out as cellar_plan.inl says (tools/cellar_plan.py), the doorway and the stair's
// opening are cut out, and the rest is drawn from vertex buffers of our own in the game's materials.
// In the same way Peter's room on the upper floor is a raised copy of district 1006, FM_INT_A (tools/bedroom_plan.py).
// The lawn is one flat sheet that goes on under the house, through the room just below its ceiling: while the room can be
// seen, a copy of those few triangles with a hole is drawn instead.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <span>
#include <thread>
#include <vector>

#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"

#ifdef _WIN32

void AddMesh(X86Context& ctx, uint8_t* base, uint32_t mesh, const float* place);  // house.cpp

namespace {

struct Move {
    uint32_t mesh;
    float box[6];
    int stays;  // 0: left out
    float turn, by[3];
};
struct Copied {
    uint32_t mesh;
    float box[6], by[3], seen[6];
};
struct Cut {
    float box[6];
};
struct Layout {  // how a room is made out of the game's
    float shift[3], clip[6];
    std::span<const Move> moves;
    std::span<const Copied> copies;
    std::span<const Cut> cuts;
    std::span<const std::array<float, 3>> lamps;  // more of them than the game's room has
};
#include "cellar_plan.inl"

constexpr float kX = -1271.10f, kZ = -793.64f;  // the plan's corner in the city: x = kX - u, z = v + kZ
constexpr uint32_t kLawn = 0xF5E1F518, kLawnSection = 2;
constexpr float kHole[6] = {5.6f, 0.04f, 0, 18.9f, 9.6f, 0.5f};

struct Corner {
    float x, y, z, u, v;
    uint32_t c;
};
struct Point {
    float p[3], t[2], c[4];  // u, v, y of the plan; texture coordinates; colour
};
struct Source {  // a section of the game's
    uint32_t mesh, section, material;
    std::vector<Corner> v;
    std::vector<uint32_t> tri;
    bool plain;  // of the kind that takes its light from its corners, not one to be seen through
};
struct Part {  // one of ours: all that has the same material
    uint32_t mesh = 0, section = 0;
    std::vector<Corner> v;
    float ball[5] = {};
    bool plain = false;
};
struct Made {  // a mesh of the game's kind
    std::vector<Part> parts;
    uint32_t mesh = 0;
    std::vector<uint32_t> at, data;
};

struct Room {
    const Layout& plan;
    uint32_t first, last;                  // the names of the district's meshes
    std::vector<Source> source;
    Made made;
    std::atomic<int> state{0};             // 1 being made, 2 there, 3 none
    std::map<uint32_t, uint32_t> where;    // the meshes by name, while the district is loaded
    int time = 0;                          // of the day, the light its corners have now
    uint32_t At(uint32_t id) const {
        const auto it = where.find(id);
        return it == where.end() ? 0 : it->second;
    }
};
Room g_cellar{kCellar, 0xDAEC0000, 0xDAECFFFF}, g_bedroom{kBedroom, 0xDAC8487F, 0xDAC8487F};
Made g_lawn;
uint32_t g_lawn_at = 0;                    // the lawn's mesh, once the game has drawn it
uint32_t g_lawns = 0;                      // how often it went

uint32_t SectionOf(uint8_t* base, uint32_t mesh, uint32_t i) { return X86_MEM32(X86_MEM32(mesh + 0xC) + i * 8 + 4); }

bool Read(uint8_t* base, uint32_t mesh, uint32_t section, Source& s) {
    const uint32_t at = SectionOf(base, mesh, section), kind = X86_MEM32(at + 0x28), n = X86_MEM32(at + 0x2C), ix = X86_MEM32(at + 0x30);
    const uint32_t many = X86_MEM32(at + 0x40), data = X86_MEM32(at + 0x44);
    if (X86_MEM32(at + 0x50) != sizeof(Corner) || !data || many > 20000 || n > 60000) return false;
    s = {X86_MEM32(mesh), section, X86_MEM32(at), {}, {}, X86_MEM32(at + 4) && X86_MEM32(X86_MEM32(at + 4) + 0x10) == 7};
    s.v.resize(many);
    std::memcpy(s.v.data(), X86_HOST(data), many * sizeof(Corner));
    const uint32_t count = n ? n : many;
    auto index = [&](uint32_t i) { return n ? uint32_t(X86_MEM16(ix + i * 2)) : i; };
    auto add = [&](uint32_t a, uint32_t b, uint32_t c) {
        const uint32_t t[3] = {index(a), index(b), index(c)};
        if (t[0] >= many || t[1] >= many || t[2] >= many) return;
        for (int i = 0; i < 3; i++)
            if (!std::memcmp(&s.v[t[i]], &s.v[t[(i + 1) % 3]], 12)) return;  // joins two strips
        s.tri.insert(s.tri.end(), t, t + 3);
    };
    if (kind == 5) for (uint32_t i = 0; i + 2 < count; i += 3) add(i, i + 1, i + 2);
    else if (kind == 6) for (uint32_t i = 0; i + 2 < count; i++) i & 1 ? add(i, i + 2, i + 1) : add(i, i + 1, i + 2);
    else if (kind == 8) for (uint32_t i = 0; i + 3 < count; i += 4) add(i, i + 1, i + 2), add(i, i + 2, i + 3);
    else return false;
    return true;
}

using Poly = std::vector<Point>;
Point Between(const Point& a, const Point& b, float t) {
    Point r;
    const float *x = a.p, *y = b.p;
    for (int i = 0; i < 9; i++) r.p[i] = x[i] + (y[i] - x[i]) * t;
    return r;
}
static_assert(sizeof(Point) == 36);
// a flat piece parted by a plane: what is on the far side of it goes to out
Poly Split(const Poly& poly, int axis, float side, float at, Poly* out) {
    Poly in;
    for (size_t i = 0; i < poly.size(); i++) {
        const Point &p = poly[(i + poly.size() - 1) % poly.size()], &q = poly[i];
        const float dp = side * (p.p[axis] - at), dq = side * (q.p[axis] - at);
        if ((dp < 0) != (dq < 0)) {
            const Point m = Between(p, q, dp / (dp - dq));
            in.push_back(m);
            if (out) out->push_back(m);
        }
        if (dq >= 0) in.push_back(q);
        else if (out) out->push_back(q);
    }
    if (in.size() < 3) in.clear();
    return in;
}
Poly Within(Poly poly, const float* box) {
    for (int a = 0; a < 3 && !poly.empty(); a++) poly = Split(Split(poly, a, 1, box[a], nullptr), a, -1, box[a + 3], nullptr);
    return poly;
}
void Without(Poly poly, const float* box, std::vector<Poly>& out) {
    if (Within(poly, box).empty()) return out.push_back(poly);
    for (int a = 0; a < 3 && !poly.empty(); a++)
        for (int s = 0; s < 2 && !poly.empty(); s++) {
            Poly rest;
            poly = Split(poly, a, s ? -1.0f : 1.0f, box[a + s * 3], &rest);
            if (rest.size() > 2) out.push_back(rest);
        }
}

Point Of(const Corner& c, const float* shift) {
    Point p{{kX - c.x + shift[0], c.z - kZ + shift[1], c.y + shift[2]}, {c.u, c.v}, {}};
    for (int i = 0; i < 4; i++) p.c[i] = float(c.c >> (i * 8) & 0xFF);
    return p;
}
void Emit(std::vector<Corner>& to, const Poly& p) {
    auto corner = [](const Point& q) {
        uint32_t c = 0;
        for (int i = 0; i < 4; i++) c |= uint32_t(std::clamp(q.c[i] + 0.5f, 0.0f, 255.0f)) << (i * 8);
        return Corner{kX - q.p[0], q.p[2], q.p[1] + kZ, q.t[0], q.t[1], c};
    };
    for (size_t i = 1; i + 1 < p.size(); i++)
        for (size_t k : {size_t(0), i, i + 1}) to.push_back(corner(p[k]));
}
void Ball(Part& p) {
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (const Corner& c : p.v)
        for (int i = 0; i < 3; i++) lo[i] = std::min(lo[i], (&c.x)[i]), hi[i] = std::max(hi[i], (&c.x)[i]);
    for (int i = 0; i < 3; i++) p.ball[i] = (lo[i] + hi[i]) / 2;
    p.ball[3] = 1, p.ball[4] = std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]) / 2 + 0.05f;
}

// the light of the lamps that hang there only in ours, added to what the game painted on the corners
void Shine(Part& part, std::span<const std::array<float, 3>> lamps) {
    for (size_t t = 0; t + 2 < part.v.size(); t += 3) {
        const Corner *a = &part.v[t], *b = a + 1, *c = a + 2;
        const float e[3] = {b->x - a->x, b->y - a->y, b->z - a->z}, f[3] = {c->x - a->x, c->y - a->y, c->z - a->z};
        float n[3] = {e[2] * f[1] - e[1] * f[2], e[0] * f[2] - e[2] * f[0], e[1] * f[0] - e[0] * f[1]};  // towards who sees it
        const float l = std::hypot(n[0], n[1], n[2]) + 1e-9f;
        for (size_t k = t; k < t + 3; k++) {
            Corner& q = part.v[k];
            float more = 0;
            for (const auto& lamp : lamps) {
                const float d[3] = {kX - lamp[0] - q.x, lamp[2] - q.y, lamp[1] + kZ - q.z}, r = std::max(0.4f, std::hypot(d[0], d[1], d[2]));
                const float facing = std::max(0.0f, (n[0] * d[0] + n[1] * d[1] + n[2] * d[2]) / (l * r));
                more += (0.13f + 0.48f * facing) / (1 + 0.28f * r * r);
            }
            uint32_t to = q.c & 0xFF000000;
            constexpr float kHue[3] = {0.92f, 1, 0.97f};
            for (int i = 0; i < 3; i++) to |= uint32_t(std::min(255.0f, float(q.c >> (16 - i * 8) & 0xFF) + 255 * std::min(more, 0.6f) * kHue[i])) << (16 - i * 8);
            q.c = to;
        }
    }
}

void Make(Room* room) {
    const Layout& plan = room->plan;
    std::vector<Part>& parts = room->made.parts;
    std::map<uint32_t, size_t> of;  // material: its part
    for (const Source& s : room->source) {
        auto [it, fresh] = of.try_emplace(s.material, parts.size());
        if (fresh) parts.push_back({s.mesh, s.section, {}, {}, s.plain});
        std::vector<Corner>& to = parts[it->second].v;
        std::vector<Point> at(s.v.size());
        for (size_t i = 0; i < at.size(); i++) at[i] = Of(s.v[i], plan.shift);
        // connected parts: corners at the same place, to the centimetre, are one
        std::vector<uint32_t> up(at.size());
        std::map<std::array<int, 3>, uint32_t> places;
        for (uint32_t i = 0; i < up.size(); i++) up[i] = places.try_emplace({int(std::lround(at[i].p[0] * 100)), int(std::lround(at[i].p[1] * 100)), int(std::lround(at[i].p[2] * 100))}, i).first->second;
        auto top = [&](uint32_t i) {
            while (up[i] != i) i = up[i] = up[up[i]];
            return i;
        };
        for (size_t t = 0; t < s.tri.size(); t += 3) up[top(s.tri[t + 1])] = top(s.tri[t]), up[top(s.tri[t + 2])] = top(s.tri[t]);
        struct Reach {
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        };
        std::map<uint32_t, Reach> reach;
        for (uint32_t i : s.tri) {
            Reach& r = reach[top(i)];
            for (int a = 0; a < 3; a++) r.lo[a] = std::min(r.lo[a], at[i].p[a]), r.hi[a] = std::max(r.hi[a], at[i].p[a]);
        }
        auto put = [&](Poly p, const float* seen) {
            p = Within(p, seen);
            if (p.empty()) return;
            std::vector<Poly> now{p}, next;
            for (const Cut& cut : plan.cuts) {
                next.clear();
                for (const Poly& q : now) Without(q, cut.box, next);
                now.swap(next);
            }
            for (const Poly& q : now) Emit(to, q);
        };
        for (size_t t = 0; t < s.tri.size(); t += 3) {
            const Reach& r = reach[top(s.tri[t])];
            auto fits = [&](uint32_t mesh, const float* box) {
                if (mesh && mesh != s.mesh) return false;
                for (int a = 0; a < 3; a++)
                    if (r.lo[a] < box[a] - 0.02f || r.hi[a] > box[a + 3] + 0.02f) return false;
                return true;
            };
            const Poly p{at[s.tri[t]], at[s.tri[t + 1]], at[s.tri[t + 2]]};
            Poly q = p;
            for (const Move& m : plan.moves) {
                if (!fits(m.mesh, m.box)) continue;
                if (!m.stays) q.clear();
                const float turn = m.turn * 3.14159265f / 180, c = std::cos(turn), n = std::sin(turn);
                for (Point& k : q) {
                    const float u = k.p[0], v = k.p[1];
                    k.p[0] = c * u - n * v + m.by[0], k.p[1] = n * u + c * v + m.by[1], k.p[2] += m.by[2];
                }
                break;
            }
            if (!q.empty()) put(q, plan.clip);
            for (const Copied& m : plan.copies) {
                if (!fits(m.mesh, m.box)) continue;
                q = p;
                for (Point& k : q)
                    for (int a = 0; a < 3; a++) k.p[a] += m.by[a];
                put(q, m.seen);
            }
        }
    }
    std::erase_if(parts, [](const Part& p) { return p.v.empty(); });
    size_t n = 0;
    for (Part& p : parts) {
        if (p.plain && !plan.lamps.empty()) Shine(p, plan.lamps);
        Ball(p), n += p.v.size();
    }
    LOGI("cellar: %08X: %zu corners in %zu parts", room->first, n, parts.size());
    room->source.clear(), room->source.shrink_to_fit();
    room->state = n ? 2 : 3;
}

// where: the address of a part's mesh now. False while one is missing
template <class F> bool Send(uint8_t* base, Made& m, F where) {
    for (const Part& p : m.parts)
        if (!where(p.mesh)) return false;
    const uint32_t n = uint32_t(m.parts.size()), first = 0x40 + ((n * 8 + 63) & ~63u);
    if (!m.mesh) {
        m.at.assign(n, 0), m.data.assign(n, 0);
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t bytes = uint32_t(m.parts[i].v.size() * sizeof(Corner));
            if (!m.data[i]) m.data[i] = mem::AllocContiguousHost(bytes, 64);
            if (!m.data[i]) return false;
            std::memcpy(X86_HOST(m.data[i]), m.parts[i].v.data(), bytes);
        }
        m.mesh = mem::AllocSystem(first + n * 0xB0, 64);
        Part all;
        for (const Part& p : m.parts) all.v.insert(all.v.end(), p.v.begin(), p.v.end());
        Ball(all);
        std::memcpy(X86_HOST(m.mesh + 0x20), all.ball, sizeof all.ball);
        X86_MEM32(m.mesh + 8) = n;
        X86_MEM32(m.mesh + 0xC) = m.mesh + 0x40;
        for (uint32_t i = 0; i < n; i++) {
            m.at[i] = m.mesh + first + i * 0xB0;
            X86_MEM32(m.mesh + 0x40 + i * 8 + 4) = m.at[i];
            X86_MEM32(m.at[i] + 0x80) = 1;  // a vertex buffer: one reference, where it is
            X86_MEM32(m.at[i] + 0x84) = m.data[i] & 0x7FFFFFFF;
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t at = m.at[i], count = uint32_t(m.parts[i].v.size());
        std::memcpy(X86_HOST(at), X86_HOST(SectionOf(base, where(m.parts[i].mesh), m.parts[i].section)), 0x60);
        std::memcpy(X86_HOST(at + 0x10), m.parts[i].ball, sizeof m.parts[i].ball);
        X86_MEM32(at + 0x28) = 5;  // triangles, in order
        X86_MEM32(at + 0x2C) = X86_MEM32(at + 0x30) = 0;
        X86_MEM32(at + 0x40) = count;
        X86_MEM32(at + 0x44) = m.data[i];
        X86_MEM32(at + 0x48) = count * uint32_t(sizeof(Corner));
        X86_MEM32(at + 0x4C) = at + 0x80;
        X86_MEM32(at + 0x50) = sizeof(Corner);
        X86_MEM32(at + 0x5C) = 0;
    }
    return true;
}

// the lawn's own triangles over the room out of the strip or back into it; true while they are out
bool Hole(uint8_t* base, bool open) {
    static uint32_t whose = 0, from = 0, till = 0, lawns = 0;
    static std::vector<uint16_t> was;
    static bool out = false;
    if (!g_lawn_at || X86_MEM32(g_lawn_at) != kLawn) return false;
    const uint32_t at = SectionOf(base, g_lawn_at, kLawnSection), ix = X86_MEM32(at + 0x30), n = X86_MEM32(at + 0x2C), data = X86_MEM32(at + 0x44);
    if (whose != ix || lawns != g_lawns) {  // loaded anew, perhaps to the same place
        whose = 0, out = false, lawns = g_lawns;
        if (X86_MEM32(at + 0x28) != 6 || !ix || n > 60000) return false;
        Source s;
        if (!Read(base, g_lawn_at, kLawnSection, s)) return false;
        constexpr float kStill[3] = {0, 0, 0};
        Part part{kLawn, kLawnSection, {}, {}};
        from = ~0u, till = 0;
        for (uint32_t i = 0; i + 2 < n; i++) {
            Corner t[3];
            for (uint32_t k = 0; k < 3; k++) std::memcpy(&t[k], X86_HOST(data + X86_MEM16(ix + (i + k) * 2) * sizeof(Corner)), sizeof(Corner));
            if (!std::memcmp(&t[0], &t[1], 12) || !std::memcmp(&t[1], &t[2], 12) || !std::memcmp(&t[0], &t[2], 12)) continue;
            if (i & 1) std::swap(t[1], t[2]);
            const Poly p{Of(t[0], kStill), Of(t[1], kStill), Of(t[2], kStill)};
            if (Within(p, kHole).empty()) continue;
            from = std::min(from, i), till = std::max(till, i);
        }
        if (from >= till || till - from < 3) {
            LOG_FIRST(3, "cellar: no lawn over the room");
            return false;
        }
        // all between the first and the last go: strips have no other way
        for (uint32_t i = from; i <= till; i++) {
            Corner t[3];
            for (uint32_t k = 0; k < 3; k++) std::memcpy(&t[k], X86_HOST(data + X86_MEM16(ix + (i + k) * 2) * sizeof(Corner)), sizeof(Corner));
            if (!std::memcmp(&t[0], &t[1], 12) || !std::memcmp(&t[1], &t[2], 12) || !std::memcmp(&t[0], &t[2], 12)) continue;
            if (i & 1) std::swap(t[1], t[2]);
            std::vector<Poly> rest;
            Without({Of(t[0], kStill), Of(t[1], kStill), Of(t[2], kStill)}, kHole, rest);
            for (const Poly& p : rest) Emit(part.v, p);
        }
        Ball(part);
        if (g_lawn.parts.empty()) {
            g_lawn.parts.push_back(part);
            LOGI("cellar: the lawn's triangles %u to %u, %zu corners of ours", from, till, part.v.size());
        }
        was.resize(till - from + 3);
        std::memcpy(was.data(), X86_HOST(ix + from * 2), was.size() * 2);
        whose = ix;
    }
    if (open != out) {
        out = open;
        for (uint32_t i = 2; i + 2 < was.size(); i++) X86_MEM16(ix + (from + i) * 2) = !open ? was[i] : i + 3 < was.size() ? was[1] : was[was.size() - 2];
    }
    return out;
}

}  // namespace

// house.cpp, for each mesh the game puts into a scene
void CellarMesh(uint32_t id, uint32_t mesh) {
    if (id == kLawn) g_lawn_at = mesh;
}
void CellarGone() { g_cellar.where.clear(); }
void BedroomGone() { g_bedroom.where.clear(); }
void LawnGone() { g_lawn_at = 0, g_lawns++; }

// while the district (region) is loaded: its meshes are a list at +0x28, from +4 to +8
static void Find(uint8_t* base, uint32_t region, Room& room) {
    if (!room.where.empty()) return;
    const uint32_t list = X86_MEM32(region + 0x28);
    if (!list) return;
    const uint32_t from = X86_MEM32(list + 4), to = X86_MEM32(list + 8);
    if (!from || to - from > 0x4000) return;
    for (uint32_t at = from; at < to; at += 4)
        if (const uint32_t mesh = X86_MEM32(at); mesh && X86_MEM32(mesh) >= room.first && X86_MEM32(mesh) <= room.last) room.where[X86_MEM32(mesh)] = mesh;
    if (room.where.empty() || room.state) return;
    for (const auto& [id, mesh] : room.where)
        for (uint32_t i = 0; i < std::min(X86_MEM32(mesh + 8), 64u); i++)
            if (Source s; Read(base, mesh, i, s)) room.source.push_back(std::move(s));
    room.state = 1;
    std::thread(Make, &room).detach();
}
void CellarFind(uint8_t* base, uint32_t region) { Find(base, region, g_cellar); }
void BedroomFind(uint8_t* base, uint32_t region) { Find(base, region, g_bedroom); }
bool CellarMade() { return g_cellar.state == 2; }
bool BedroomThere() { return g_bedroom.state == 2 && !g_bedroom.where.empty(); }

constexpr float kHere[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
static bool Send(uint8_t* base, Room& room) {
    return room.state == 2 && Send(base, room.made, [&](uint32_t id) { return room.At(id); });
}

// once a scene, after the districts' meshes: the room if it can be seen, and the lawn with or without its hole
void CellarDraw(X86Context& ctx, uint8_t* base, bool seen) {
    seen = seen && Send(base, g_cellar);
    if (seen) AddMesh(ctx, base, g_cellar.made.mesh, kHere);
    if (Hole(base, seen) && Send(base, g_lawn, [](uint32_t) { return g_lawn_at; })) AddMesh(ctx, base, g_lawn.mesh, kHere);
}

// Peter's room, whose light the game painted on its corners for no time of the day: by tint (red, green, blue) for this one
void BedroomDraw(X86Context& ctx, uint8_t* base, int time, const float* tint) {
    if (!Send(base, g_bedroom)) return;
    if (g_bedroom.time != time + 1) {
        g_bedroom.time = time + 1;
        for (size_t i = 0; i < g_bedroom.made.parts.size(); i++) {
            std::vector<Corner> v = g_bedroom.made.parts[i].v;
            for (Corner& c : v) {
                uint32_t to = c.c & 0xFF000000;
                for (int k = 0; k < 3; k++) to |= uint32_t(std::min(255.0f, float(c.c >> (16 - k * 8) & 0xFF) * tint[k])) << (16 - k * 8);
                c.c = to;
            }
            std::memcpy(X86_HOST(g_bedroom.made.data[i]), v.data(), v.size() * sizeof(Corner));
        }
    }
    AddMesh(ctx, base, g_bedroom.made.mesh, kHere);
}

#endif
