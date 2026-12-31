// Peter's cellar in play, from the garden. The house has cellar doors in the yard with five steps under them that end at a
// black wall; under it, 9 m down, the story's cut scenes have a whole room, FM_INT_C, that the terrain keeps locked (region
// +0x50 bit 0, LOCK_INTERIORS) and never loads outside the story. Here:
// - near the house that room's district (1008) is unlocked, with the game's own call, and the streamer loads it: cellar.cpp
//   makes the room right under the house of it, house.cpp the way down to that from inside and the hall before our steps;
// - the doors swing open for the player, who walks in: the black wall is gone, five more steps lead into the hall (a mesh of
//   our own in the game's materials), no cut and no fade;
// - what holds the player on the steps is ours: slabs put into the lists the game collides with, instead of the ground;
// - the steps, the cellar and the rooms above have a camera of their own: the game's keeps above the city's ground.
// The doors stay shut while a mission of the story runs (it may need the room itself) and in cut scenes.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"

float FrameSeconds();  // frame_wait.cpp

namespace {

constexpr uint32_t kWorld = 0x00507490;     // g_world_ptr: the player at +0x230
constexpr uint32_t kMissions = 0x00507A78;  // the mission manager: the running one's script at +0x40
constexpr uint32_t kCutScenes = 0x00520860; // g_cut_scene_player: +0xE1, +0xE2 one plays
constexpr uint32_t kScene = 0x004E5B10;     // nglCurScene
constexpr uint32_t kFrame = 0x004E5E94;     // nglFrame
constexpr uint32_t kDistrict = 1008, kBedroom = 1006;  // and Peter's room, which house.cpp has a copy of upstairs
constexpr uint32_t kLocked = 1, kLoaded = 0x10;  // region +0x50
constexpr uint32_t kHouseId = 0x58E093BA;        // the house, an object with the doors as parts
constexpr uint32_t kHouse = 0xC2473F6B, kFringe = 0xF5E1F980;  // meshes: it, the grass along walls

constexpr float kPi = 3.14159265f;
constexpr float kDoorX = -1293.02f, kDoorZ = -782.4f;     // the middle of the doors
constexpr float kOutside[3] = {-1293.0f, 1.2f, -778.2f};  // on the lawn
constexpr float kOpen = 110 * kPi / 180;
constexpr float kFeet = 0.8f;  // the player's middle over what they stand on

// The way down: x between the pit's walls, steps from the grass (0.24) towards -z, the hall's floor
constexpr float kWest = -1294.54f, kEast = -1291.48f;
constexpr float kHall = -2.63f, kSlope = 0.7255f, kStepsZ = -783.95f, kStepsY = -1.28f, kHallTop = 0;
constexpr float kFoot = -785.80f;  // from here on it is the house's: house.cpp's kExit
constexpr int kSteps = 5;
constexpr float kRise = (kStepsY - kHall) / kSteps, kRun = 0.37f;
constexpr float kDeep[3] = {4.35f, 6.37f, 2.69f};  // from the game's own room to ours
float Stairs(float z) { return std::clamp(0.24f + (z + 781.7f) * kSlope, kHall, 0.24f); }
float Roof(float z) { return z > -783.64f ? 1e3f : std::max(kHallTop, 1.3f + std::min(0.0f, z + 783.89f) * kSlope); }

int g_zone = 0;          // 0 in the city or in the house, 1 on the way down
bool g_unlocked = false, g_unlocked_up = false; // by us: the cellar, Peter's room
bool g_loaded = false;
float g_open = 0;        // the doors, 0 shut to 1
float g_yaw = 0, g_pitch = 0.3f, g_reach = 3.4f, g_mix = 0;  // our camera, how much of it is in the picture
float g_height = 0;      // the pitch it has, where g_pitch has no room
float g_still = 0;       // since it was last turned by hand
float g_walk[2] = {0, 0};  // the player's speed along x and z
bool g_room = false;     // the camera is ours in this picture
bool g_shown = false;    // and was in the last one
float g_top = 0;         // the ceiling over the player, as the camera takes it
float g_far = 0;         // from the player to the camera between ours and the game's
uint32_t g_steps = 0, g_view_step = 0;  // steps of the game, and the one our view is of
float g_rise = 0;        // the player's speed up
float g_seen[6] = {}, g_lag[6] = {};  // the game's eye and where it looks as drawn, and how far that is from what its mode says
float g_view[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};

// in the game's own room, or on the way that once led there
bool Under(const float* p) { return p[0] > -1294.8f && p[0] < -1280.7f && p[1] > -10.5f && p[1] < -4.2f && p[2] > -796.9f && p[2] < -783.7f; }

struct Box {  // from above: x, z of two corners
    float x0, z0, x1, z1;
};
constexpr float kWide = 0.3f;  // half the player

// where the player's middle may be on the way down
constexpr Box kWay{kWest + kWide, -786.5f, kEast - kWide, -781.2f};
bool FreeWay(float* p) {
    const float x = p[0], y = p[1], z = p[2];
    p[0] = std::clamp(x, kWay.x0, kWay.x1), p[2] = std::clamp(z, kWay.z0, kWay.z1);
    const float floor = Stairs(p[2]);
    p[1] = std::max(std::min(y, std::max(Roof(p[2]) - 0.95f, floor + kFeet + 0.1f)), floor + kFeet - 0.15f);
    return std::fabs(p[0] - x) + std::fabs(p[2] - z) + std::fabs(p[1] - y) > 0.002f;
}

// room for the camera on the steps and in the yard
bool WayClear(const float* p, bool leaves = true) {
    const float x = p[0], y = p[1], z = p[2];
    if (leaves) {  // they stand on the frame's sloping sides, 20 degrees outwards
        const float dz = z + 783.84f, dy = y - 1.33f, along = dz * 0.914f - dy * 0.405f, up = dz * 0.405f + dy * 0.914f, off = x < kDoorX ? kWest - x : x - kEast;
        if (along > -0.2f && along < 2.67f && up > -0.1f && up < 1.65f && std::fabs(off * 0.94f - up * 0.34f) < 0.2f) return false;
    }
    // the frame's sides, higher towards the house, the open doors on them, its lower edge
    if (z > -783.9f && z < -781.3f && y > 0) {
        const float top = 0.92f + std::max(0.0f, -781.55f - z) * 0.56f, out = x < kDoorX ? kWest - x : x - kEast;
        if (y < top + 0.12f && out > -0.15f && out < 0.35f) return false;
        if (z > -781.65f && y < 1.05f) return false;
    }
    if (z < -783.4f && x < -1288 && x > -1306 && y > 6.4f) return true;  // over the eaves the game knows its way
    if ((z > -783.35f && y > 1.0f) || (z > -781.2f && y > 0.5f)) return true;  // the yard
    return x > kWest + 0.22f && x < kEast - 0.22f && z > kFoot - 0.05f && z < -781.75f && y > Stairs(z) + 0.2f && y < (z < -783.35f ? std::min(Roof(z), 1.3f) : 1e3f) - 0.15f;
}

// ---- what is drawn: quads of position, texture coordinates and colour, a section for each material

struct Corner {
    float x, y, z, u, v;
    uint32_t c;
};
struct Part {
    uint32_t mesh, section;  // whose material
    std::vector<Corner> v;
    uint32_t at = 0;         // our section, 0x60 bytes
    uint32_t from = 0;       // the mesh, once the game has drawn with it
};
Part g_parts[3] = {{kHouse, 5, {}}, {kHouse, 11, {}}, {kFringe, 0, {}}};
uint32_t g_mesh = 0;

uint32_t Grey(float c) {
    const uint32_t r = uint32_t(c), g = uint32_t(c * 0.9f);
    return 0xFF000000 | r << 16 | g << 8 | g;
}
// seen from the side n points to: the front of a quad goes round the other way
void Quad(Part& to, Corner a, Corner b, Corner c, Corner d, float nx, float ny, float nz) {
    const float e[3] = {b.x - a.x, b.y - a.y, b.z - a.z}, f[3] = {c.x - a.x, c.y - a.y, c.z - a.z};
    const float dot = (e[1] * f[2] - e[2] * f[1]) * nx + (e[2] * f[0] - e[0] * f[2]) * ny + (e[0] * f[1] - e[1] * f[0]) * nz;
    if (dot > 0) std::swap(b, d);
    for (const Corner& k : {a, b, c, d}) to.v.push_back(k);
}

void Shape() {
    Part &wood = g_parts[0], &wall = g_parts[1], &grass = g_parts[2];
    // the steps, as the five of the house: a strip of the picture for each face
    auto flat = [&](float y, float z0, float z1, float c) {
        Quad(wood, {kEast, y, z0, 0.28f, 0.97f, Grey(c)}, {kWest, y, z0, 0.28f, 0.03f, Grey(c)}, {kWest, y, z1, 0, 0.03f, Grey(c)}, {kEast, y, z1, 0, 0.97f, Grey(c)}, 0, 1, 0);
    };
    for (int i = 0; i < kSteps; i++) {
        const float y = kStepsY - kRise * i, z = kStepsZ - kRun * i, c = 150;
        Quad(wood, {kEast, y, z, 0.28f, 0.97f, Grey(c * 0.6f)}, {kWest, y, z, 0.28f, 0.03f, Grey(c * 0.6f)}, {kWest, y - kRise, z, 0, 0.03f, Grey(c * 0.5f)},
             {kEast, y - kRise, z, 0, 0.97f, Grey(c * 0.5f)}, 0, 0, -1);
        flat(y - kRise, z, i < kSteps - 1 ? z - kRun : kFoot, c);
    }
    // the ring of grass between the top step and the frame
    Quad(wood, {kEast + 0.25f, 0.235f, -781.6f, 0.28f, 1, Grey(150)}, {kWest - 0.25f, 0.235f, -781.6f, 0.28f, 0, Grey(150)}, {kWest - 0.25f, 0.235f, -781.38f, 0.15f, 0, Grey(150)},
         {kEast + 0.25f, 0.235f, -781.38f, 0.15f, 1, Grey(150)}, 0, 1, 0);
    for (int side = 0; side < 2; side++) {
        const float a = side ? kEast - 0.01f : kWest + 0.01f, b = side ? kEast + 0.25f : kWest - 0.25f;
        Quad(wood, {a, 0.235f, -783.9f, 0.28f, 1, Grey(130)}, {b, 0.235f, -783.9f, 0.15f, 1, Grey(130)}, {b, 0.235f, -781.5f, 0.15f, 0, Grey(130)}, {a, 0.235f, -781.5f, 0.28f, 0, Grey(130)}, 0, 1, 0);
    }
    // the side walls, from the pit's on, the roof along the steps
    const float up0 = 1.3f, z0 = -783.64f, zr = -783.89f - (up0 - kHallTop) / kSlope;
    for (int side = 0; side < 2; side++) {
        const float x = side ? kEast + 0.01f : kWest - 0.01f, n = side ? -1.0f : 1.0f;
        auto at = [&](float y, float z, float c) { return Corner{x, y, z, side ? z : -z, -y, Grey(c * 1.6f)}; };
        Quad(wall, at(up0 + 0.1f, z0, 90), at(-1.6f, z0, 70), at(kHall - 0.4f, kFoot, 70), at(kHallTop + 0.1f, kFoot, 90), n, 0, 0);
    }
    const float w = kWest - 0.1f, e = kEast + 0.1f;  // a little into the walls: no light through the seams
    auto roof = [&](float ya, float za, float yb, float zb, float c) {
        Quad(wall, {w, ya, za, w, za, Grey(c)}, {e, ya, za, e, za, Grey(c)}, {e, yb, zb, e, zb, Grey(c)}, {w, yb, zb, w, zb, Grey(c)}, 0, -1, 0);
    };
    roof(up0, -783.89f, kHallTop, zr, 95);
    roof(kHallTop, zr, kHallTop, kFoot, 100);
    // the grass at the foot of the wall, west of the doors: Trim() cuts the strip that went on over the hole
    auto blade = [&](float x, float z, float v) { return Corner{x, z < -783.5f ? 0.25f : 0.24f, z, 5.77f - (x + 1299.96f) * 0.3136f, v, 0xFFFFFFFF}; };
    Quad(grass, blade(-1299.96f, -783.97f, 1), blade(-1294.76f, -783.97f, 1), blade(-1294.76f, -783.11f, 0), blade(-1299.96f, -783.11f, 0), 0, 1, 0);
}

// ---- what the player stands on: slabs as the game's (subdivision_node_large_obb: type 7, middle +4, axes +0x18, half sizes
// +0x3C), in a list as its queries make them (next, slab, -, 0: not an entity, 0)
constexpr int kSlabs = 7;
uint32_t g_slabs = 0;  // kSlabs lists' nodes of 0x20, then the slabs of 0x50
void Slab(uint8_t* base, int i, float x0, float x1, float ya, float za, float yb, float zb, bool along_x) {
    // the upper side runs from (ya, za) to (yb, zb), or with along_x from (x0, ya) to (x1, yb) between za and zb
    const uint32_t node = g_slabs + i * 0x20, at = g_slabs + kSlabs * 0x20 + i * 0x50;
    const float run = along_x ? x1 - x0 : zb - za, rise = yb - ya, len = std::hypot(run, rise), c = run / len, s = rise / len, half = 0.6f;
    float ax[9], size[3];
    if (along_x) {
        const float a[9] = {c, s, 0, -s, c, 0, 0, 0, 1};
        std::memcpy(ax, a, sizeof ax);
        size[0] = len / 2, size[1] = half, size[2] = (zb - za) / 2;
    } else {
        const float a[9] = {1, 0, 0, 0, c, -s, 0, s, c};
        std::memcpy(ax, a, sizeof ax);
        size[0] = (x1 - x0) / 2, size[1] = half, size[2] = len / 2;
    }
    const float mid[3] = {(x0 + x1) / 2 - ax[3] * half, (ya + yb) / 2 - ax[4] * half, (za + zb) / 2 - ax[5] * half};
    X86_MEM8(at) = 7;
    X86_MEM8(at + 1) = 2;
    std::memcpy(X86_HOST(at + 4), mid, 12);
    std::memcpy(X86_HOST(at + 0x18), ax, 36);
    std::memcpy(X86_HOST(at + 0x3C), size, 12);
    X86_MEM32(node) = i + 1 < kSlabs ? node + 0x20 : 0;
    X86_MEM32(node + 4) = at;
}
void Slabs(uint8_t* base) {
    if (g_slabs) return;
    g_slabs = mem::AllocSystem(kSlabs * 0x70, 16);
    const float w = kWest - 0.3f, e = kEast + 0.3f;
    Slab(base, 0, w, e, 0.6f, -781.41f, 0.18f, -779.9f, false);  // over the frame's lower edge
    Slab(base, 1, w, e, 0.6f, -781.54f, 0.6f, -781.40f, false);
    Slab(base, 2, w, e, kHall, -781.7f - (0.24f - kHall) / kSlope, 0.24f + 0.15f * kSlope, -781.55f, false);
    Slab(base, 3, w, e, kHall, -787.3f, kHall, -785.4f, false);
    // out of the pit over that edge. The game looks 0.8 m ahead at the player's middle: a slab's end that shows there,
    // by centimetres, is a wall to one who walks slowly. The edge is 0.84 high, but the ramp floats over the steps
    Slab(base, 4, w, e, -1.574f, -784.2f, 0.6f, -781.55f, false);
    Slab(base, 5, w, -1289.8f, kHall, -787.3f, kHall, -785.8f, false);  // the hall goes on to the room
    Slab(base, 6, w, e, 6.4f, -783.64f, 1.3f, -783.639f, false);  // the house's wall over the doors: a jump against it went in
}
// from here on only they count, not the ground nor the house: the way down with the doors open
bool Below(const float* p) {
    const float x = p[0], y = p[1], z = p[2];
    if (g_zone != 1 && g_open < 0.6f) return false;
    return x > kWest - 0.1f && x < kEast + 0.1f && z > kFoot && z < -780.6f && y < (z > -783.64f ? 5.0f : Roof(z) + 0.3f) && y > (z > -781.7f ? -0.5f : Stairs(z) - 1.2f);
}
uint32_t RoomList(uint8_t* base, const float* p, uint32_t list) {
    if (!g_loaded || !g_slabs || p[0] < -1298 || p[0] > -1280 || p[2] < -798 || p[2] > -778 || p[1] < -12 || p[1] > 6) return list;
    if (!Below(p)) return list;
    X86_MEM32(g_slabs + (kSlabs - 1) * 0x20) = 0;
    return g_slabs;
}

}  // namespace

#ifdef _WIN32
bool MomentsShutCellar();  // story_moments.cpp: the doors shut, whoever is near
bool MomentsShutHouse();
#else
static bool MomentsShutCellar() { return false; }
static bool MomentsShutHouse() { return false; }
#endif
int HeroKind(uint8_t* base);  // peter.cpp: 1 Spider-Man, 2 Venom, 3 Peter
static bool g_porch = false;  // the player is before the doors, which open but for Venom
bool CellarPorch() { return g_porch; }
float CellarOpen() { return g_open; }
bool CellarThere() { return g_loaded; }
bool CellarWay() { return g_zone == 1; }

uint32_t RopeList(uint8_t* base, const float* p, uint32_t list);  // web_ropes.cpp: what holds the player on a rope
void RopeStep(X86Context& ctx, uint8_t* base);                    // the same: each step of the game
void RopeDraw(X86Context& ctx, uint8_t* base);                    // once a scene
// house.cpp: the rooms above
uint32_t HouseList(uint8_t* base, const float* p, uint32_t list);
void HouseStep(uint8_t* base, float* p, bool free, bool shut, bool& moved);
bool HouseMesh(uint8_t* base, uint32_t mesh);
void HouseGone();
bool HouseIn();
bool HouseReady();
void PeterLost(const float* at);  // peter.cpp
int HouseCellar();
bool HouseHall();
bool HouseLowCamera();
bool HouseClear(const float* p, bool leaves = true);  // leaves: the doors inside are in the way too
void HouseFunnel(float* p, float how);
void HouseFind(uint8_t* base, uint32_t region);
void HouseFindUp(uint8_t* base, uint32_t region);
void HouseUpGone();
void HouseShellGone();
bool HouseWithin();
float HouseDoor();  // the front door: 0 shut, 1 open
float HouseSwung(int i);
void HouseDraw(X86Context& ctx, uint8_t* base);
static uint32_t ListFor(uint8_t* base, const float* p, uint32_t list) { return RopeList(base, p, RoomList(base, p, HouseList(base, p, list))); }

X86_EXTERN_FUNC(sub_00132EC0);  // subdivision_node_obb_base::get_extents(box): its low corner to edi, its high one to esi
X86_EXTERN_FUNC(__imp__sub_0013A410);  // terrain in edi, a district's number: locks it
X86_EXTERN_FUNC(__imp__sub_0013A470);  // the same: unlocks it
X86_EXTERN_FUNC(__imp__sub_000D2050);  // an entity (esi) put at a point (edi), one argument
X86_EXTERN_FUNC(__imp__sub_00137A40);
X86_EXTERN_FUNC(__imp__sub_000B6C00);
X86_EXTERN_FUNC(__imp__sub_002F9950);
X86_EXTERN_FUNC(__imp__sub_0012BB40);
X86_EXTERN_FUNC(__imp__sub_0012BF40);
X86_EXTERN_FUNC(__imp__sub_0012B820);

X86_FUNC(sub_0012BB40) {  // local_collision::get_closest_line_intersection: list in eax, two points at [esp+4]
    float p[3];
    std::memcpy(p, X86_HOST(X86_MEM32(ctx.esp + 4)), sizeof p);
    ctx.eax = ListFor(base, p, ctx.eax);
    __imp__sub_0012BB40(ctx, base);
}
X86_FUNC(sub_0012BF40) {  // local_collision::get_all_capsule_intersections: the same, a radius after the points
    float p[3];
    std::memcpy(p, X86_HOST(X86_MEM32(ctx.esp + 4)), sizeof p);
    ctx.eax = ListFor(base, p, ctx.eax);
    __imp__sub_0012BF40(ctx, base);
}
X86_FUNC(sub_0012B820) {  // local_collision::get_closest_sphere_intersection: list in ecx, the middle at eax
    float p[3];
    std::memcpy(p, X86_HOST(ctx.eax), sizeof p);
    ctx.ecx = ListFor(base, p, ctx.ecx);
    __imp__sub_0012B820(ctx, base);
}

static uint32_t Section(uint8_t* base, uint32_t mesh, uint32_t i) { return X86_MEM32(X86_MEM32(mesh + 0xC) + i * 8 + 4); }

// The two meshes of the game that are in the way, changed in memory each time they are loaded. Corners are 24 bytes:
// position, texture coordinates, colour
static void Trim(uint8_t* base, uint32_t house, uint32_t fringe) {
    auto corner = [&](uint32_t section, uint32_t i, float* p) {
        const uint32_t at = X86_MEM32(section + 0x44) + i * X86_MEM32(section + 0x50);
        std::memcpy(p, X86_HOST(at), 12);
        return at;
    };
    float p[3];
    // the pit's black floor and end wall drawn together to a point under the last step; its darkness made that of the room.
    // The house's own axes: x is 787.75 + z of the city the other way, z its x + 1288.78
    static uint32_t done = 0;
    const uint32_t steps = Section(base, house, 5), walls = Section(base, house, 11);
    if (done != X86_MEM32(steps + 0x44) || X86_MEM8(X86_MEM32(steps + 0x44) + 23) != 254) {
        for (const uint32_t s : {steps, walls})
            for (uint32_t i = 0; i < X86_MEM32(s + 0x40); i++) {
                const uint32_t at = corner(s, i, p);
                const float x = p[2] - 1288.78f, y = p[1] + 9.11f, z = -787.75f - p[0];
                if (x < kWest - 0.1f || x > kEast + 0.1f || z > -781.5f || z < -786.1f || y > 1.4f) continue;
                if (s == steps && (y < -1.5f || z < -785.9f)) {
                    const float hidden[3] = {-787.75f + 783.75f, -1.45f - 9.11f, -1293.0f + 1288.78f};
                    std::memcpy(X86_HOST(at), hidden, sizeof hidden);
                }
                if (X86_MEM8(at + 20) < 130) X86_MEM8(at + 20) = X86_MEM8(at + 21) = X86_MEM8(at + 22) = 130;
            }
        done = X86_MEM32(steps + 0x44);
        X86_MEM8(done + 23) = 254;  // changed: a fresh copy has 255 there
    }
    // the grass over the hole: from the doors' east side on
    const uint32_t grass = Section(base, fringe, 0);
    for (uint32_t i : {68u, 71u}) {
        const uint32_t at = corner(grass, i, p);
        if (p[0] > -1299.9f || p[2] < -784 || p[2] > -783) continue;
        X86_MEMF32(at) = -1291.26f;
        X86_MEMF32(at + 12) = 3.04f;
    }
    // the strip on the house's other side: not into the cellar and its stair, which come up to the wall
    for (uint32_t i : {72u, 73u}) {
        const uint32_t at = corner(grass, i, p);
        if (p[2] > -793.5f && p[2] < -793.3f) X86_MEMF32(at + 8) = -793.56f;
    }
}

static void Draw(X86Context& ctx, uint8_t* base) {
    uint32_t from[3];
    for (int i = 0; i < 3; i++) {
        from[i] = g_parts[i].from;
        if (!from[i] || X86_MEM32(from[i]) != g_parts[i].mesh || X86_MEM32(from[i] + 8) <= g_parts[i].section) return;
    }
    Trim(base, from[0], from[2]);
    if (!g_mesh) {
        Shape();
        g_mesh = mem::AllocSystem(0x80 + 3 * 0xA0, 64);
        const float ball[4] = {-1293, -1, -784, 1};
        std::memcpy(X86_HOST(g_mesh + 0x20), ball, sizeof ball);
        X86_MEMF32(g_mesh + 0x30) = 9;
        X86_MEM32(g_mesh + 8) = 3;
        X86_MEM32(g_mesh + 0xC) = g_mesh + 0x40;
        for (int i = 0; i < 3; i++) {
            Part& part = g_parts[i];
            part.at = g_mesh + 0x80 + i * 0xA0;
            X86_MEM32(g_mesh + 0x40 + i * 8 + 4) = part.at;
            const uint32_t bytes = uint32_t(part.v.size() * sizeof(Corner)), at = mem::AllocContiguousHost(bytes, 64);
            if (at) std::memcpy(X86_HOST(at), part.v.data(), bytes);
            // a vertex buffer: one reference, where it is
            X86_MEM32(part.at + 0x80) = 1;
            X86_MEM32(part.at + 0x84) = at & 0x7FFFFFFF;
            X86_MEM32(part.at + 0x90) = at;
        }
    }
    for (int i = 0; i < 3; i++) {
        const Part& part = g_parts[i];
        std::memcpy(X86_HOST(part.at), X86_HOST(Section(base, from[i], part.section)), 0x60);
        std::memcpy(X86_HOST(part.at + 0x10), X86_HOST(g_mesh + 0x20), 0x14);
        const uint32_t n = uint32_t(part.v.size());
        X86_MEM32(part.at + 0x28) = 8;  // quads, in order
        X86_MEM32(part.at + 0x2C) = X86_MEM32(part.at + 0x30) = 0;
        X86_MEM32(part.at + 0x40) = n;
        X86_MEM32(part.at + 0x44) = X86_MEM32(part.at + 0x90);
        X86_MEM32(part.at + 0x48) = n * uint32_t(sizeof(Corner));
        X86_MEM32(part.at + 0x4C) = part.at + 0x80;
        X86_MEM32(part.at + 0x50) = sizeof(Corner);
        X86_MEM32(part.at + 0x5C) = 0;
    }
    const auto kept = ctx;
    ctx.esp = (ctx.esp - 0x200) & ~15u;
    const uint32_t m = ctx.esp + 0x100;
    std::memset(X86_HOST(m), 0, 64);
    for (int i = 0; i < 4; i++) X86_MEMF32(m + i * 20) = 1;
    X86_MEM32(ctx.esp) = g_mesh;
    X86_MEM32(ctx.esp + 4) = m;
    X86_MEM32(ctx.esp + 8) = X86_MEM32(ctx.esp + 12) = 0;
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_002F9950(ctx, base);  // nglListAddMesh
    ctx = kept;
}

// project_view_frustum: the outline of the view on the ground, the districts in it are drawn. From under the ground, looking
// up, there is none: it gets a view from high over the doors instead (the eye, then the view's four far corners)
X86_EXTERN_FUNC(__imp__sub_00111BC0);
X86_FUNC(sub_00111BC0) {
    constexpr uint32_t kEye = 0x00515C58;
    if (!g_zone && !HouseLowCamera()) return __imp__sub_00111BC0(ctx, base);
    const uint32_t corners = X86_MEM32(kEye + 0x3C);
    float kept[15], view[15] = {kDoorX, 60, kDoorZ};
    std::memcpy(kept, X86_HOST(kEye), sizeof kept);
    for (int i = 0; i < 4; i++) {
        view[3 + i * 3] = kDoorX + (i == 1 || i == 2 ? 45.0f : -45.0f);
        view[4 + i * 3] = -2;
        view[5 + i * 3] = kDoorZ + (i >= 2 ? 45.0f : -45.0f);
    }
    std::memcpy(X86_HOST(kEye), view, sizeof view);
    X86_MEM32(kEye + 0x3C) = 4;
    __imp__sub_00111BC0(ctx, base);
    std::memcpy(X86_HOST(kEye), kept, sizeof kept);
    X86_MEM32(kEye + 0x3C) = corners;
}

// whether an entity (edi) is in a room; asked of the camera before the world is drawn, and then neither the city nor its sky is
X86_EXTERN_FUNC(__imp__sub_000D53B0);
X86_FUNC(sub_000D53B0) {
    const bool world = X86_MEM32(ctx.esp) == 0x0012C536;
    __imp__sub_000D53B0(ctx, base);
    if (world && (g_zone || HouseLowCamera() || HouseWithin() || HouseIn())) ctx.eax &= ~0xFFu;  // our cellar is open to the garden and the rooms above, those have windows
}

X86_FUNC(sub_000B6C00) {  // a mesh put into the scene; from wds_render_manager one of the districts'
    const bool district = X86_MEM32(ctx.esp) == 0x001126F6;
    const uint32_t mesh = X86_MEM32(ctx.esp + 4);
    for (Part& part : g_parts)
        if (mesh && part.from != mesh && X86_MEM32(mesh) == part.mesh) {
            part.from = mesh;
            LOGI("basement: mesh %08X at %08X", part.mesh, mesh);
        }
    if (mesh && HouseMesh(base, mesh)) ctx.esp += 4;  // its return
    else __imp__sub_000B6C00(ctx, base);
    if (district) RopeDraw(ctx, base);
    static uint32_t scene = 0, frame = 0;
    if (!g_loaded || !district || (scene == X86_MEM32(kScene) && frame == X86_MEM32(kFrame))) return;
    scene = X86_MEM32(kScene), frame = X86_MEM32(kFrame);
    Draw(ctx, base);
    HouseDraw(ctx, base);
}

static void Lock(X86Context& ctx, uint8_t* base, bool locked, uint32_t which = kDistrict) {
    const auto kept = ctx;
    ctx.esp -= 64;
    X86_MEM32(ctx.esp) = which;
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    (locked ? __imp__sub_0013A410 : __imp__sub_0013A470)(ctx, base);
    ctx = kept;
    (which == kDistrict ? g_unlocked : g_unlocked_up) = !locked;
    LOGI("basement: %u %s", which, locked ? "locked" : "unlocked");
}

static void Put(X86Context& ctx, uint8_t* base, uint32_t who, const float* where) {
    const auto kept = ctx;
    ctx.esp -= 64;
    const uint32_t at = ctx.esp + 32;
    std::memcpy(X86_HOST(at), where, 12);
    ctx.esi = who;
    ctx.edi = at;
    X86_MEM32(ctx.esp) = 0;
    ctx.esp -= 4;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_000D2050(ctx, base);
    ctx = kept;
}

static uint32_t Region(uint8_t* base, uint32_t terrain, uint32_t which = kDistrict) {
    const uint32_t list = X86_MEM32(terrain), n = X86_MEM32(terrain + 12);
    static uint32_t lasts[2] = {};
    uint32_t& last = lasts[which == kBedroom];
    if (last < n)
        if (const uint32_t r = X86_MEM32(list + last * 4); r && X86_MEM32(r + 0xC0) == which) return r;
    for (uint32_t i = 0; i < n; i++)
        if (const uint32_t r = X86_MEM32(list + i * 4); r && X86_MEM32(r + 0xC0) == which) return last = i, r;
    return 0;
}

// a mission of the story runs: its script is called s and its number (s02_workout); the city's events (pn12_...) and the
// races (lm_...) are missions to the game too
static bool InStory(uint8_t* base) {
    const uint32_t missions = X86_MEM32(kMissions), script = missions ? X86_MEM32(missions + 0x40) : 0;
    const uint32_t name = script ? X86_MEM32(script + 8) : 0;
    return !missions || (name && X86_MEM8(name) == 's' && X86_MEM8(name + 1) >= '0' && X86_MEM8(name + 1) <= '9');
}

int CellarZone() { return g_zone ? 1 : HouseCellar(); }  // for others: 0 in the city or upstairs, 1 on the ways down, 2 in the room
bool StoryMission(uint8_t* base) { return InStory(base); }

X86_FUNC(sub_00137A40) {  // terrain::frame_advance, terrain in edi
    RopeStep(ctx, base);
    g_steps++;
    const uint32_t terrain = ctx.edi, world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    const uint32_t region = hero && X86_MEM32(hero + 0x14) ? Region(base, terrain) : 0;
    if (!region) {
        g_loaded = false, g_open = 0, g_zone = 0, g_porch = false;  // what is unlocked stays noted: the hero may only be changed
        return __imp__sub_00137A40(ctx, base);
    }
    float p[3];
    std::memcpy(p, X86_HOST(X86_MEM32(hero + 0x14) + 0x30), sizeof p);
    const float s = FrameSeconds(), away = std::hypot(p[0] - kDoorX, p[2] - kDoorZ);
    const bool scene = X86_MEM8(kCutScenes + 0xE1) || X86_MEM8(kCutScenes + 0xE2);
    // agent knob "tale" 1: as if a mission of the story ran and had unlocked Peter's room for a scene
    const bool tale = agent::On() && agent::Knob("tale") > 0, free = !scene && !InStory(base) && !tale;

    // a mission that starts meanwhile finds it unlocked, and does as it likes with it; far off it gets the place in memory back
    if (free || (!scene && away > 90 && g_unlocked)) {
        const bool locked = X86_MEM32(region + 0x50) & kLocked;
        if (locked && (g_zone || away < 60)) Lock(ctx, base, false);
        else if (!locked && g_unlocked && !g_zone && away > 90) Lock(ctx, base, true);
    }
    g_loaded = X86_MEM32(region + 0x50) & kLoaded;
    const uint32_t up = Region(base, terrain, kBedroom);
    if (up && (free || (!scene && away > 90 && g_unlocked_up))) {
        const bool locked = X86_MEM32(up + 0x50) & kLocked;
        if (locked && away < 60) Lock(ctx, base, false, kBedroom);
        else if (!locked && g_unlocked_up && away > 90) Lock(ctx, base, true, kBedroom);
    }
    if (up && tale && X86_MEM32(up + 0x50) & kLocked) Lock(ctx, base, false, kBedroom);
    if (up && X86_MEM32(up + 0x50) & kLoaded) HouseFindUp(base, up);
    else HouseUpGone();
    if (g_loaded) Slabs(base), HouseFind(base, region);
    else HouseGone();

    // where the player is: the way down begins on the first steps and ends at their foot, in the house's hall
    const int was = g_zone;
    static float before[3];
    static float g_deep = 0;  // seconds in the game's own room
    const bool between = p[0] > kWest && p[0] < kEast;
    if (std::hypot(p[0] - before[0], p[1] - before[1], p[2] - before[2]) > 3) g_zone = 0;  // put elsewhere by the game: look anew
    if (scene || !g_loaded || away > 25) g_zone = 0;
    else if (g_zone == 1 && ((p[2] > -781.6f && p[1] > 0.6f) || (p[2] > -783.6f && p[1] > 1.7f) || p[2] < kFoot - 0.04f)) g_zone = 0;
    else if (g_zone == 0 && free && g_open > 0.6f && between && p[1] < 1.4f && p[1] > -2 && p[2] < -781.6f && p[2] > -785) g_zone = 1;
    else if (g_zone == 0 && between && p[1] < std::min(Roof(p[2]), Stairs(p[2]) + 1.5f) && p[1] > -3 && p[2] > kFoot && p[2] < -782) g_zone = 1;
    if (g_zone != was) LOGI("basement: zone %d to %d at %.2f %.2f %.2f", was, g_zone, p[0], p[1], p[2]);

    const bool near_doors = free && g_loaded && away < 4.5f && p[1] > -1 && p[1] < 5;
    g_porch = near_doors;
    const bool open = !MomentsShutCellar() && HouseReady() && ((near_doors && HeroKind(base) != 2) || g_zone == 1 || HouseHall());
    g_open = std::clamp(g_open + (open ? s / 0.7f : -s / 0.9f), 0.0f, 1.0f);

    // a mission or a cut scene of the story left him in the game's own room, which has no way out: the same place in ours
    g_deep = free && Under(p) ? g_deep + s : 0;
    if (g_deep > 1 && HouseReady()) {
        float to[3] = {p[0] + kDeep[0], p[1] + kDeep[1] + 0.05f, p[2] + kDeep[2]};
        const bool room = HouseClear(to);
        if (!room) to[0] = -1281.7f, to[1] = -1.8f, to[2] = -788.4f;
        Put(ctx, base, hero, to);
        g_deep = 0;
        LOGI("basement: from the game's own room to ours%s", room ? "" : ", its middle");
    } else if (free && !g_loaded && (Under(p) || g_zone)) {  // there without the room (a saved game?): nothing to stand on
        PeterLost(p);
        Put(ctx, base, hero, kOutside);
        LOGI("basement: not loaded, put outside");
    } else if (g_zone && FreeWay(p)) {
        // the player's place in the city and in what holds them, the same with nothing
        for (const uint32_t m : {X86_MEM32(hero + 0x14), X86_MEM32(hero + 0xC)})
            if (m) std::memcpy(X86_HOST(m + 0x30), p, sizeof p);
    }
    bool moved;
    HouseStep(base, p, free, MomentsShutHouse(), moved);
    if (moved && !g_zone)
        for (const uint32_t m : {X86_MEM32(hero + 0x14), X86_MEM32(hero + 0xC)})
            if (m) std::memcpy(X86_HOST(m + 0x30), p, sizeof p);
    std::memcpy(before, p, sizeof before);
    static float last[3];
    const float dx = p[0] - last[0], dz = p[2] - last[1], dy = p[1] - last[2];
    last[0] = p[0], last[1] = p[2], last[2] = p[1];
    const float part = std::min(1.0f, s * 6);
    if (s > 0 && std::hypot(dx, dz) < 1) g_walk[0] += (dx / s - g_walk[0]) * part, g_walk[1] += (dz / s - g_walk[1]) * part, g_rise += (std::clamp(dy / s, -5.0f, 5.0f) - g_rise) * part;
    __imp__sub_00137A40(ctx, base);
}

// crowd.cpp, before a conglomerate is drawn: the cellar doors turned about their hinges. The object's two parts (+0xC0)
// have their place in the city at [+0x14]: along the hinge, off the door, across it, the hinge
void CellarDoors(uint8_t* base, uint32_t e) {
    constexpr uint32_t kLeft = 0x70DF26D0, kRight = 0x8D32C883;
    if (X86_MEM32(e + 0x10) != kHouseId || X86_MEM16(e + 0xC4) != 2) return;
    static uint32_t whose = 0;
    static float shut[2][8];
    static float drawn = 0;
    if (whose != e) {
        whose = 0;
        if (g_open > 0 && drawn > 0) return;
    }
    if (g_open == 0 && drawn == 0 && whose == e) return;
    for (int i = 0; i < 2; i++) {
        const uint32_t part = X86_MEM32(X86_MEM32(e + 0xC0) + uint32_t(i) * 4), id = X86_MEM32(part + 0x10), m = X86_MEM32(part + 0x14);
        if ((id != kLeft && id != kRight) || !m) return;
        if (whose != e) std::memcpy(shut[i], X86_HOST(m + 0x10), sizeof shut[i]);
        const float t = g_open * g_open * (3 - 2 * g_open), a = (id == kRight ? kOpen : -kOpen) * t, c = std::cos(a), n = std::sin(a);
        float r[8];
        std::memcpy(r, shut[i], sizeof r);
        for (int k = 0; k < 3; k++) r[k] = shut[i][k] * c - shut[i][4 + k] * n, r[4 + k] = shut[i][4 + k] * c + shut[i][k] * n;
        std::memcpy(X86_HOST(m + 0x10), r, sizeof r);
    }
    whose = e, drawn = g_open;
}

// camera.cpp, after the game's camera about the player: the stick (-1 to 1) and the mouse (radians) turn ours, which
// stops short of the walls. It comes in from where the game's is and hands back to it. po: position, ahead, up
bool RoomCamera(uint8_t* base, uint32_t po, uint32_t target, float stick_x, float stick_y, float mouse_x, float mouse_y) {
    float aim[3], out[9];
    std::memcpy(aim, X86_HOST(target), sizeof aim);
    std::memcpy(out, X86_HOST(po), sizeof out);
    const float s = FrameSeconds();
    // before the front door already: the game's camera is stopped by the house's front, which he goes through
    const float to_front = -1271.1f - aim[0], going = std::clamp(-g_walk[0], 0.0f, 8.0f) * 0.3f;
    const bool level = aim[1] > 0.2f && aim[1] < (g_mix > 0 ? 9 : 4);  // a jump there is no way out
    const bool porch = level && HouseDoor() > 0 && std::fabs(aim[2] + 790.99f) < 1.7f && to_front < 0.6f && to_front + going > -2.2f;
    const bool front = level && to_front < 5 && to_front > -8 && std::fabs(aim[2] + 790.99f) < 6;
    const bool here = g_zone || HouseIn() || porch;
    // by the open garden doors the game's camera is held off their leaves, which it does not know, and the house
    const bool yard = aim[2] > -786.5f && std::fabs(aim[0] - kDoorX) < 6 && aim[2] < -774 && aim[1] < 4 && g_loaded && g_open > 0.05f;
    static bool behind = false, held = false;  // it was held and is not where the game's is yet
    const auto clear = [](const float* p) { return HouseClear(p) || WayClear(p); };
    if (g_mix <= 0) {
        if (!here && !yard && !behind) return g_room = false, g_far = 0, false;
        g_yaw = std::atan2(-out[3], -out[5]), g_pitch = std::clamp(std::asin(std::clamp(-out[4], -1.0f, 1.0f)), 0.0f, 0.7f);
        if (!g_zone) g_pitch = std::min(g_pitch, 0.22f);  // the ceiling is low
        g_reach = std::clamp(std::hypot(out[0] - aim[0], out[1] - aim[1], out[2] - aim[2]), 1.0f, 3.4f);
        g_still = 0;
        g_top = aim[1] + 1.35f;
        // the game moves its camera once more after its mode placed it: ours sets out from what was seen
        const bool near_by = std::hypot(g_seen[0] - out[0], g_seen[1] - out[1], g_seen[2] - out[2]) < 2.5f;
        for (int i = 0; i < 6; i++) g_lag[i] = near_by && here ? g_seen[i] - out[i] : 0;
    }
    g_mix = std::clamp(g_mix + (here ? s / 0.5f : -s / 0.6f), 0.0f, 1.0f);
    if (g_mix <= 0 && !yard && !behind) return g_room = false, g_far = 0, false;
    if (const float whole = g_mix * g_mix * (3 - 2 * g_mix); g_mix > 0)
        for (int i = 0; i < 6; i++) out[i] += g_lag[i] * (1 - whole);
    aim[1] += 0.35f;
    if (aim[2] > -784.3f && aim[2] < -783.3f && aim[1] > 1.1f && yard) aim[2] = -783.3f;  // on the house's wall
    const auto free_of_walls = [](const float* p) { return HouseClear(p, false) || WayClear(p); };
    if (!free_of_walls(aim)) {  // a jump's head touches the ceiling, or a shoulder a wall
        const float at[3] = {aim[0], aim[1], aim[2]};
        const auto beside = [&] {
            for (int k = 1; k <= 4; k++)
                for (int i = 0; i < 4; i++) {
                    aim[0] = at[0] + (i == 0 ? 0.1f : i == 1 ? -0.1f : 0) * k, aim[2] = at[2] + (i == 2 ? 0.1f : i == 3 ? -0.1f : 0) * k;
                    if (free_of_walls(aim)) return true;
                }
            aim[0] = at[0], aim[2] = at[2];
            return false;
        };
        if (!beside()) {
            for (int k = 0; k < 24 && !free_of_walls(aim); k++) aim[1] -= 0.05f;
            if (!free_of_walls(aim)) aim[1] = at[1];
        }
    }
    // under a low ceiling a jump does not take the camera's eye up with it: there would be no way back from there
    if (g_mix > 0) {
        float up[3] = {aim[0], aim[1], aim[2]};
        for (int k = 0; k < 20 && clear(up); k++) up[1] += 0.05f;
        g_top += std::clamp(up[1] - g_top, -s * 3, s * 8);
        aim[1] = std::min(aim[1], std::max(g_top - 0.6f, aim[1] - 1.2f));
    }
    // how far the camera can go from a place towards d, up to most
    const auto room = [&](const float* a, const float* d, float most) {
        float r = 0.1f;
        for (; r < most; r += 0.08f) {
            const float at[3] = {a[0] + d[0] * (r + 0.08f), a[1] + d[1] * (r + 0.08f), a[2] + d[2] * (r + 0.08f)};
            // it may look past a garden leaf, not be in it; a door the player is just brushing past is not in the way
            if (!HouseClear(at, r > 0.45f) && !WayClear(at, false)) break;
        }
        return std::min(r, most);
    };
    // where the player will be in a moment, less room: it comes in before, not all at once
    const auto soon = [&](const float* d, float most) {
        for (int k = 1; k <= 8; k++) {
            const float t = k * 0.06f;
            float a[3] = {aim[0] + g_walk[0] * t, aim[1] + g_rise * t, aim[2] + g_walk[1] * t};
            // on a doorway's edge they slide past it
            const float pace = std::max(0.1f, std::hypot(g_walk[0], g_walk[1])), x = a[0], z = a[2];
            for (const float side : {0.15f, -0.15f, 0.3f, -0.3f, 0.45f, -0.45f}) {
                if (clear(a)) break;
                a[0] = x + g_walk[1] / pace * side, a[2] = z - g_walk[0] / pace * side;
            }
            if (!clear(a)) continue;
            if (t * 6 < most) most = std::min(most, std::max(room(a, d, most), 0.3f) + t * 6);
        }
        return most;
    };
    g_still = stick_x || stick_y || mouse_x || mouse_y ? 0 : g_still + s;
    g_yaw = std::remainder(g_yaw - stick_x * s * 4 - mouse_x, 2 * kPi);
    g_pitch = std::clamp(g_pitch - stick_y * s * 3.5f + mouse_y, -0.6f, 0.9f);  // mouse up (less than 0) looks up: the eye goes down
    // left alone, it comes round behind a walking player
    const float speed = std::hypot(g_walk[0], g_walk[1]);
    if (g_still > 0.8f && speed > 0.8f) {
        const float off = std::remainder(std::atan2(-g_walk[0], -g_walk[1]) - g_yaw, 2 * kPi);
        if (std::fabs(off) < 2.2f) g_yaw += off * std::min(1.0f, s * 2.2f);
        if (!g_zone) g_pitch += (std::clamp(g_pitch, 0.0f, 0.22f) - g_pitch) * std::min(1.0f, s * 1.5f);  // steep only on the garden's steps
    }
    const float cy = std::cos(g_yaw), sy = std::sin(g_yaw);
    float back[3], reach = 0.1f;
    // with the player's back to a wall there is no room behind them: from higher up then
    // and walking down towards it, from below: room behind (1.6 m is enough) against how far it is from the height asked for.
    // Of the same heights each time (-0.75 to 1.35), so that what is chosen only ever moves the way the player turns it.
    float best = -100, best_back[3] = {};
    for (int k = -1; k <= 42; k++) {
        const float pitch = k < 0 ? g_pitch : -0.75f + k * 0.05f, cp = std::cos(pitch), off = std::fabs(pitch - g_pitch) * 0.6f;
        if (1.6f - off <= best) continue;
        const float to[3] = {cp * sy, std::sin(pitch), cp * cy}, r = room(aim, to, 3.4f), score = std::min(r, 1.6f) - off;
        if (score > best) best = score, reach = r, std::memcpy(best_back, to, sizeof to);
    }
    // from one height to another in steps the eye can follow
    const float want = std::asin(std::clamp(best_back[1], -1.0f, 1.0f));
    g_height = g_mix < 0.1f ? want : g_height + std::clamp(want - g_height, -s * 3, s * (3 + 6 * std::clamp(1.8f - 1.5f * g_reach, 0.0f, 1.0f)));  // quicker over him when it is near
    back[0] = std::cos(g_height) * sy, back[1] = std::sin(g_height), back[2] = std::cos(g_height) * cy;
    reach = room(aim, back, reach);
    // turning past the edge of a doorway it would be thrown at the player: what is to either side holds it back before
    for (int k = 1; k <= 12; k++)
        for (const float side : {k * 0.06f, k * -0.06f}) {
            const float least = k * 0.06f * 4.5f, x = std::cos(g_height) * std::sin(g_yaw + side), z = std::cos(g_height) * std::cos(g_yaw + side);
            for (float r = 0.1f; r + least < reach; r += 0.08f) {
                const float at[3] = {aim[0] + x * (r + 0.08f), aim[1] + back[1] * (r + 0.08f), aim[2] + z * (r + 0.08f)};
                if (!clear(at)) reach = r + least;
            }
        }
    reach = soon(back, reach);
    // no room there: a little to the side, if that is better
    if (reach < 1.4f && g_still > 0.25f && speed > 0.5f && g_mix > 0) {
        float most = reach + 0.3f, way = 0;
        for (const float side : {0.25f, -0.25f, 0.5f, -0.5f, 0.8f, -0.8f}) {
            const float to[3] = {std::cos(g_height) * std::sin(g_yaw + side), back[1], std::cos(g_height) * std::cos(g_yaw + side)};
            if (const float r = soon(to, room(aim, to, 3.0f)); r > most + 0.1f) most = r, way = side > 0 ? 1.0f : -1.0f;
        }
        g_yaw += way * s * 2.2f * std::min(1.0f, 2 * (1.4f - reach));
    }
    // what comes between is passed in some pictures, not in one, where the camera has room on the way
    const auto come = [&](const float* d, float from, float to) {
        for (float r = from - s * 12; r > to; r -= 0.04f) {
            const float at[3] = {aim[0] + d[0] * r, aim[1] + d[1] * r, aim[2] + d[2] * r};
            if (HouseClear(at, false) || WayClear(at, false)) return r;  // through a door's leaf, which is not drawn then
        }
        return to;
    };
    const bool below = aim[2] > -788.5f || aim[1] < 0.3f || HouseIn() || front;
    g_reach = reach < g_reach && below ? come(back, g_reach, reach) : std::min(reach, g_reach + s * 4);
    const float w = g_mix * g_mix * (3 - 2 * g_mix);
    float ahead[3];
    for (int i = 0; i < 3; i++) ahead[i] = out[3 + i] + (-back[i] - out[3 + i]) * w;
    held = behind, behind = false;
    if (g_mix < 1 && (g_mix <= 0 || front || HouseIn() || (aim[2] > -788.5f && aim[0] < -1289))) {
        // by the doors: round the player from one place to the other, always in sight of them
        float to[3], theirs = 0, n = 0;
        for (int i = 0; i < 3; i++) to[i] = out[i] - aim[i], theirs += to[i] * to[i];
        theirs = std::max(0.1f, std::sqrt(theirs));
        for (int i = 0; i < 3; i++) to[i] = to[i] / theirs * (1 - w) + back[i] * w, n += to[i] * to[i];
        n = std::max(1e-3f, std::sqrt(n));
        for (float& a : to) a /= n;
        // the game sees to its own camera, but for the leaves
        float most = g_mix <= 0 ? theirs : soon(to, room(aim, to, theirs + (g_reach - theirs) * w));
        if (g_far <= 0) g_far = theirs;  // from where the game's is
        g_far = most < g_far ? (g_mix > 0 ? come(to, g_far, most) : most) : std::min(most, g_far + s * 8);
        for (; (yard || held) && g_far > 0.5f; g_far -= 0.04f)
            if (const float at[3] = {aim[0] + to[0] * g_far, aim[1] + to[1] * g_far, aim[2] + to[2] * g_far}; WayClear(at) || HouseClear(at) || at[1] > 6) break;
        if (g_mix <= 0 && g_far > theirs - 0.02f) return g_far = 0, g_room = false;
        behind = true;
        // nearer than the game's own it looks at the player, not along with that one
        const float turn = std::max(w, std::clamp(2 * (1 - g_far / theirs), 0.0f, 1.0f));
        for (int i = 0; i < 3; i++) out[i] = aim[i] + to[i] * g_far, ahead[i] = out[3 + i] + (-to[i] - out[3 + i]) * turn;
    } else {
        for (int i = 0; i < 3; i++) out[i] += (aim[i] + back[i] * g_reach - out[i]) * w;
        HouseFunnel(out, std::clamp(4 * std::min(g_mix, 1 - g_mix), 0.0f, 1.0f));
        g_far = g_reach;
    }
    // over the rails of the front steps, not beside them
    if (const float u = -1271.1f - out[0], v = out[2] + 793.64f; front && u > -2.4f && u < 0.1f && g_mix > 0) {
        const float to = std::hypot(std::max({0.0f, -1.45f - u, u}), std::min(std::fabs(v - 1.73f), std::fabs(v - 3.55f)));
        out[1] += std::max(0.0f, 2.25f - 1.6f * std::max(0.0f, to - 0.1f) - out[1]) * std::min(1.0f, g_mix * 3);
    }
    // between the leaves, not into one of them
    const float off = 1.15f + std::max({0.0f, out[2] + 780.9f, out[1] - 2.9f}) * 0.8f, part = std::min(1.0f, g_mix * 3);
    if (out[2] > -783.9f && aim[2] > -788.5f && aim[0] < -1289 && aim[1] < 4) out[0] += (std::clamp(out[0], kDoorX - off, kDoorX + off) - out[0]) * part * part * (3 - 2 * part);
    const float n = std::max(1e-4f, std::hypot(ahead[0], ahead[1], ahead[2])), flat = std::max(1e-4f, std::hypot(ahead[0], ahead[2]));
    for (float& a : ahead) a /= n;
    const float right[3] = {ahead[2] * n / flat, 0, -ahead[0] * n / flat};
    const float up[3] = {ahead[1] * right[2] - ahead[2] * right[1], ahead[2] * right[0] - ahead[0] * right[2], ahead[0] * right[1] - ahead[1] * right[0]};
    for (int i = 0; i < 3; i++) {
        out[3 + i] = ahead[i], out[6 + i] = up[i];
        g_view[i] = right[i], g_view[4 + i] = up[i], g_view[8 + i] = ahead[i], g_view[12 + i] = out[i];
    }
    std::memcpy(X86_HOST(po), out, sizeof out);
    return g_room = true;
}

// crowd.cpp, before the player is drawn: not at all while the camera is as good as in him, where there is no room for it
// elsewhere (the game's own "how solid" does nothing to a body). bones: their matrices in the world, many of them
bool RoomHides(uint8_t* base, uint32_t bones, uint32_t many) {
    static bool hidden = false;
    if (!g_shown || !bones || (agent::On() && agent::Knob("nohide") > 0)) return hidden = false;
    float near_by = 9;
    for (uint32_t i = 0; i < std::min(many, 40u); i++) {
        float at[3];
        std::memcpy(at, X86_HOST(bones + i * 64 + 48), sizeof at);
        near_by = std::min(near_by, std::hypot(at[0] - g_view[12], at[1] - g_view[13], at[2] - g_view[14]));
    }
    return hidden = near_by < (hidden ? 0.46f : 0.36f);
}

// for scripts, agent knob "eyelog" 1: every picture's time, the player, the eye, where it looks, the doors, our camera's part
void EyeLog(uint8_t* base, const float* m) {
    if (!agent::On() || agent::Knob("eyelog") <= 0) return;
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0, at = hero ? X86_MEM32(hero + 0x14) : 0;
    if (!at) return;
    float p[3];
    std::memcpy(p, X86_HOST(at + 0x30), sizeof p);
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    agent::Out("eye %.4f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %d %.2f %.2f %.2f %.2f %.2f %.2f", t, p[0], p[1], p[2], m[12], m[13], m[14], m[8], m[9], m[10], g_open, g_mix, g_zone * 10 + g_shown, HouseSwung(0), HouseSwung(1), HouseSwung(2), HouseSwung(3), HouseSwung(4), HouseSwung(5));
}

// photo_mode.cpp, before the world is drawn from this camera: the game moves it once more after its mode placed it
void RoomView(uint8_t* base, uint32_t camera) {
    // while a box or the menu stops the game its camera is not asked: ours stays
    g_shown = g_room || (g_shown && g_view_step == g_steps);
    if (!g_shown) {
        const uint32_t m = X86_MEM32(camera + 0x14);
        std::memcpy(g_seen, X86_HOST(m + 0x30), 12), std::memcpy(g_seen + 3, X86_HOST(m + 0x20), 12);
        return;
    }
    g_view_step = g_steps;
    g_room = false;
    std::memcpy(X86_HOST(X86_MEM32(camera + 0x14)), g_view, sizeof g_view);
    X86_MEM32(camera + 8) &= ~(1u << 28);
}

// loaded_regions_cache::add(region in eax): puts the district into the list of the nine loaded ones and collects the bounds
// of all their neighbours that are not loaded, where nobody may walk. The game notes those on its stack in 32 places and
// does not count: a mission that begins far away while districts here and there are still loaded had more, and the game fell.
// Here the 32 nearest to the player stay.
X86_FUNC(sub_00144A80) {
    constexpr uint32_t kSlots = 0x004CD748, kSlotSize = 0x1C, kSize = 0x134, kNotOurs = 0x40100;
    constexpr size_t kMost = 32;
    const uint32_t regions = X86_MEM32(0x0050763C), region = ctx.eax;
    const auto Bounds = [&](uint32_t r, uint32_t low, uint32_t high) {  // get_extents of the district's box
        const auto kept = ctx;
        ctx.edi = low, ctx.esi = high;
        X86_MEM32(ctx.esp -= 4) = X86_MEM32(r + 0x64);
        X86_MEM32(ctx.esp -= 4) = 0;
        sub_00132EC0(ctx, base);
        ctx = kept;
    };
    const uint16_t number = uint16_t((region - regions) / kSize);
    ctx.esp -= 0x60;
    int slot = 0;
    while (slot < 9 && X86_MEM16(kSlots + slot * kSlotSize + 0x18) != 0xFFFF && X86_MEM16(kSlots + slot * kSlotSize + 0x18) != number) slot++;
    if (slot < 9 && X86_MEM16(kSlots + slot * kSlotSize + 0x18) == 0xFFFF) {
        const uint32_t at = kSlots + slot * kSlotSize;
        Bounds(region, at, at + 12);
        X86_MEM16(at + 0x18) = number;

        struct Near { float x1, z1, x0, z0, away; };
        static std::vector<uint32_t> seen;
        static std::vector<Near> found;
        seen.clear(), found.clear();
        const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0, po = hero ? X86_MEM32(hero + 0x14) : 0;
        const float x = po ? X86_MEMF32(po + 0x30) : 0, z = po ? X86_MEMF32(po + 0x38) : 0;
        const uint32_t all = X86_MEM32(X86_MEM32(world + 0x1AC)), box = ctx.esp + 0x20;
        for (int i = 0; i < 9; i++) {
            const uint16_t n = X86_MEM16(kSlots + i * kSlotSize + 0x18);
            const uint32_t r = regions + n * kSize;
            if (n == 0xFFFF || (X86_MEM32(r + 0x50) & kNotOurs)) continue;
            const uint32_t from = X86_MEM32(r + 0x6C), to = X86_MEM32(r + 0x70);
            for (uint32_t k = from; from && k < to; k += 2) {
                const uint32_t next = X86_MEM32(all + X86_MEM16(k) * 4);
                if ((X86_MEM32(next + 0x50) & (kNotOurs | kLoaded)) || std::find(seen.begin(), seen.end(), next) != seen.end()) continue;
                seen.push_back(next);
                Bounds(next, box, box + 16);
                float low[3], high[3];
                std::memcpy(low, X86_HOST(box), sizeof low), std::memcpy(high, X86_HOST(box + 16), sizeof high);
                const float e = X86_MEMF32(0x00488A68);
                const float dx = std::max({low[0] - x, 0.f, x - high[0]}), dz = std::max({low[2] - z, 0.f, z - high[2]});
                found.push_back({high[0] + e, high[2] + e, low[0] - e, low[2] - e, dx * dx + dz * dz});
            }
        }
        if (found.size() > kMost) {
            if (agent::On()) LOGI("basement: %zu districts round the loaded ones, the nearest %zu stay", found.size(), kMost);
            std::stable_sort(found.begin(), found.end(), [](const Near& a, const Near& b) { return a.away < b.away; });
            found.resize(kMost);
        }
        const uint32_t out = X86_MEM32(0x004C07C8), groups = uint32_t(found.size() + 3) / 4;
        const float none = X86_MEMF32(0x00488A08), nor = X86_MEMF32(0x00488938);
        found.resize(groups * 4, {none, none, nor, nor, 0});
        for (uint32_t i = 0; i < found.size(); i++) {  // four by four: x to, z to, x from, z from
            const uint32_t to = out + i / 4 * 0x40 + i % 4 * 4;
            X86_MEMF32(to) = found[i].x1, X86_MEMF32(to + 0x10) = found[i].z1, X86_MEMF32(to + 0x20) = found[i].x0, X86_MEMF32(to + 0x30) = found[i].z0;
        }
        X86_MEM32(0x00501FD4) = groups;
    }
    ctx.esp += 0x64;
}

// region::set_loaded(region, on, slot). The city has eight places in memory for its districts: what we keep of one is
// another's as soon as it is unloaded, and to put its door's picture back there would spoil that. So it is forgotten here
// and not in the next step.
X86_EXTERN_FUNC(__imp__sub_00144FB0);
X86_FUNC(sub_00144FB0) {
    constexpr uint32_t kBlock = 91;  // the house stands in it
    const uint32_t which = X86_MEM32(X86_MEM32(ctx.esp + 4) + 0xC0);
    if (agent::On()) LOGI("basement: district %u %s, flags %X", which, X86_MEM32(ctx.esp + 8) ? "loaded" : "unloaded", X86_MEM32(X86_MEM32(ctx.esp + 4) + 0x50));
    if (!X86_MEM32(ctx.esp + 8)) {
        if (which == kBlock || which == kDistrict)
            for (Part& part : g_parts) part.from = 0;
        if (which == kBlock) HouseShellGone();
        if (which == kDistrict) g_loaded = false, HouseGone();
        if (which == kBedroom) HouseUpGone();
    }
    __imp__sub_00144FB0(ctx, base);
}

// the game itself unlocks a district (its number the argument): then it is no longer ours to lock
X86_FUNC(sub_0013A470) {
    const uint32_t which = X86_MEM32(ctx.esp + 4);
    if (which == kDistrict) g_unlocked = false;
    if (which == kBedroom) g_unlocked_up = false;
    if (which == kDistrict || which == kBedroom) LOGI("basement: %u unlocked by the game", which);
    __imp__sub_0013A470(ctx, base);
}
