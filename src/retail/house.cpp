// Peter's house in play: rooms of our own inside the Parkers' house, which the game has only from outside. The plan is data
// (house_plan.inl, made by tools/house_plan.py from what was drawn with the user): boxes of air, all else is wall. From it come
// - what is drawn: walls, floors, ceilings, skirting, frames, the stair, in the materials of the basement's room (district 1008,
//   which basement.cpp has loaded near the house), with light worked out once for each corner: from the windows, from the lamps;
// - what holds the player and the camera: the walls as the game's own collision boxes, put into its lists;
// - where the camera is: within the house the shell is not drawn, so the city stands in the windows; from outside it is as ever.
// The front door is a picture on the shell; a leaf of our own takes its place while it is open.
// Under it the cellar: its room is the game's own, put there by cellar.cpp; the stair down from the dining place, the hall before
// the garden's steps and all that holds in there are the same boxes as above, in a table of their own (g_low).
// The upper floor is a third table (g_up). Peter's room there is the game's own too, raised by cellar.cpp; the original stays
// where it is, across our two floors, for the story's cut scenes, and is not drawn in the free city.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"
#include "xdk/d3d8.h"

#ifdef _WIN32

float FrameSeconds();  // frame_wait.cpp
int HeroKind(uint8_t* base);  // peter.cpp: 1 Spider-Man, 2 Venom, 3 Peter
void PeterLost(const float* at);  // peter.cpp: brings him back when the rooms are
bool CellarThere();    // basement.cpp: the district with our materials is loaded
float CellarOpen();    // the same: how far the garden doors are open
bool CellarWay();      // the player is on the steps under them
void CellarMesh(uint32_t id, uint32_t mesh);  // cellar.cpp
void CellarGone();
bool CellarMade();
void CellarFind(uint8_t* base, uint32_t region);
void CellarDraw(X86Context& ctx, uint8_t* base, bool seen);
bool BedroomThere();   // the same: Peter's room
void BedroomGone();
void LawnGone();
void BedroomFind(uint8_t* base, uint32_t region);
void BedroomDraw(X86Context& ctx, uint8_t* base, int time, const float* tint);
void FurnitureMake();  // furniture.cpp
void FurnitureDraw(X86Context& ctx, uint8_t* base, int which, int time, uint32_t plain, uint32_t blended);
void SoundRoom(const float* box, float walls);  // sdk/runtime/xdk/dsound.cpp

namespace {

struct Block {
    float u0, v0, y0, u1, v1, y1;
    int kind;
};
struct Swing {  // a door of the upper floor: its opening, the hinge (u, v), the way the open leaf points, the rooms on both sides
    Block at;
    float hinge[2], open[2];
    int rooms[2];
};
#include "house_plan.inl"
#include "furniture_things.inl"

constexpr float kX = -1271.10f, kZ = -793.64f;  // the plan's corner in the city: x = kX - u, z = v + kZ
constexpr float kLong = 17, kWide = 10, kFloor = 0.79f, kUp = 4.19f, kTop = 7.6f;  // kTop: over the upper ceiling
constexpr float kHinge[2] = {0.03f, 3.4f};      // the front door's
constexpr float kStairHinge[2] = {11.45f, 0.3f};  // the cellar door's
constexpr float kLowFloor = -2.63f, kExit = 7.84f;  // the cellar's; v of the foot of the garden's steps
constexpr float kPi = 3.14159265f, kSwing = 97 * kPi / 180;

struct V3 {
    float x, y, z;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Len(V3 a) { return std::sqrt(Dot(a, a)); }
// in here x is the plan's u, y the height, z its v

// ---- the plan as cells

struct Cells {
    std::vector<float> at[3];      // the planes across u, y, v
    std::vector<int8_t> what;      // -9 wall, else the room's number, -1 an opening, -2 a window, -3 open to what is not ours, -4 the street before a window
    std::vector<int8_t> stands;    // what a wall is of: 0 the room's own, 1 a step, 2 brick, 3 a thing that cellar.cpp draws, 4 a step of the cellar's stair
    std::vector<uint8_t> of[3];    // the cell of each centimetre
    int n[3] = {};
    int Index(int i, int j, int k) const { return (i * n[1] + j) * n[2] + k; }
    int What(int i, int j, int k) const { return i < 0 || j < 0 || k < 0 || i >= n[0] || j >= n[1] || k >= n[2] ? -9 : what[size_t(Index(i, j, k))]; }
    int At(V3 p) const {
        const float q[3] = {p.x, p.y, p.z};
        int c[3];
        for (int a = 0; a < 3; a++) {
            const int k = int((q[a] - at[a][0]) * 100);
            if (q[a] < at[a][0] || k >= int(of[a].size())) return -9;
            c[a] = of[a][size_t(k)];
        }
        return What(c[0], c[1], c[2]);
    }
};
Cells g_cells, g_low, g_up;  // the ground floor, the cellar, the upper floor: parted at the heights kSplit and kMid
int RoomAt(V3 p) { return (p.y < kSplit ? g_low : p.y < kMid ? g_cells : g_up).At(p); }
bool Air(V3 p) {
    const int w = RoomAt(p);
    return w != -9 && w != -4;
}

// the furniture as the camera has to keep off it, by the square metre
std::array<std::vector<Block>, 3 * 24 * 10> g_things;
int ThingsAt(V3 p) { return (p.y < kSplit ? 2 : p.y < kMid ? 0 : 1) * 240 + std::clamp(int(p.z), 0, 9) * 24 + std::clamp(int(p.x), 0, 23); }
bool InThing(V3 p, float off) {
    for (const Block& b : g_things[size_t(ThingsAt(p))])
        if (p.x > b.u0 - off && p.x < b.u1 + off && p.z > b.v0 - off && p.z < b.v1 + off && p.y > b.y0 - off && p.y < b.y1 + off) return true;
    return false;
}
void SortThings() {
    for (const Block& b : kThings)
        for (int u = int(std::max(0.0f, b.u0 - 0.3f)); u <= std::min(23, int(b.u1 + 0.3f)); u++)
            for (int v = int(std::max(0.0f, b.v0 - 0.3f)); v <= std::min(9, int(b.v1 + 0.3f)); v++)
                g_things[size_t((b.kind == 2 ? 2 : b.kind) * 240 + v * 24 + u)].push_back(b);
}

void Cut(Cells& c, const std::vector<Block>& open, const std::vector<Block>& stand, const Block& all) {
    auto add = [&](const Block& b) {
        for (float x : {b.u0, b.u1}) c.at[0].push_back(x);
        for (float y : {b.y0, b.y1}) c.at[1].push_back(y);
        for (float z : {b.v0, b.v1}) c.at[2].push_back(z);
    };
    for (const Block& b : open) add(b);
    for (const Block& b : stand) add(b);
    add(all);
    for (int a = 0; a < 3; a++) {
        auto& p = c.at[a];
        std::sort(p.begin(), p.end());
        p.erase(std::unique(p.begin(), p.end(), [](float x, float y) { return y - x < 0.004f; }), p.end());
        c.n[a] = int(p.size()) - 1;
        c.of[a].resize(size_t((p.back() - p[0]) * 100));
        for (size_t k = 0, i = 0; k < c.of[a].size(); k++) {
            const float x = p[0] + (float(k) + 0.5f) / 100;
            while (i + 1 < size_t(c.n[a]) && p[i + 1] <= x) i++;
            c.of[a][k] = uint8_t(i);
        }
    }
    c.what.assign(size_t(c.n[0] * c.n[1] * c.n[2]), -9);
    c.stands.assign(c.what.size(), 0);
    auto fill = [&](const Block& b, bool wall) {
        for (int i = 0; i < c.n[0]; i++)
            for (int j = 0; j < c.n[1]; j++)
                for (int k = 0; k < c.n[2]; k++) {
                    const float x = (c.at[0][i] + c.at[0][i + 1]) / 2, y = (c.at[1][j] + c.at[1][j + 1]) / 2, z = (c.at[2][k] + c.at[2][k + 1]) / 2;
                    if (x < b.u0 || x > b.u1 || y < b.y0 || y > b.y1 || z < b.v0 || z > b.v1) continue;
                    const size_t at = size_t(c.Index(i, j, k));
                    if (wall) c.what[at] = -9, c.stands[at] = int8_t(b.kind);
                    else if (c.what[at] == -9) c.what[at] = int8_t(b.kind);
                }
    };
    for (const Block& b : open) fill(b, false);
    for (const Block& b : stand) fill(b, true);
}
template <class T> std::vector<Block> All(const T& t) { return {std::begin(t), std::end(t)}; }
constexpr Block kLowAll{0, 0, -3.1f, 23.74f, 9.5f, kSplit, 0};

// ---- what is drawn

enum Mat { Boards, Stripes, Plaster, Trim, Wood, Brick, Panel, Door, Mats };
constexpr struct {
    uint32_t mesh, section;
} kFrom[Mats] = {{0xDAEC7986, 0}, {0xDAEC79ED, 0}, {0xDAEC79A4, 0}, {0xDAEC79EC, 4}, {0xDAEC79EB, 0}, {0xDAEC79E5, 1}, {0xDAEC79E5, 0}, {0xC2473F6B, 4}};
constexpr uint32_t kBlended = 0xDAEC79A7;
constexpr uint32_t kOwnRoom = 0xDAC8487F;  // the game's room of Peter's
constexpr uint32_t kHouse = 0xC2473F6B, kStepsOf[] = {5, 6};  // their rails, their stone

struct Tint {
    float r, g, b;
};
constexpr struct {
    Mat wall;
    Tint paint, ceiling, floor;
} kLooks[] = {{Stripes, {1, 1, 0.92f}, {1, 0.98f, 0.92f}, {1, 1, 1}},        // hall
              {Plaster, {0.80f, 0.92f, 1}, {1, 0.98f, 0.92f}, {1, 1, 1}},    // living room
              {Stripes, {1, 0.92f, 0.80f}, {1, 0.98f, 0.92f}, {1, 1, 1}},    // dining place
              {Plaster, {1, 0.96f, 0.72f}, {1, 0.98f, 0.92f}, {1, 1, 1}},    // kitchen
              {Stripes, {1, 1, 0.92f}, {1, 0.98f, 0.92f}, {1, 1, 1}},        // stair
              {Panel, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}},                      // the cellar's room: not drawn from here
              {Panel, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}},                      // its stair
              {Brick, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}},                      // the hall before the garden's steps
              {Stripes, {1, 1, 0.92f}, {1, 0.98f, 0.92f}, {1, 1, 1}},        // upper hall
              {Plaster, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}},                    // Peter's room: not drawn from here
              {Plaster, {0.86f, 0.97f, 0.94f}, {1, 1, 1}, {0.92f, 0.96f, 1}},  // bathroom
              {Plaster, {0.95f, 1, 0.82f}, {1, 0.98f, 0.92f}, {1, 1, 1}},    // guest room
              {Stripes, {1, 0.90f, 0.88f}, {1, 0.98f, 0.92f}, {1, 1, 1}}};   // Aunt May's room
constexpr int kRoom = 5, kPeter = 9, kBath = 10;
constexpr size_t kLeaves = std::size(kSwings);
constexpr Tint kWhite{1, 1, 1}, kPaint{1, 0.94f, 0.88f};

struct Corner {
    float x, y, z, u, v;
    uint32_t c;
};
struct Lit {
    Tint tint;
    float sky, lamp;  // how much of the windows' light it gets, and of the lamps'
};
struct Piece {  // a mesh of the game's kind: a section for each material
    std::vector<Corner> v[Mats];
    std::vector<Lit> lit[Mats];
    uint32_t mesh = 0, at[Mats] = {}, data[Mats] = {};
    int painted = -1;
};
Piece g_house, g_leaf, g_under, g_stair_leaf;  // the ground floor, the front door, stair and hall of the cellar, its door
Piece g_upper, g_leaves[kLeaves];              // the upper floor, its doors

struct Light {
    float sky, lamp;
};
bool Sees(V3 a, V3 b) {
    const V3 d = b - a;
    const float l = Len(d);
    for (float t = 0.05f; t < l - 0.05f; t += 0.09f)
        if (!Air(a + d * (t / l))) return false;
    return true;
}
Light Lighten(V3 p, V3 n, bool low) {
    Light l{0, 0};
    p = p + n * 0.07f;
    auto lamp = [&](const float* q) {
        const V3 s{q[0], q[2] - 0.42f, q[1]}, d = s - p;
        const float r = std::max(0.3f, Len(d));
        if (r < 9 && Sees(p, s)) l.lamp += (0.35f + 0.65f * std::max(0.0f, Dot(n, d) / r)) / (1 + r * r * 0.10f);
    };
    if (low) {  // no daylight down there
        for (const auto& q : kLowLamps) lamp(q);
        return l;
    }
    for (const Block& w : kWindows) {
        const float wide = std::max(w.u1 - w.u0, w.v1 - w.v0), high = w.y1 - w.y0;
        if ((p.y > kMid) != (w.y0 > kMid)) continue;  // the other floor's
        const V3 in = w.v1 - w.v0 > w.u1 - w.u0 ? V3{w.u0 < kLong / 2 ? 1.0f : -1.0f, 0, 0} : V3{0, 0, w.v0 < 0.01f ? 1.0f : -1.0f};
        for (int i = 0; i < 6; i++) {
            const float a = (float(i % 3) + 0.5f) / 3, b = (float(i / 3) + 0.5f) / 2;
            V3 s{w.u0 + (w.u1 - w.u0) * a, w.y0 + high * b, w.v0 + (w.v1 - w.v0) * a};
            (in.x != 0 ? s.x : s.z) = in.x != 0 ? (w.u0 + w.u1) / 2 : (w.v0 + w.v1) / 2;
            const V3 d = s - p;
            const float r = std::max(0.3f, Len(d)), facing = Dot(n, d) / r, out = -Dot(in, d) / r;
            if (out <= 0 || !Sees(p, s)) continue;
            l.sky += wide * high / 6 * (std::max(0.0f, facing) * out / (kPi * r * r) + 0.055f * out / (r + 1));  // straight, and off the floor and the walls
        }
    }
    for (const auto& q : kLamps) lamp(q);
    for (const auto& q : kGlows) {  // those that stand: small, and seen from near
        const V3 s{q[0], q[2], q[1]}, d = s - p;
        const float r = std::max(0.25f, Len(d));
        if (r < 4 && Sees(p, s)) l.lamp += q[3] * (0.4f + 0.6f * std::max(0.0f, Dot(n, d) / r)) / (1 + r * r * 0.9f) * std::min(1.0f, (4 - r) / 2);
    }
    return l;
}

void Put(Piece& to, Mat m, const V3 (&p)[4], const float (&uv)[4][2], V3 n, Tint tint) {
    V3 e = p[1] - p[0], f = p[2] - p[0];
    const V3 across{e.y * f.z - e.z * f.y, e.z * f.x - e.x * f.z, e.x * f.y - e.y * f.x};
    const bool turn = Dot(across, n) < 0;  // the plan's hand is the other one than the city's
    for (int i = 0; i < 4; i++) {
        const int k = turn ? 3 - i : i;
        const Light l = Lighten(p[k], n, &to == &g_under);
        to.v[m].push_back({kX - p[k].x, p[k].y, p[k].z + kZ, uv[k][0], uv[k][1], 0xFFFFFFFF});
        to.lit[m].push_back({tint, l.sky, l.lamp});
    }
}

constexpr float kPatch = 0.6f;
// a rectangle across the axis a (0 u, 1 height, 2 v) at the place s, seen from the side n (-1, 1), in patches
void Sheet(Piece& to, Mat m, int a, float s, float n, float p0, float p1, float q0, float q1, Tint tint, bool along_q = false, float scale = 1) {
    const int p = a == 0 ? 2 : 0, q = a == 1 ? 2 : 1;  // the other two: p level, q the height, or v on floors
    const V3 normal{a == 0 ? n : 0, a == 1 ? n : 0, a == 2 ? n : 0};
    auto cuts = [](float from, float till) {
        std::vector<float> c{from};
        for (float x = std::ceil(from / kPatch + 0.15f) * kPatch; x < till - 0.1f; x += kPatch) c.push_back(x);
        c.push_back(till);
        return c;
    };
    const auto cp = cuts(p0, p1), cq = cuts(q0, q1);
    constexpr float kSize[Mats][2] = {{1, 1}, {1, 1}, {0.93f, 0.93f}, {1, 6}, {0.9f, 2.2f}, {1, 1}, {2, 4}, {1, 1}};  // pictures a metre
    for (size_t i = 0; i + 1 < cp.size(); i++)
        for (size_t j = 0; j + 1 < cq.size(); j++) {
            V3 at[4];
            float uv[4][2];
            for (int k = 0; k < 4; k++) {
                float c[3];
                c[a] = s, c[p] = cp[i + (k == 1 || k == 2)], c[q] = cq[j + (k >= 2)];
                at[k] = {c[0], c[1], c[2]};
                const float level = p == 0 ? c[0] : c[2], other = q == 1 ? -c[1] : c[2];
                uv[k][0] = (along_q ? other : level) * kSize[m][0] * scale, uv[k][1] = (along_q ? level : other) * kSize[m][1] * scale;
            }
            Put(to, m, at, uv, normal, tint);
        }
}
// a box of wood, its grain along the longest side
void Bar(Piece& to, Mat m, float u0, float y0, float v0, float u1, float y1, float v1, Tint tint) {
    const float d[3] = {u1 - u0, y1 - y0, v1 - v0};
    const int most = d[1] >= d[0] && d[1] >= d[2] ? 1 : d[0] >= d[2] ? 0 : 2;
    for (int s = 0; s < 2; s++) {
        const float n = s ? 1.0f : -1.0f;
        Sheet(to, m, 0, s ? u1 : u0, n, v0, v1, y0, y1, tint, most == 1);
        Sheet(to, m, 2, s ? v1 : v0, n, u0, u1, y0, y1, tint, most == 1);
        Sheet(to, m, 1, s ? y1 : y0, n, u0, u1, v0, v1, tint, most == 2);
    }
}
// a bar from a to b in the plane of u and the height, square
void Rail(Piece& to, Mat m, V3 a, V3 b, float wide, float high, Tint tint) {
    const V3 d = b - a, way = d * (1 / Len(d)), up{-way.y, way.x, 0}, side{0, 0, 1};
    for (int s = 0; s < 4; s++) {
        const V3 n = s == 0 ? up : s == 1 ? up * -1 : s == 2 ? side : side * -1, t = s < 2 ? side * (wide / 2) : up * (high / 2), o = n * (s < 2 ? high / 2 : wide / 2);
        const V3 p[4] = {a + o - t, b + o - t, b + o + t, a + o + t};
        const float uv[4][2] = {{0, 0}, {Len(d), 0}, {Len(d), 0.4f}, {0, 0.4f}};
        Put(to, m, p, uv, n, tint);
    }
}

// a door of boards and panels, w along the wall
void Leaf(Piece& to, bool along_u, float s0, float s1, float w0, float w1, float y0, float y1, bool face0, bool face1, Tint tint) {
    auto bar = [&](float a0, float a1, float h0, float h1, float t0, float t1) {
        if (along_u) Bar(to, Wood, a0, h0, t0, a1, h1, t1, tint);
        else Bar(to, Wood, t0, h0, a0, t1, h1, a1, tint);
    };
    const float w = w1 - w0, h = y1 - y0, stile = 0.13f;
    const float rails[] = {0, 0.24f, h * 0.44f, h * 0.44f + 0.16f, h * 0.80f, h * 0.80f + 0.12f, h - 0.13f, h};
    for (int f = 0; f < 2; f++) {
        if (!(f ? face1 : face0)) continue;
        const float t0 = f ? s1 : s0 - 0.02f, t1 = f ? s1 + 0.02f : s0;
        bar(w0, w0 + stile, y0, y1, t0, t1), bar(w1 - stile, w1, y0, y1, t0, t1);
        bar(w0 + w / 2 - 0.06f, w0 + w / 2 + 0.06f, y0, y1, t0, t1);
        for (int i = 0; i < 4; i++) bar(w0 + stile, w1 - stile, y0 + rails[i * 2], y0 + rails[i * 2 + 1], t0, t1);
    }
    const Tint dark{tint.r * 0.72f, tint.g * 0.72f, tint.b * 0.72f};
    if (along_u) Bar(to, Wood, w0, y0, s0, w1, y1, s1, dark);
    else Bar(to, Wood, s0, y0, w0, s1, y1, w1, dark);
}

// the faces between air and wall, as large rectangles
void Walls(Piece& to, const Cells& c) {
    for (int a = 0; a < 3; a++) {
        const int p = a == 0 ? 2 : 0, q = a == 1 ? 2 : 1;
        for (int s = 0; s <= c.n[a]; s++)
            for (int side = 0; side < 2; side++) {  // 0: the air is before the plane, seen from there
                std::vector<int> key(size_t(c.n[p] * c.n[q]), -1);
                auto cell = [&](int along, int i, int j) {
                    int x[3];
                    x[a] = along, x[p] = i, x[q] = j;
                    return std::array<int, 3>{x[0], x[1], x[2]};
                };
                for (int i = 0; i < c.n[p]; i++)
                    for (int j = 0; j < c.n[q]; j++) {
                        const auto air = cell(side ? s : s - 1, i, j), wall = cell(side ? s - 1 : s, i, j);
                        const int w = c.What(air[0], air[1], air[2]);
                        if (w == -9 || w == -3 || w == -4 || w == kRoom || w == kPeter || c.What(wall[0], wall[1], wall[2]) != -9) continue;
                        const bool beyond = wall[size_t(a)] < 0 || wall[size_t(a)] >= c.n[a];
                        if (beyond) continue;  // a window or the door: the street
                        if (c.stands[size_t(c.Index(wall[0], wall[1], wall[2]))] >= 3) continue;
                        key[size_t(i * c.n[q] + j)] = (w + 9) * 8 + c.stands[size_t(c.Index(wall[0], wall[1], wall[2]))];
                    }
                for (int i = 0; i < c.n[p]; i++)
                    for (int j = 0; j < c.n[q]; j++) {
                        const int k = key[size_t(i * c.n[q] + j)];
                        if (k < 0) continue;
                        int i1 = i + 1, j1 = j + 1;
                        while (j1 < c.n[q] && key[size_t(i * c.n[q] + j1)] == k) j1++;
                        for (bool same = true; i1 < c.n[p] && same;) {
                            for (int t = j; t < j1; t++) same &= key[size_t(i1 * c.n[q] + t)] == k;
                            if (same) i1++;
                        }
                        for (int x = i; x < i1; x++)
                            for (int y = j; y < j1; y++) key[size_t(x * c.n[q] + y)] = -1;
                        const int what = k / 8 - 9, stands = k % 8;
                        const float at = c.at[a][size_t(s)], n = side ? 1.0f : -1.0f, over = 0.002f;
                        const float p0 = c.at[p][size_t(i)], p1 = c.at[p][size_t(i1)], q0 = c.at[q][size_t(j)], q1 = c.at[q][size_t(j1)];
                        const auto& look = kLooks[std::max(0, what)];
                        const bool room = what >= 0;
                        Mat m = room ? look.wall : Trim;
                        Tint t = room ? look.paint : kPaint;
                        bool grain = false;
                        if (a == 1) m = n > 0 ? Boards : Plaster, t = n > 0 ? look.floor : look.ceiling;
                        if (a == 1 && !room && (n < 0 || (at > kFloor + 0.1f && std::fabs(at - kUp) > 0.1f))) m = Trim, t = kPaint, grain = c.at[2][size_t(j1)] - q0 > p1 - p0;
                        if (stands == 1) m = Wood, t = a == 1 ? kWhite : Tint{0.78f, 0.78f, 0.78f}, grain = a == 1;
                        if (stands == 2) m = Brick, t = kWhite;
                        if (m == Panel) grain = true;
                        if (a != 1 && !room) grain = q1 - q0 > p1 - p0;
                        Sheet(to, m, a, at, n, p0 - over, p1 + over, q0 - over, q1 + over, t, grain);
                        if (a == 1 || !room || stands) continue;
                        // skirting and a rail under the ceiling
                        auto strip = [&](float y0, float y1, float thick, bool top) {
                            const float f = at + n * thick, s0 = p0 - thick, s1 = p1 + thick, lo = std::min(at, f), hi = std::max(at, f);
                            Sheet(to, Trim, a, f, n, s0, s1, y0, y1, kPaint);
                            if (a == 0) Sheet(to, Trim, 1, top ? y0 : y1, top ? -1.0f : 1.0f, lo, hi, s0, s1, kPaint, true);
                            else Sheet(to, Trim, 1, top ? y0 : y1, top ? -1.0f : 1.0f, s0, s1, lo, hi, kPaint);
                        };
                        if (std::fabs(q0 - kFloor) < 0.01f || std::fabs(q0 - kUp) < 0.01f) strip(q0, q0 + 0.15f, 0.022f, false);
                        if ((std::fabs(q1 - 3.89f) < 0.01f || std::fabs(q1 - 7.19f) < 0.01f) && what != 4) strip(q1 - 0.09f, q1, 0.03f, true);
                    }
            }
    }
}

// boards round an opening of the wall, on one of its sides or on both
void Casing(Piece& to, const Block& b, bool low, bool high, bool foot) {
    const bool along_u = b.u1 - b.u0 > b.v1 - b.v0;
    const float w0 = along_u ? b.u0 : b.v0, w1 = along_u ? b.u1 : b.v1, s0 = along_u ? b.v0 : b.u0, s1 = along_u ? b.v1 : b.u1, wide = 0.11f, thick = 0.03f;
    auto bar = [&](float a0, float a1, float y0, float y1, float t0, float t1) {
        if (along_u) Bar(to, Trim, a0, y0, t0, a1, y1, t1, kPaint);
        else Bar(to, Trim, t0, y0, a0, t1, y1, a1, kPaint);
    };
    for (int side = 0; side < 2; side++) {
        if (!(side ? high : low)) continue;
        const float t0 = side ? s1 : s0 - thick, t1 = side ? s1 + thick : s0, top = std::min(b.y1 + wide, 3.885f);
        bar(w0 - wide, w0, b.y0 - (foot ? 0.04f : 0), b.y1, t0, t1), bar(w1, w1 + wide, b.y0 - (foot ? 0.04f : 0), b.y1, t0, t1);
        if (b.y1 < 3.7f || b.y0 > 4) bar(w0 - wide, w1 + wide, b.y1, b.y0 > 4 ? b.y1 + wide : top, t0, t1);
        else bar(w0 - wide, w1 + wide, b.y1, top, t0, t1);
        if (foot) bar(w0 - wide - 0.03f, w1 + wide + 0.03f, b.y0 - 0.06f, b.y0, side ? s1 - 0.02f : s0 - 0.09f, side ? s1 + 0.09f : s0 + 0.02f);
    }
}

// the cellar's stair as the game's own there: boards on two beams, open to the room; closed where walls stand on both sides
void LowStair(Piece& to) {
    const float u = kLowStair[0], y = kLowStair[1], run = kLowStair[2], rise = kLowStair[3], end = kLowStair[4], v0 = 0.2f, v1 = 1.4f;
    const int n = int((kFloor - y) / rise + 0.5f) - 1;
    for (int i = 0; i < n; i++) {
        const float at = u + run * float(i), top = y + rise * float(i + 1);
        Bar(to, Wood, at - 0.025f, top - 0.045f, v0, at + run, top, v1, kWhite);
        if (at > end - run) Bar(to, Wood, at, top - rise, v0, at + 0.02f, top - 0.045f, v1, {0.8f, 0.8f, 0.8f});
    }
    Bar(to, Wood, u + run * float(n), kFloor - rise, v0, u + run * float(n) + 0.02f, kFloor - 0.001f, v1, {0.8f, 0.8f, 0.8f});
    auto nose = [&](float at) { return y + rise + (at - u) / run * rise; };
    for (float v : {v0 + 0.03f, v1 - 0.03f}) Rail(to, Wood, {u - 0.06f, nose(u - 0.06f) - 0.2f, v}, {end + 1.2f, nose(end + 1.2f) - 0.2f, v}, 0.055f, 0.27f, {0.85f, 0.85f, 0.85f});
    // the banister
    const float v = v1 - 0.045f;
    Bar(to, Wood, u - 0.06f, y, v - 0.045f, u + 0.03f, nose(u) + 0.92f, v + 0.045f, kWhite);
    for (float at = u + run * 1.5f; at < end - 0.1f; at += run) Bar(to, Wood, at - 0.015f, nose(at) - 0.12f, v - 0.015f, at + 0.015f, nose(at) + 0.82f, v + 0.015f, kWhite);
    Rail(to, Wood, {u - 0.02f, nose(u - 0.02f) + 0.85f, v}, {end + 0.02f, nose(end) + 0.85f, v}, 0.07f, 0.055f, kWhite);
}

// a door of the upper floor: whether its wall runs along u, the way the shut leaf points from the hinge, how it turns (1: u to v)
struct Hang {
    bool along_u;
    float e[2], turn, wide;
};
Hang Hung(const Swing& s) {
    Hang h;
    h.along_u = s.at.u1 - s.at.u0 > s.at.v1 - s.at.v0;
    h.wide = h.along_u ? s.at.u1 - s.at.u0 : s.at.v1 - s.at.v0;
    const float way = h.along_u ? (s.hinge[0] < (s.at.u0 + s.at.u1) / 2 ? 1.0f : -1.0f) : s.hinge[1] < (s.at.v0 + s.at.v1) / 2 ? 1.0f : -1.0f;
    h.e[0] = h.along_u ? way : 0, h.e[1] = h.along_u ? 0 : way;
    h.turn = s.open[1] * h.e[0] - s.open[0] * h.e[1];
    return h;
}

void Shape() {
    Piece& h = g_house;
    Walls(h, g_cells);
    Walls(g_under, g_low);
    Walls(g_upper, g_up);
    LowStair(g_under);
    for (const Block& b : kLowOpen)
        if (b.kind == -1) Casing(g_under, b, true, true, false);
    const float* hall = kLowLamps[6];
    Bar(g_under, Trim, hall[0] - 0.24f, hall[2] - 0.04f, hall[1] - 0.24f, hall[0] + 0.24f, hall[2], hall[1] + 0.24f, kPaint);
    Bar(g_under, Plaster, hall[0] - 0.2f, hall[2] - 0.12f, hall[1] - 0.2f, hall[0] + 0.2f, hall[2] - 0.04f, hall[1] + 0.2f, {-1, 1, 0.9f});
    for (const Block& b : kTrims) {
        const bool along_u = b.u1 - b.u0 > b.v1 - b.v0, outer = b.kind == 1;
        const bool low = !outer || (along_u ? b.v1 > kWide - 0.01f : b.u1 > kLong - 0.01f), high = !outer || !low;
        if (b.y0 > kMid) Casing(g_upper, b, b.kind != 2, true, false);  // 2: before it is Peter's room, with the game's own frame
        else Casing(h, b, low, high, b.y0 > kFloor + 0.2f);
    }
    for (const Block& w : kWindows) {
        Piece& h = w.y0 > kMid ? g_upper : g_house;
        const bool along_u = w.u1 - w.u0 > w.v1 - w.v0, high = along_u ? w.v0 < 0.01f : w.u0 < 0.01f;
        if (w.kind != 1) Casing(h, w, !high, high, true);  // 1: Peter's, the game's own frame
        const float w0 = along_u ? w.u0 : w.v0, w1 = along_u ? w.u1 : w.v1, mid = along_u ? (w.v0 + w.v1) / 2 : (w.u0 + w.u1) / 2, tall = w.y1 - w.y0;
        auto bar = [&](float a0, float a1, float y0, float y1, float thick) {
            if (along_u) Bar(h, Trim, a0, y0, mid - thick, a1, y1, mid + thick, kPaint);
            else Bar(h, Trim, mid - thick, y0, a0, mid + thick, y1, a1, kPaint);
        };
        bar(w0, w0 + 0.055f, w.y0, w.y1, 0.035f), bar(w1 - 0.055f, w1, w.y0, w.y1, 0.035f);
        bar(w0, w1, w.y0, w.y0 + 0.07f, 0.035f), bar(w0, w1, w.y1 - 0.06f, w.y1, 0.035f);
        bar(w0, w1, w.y0 + tall / 2 - 0.035f, w.y0 + tall / 2 + 0.035f, 0.03f);
        const int panes = std::max(1, int((w1 - w0) / 0.62f + 0.5f));
        for (int i = 1; i < panes; i++) {
            const float a = w0 + (w1 - w0) * float(i) / float(panes);
            bar(a - 0.016f, a + 0.016f, w.y0, w.y1, 0.015f);
        }
        if (tall > 2)
            for (float t : {0.25f, 0.75f}) bar(w0, w1, w.y0 + tall * t - 0.016f, w.y0 + tall * t + 0.016f, 0.015f);
    }
    for (const Block& d : kDoors) {
        const bool along_u = d.u1 - d.u0 > d.v1 - d.v0;
        if (d.kind == 1) {
            Leaf(g_leaf, false, 0.012f, 0.045f, d.v0 + 0.005f, d.v1 - 0.005f, d.y0 + 0.01f, d.y1 - 0.005f, false, true, kPaint);
            continue;
        }
        if (d.kind == 2) {
            Leaf(g_stair_leaf, false, d.u1 - 0.06f, d.u1 - 0.02f, d.v0 + 0.005f, d.v1 - 0.005f, d.y0 + 0.01f, d.y1 - 0.005f, true, true, kPaint);
            continue;
        }
        const float s0 = along_u ? d.v0 : d.u0, s1 = along_u ? d.v1 : d.u1;
        Leaf(h, along_u, s0 + (s1 - s0) * 0.5f - 0.02f, s0 + (s1 - s0) * 0.5f + 0.02f, along_u ? d.u0 : d.v0, along_u ? d.u1 : d.v1, d.y0, d.y1, true, true, kPaint);
    }
    // the banister: posts, a bar on each step, the rail
    const float u = kStair[0], y = kStair[2], run = kStair[3], rise = kStair[4], v = kStair[5] - 0.05f, end = kStair[6];
    auto height = [&](float at) { return y + (std::floor((at - u) / run) + 1) * rise; };
    Bar(h, Wood, u + 0.02f, y, v - 0.06f, u + 0.14f, y + 1.25f, v + 0.06f, kPaint);
    Bar(h, Wood, u, y + 1.25f, v - 0.08f, u + 0.16f, y + 1.30f, v + 0.08f, kPaint);
    auto rail = [&](float at) { return y + 1.10f + (at - u - 0.08f) / run * rise; };
    for (float at = u + run * 0.75f; at < end - 0.03f; at += run / 2)
        if (at > u + 0.2f) Bar(h, Wood, at - 0.016f, height(at), v - 0.016f, at + 0.016f, rail(at) - 0.03f, v + 0.016f, kPaint);
    Rail(h, Wood, {u + 0.1f, rail(u + 0.1f), v}, {end + 0.01f, rail(end), v}, 0.075f, 0.06f, kPaint);
    // plain lamps under the ceilings
    for (const auto& q : kLamps) {
        Piece& h = q[2] > kMid ? g_upper : g_house;
        Bar(h, Trim, q[0] - 0.24f, q[2] - 0.05f, q[1] - 0.24f, q[0] + 0.24f, q[2], q[1] + 0.24f, kPaint);
        Bar(h, Plaster, q[0] - 0.2f, q[2] - 0.17f, q[1] - 0.2f, q[0] + 0.2f, q[2] - 0.05f, q[1] + 0.2f, {-1, 1, 0.9f});  // red below 0: it shines
    }
    // the upper floor's doors, shut; the hatch to the attic
    for (size_t i = 0; i < kLeaves; i++) {
        const Swing& s = kSwings[i];
        const bool along_u = Hung(s).along_u;
        const float at = s.hinge[along_u ? 1 : 0];
        Leaf(g_leaves[i], along_u, at - 0.02f, at + 0.02f, (along_u ? s.at.u0 : s.at.v0) + 0.005f, (along_u ? s.at.u1 : s.at.v1) - 0.005f, s.at.y0 + 0.01f, s.at.y1 - 0.005f, true, true, kPaint);
    }
    Bar(g_upper, Trim, kHatch[0], 7.16f, kHatch[1], kHatch[2], 7.19f, kHatch[3], {0.8f, 0.76f, 0.7f});
    for (int i = 0; i < 2; i++) {
        const float u = kHatch[i * 2], v = kHatch[1 + i * 2];
        Bar(g_upper, Trim, u - 0.05f, 7.14f, kHatch[1] - 0.05f, u + 0.05f, 7.19f, kHatch[3] + 0.05f, kPaint);
        Bar(g_upper, Trim, kHatch[0] - 0.05f, 7.14f, v - 0.05f, kHatch[2] + 0.05f, 7.19f, v + 0.05f, kPaint);
    }
}

std::atomic<int> g_made{0};  // 1 being made, 2 there

// the light by the time of day: 0 day, 1 night, 2 rain, 3 sunset; 4 the cellar's, always the same
constexpr struct {
    Tint around, sky, lamp;
    float shine;
} kTimes[] = {{{0.66f, 0.66f, 0.67f}, {1.30f, 1.27f, 1.18f}, {0.09f, 0.08f, 0.05f}, 0.80f},
              {{0.18f, 0.17f, 0.22f}, {0.14f, 0.16f, 0.30f}, {0.84f, 0.67f, 0.43f}, 1},
              {{0.31f, 0.31f, 0.35f}, {0.38f, 0.36f, 0.48f}, {0.66f, 0.55f, 0.39f}, 1},
              {{0.47f, 0.40f, 0.38f}, {1.30f, 0.82f, 0.48f}, {0.42f, 0.34f, 0.23f}, 0.95f},
              {{0.12f, 0.105f, 0.10f}, {0, 0, 0}, {0.42f, 0.36f, 0.33f}, 1}};
constexpr int kLowTime = 4;
// Peter's room, whose own light is painted on it: the same times
constexpr float kPeterTimes[4][3] = {{0.86f, 0.86f, 0.86f}, {0.70f, 0.60f, 0.50f}, {0.66f, 0.60f, 0.56f}, {0.86f, 0.70f, 0.56f}};
uint32_t Colour(const Lit& l, int time) {
    const auto& t = kTimes[time];
    auto part = [&](float tint, float around, float sky, float lamp) {
        const float x = l.tint.r < 0 ? t.shine : around + sky * std::min(l.sky, 0.75f) + lamp * std::min(l.lamp, 1.1f);
        return uint32_t(std::clamp(std::fabs(tint) * x, 0.0f, 1.0f) * 255);
    };
    return 0xFF000000 | part(l.tint.r, t.around.r, t.sky.r, t.lamp.r) << 16 | part(l.tint.g, t.around.g, t.sky.g, t.lamp.g) << 8 | part(l.tint.b, t.around.b, t.sky.b, t.lamp.b);
}

// ---- where things are

float g_open = 0;        // the front door, 0 shut to 1
bool g_in = false;       // the player is in the house
bool g_camera = false;   // the camera is, in this picture
bool g_low_camera = false;  // it is in the cellar or on the garden's steps
bool g_low_seen = false;    // the cellar can be seen from where it is
float g_stair_open = 0;     // the cellar door
float g_swung[kLeaves] = {};  // the upper floor's doors
bool g_leaf_holds[kLeaves] = {};  // the open leaf holds the player: once it stands and they are not in it
bool g_free = false;        // no mission of the story, no cut scene
V3 g_eye{};                 // the camera, in the plan
float g_good[3];         // the last place the player could stand at
uint32_t g_from[Mats + 1] = {};  // the meshes with our materials
uint32_t g_blend = 0;                    // one of theirs whose material lets through what is behind it
uint32_t g_shell = 0;

V3 Plan(const float* p) { return {kX - p[0], p[1], p[2] - kZ}; }

// ---- the walls as the game's own boxes (subdivision_node_large_obb: type 7, middle +4, axes +0x18, half sizes +0x3C)
uint32_t g_slabs = 0, g_nodes = 0, g_pool = 0, g_door_node = 0, g_stair_node = 0;
uint32_t g_first = 0, g_end = 0, g_low_first = 0, g_low_end = 0;  // the ground floor's first and last box, the cellar's; before them the upper floor's
uint32_t g_swing_nodes = 0;
// down in the cellar, its stair and its hall too, up to the ground floor's boards; on the garden's steps he is basement.cpp's
float LowEnd(V3 q) { return q.x > 18.8f ? kExit : 9.4f; }  // the hall's v is up to the garden's steps, the room's its own
bool Low(V3 q) { return q.y < 0.5f && q.y > -3 && q.x > 5.6f && q.x < 23.6f && q.z > 0.1f && q.z < LowEnd(q); }
bool InShaft(V3 q) { return q.y < 3.9f && q.x > 7.0f && q.x < 11.38f && q.z < 1.45f && q.z > 0; }
constexpr uint32_t kPool = 64, kBanks = 16;

void Slabs(uint8_t* base) {
    if (g_slabs) return;
    struct Box {
        float lo[3], hi[3], tilt;  // 1 rises with u, 2 with v
    };
    std::vector<Box> boxes;
    auto walls = [&](const Cells& c) {
        std::vector<uint8_t> todo(c.what.size());
        auto solid = [&](int i, int j, int k) {  // windows hold as walls do; the steps are a ramp
            const int w = c.What(i, j, k);
            return w == -2 || w == -4 || (w == -9 && c.stands[size_t(c.Index(i, j, k))] != 1);
        };
        for (int i = 0; i < c.n[0]; i++)
            for (int j = 0; j < c.n[1]; j++)
                for (int k = 0; k < c.n[2]; k++) todo[size_t(c.Index(i, j, k))] = solid(i, j, k);
        for (int j = 0; j < c.n[1]; j++)
            for (int i = 0; i < c.n[0]; i++)
                for (int k = 0; k < c.n[2]; k++) {
                    if (!todo[size_t(c.Index(i, j, k))]) continue;
                    int e[3] = {i + 1, j + 1, k + 1};
                    auto all = [&](int i0, int j0, int k0, int i1, int j1, int k1) {
                        for (int x = i0; x < i1; x++)
                            for (int y = j0; y < j1; y++)
                                for (int z = k0; z < k1; z++)
                                    if (!solid(x, y, z)) return false;
                        return true;
                    };
                    while (e[2] < c.n[2] && all(i, j, e[2], e[0], e[1], e[2] + 1)) e[2]++;
                    while (e[0] < c.n[0] && all(e[0], j, k, e[0] + 1, e[1], e[2])) e[0]++;
                    while (e[1] < c.n[1] && all(i, e[1], k, e[0], e[1] + 1, e[2])) e[1]++;
                    for (int x = i; x < e[0]; x++)
                        for (int y = j; y < e[1]; y++)
                            for (int z = k; z < e[2]; z++) todo[size_t(c.Index(x, y, z))] = 0;
                    boxes.push_back({{c.at[0][i], c.at[1][j], c.at[2][k]}, {c.at[0][e[0]], c.at[1][e[1]], c.at[2][e[2]]}, 0});
                }
    };
    Cells high;
    Cut(high, All(kUpOpen), {}, {0, 0, kMid, kLong, kWide, kTop, 0});
    walls(high);
    for (const Block& r : kUpSolid)
        if (r.kind == 3) boxes.push_back({{r.u0, r.y0, r.v0}, {r.u1, r.y1, r.v1}, 0});
    auto things = [&](int floor) {
        for (const Block& t : kThings)
            if (t.kind == floor) boxes.push_back({{t.u0, t.y0, t.v0}, {t.u1, t.y1, t.v1}, 0});
    };
    things(1);
    const uint32_t first = uint32_t(boxes.size());
    walls(g_cells);
    // floors go on under the walls by themselves; ramps for the stairs
    // they end a little over the floor: with its edge in the way a slow step at 120 pictures a second did not get up
    constexpr float kOver = 0.04f;
    for (const Block& r : kRamps) boxes.push_back({{r.u0, r.y0, r.v0}, {r.u1, r.y1 + kOver, r.v1}, 1});
    things(0);
    const uint32_t upper = uint32_t(boxes.size());
    // the cellar's walls without what stands before them, which would cut them into hundreds: each thing is a box itself
    Cells bare;
    Cut(bare, All(kLowOpen), {}, kLowAll);
    walls(bare);
    for (const Block& r : kLowSolid)
        if (r.kind == 3) boxes.push_back({{r.u0, r.y0, r.v0}, {r.u1, r.y1, r.v1}, 0});
    things(2);
    for (const Block& r : kLowRamps) boxes.push_back({{r.u0, r.y0, r.v0}, {r.u1, r.y1 + (r.kind == 1 ? kOver : 0), r.v1}, float(r.kind)});
    const uint32_t n = uint32_t(boxes.size());
    constexpr uint32_t kDoorsToo = 2 + 2 * uint32_t(kLeaves);
    g_nodes = mem::AllocSystem((n + kDoorsToo) * 0x20, 16);
    g_slabs = mem::AllocSystem((n + kDoorsToo) * 0x50, 16);
    g_pool = mem::AllocSystem(kPool * kBanks * 0x20, 16);
    for (uint32_t i = 0; i < n + kDoorsToo; i++) {
        // the last ones: the front door, the cellar's, the upper floor's
        const Swing& leaf = kSwings[i < n + 2 ? 0 : (i - n - 2) % kLeaves];
        Block w = leaf.at;  // shut, and after those as they stand open
        if (i >= n + 2 + kLeaves) {
            const float tip = Hung(leaf).wide - 0.05f, u = leaf.hinge[0] + leaf.open[0] * tip, v = leaf.hinge[1] + leaf.open[1] * tip, du = leaf.open[0] ? 0.03f : 0.07f, dv = leaf.open[0] ? 0.04f : 0;
            w.u0 = std::min(leaf.hinge[0], u) - du, w.u1 = std::max(leaf.hinge[0], u) + du, w.v0 = std::min(leaf.hinge[1], v) - dv, w.v1 = std::max(leaf.hinge[1], v) + dv;
        }
        const Box b = i < n ? boxes[i] : i >= n + 2 ? Box{{w.u0 + 0.03f, w.y0, w.v0}, {w.u1 - 0.03f, w.y1, w.v1}, 0} : i == n ? Box{{-0.05f, 0.79f, 1.9f}, {0.05f, 3.79f, 3.4f}, 0} : Box{{11.36f, 0.79f, 0.3f}, {11.45f, 2.99f, 1.3f}, 0};
        float ax[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, mid[3], half[3];
        const float lo[3] = {kX - b.hi[0], b.lo[1], b.lo[2] + kZ}, hi[3] = {kX - b.lo[0], b.hi[1], b.hi[2] + kZ};
        for (int a = 0; a < 3; a++) mid[a] = (lo[a] + hi[a]) / 2, half[a] = (hi[a] - lo[a]) / 2;
        if (b.tilt == 2) {  // with v, that is z
            const float run = hi[2] - lo[2], rise = hi[1] - lo[1], l = std::hypot(run, rise), co = run / l, si = rise / l;
            const float t[9] = {1, 0, 0, 0, co, -si, 0, si, co};
            std::memcpy(ax, t, sizeof ax);
            half[2] = l / 2, half[1] = 0.6f;
            for (int a = 0; a < 3; a++) mid[a] -= ax[3 + a] * half[1];
        }
        if (b.tilt == 1) {  // it rises with u, that is towards -x
            const float run = hi[0] - lo[0], rise = hi[1] - lo[1], l = std::hypot(run, rise), co = run / l, si = -rise / l;
            const float t[9] = {co, si, 0, -si, co, 0, 0, 0, 1};
            std::memcpy(ax, t, sizeof ax);
            half[0] = l / 2, half[1] = 0.6f;
            for (int a = 0; a < 3; a++) mid[a] -= ax[3 + a] * half[1];
        }
        const uint32_t node = g_nodes + i * 0x20, at = g_slabs + i * 0x50;
        X86_MEM8(at) = 7;
        X86_MEM8(at + 1) = 2;
        std::memcpy(X86_HOST(at + 4), mid, 12);
        std::memcpy(X86_HOST(at + 0x18), ax, 36);
        std::memcpy(X86_HOST(at + 0x3C), half, 12);
        X86_MEM32(node) = i + 1 < n ? node + 0x20 : 0;
        X86_MEM32(node + 4) = at;
    }
    g_door_node = g_nodes + n * 0x20, g_stair_node = g_nodes + (n + 1) * 0x20, g_swing_nodes = g_nodes + (n + 2) * 0x20;
    g_first = g_nodes + first * 0x20;
    g_end = g_nodes + (upper - 1) * 0x20, g_low_first = g_nodes + upper * 0x20, g_low_end = g_nodes + (n - 1) * 0x20;
    LOGI("house: %u boxes hold the player, %u of them in the cellar, %u on the upper floor", n, n - upper, first);
}

// where a box of the game's is and how far it reaches (subdivision_node_obb_base::unpack_axii and get_extents). Its kinds: 4 upright
// with short numbers, 5 upright, 6 turned with short numbers, 7 turned
bool Extents(uint8_t* base, uint32_t s, float mid[3], float half[3]) {
    constexpr float kShort = 35 / 32767.0f, kUnit = 1 / 32768.0f;
    std::memcpy(mid, X86_HOST(s + 4), 12);
    float ax[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, size[3];
    switch (X86_MEM8(s) & 0x7F) {
        case 4: for (uint32_t i = 0; i < 3; i++) size[i] = X86_MEM16(s + 0x16 + i * 2) * kShort; break;
        case 5: std::memcpy(size, X86_HOST(s + 0x18), 12); break;
        case 6:
            for (uint32_t i = 0; i < 9; i++) ax[i] = int16_t(X86_MEM16(s + 0x16 + i * 2)) * kUnit;
            for (uint32_t i = 0; i < 3; i++) size[i] = X86_MEM16(s + 0x28 + i * 2) * kShort;
            break;
        case 7: std::memcpy(ax, X86_HOST(s + 0x18), 36), std::memcpy(size, X86_HOST(s + 0x3C), 12); break;
        default: return false;
    }
    for (int i = 0; i < 3; i++) half[i] = std::fabs(ax[i]) * size[0] + std::fabs(ax[3 + i]) * size[1] + std::fabs(ax[6 + i]) * size[2];
    return true;
}

// a box of the shell: one that reaches into our rooms and does not go far beyond the house. Not the ground, not the front steps
bool OfShell(uint8_t* base, uint32_t node) {
    const uint32_t s = X86_MEM32(node + 4);
    float mid[3], half[3];
    if (X86_MEM8(node + 0xC) || !s || !Extents(base, s, mid, half)) return false;  // somebody or something
    const V3 q = Plan(mid);
    return half[0] < 25 && half[2] < 12 && q.y + half[1] > 0.95f && q.x + half[0] > 0.02f && q.x - half[0] < kLong && q.z + half[2] > 0.1f && q.z - half[2] < kWide - 0.1f;
}

}  // namespace

// furniture.cpp: the light on a corner of a thing (u, height, v), and its colour by the time of day
void HouseLight(const float* at, const float* n, bool low, float* sky, float* lamp) {
    const Light l = Lighten({at[0], at[1], at[2]}, {n[0], n[1], n[2]}, low);
    *sky = l.sky, *lamp = l.lamp;
}
uint32_t HouseColour(const float* tint, float sky, float lamp, bool shines, int time) {
    if (!shines) return Colour({{tint[0], tint[1], tint[2]}, sky, lamp}, time);
    return Colour({{-tint[0], tint[1], tint[2]}, 0, 0}, time);
}

bool HouseIn() { return g_in; }
static bool g_porch = false;  // the player is before the front door, which could be opened to him
bool HousePorch() { return g_porch; }
float HouseDoor() { return g_open; }
float HouseOpen() { return g_open; }
float HouseSwung(int i) { return i < int(kLeaves) ? g_swung[i] : g_stair_open; }  // for the tests: the upper floor's doors, the cellar's
bool HouseWithin() { return g_camera || g_low_camera || g_open > 0; }  // the far copy of the shell has the shut door on it
bool HouseLowSeen() { return g_low_seen; }                            // far_city.cpp: not its lawn in the cellar
bool HouseLowCamera() { return g_low_camera; }
static V3 g_who{};  // the player, in the plan
// where the player is under the house: 0 not there, 1 on the stair up or in the hall before the garden's steps, 2 in the room
int HouseCellar() { return !g_in || !Low(g_who) ? 0 : g_who.x > 18.7f || (InShaft(g_who) && g_who.y > -1.4f) ? 1 : 2; }
bool HouseReady() { return g_made == 2 && g_shell && CellarMade(); }  // the rooms can be walked into
bool HouseHall() { return g_in && Low(g_who) && g_who.x > 18.7f; }
bool HouseStairTop() { return g_in && InShaft(g_who) && g_who.y > -0.2f; }

// whether the camera may be at p: off the walls; outside only by way of the open door
static float SwungBy(size_t i) { return g_swung[i] < 0.5f ? 0 : kPi / 2; }  // for the camera: shut or open
static float StairSwung() { return kPi / 2 * g_stair_open * g_stair_open * (3 - 2 * g_stair_open); }
static float Swung() { return kSwing * g_open * g_open * (3 - 2 * g_open); }  // the front door's angle
// basement.cpp: the camera on its way between the game's place and ours (how: 0 to 1) goes through the doorway, not
// through what is beside it
void HouseFunnel(float* p, float how) {
    const V3 q = Plan(p);
    const float off = std::max({0.0f, -0.3f - q.x, q.x - 1.6f}) * 1.5f, to = std::clamp(q.z, 2.25f - off, 3.05f + off);
    p[2] += (to - q.z) * how;
}
bool HouseClear(const float* p, bool leaves) {
    constexpr float kOff = 0.21f;
    const V3 q = Plan(p);
    if (q.y < kSplit && q.x > 0.5f) {
        if (q.z > LowEnd(q) || !Air(q)) return false;  // the garden's steps are basement.cpp's
    } else if (q.x < 0.2f + kOff && q.x > -kOff)
        return g_open >= 0.5f && q.z > 1.9f + kOff && q.z < 3.4f - kOff && q.y > kFloor + kOff && q.y < 3.79f - kOff;
    if (g_open > 0.85f) {  // the leaf; on its way it goes through the player
        const float a = Swung(), c = std::cos(a), s = std::sin(a), x = q.x - kHinge[0], z = kHinge[1] - q.z;
        if (std::fabs(x * c - z * s) < kOff + 0.05f && x * s + z * c > -kOff && x * s + z * c < 1.5f + kOff) return false;
    }
    if (leaves && q.y > 0.5f && q.y < 3.4f && q.z < 1.9f && q.x > 10.8f && q.x < 13) {  // the cellar door, shut or open
        if (g_stair_open < 0.5f && std::fabs(q.x - 11.4f) < kOff + 0.05f && q.z < 1.5f) return false;
        const float a = StairSwung(), c = std::cos(a), s = std::sin(a), x = q.x - kStairHinge[0], z = q.z - kStairHinge[1];
        if (g_stair_open > 0.85f && std::fabs(x * c - z * s) < kOff + 0.03f && x * s + z * c > 0 && x * s + z * c < 1.0f + kOff) return false;
    }
    if (q.y > kMid && leaves)
        for (size_t i = 0; i < kLeaves; i++) {  // the upper floor's doors, shut or open
            const Swing& s = kSwings[i];
            const Hang h = Hung(s);
            const float a = SwungBy(i) * h.turn, c = std::cos(a), n = std::sin(a), ex = c * h.e[0] - n * h.e[1], ez = n * h.e[0] + c * h.e[1];
            const float x = q.x - s.hinge[0], z = q.z - s.hinge[1], along = x * ex + z * ez;
            if (along > (g_swung[i] < 0.5f ? -kOff - 0.05f : 0) && along < h.wide - 0.05f + kOff && std::fabs(x * ez - z * ex) < kOff + 0.04f) return false;
        }
    if (q.x <= -kOff) return q.y > 0.4f + kFloor * std::clamp(1 + q.x / 2.5f, 0.0f, 1.0f);
    for (const V3 d : {V3{kOff, 0, 0}, V3{-kOff, 0, 0}, V3{0, kOff, 0}, V3{0, -kOff, 0}, V3{0, 0, kOff}, V3{0, 0, -kOff}}) {
        const V3 r = q + d;
        if (!Air(r)) return false;
    }
    return !InThing(q, kOff);
}

// basement.cpp: what a question of the game's collision that begins at p is asked of
uint32_t HouseList(uint8_t* base, const float* p, uint32_t list) {
    if (!g_nodes) return list;
    const V3 q = Plan(p);
    const bool in = q.x > 0 && q.x < kLong && q.z > 0 && q.z < kWide && q.y > 0.4f && q.y < kTop && (g_in || g_open > 0.4f);
    const bool low = Low(q) && (g_in || CellarWay() || g_stair_open > 0.4f), shaft = (in || low) && q.y < 3.9f && q.x > 6 && q.x < 13 && q.z < 2.3f;
    const bool step = q.x <= 0 && q.x > -2.4f && q.z > 0.9f && q.z < 4.4f && q.y > 0.1f && q.y < 4 && g_open > 0.4f;
    if (!in && !step && !low) return list;
    static uint32_t bank = 0;
    const uint32_t pool = g_pool + (bank++ % kBanks) * kPool * 0x20;
    uint32_t used = 0;
    if (agent::On())
        if (static double said = 0; agent::Knob("houselog") > said) {
            said = agent::Knob("houselog");
            for (uint32_t n = list; n; n = X86_MEM32(n)) {
                const uint32_t s = X86_MEM32(n + 4);
                float m[3] = {}, h[3] = {};
                if (s && !X86_MEM8(n + 0xC)) Extents(base, s, m, h);
                const V3 a = Plan(m);
                agent::Out("house list: %08X entity %d type %d at u %.2f v %.2f y %.2f half %.2f %.2f %.2f shell %d", s, X86_MEM8(n + 0xC), s ? X86_MEM8(s) : -1, a.x, a.z, a.y, h[0], h[2], h[1], OfShell(base, n));
            }
        }
    for (uint32_t n = list; n && used + 2 + 2 * kLeaves < kPool; n = X86_MEM32(n))
        if (low || shaft ? X86_MEM8(n + 0xC) != 0 : !OfShell(base, n)) std::memcpy(X86_HOST(pool + used * 0x20), X86_HOST(n), 0x20), used++;
    if (const uint32_t door = low || shaft ? (g_stair_open < 0.5f ? g_stair_node : 0) : g_open < 0.5f ? g_door_node : 0) std::memcpy(X86_HOST(pool + used * 0x20), X86_HOST(door), 0x20), used++;
    if (q.y > kMid)
        for (uint32_t i = 0; i < kLeaves; i++)
            if (g_swung[i] < 0.5f || g_leaf_holds[i]) std::memcpy(X86_HOST(pool + used * 0x20), X86_HOST(g_swing_nodes + (g_swung[i] < 0.5f ? i : i + uint32_t(kLeaves)) * 0x20), 0x20), used++;
    for (uint32_t i = 0; i < used; i++) X86_MEM32(pool + i * 0x20) = i + 1 < used ? pool + (i + 1) * 0x20 : 0;
    const uint32_t rest = used ? pool : 0;
    X86_MEM32(g_low_end) = rest;
    X86_MEM32(g_end) = shaft ? g_low_first : rest;
    return low && !shaft ? g_low_first : q.y > 2.2f || (q.x > 1.5f && q.x < 8 && q.z < 1.7f) ? g_nodes : g_first;
}

// basement.cpp, each step of the game: where the player is, the door. Moves the player only where they cannot be
void HouseStep(uint8_t* base, float* p, bool free, bool shut, bool& moved) {
    moved = false;
    g_free = free;
    const V3 q = Plan(p);
    const float s = FrameSeconds();
    if (!g_made && std::hypot(q.x, q.z - 5) < 70) {
        g_made = 1;
        std::thread([] {
            Cut(g_cells, All(kOpen), All(kSolid), {0, 0, kSplit, kLong, kWide, kMid, 0});
            Cut(g_up, All(kUpOpen), All(kUpSolid), {0, 0, kMid, kLong, kWide, kTop, 0});
            Cut(g_low, All(kLowOpen), All(kLowSolid), kLowAll);
            SortThings();
            Shape();
            FurnitureMake();
            size_t n = 0;
            for (const auto& v : g_house.v) n += v.size();
            for (const auto& v : g_under.v) n += v.size();
            for (const auto& v : g_upper.v) n += v.size();
            LOGI("house: %zu corners", n);
            g_made = 2;
        }).detach();
    }
    if (g_made != 2) return;
    Slabs(base);
    const bool there = CellarThere() && g_shell;
    const bool within = (q.x > 0.05f && q.x < kLong && q.z > 0 && q.z < kWide && q.y > 0.5f && q.y < kTop) || Low(q);
    const bool was = g_in;
    static V3 last{};
    const bool jumped = Len(q - last) > 3;  // put there by the game
    last = q;
    // the game's own room of Peter's reaches from under our upper floor's boards into it: there he is the story's
    const bool tale = q.x > 5.5f && q.x < 13 && q.z > 1.8f && q.z < 8.4f && q.y > 3.3f && q.y < 4.4f;
    if (!within || jumped || (tale && !free)) g_in = false;
    static float left = 0;  // seconds he was left there
    left = tale && free && !g_in ? left + s : 0;
    static float awaited = 0;  // seconds the shell may still take: from in there the city was not drawn
    if (left > 1 && BedroomThere() && CellarThere()) {
        V3 to{q.x - 0.5f, kUp + 0.85f, q.z - 0.45f};
        if (g_up.At(to) != kPeter) to = {8.5f, kUp + 0.85f, 5.2f};
        p[0] = kX - to.x, p[1] = to.y, p[2] = to.z + kZ, moved = true;
        g_in = true, left = 0, last = to, awaited = 1;
        std::memcpy(g_good, p, sizeof g_good);
        LOGI("house: from the game's own room of Peter's to ours");
        return;
    }
    // by the door, or put there (the developer's page), perhaps before the rooms were: onto their floor then
    if (within && !g_in && there && (q.y < 3.5f || was || (free && !tale)) && Air({q.x, Low(q) ? q.y : std::max(q.y, 1.0f), q.z})) {
        g_in = true;
        if (!InShaft(q))
            if (const float floor = Low(q) ? kLowFloor : q.y > kMid && (q.x > 7.3f || q.z > 1.5f) ? kUp : kFloor; q.y < floor + 0.6f) p[1] = floor + 0.8f, moved = true;
    }
    // the rooms go (a mission has their district): out before the door
    awaited = there ? 0 : std::max(0.0f, awaited - s);
    if (g_in && !there && awaited == 0) {
        g_in = false, moved = true;
        if (free) PeterLost(g_good);
        p[0] = kX + 2.6f, p[1] = 1.1f, p[2] = 2.65f + kZ;
        if (Low(q)) p[0] = -1293.0f, p[1] = 1.2f, p[2] = -778.2f;  // by the garden doors
        last = Plan(p);
        LOGI("house: gone, put before the door");
        return;
    }
    // out through a wall: back
    if (was && !jumped && !(tale && !free)) {
        const bool door = q.x < 0.6f && q.z > 1.6f && q.z < 3.7f && q.y < 4.2f;
        const bool steps = q.z >= kExit && q.z < kExit + 2.5f && q.x > 20 && q.y < 0.5f;  // on to the garden's
        if (steps) g_in = false;
        else if (!door && (!within || !Air(q))) {
            LOGI("house: at %.2f %.2f %.2f, back to %.2f %.2f %.2f", p[0], p[1], p[2], g_good[0], g_good[1], g_good[2]);
            std::memcpy(p, g_good, sizeof g_good);
            g_in = true, moved = true;
            last = Plan(p);
        }
    }
    if (g_in && !moved && q.y > kMid && g_up.At(q) == kPeter && !BedroomThere()) {  // his room is gone, not the rest
        p[0] = kX - 11.13f, p[1] = kUp + 0.85f, p[2] = 6.3f + kZ, moved = true;
        last = Plan(p);
    }
    if (g_in && !moved && Air(q)) std::memcpy(g_good, p, sizeof g_good);
    if (g_in != was) LOGI("house: %s at %.2f %.2f %.2f", g_in ? "in" : "out", p[0], p[1], p[2]);
    const V3 now_at = Plan(p);
    g_who = now_at;
    const bool upper = g_in && !Low(now_at);
    // the cellar door: open to whoever comes from either side, and while the camera still is on the other one
    const bool by_stair = g_in && ((q.y > 0.5f && q.x > 11.3f && q.x < 13.3f && q.z < 2.3f && q.y < 3.5f) || (InShaft(q) && q.x > 9.4f && HeroKind(base) == 3));  // up from the cellar Peter only
    const bool parted = g_in && q.y < 3.9f && (g_camera || g_low_camera) && q.x < 16 && q.z < 6 && InShaft(q) != InShaft(g_eye) && (g_stair_open > 0 || HeroKind(base) == 3) && (InShaft(q) || g_eye.x > 9.6f) && !(Low(q) && !InShaft(q));
    g_stair_open = std::clamp(g_stair_open + (there && (by_stair || parted) ? s / 0.45f : -s / 0.6f), 0.0f, 1.0f);
    if (agent::On() && agent::Knob("stairdoor") != 0) g_stair_open = std::clamp(float(agent::Knob("stairdoor")), 0.0f, 1.0f);
    if (!there) g_stair_open = 0;
    // the upper floor's: the same. Peter's room is shut while it is not there
    const int room = q.y > kMid ? g_up.At(q) : -9, eye_room = g_camera && g_eye.y > kMid ? g_up.At(g_eye) : -9;
    static V3 speed{}, before_at{};
    if (s > 0) speed = Len(q - before_at) > 1 ? V3{} : speed + ((q - before_at) * (1 / s) - speed) * std::min(1.0f, s * 12);
    before_at = q;
    for (size_t i = 0; i < kLeaves; i++) {
        const Swing& w = kSwings[i];
        const auto in = [&](V3 a) { return a.x >= w.at.u0 && a.x <= w.at.u1 && a.z >= w.at.v0 && a.z <= w.at.v1; };
        const float u = std::fabs(q.x - (w.at.u0 + w.at.u1) / 2), v = std::fabs(q.z - (w.at.v0 + w.at.v1) / 2);
        const bool along_u = w.at.u1 - w.at.u0 > w.at.v1 - w.at.v0, by_it = room != -9 && (along_u ? v : u) < 1.8f && (along_u ? u : v) < 0.95f;
        // it opens towards who comes to it, not into who only passes
        const float side = (q.x - w.hinge[0]) * w.open[0] + (q.z - w.hinge[1]) * w.open[1], to = -(speed.x * w.open[0] + speed.z * w.open[1]);
        const bool near_by = by_it && (g_swung[i] > 0 || side < 0.75f || to > 0.8f);
        const bool between = eye_room != -9 && ((room == w.rooms[0] && eye_room == w.rooms[1]) || (room == w.rooms[1] && eye_room == w.rooms[0]) || in(q) || in(g_eye));
        // not through the camera on its way
        const bool swept = eye_room != -9 && g_swung[i] > 0.5f && std::hypot(g_eye.x - w.hinge[0], g_eye.z - w.hinge[1]) < Hung(w).wide + 0.3f;
        const bool may = there && g_in && ((w.rooms[0] != kPeter && w.rooms[1] != kPeter) || BedroomThere());
        // who stands behind the bathroom's open leaf is shut in by the tub: it goes shut and lets them out
        const Hang hang = Hung(w);
        const bool caught = w.rooms[1] == kBath && room == kBath && (q.x - w.hinge[0]) * hang.e[0] + (q.z - w.hinge[1]) * hang.e[1] < -0.1f;
        g_swung[i] = !there ? 0 : std::clamp(g_swung[i] + (may && (!caught && (near_by || between || swept)) ? s / 0.32f : -s / 0.6f), 0.0f, 1.0f);
        const float x = q.x - w.hinge[0], z = q.z - w.hinge[1], along = x * w.open[0] + z * w.open[1], off = std::fabs(x * w.open[1] - z * w.open[0]);
        // not while they are in the doorway or before it: the leaf stands within its frame and would leave them a hand's breadth
        g_leaf_holds[i] = g_swung[i] > 0.9f && along > 0.4f && (g_leaf_holds[i] || off > 0.42f || along > Hung(w).wide + 0.35f);
        if (agent::On() && agent::Knob("updoors") != 0) g_swung[i] = std::clamp(float(agent::Knob("updoors")), 0.0f, 1.0f);
    }
    const bool before = q.x <= 0.05f && q.x > -3 && std::fabs(q.z - 2.65f) < 1.6f && q.y > 0 && q.y < 3.5f;
    g_porch = there && free && !shut && before;
    // in from the street Peter only; whoever is inside may go
    const bool open = there && ((g_porch && HeroKind(base) == 3) || (upper && ((q.x < 2.3f && std::fabs(q.z - 2.65f) < 1.6f && q.y < 3.5f) || (q.x < 5 && !g_camera))) || (!g_in && g_camera && g_open > 0 && q.x > -8));
    g_open = std::clamp(g_open + (open ? s / 0.45f : -s / 0.6f), 0.0f, 1.0f);
    if (agent::On() && agent::Knob("housedoor") != 0) g_open = std::clamp(float(agent::Knob("housedoor")), 0.0f, 1.0f);
    if (!there) g_open = 0;
    // the city through closed windows, louder by the open door
    static float walls = 0;
    const float to = !g_in ? 0.0f : upper ? 1 - 0.6f * g_open : HouseHall() ? 1 - 0.6f * CellarOpen() : 1 - 0.3f * CellarOpen(), now = walls + std::clamp(to - walls, -s * 3, s * 3);
    if (now != walls || now > 0) {
        walls = now;
        const float room[6] = {kX - (upper ? kLong : 23.6f), upper ? 0.0f : -3.0f, kZ, kX, kTop, kZ + kWide};
        SoundRoom(room, walls);
    }
}

// The game leaves out what stands behind a big wall: each district brings such walls as squares, and the best of them for
// the camera are kept in a list (0x512358, 0x90 bytes each, the four corners first; how many at 0x5075A8). The squares of
// this house (it goes on for 20 m behind the rooms) stand across them: the player was gone behind one in the dining room.
X86_EXTERN_FUNC(__imp__sub_0012D1A0);
X86_FUNC(sub_0012D1A0) {
    __imp__sub_0012D1A0(ctx, base);
    if (!HouseWithin()) return;
    constexpr uint32_t kWalls = 0x512358, kCount = 0x5075A8;
    uint32_t n = std::min(X86_MEM32(kCount), 16u);
    for (uint32_t i = 0; i < n;) {
        float c[12];
        std::memcpy(c, X86_HOST(kWalls + i * 0x90), sizeof c);
        bool ours = true;
        for (int k = 0; k < 4; k++) {
            const V3 q = Plan(c + k * 3);
            ours &= q.x > -1 && q.x < 38 && q.z > -1 && q.z < kWide + 1;
        }
        if (agent::On() && agent::Knob("houselog") < 0) {
            const V3 a = Plan(c), b = Plan(c + 6);
            agent::Out("house wall %u %s %.1f %.1f %.1f to %.1f %.1f %.1f", i, ours ? "ours" : "-", a.x, a.z, a.y, b.x, b.z, b.y);
        }
        if (ours) std::memmove(X86_HOST(kWalls + i * 0x90), X86_HOST(kWalls + (i + 1) * 0x90), (--n - i) * 0x90);
        else i++;
    }
    X86_MEM32(kCount) = n;
}

// no swinging and no web zips in the rooms: the lines went through the ceiling to nothing and threw the player at the walls
X86_EXTERN_FUNC(__imp__sub_00068B70);
X86_FUNC(sub_00068B70) {  // ai::swing_inode::is_eligible, three arguments
    if (!g_in) return __imp__sub_00068B70(ctx, base);
    ctx.eax = 0, ctx.esp += 4 + 0xC;
}
X86_EXTERN_FUNC(__imp__sub_0006C750);
X86_FUNC(sub_0006C750) {  // ai::web_zip_inode::is_eligible, two
    if (!g_in) return __imp__sub_0006C750(ctx, base);
    ctx.eax = 0, ctx.esp += 4 + 8;
}

// the shadows' scene, before they are laid over the picture
X86_EXTERN_FUNC(__imp__sub_00309F30);
X86_FUNC(sub_00309F30) {
    if (g_camera || g_open > 0 || g_low_seen) {
        static gpu::rooms::View v = [] {
            gpu::rooms::View r;
            const Block rooms[] = {{0.12f, 0.12f, 0.5f, kLong - 0.12f, kWide - 0.12f, 4.0f, 0}, {2.4f, 0.12f, 3.5f, 8.5f, 1.6f, 7.3f, 0},
                                   {5.1f, 0.12f, 3.9f, kLong - 0.12f, kWide - 0.12f, 7.45f, 0},
                                   {5.7f, 0.1f, -2.8f, 18.75f, 9.3f, 0.65f, 0}, {18.7f, 6.1f, -2.8f, 23.5f, 9.9f, 0.05f, 0}};
            for (const Block& b : rooms) {
                const float to[6] = {kX - b.u1, b.y0, b.v0 + kZ, kX - b.u0, b.y1, b.v1 + kZ};
                std::memcpy(r.box[r.boxes++], to, sizeof to);
            }
            return r;
        }();
        std::memcpy(v.m, X86_HOST(X86_MEM32(0x004E5B10) + 0x190), sizeof v.m);
        d3d::Rooms(v);
    }
    __imp__sub_00309F30(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_002F9950);
static uint32_t SectionOf(uint8_t* base, uint32_t mesh, uint32_t i) { return X86_MEM32(X86_MEM32(mesh + 0xC) + i * 8 + 4); }

void AddMesh(X86Context& ctx, uint8_t* base, uint32_t mesh, const float* place) {
    const auto kept = ctx;
    ctx.esp = (ctx.esp - 0x200) & ~15u;
    const uint32_t m = ctx.esp + 0x100;
    std::memcpy(X86_HOST(m), place, 64);
    X86_MEM32(ctx.esp) = mesh;
    X86_MEM32(ctx.esp + 4) = m;
    X86_MEM32(ctx.esp + 8) = X86_MEM32(ctx.esp + 12) = 0;
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_002F9950(ctx, base);  // nglListAddMesh
    ctx = kept;
}

static bool Upload(uint8_t* base, Piece& p, V3 middle, float round, int time) {
    int n = 0;
    for (int m = 0; m < Mats; m++)
        if (!p.v[m].empty()) {
            if (!g_from[m] || X86_MEM32(g_from[m]) != kFrom[m].mesh) return false;
            n++;
        }
    if (!p.mesh) {
        p.mesh = mem::AllocSystem(0x80 + Mats * 0xB0, 64);
        const float ball[4] = {kX - middle.x, middle.y, middle.z + kZ, 1};
        std::memcpy(X86_HOST(p.mesh + 0x20), ball, sizeof ball);
        X86_MEMF32(p.mesh + 0x30) = round;
        X86_MEM32(p.mesh + 8) = uint32_t(n);
        X86_MEM32(p.mesh + 0xC) = p.mesh + 0x40;
        int k = 0;
        for (int m = 0; m < Mats; m++) {
            if (p.v[m].empty()) continue;
            p.at[m] = p.mesh + 0x80 + uint32_t(m) * 0xB0;
            X86_MEM32(p.mesh + 0x40 + uint32_t(k++) * 8 + 4) = p.at[m];
            p.data[m] = mem::AllocContiguousHost(uint32_t(p.v[m].size() * sizeof(Corner)), 64);
            if (!p.data[m]) return p.mesh = 0, false;
            X86_MEM32(p.at[m] + 0x80) = 1;  // a vertex buffer: one reference, where it is
            X86_MEM32(p.at[m] + 0x84) = p.data[m] & 0x7FFFFFFF;
        }
    }
    for (int m = 0; m < Mats; m++) {
        if (p.v[m].empty()) continue;
        const uint32_t at = p.at[m], count = uint32_t(p.v[m].size());
        if (p.painted != time) {
            for (size_t i = 0; i < p.v[m].size(); i++) p.v[m][i].c = m == Door ? 0xFFBEBEBE : Colour(p.lit[m][i], time);
            std::memcpy(X86_HOST(p.data[m]), p.v[m].data(), count * sizeof(Corner));
        }
        std::memcpy(X86_HOST(at), X86_HOST(SectionOf(base, g_from[m], kFrom[m].section)), 0x60);
        std::memcpy(X86_HOST(at + 0x10), X86_HOST(p.mesh + 0x20), 0x14);
        X86_MEM32(at + 0x28) = 8;  // quads, in order
        X86_MEM32(at + 0x2C) = X86_MEM32(at + 0x30) = 0;
        X86_MEM32(at + 0x40) = count;
        X86_MEM32(at + 0x44) = p.data[m];
        X86_MEM32(at + 0x48) = count * uint32_t(sizeof(Corner));
        X86_MEM32(at + 0x4C) = at + 0x80;
        X86_MEM32(at + 0x50) = sizeof(Corner);
        X86_MEM32(at + 0x5C) = 0;
    }
    p.painted = time;
    return true;
}

// the steps before the door, copied out of the shell: they are there when it is not
static uint32_t Steps(uint8_t* base, uint32_t part) {
    static uint32_t meshes[std::size(kStepsOf)] = {};
    uint32_t& mesh = meshes[part];
    const uint32_t s = SectionOf(base, g_shell, kStepsOf[part]), data = X86_MEM32(s + 0x44), ix = X86_MEM32(s + 0x30), n = X86_MEM32(s + 0x2C);
    if (!mesh) {
        std::vector<Corner> v;
        for (uint32_t i = 0; i + 2 < n; i++) {
            Corner t[3];
            bool front = false, near_door = true;
            for (uint32_t k = 0; k < 3; k++) {
                std::memcpy(&t[k], X86_HOST(data + X86_MEM16(ix + (i + k) * 2) * 24), sizeof(Corner));
                const float x = t[k].z - 1288.78f, y = t[k].y + 9.11f, z = -787.75f - t[k].x;  // the shell's own axes
                t[k].x = x, t[k].y = y, t[k].z = z;
                front |= x > kX + 0.05f;
                near_door &= y < 2.6f && z > kZ + 1 && z < kZ + 4.3f;
            }
            if (!front || !near_door || (t[0].x == t[1].x && t[0].y == t[1].y && t[0].z == t[1].z)) continue;
            if (i & 1) std::swap(t[1], t[2]);  // out of a strip: every other one is the other way round
            for (const Corner& c : t) v.push_back(c);
        }
        if (v.empty()) return 0;
        mesh = mem::AllocSystem(0x100, 64);
        const uint32_t bytes = uint32_t(v.size() * sizeof(Corner)), at = mem::AllocContiguousHost(bytes, 64);
        std::memcpy(X86_HOST(at), v.data(), bytes);
        const float ball[5] = {kX + 1, 1, 2.65f + kZ, 1, 3};
        std::memcpy(X86_HOST(mesh + 0x20), ball, sizeof ball);
        X86_MEM32(mesh + 8) = 1;
        X86_MEM32(mesh + 0xC) = mesh + 0x40;
        X86_MEM32(mesh + 0x44) = mesh + 0x60;
        X86_MEM32(mesh + 0xE0) = 1;
        X86_MEM32(mesh + 0xE4) = at & 0x7FFFFFFF;
        X86_MEM32(mesh + 0xE8) = at;
        X86_MEM32(mesh + 0xEC) = uint32_t(v.size());
        LOGI("house: %zu triangles of the steps", v.size() / 3);
    }
    const uint32_t at = mesh + 0x60, count = X86_MEM32(mesh + 0xEC);
    std::memcpy(X86_HOST(at), X86_HOST(s), 0x60);
    std::memcpy(X86_HOST(at + 0x10), X86_HOST(mesh + 0x20), 0x14);
    X86_MEM32(at + 0x28) = 5;
    X86_MEM32(at + 0x2C) = X86_MEM32(at + 0x30) = 0;
    X86_MEM32(at + 0x40) = count;
    X86_MEM32(at + 0x44) = X86_MEM32(mesh + 0xE8);
    X86_MEM32(at + 0x48) = count * uint32_t(sizeof(Corner));
    X86_MEM32(at + 0x4C) = mesh + 0xE0;
    X86_MEM32(at + 0x50) = sizeof(Corner);
    X86_MEM32(at + 0x5C) = 0;
    return mesh;
}

// the picture of the door on the shell, drawn together to a point while ours stands open
static uint32_t g_shells = 0;  // how often the shell went
static void Picture(uint8_t* base, bool gone) {
    static uint32_t whose = 0, shells = 0;
    static float was[4][3];
    static bool away = false;
    const uint32_t s = SectionOf(base, g_shell, kFrom[Door].section), data = X86_MEM32(s + 0x44);
    if (whose != data || shells != g_shells) {  // loaded anew, perhaps to the same place
        whose = 0, away = false, shells = g_shells;
        int n = 0;
        for (uint32_t i = 4; i < 8; i++) {
            float p[5];
            std::memcpy(p, X86_HOST(data + i * 24), sizeof p);
            if (std::fabs(p[2] - 17.68f) > 0.02f) return;
            std::memcpy(was[n], p, 12);
            // the same picture on our leaf
            if (g_leaf.v[Door].size() < 4 && g_made == 2) {
                g_leaf.v[Door].push_back({kX, p[1] + 9.11f, -787.75f - p[0], p[3], p[4], 0xFFBEBEBE});
                g_leaf.lit[Door].push_back({kWhite, 0, 0});
            }
            n++;
        }
        whose = data;
    }
    if (gone == away) return;
    away = gone;
    for (uint32_t i = 0; i < 4; i++) std::memcpy(X86_HOST(data + (4 + i) * 24), was[gone ? 0 : i], 12);
}

// basement.cpp, for each mesh the game puts into a scene: true if it is not to be drawn
bool HouseMesh(uint8_t* base, uint32_t mesh) {
    const uint32_t id = X86_MEM32(mesh);
    CellarMesh(id, mesh);
    if (id == kHouse) {
        g_shell = mesh;
        return g_camera;
    }
    if (id == kOwnRoom) return g_free || g_in;  // it stands across our floors
    return false;
}
// wide_ui.cpp: the shell comes this way too, as the object with the cellar doors
bool HouseHides(uint8_t* base, uint32_t mesh) {
    return g_camera && X86_MEM32(mesh) == kHouse;
}
void HouseGone() {
    for (uint32_t& f : g_from) f = 0;
    g_blend = 0;
    CellarGone();
    g_shell = 0;
}
// the district the house stands in is unloaded: its shell and its lawn are gone
void HouseShellGone() {
    g_shell = g_from[Door] = 0;
    g_shells++;
    LawnGone();
}
// photo_mode.cpp: where the world is drawn from, before it is
void HouseView(const float* eye) {
    const V3 q = g_eye = Plan(eye);
    const bool there = g_made == 2 && g_shell && CellarThere();
    const bool upper = there && q.x > 0.0f && q.x < kLong + 0.2f && q.z > -0.05f && q.z < kWide + 0.05f && q.y > 0.5f && q.y < kTop && (g_in || g_open > 0);
    g_low_camera = there && (g_in || CellarWay() || CellarOpen() > 0) && q.x > 5.5f && q.x < 23.7f && q.z > 0 && q.z < 9.7f && q.y > -3 && q.y <= 0.5f;
    g_camera = upper || (g_low_camera && q.x < 14);  // from farther back the shell's pit can be seen, and its walls cannot
    g_low_seen = there && (g_low_camera || g_stair_open > 0 || CellarOpen() > 0 || (upper && InShaft(q)));
}

// basement.cpp, while the district with our materials (region) is loaded: its meshes are a list at +0x28, from +4 to +8
void HouseFind(uint8_t* base, uint32_t region) {
    CellarFind(base, region);
    int missing = !g_blend;
    for (int m = 0; m < Mats; m++) missing += m != Door && !g_from[m];
    const uint32_t list = missing ? X86_MEM32(region + 0x28) : 0;
    if (!list) return;
    const uint32_t from = X86_MEM32(list + 4), to = X86_MEM32(list + 8);
    if (!from || to - from > 0x4000) return;
    for (uint32_t at = from; at < to && !g_blend; at += 4)
        if (const uint32_t mesh = X86_MEM32(at); mesh && X86_MEM32(mesh) == kBlended) g_blend = mesh, missing--;
    for (uint32_t at = from; at < to; at += 4)
        for (int m = 0; m < Mats; m++)
            if (const uint32_t mesh = X86_MEM32(at); mesh && m != Door && !g_from[m] && X86_MEM32(mesh) == kFrom[m].mesh) g_from[m] = mesh, missing--;
    LOG_FIRST(3, "house: %d materials missing", missing);
}

void HouseFindUp(uint8_t* base, uint32_t region) { BedroomFind(base, region); }  // the same for the district of Peter's room
void HouseUpGone() { BedroomGone(); }

// the camera glides through an upper door that swings into its way: the leaf is not drawn while it is that near
static bool AtEye(size_t i) {
    constexpr float kNear = 0.2f;  // at rest it keeps 0.25 m from it
    const Swing& s = kSwings[i];
    const Hang h = Hung(s);
    const float a = SwungBy(i) * h.turn, c = std::cos(a), n = std::sin(a), ex = c * h.e[0] - n * h.e[1], ez = n * h.e[0] + c * h.e[1];
    const float x = g_eye.x - s.hinge[0], z = g_eye.z - s.hinge[1], along = x * ex + z * ez;
    return along > -kNear && along < h.wide + kNear && std::fabs(x * ez - z * ex) < kNear;
}

static bool StairAtEye() {  // the same for the cellar's door
    const float a = StairSwung(), c = std::cos(a), s = std::sin(a), x = g_eye.x - kStairHinge[0], z = g_eye.z - kStairHinge[1];
    return g_eye.y > 0.5f && g_eye.y < 3.4f && std::fabs(x * c - z * s) < 0.2f && x * s + z * c > -0.2f && x * s + z * c < 1.2f;
}

// basement.cpp, once a scene, after the districts' meshes
void HouseDraw(X86Context& ctx, uint8_t* base) {
    if (g_made != 2 || !g_shell) return;
    g_from[Door] = g_shell;
    Picture(base, g_open > 0);
    CellarDraw(ctx, base, g_low_seen);
    const float here[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (g_low_seen && Upload(base, g_under, {14.5f, 0, 4.5f}, 11, kLowTime)) {
        AddMesh(ctx, base, g_under.mesh, here);
        FurnitureDraw(ctx, base, 2, kLowTime, g_from[Boards], g_blend);
    }
    if (!g_camera && g_open <= 0) return;
    const int time = std::clamp(int(X86_MEM32(0x004BED70)), 0, 3);
    // the upper floor from the stair and near its foot, the ground floor from the stair's head
    const bool by_stair = g_eye.z < 5 && g_eye.x < 12.5f;
    const bool low = !g_camera || g_eye.y < kMid + 0.2f || by_stair, high = (g_camera && (g_eye.y > 3.5f || by_stair)) || (!g_camera && g_eye.x > -6 && by_stair);
    if (high) {
        if (Upload(base, g_upper, {10, 5.7f, 5}, 10, time)) AddMesh(ctx, base, g_upper.mesh, here);
        BedroomDraw(ctx, base, time, kPeterTimes[time]);
        FurnitureDraw(ctx, base, 1, time, g_from[Boards], g_blend);
        for (size_t i = 0; i < kLeaves; i++) {
            const Swing& w = kSwings[i];
            if (!Upload(base, g_leaves[i], {(w.at.u0 + w.at.u1) / 2, (w.at.y0 + w.at.y1) / 2, (w.at.v0 + w.at.v1) / 2}, 2.4f, time)) continue;
            if (AtEye(i)) continue;
            const float t = g_swung[i] * g_swung[i] * (3 - 2 * g_swung[i]), a = kPi / 2 * t * Hung(w).turn, c = std::cos(a), s = std::sin(a);
            const float x = kX - w.hinge[0], z = w.hinge[1] + kZ;
            const float m[16] = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, x - x * c - z * s, 0, z + x * s - z * c, 1};
            AddMesh(ctx, base, g_leaves[i].mesh, m);
        }
    }
    if (!low) return;
    if (!Upload(base, g_house, {8.5f, 3, 5}, 11, time)) {
        LOG_FIRST(3, "house: no materials yet");
        return;
    }
    AddMesh(ctx, base, g_house.mesh, here);
    FurnitureDraw(ctx, base, 0, time, g_from[Boards], g_blend);
    if (!StairAtEye() && Upload(base, g_stair_leaf, {11.6f, 1.9f, 0.8f}, 1.8f, time)) {
        const float a = StairSwung(), c = std::cos(a), s = std::sin(a);
        const float x = kX - kStairHinge[0], z = kStairHinge[1] + kZ;
        const float m[16] = {c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0, x - x * c + z * s, 0, z - x * s - z * c, 1};
        AddMesh(ctx, base, g_stair_leaf.mesh, m);
    }
    if (g_leaf.v[Door].size() == 4 && Upload(base, g_leaf, {0, 2.3f, 2.65f}, 3.5f, time)) {
        const float a = Swung(), c = std::cos(a), s = std::sin(a);
        const float x = kX - kHinge[0], z = kHinge[1] + kZ;
        // about the hinge: the leaf's free end goes in, towards -x
        const float m[16] = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, x - x * c - z * s, 0, z + x * s - z * c, 1};
        AddMesh(ctx, base, g_leaf.mesh, m);
    }
    if (g_camera)
        for (uint32_t i = 0; i < std::size(kStepsOf); i++)
            if (const uint32_t steps = Steps(base, i)) AddMesh(ctx, base, steps, here);
}

#else
bool HouseIn() { return false; }
bool HousePorch() { return false; }
float HouseDoor() { return 0; }
float HouseOpen() { return 0; }
float HouseSwung(int) { return 0; }
bool HouseWithin() { return false; }
bool HouseClear(const float*, bool) { return true; }
void HouseFunnel(float*, float) {}
uint32_t HouseList(uint8_t*, const float*, uint32_t list) { return list; }
void HouseStep(uint8_t*, float*, bool, bool, bool& moved) { moved = false; }
bool HouseMesh(uint8_t*, uint32_t) { return false; }
bool HouseHides(uint8_t*, uint32_t) { return false; }
void HouseGone() {}
void HouseFind(uint8_t*, uint32_t) {}
void HouseFindUp(uint8_t*, uint32_t) {}
void HouseUpGone() {}
void HouseShellGone() {}
void HouseView(const float*) {}
void HouseDraw(X86Context&, uint8_t*) {}
bool HouseLowSeen() { return false; }
bool HouseLowCamera() { return false; }
int HouseCellar() { return 0; }
bool HouseHall() { return false; }
bool HouseStairTop() { return false; }
bool HouseReady() { return false; }
#endif
