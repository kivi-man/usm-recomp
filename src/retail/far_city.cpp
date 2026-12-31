// The real city far away in place of the game's boxes (gpu/far_city.h draws it, tools/city_far.py makes its file).
//
// wds_render_manager::render (0x001137C0) lists the frame's scenes: first city_lod::render (0x00147D70), a scene of its
// own with one box per building beyond 147 m, then the districts within some 170 m of the camera
// (_build_render_data_regions, 0x00113CB0), over the same depth buffer. Lists are drawn later, by nglListSend.
//
// Here city_lod::render finds no buildings, and its scene gets one node of the boxes' shader (USLOD, vtable 0x0044C094)
// once its matrices are set (nglSetPerspectiveMatrix, 0x003016C0). When that node's turn comes to be drawn (0x00017ED0)
// the far city is, with the scene's world to screen matrix; the game's own districts cover it when they come. The other
// nodes of that shader (the street strips) are not drawn.
#include <cstring>

#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "gpu/far_city.h"
#include "xdk/d3d8.h"

const gpu::far_city::Mover* CrowdFar(uint8_t* base, uint32_t* count);  // crowd.cpp: the cars of the whole city

bool HouseLowSeen();  // house.cpp: its cellar can be seen
bool HouseWithin();  // house.cpp: the camera is in the Parkers' house

#ifdef _WIN32
bool MomentsStage(uint8_t* base, gpu::far_city::View& v);  // story_moments.cpp
#else
static bool MomentsStage(uint8_t*, gpu::far_city::View&) { return false; }
#endif

namespace {

constexpr uint32_t kScene = 0x004E5B10;     // nglCurScene
constexpr uint32_t kListPos = 0x004E5B1C;   // where the next node goes
constexpr uint32_t kLodNode = 0x0044C094;   // the boxes' node vtable
constexpr uint32_t kWorld = 0x00507490;     // g_world_ptr, its terrain at +0x1AC
constexpr uint32_t kTimeOfDay = 0x004BED70;
constexpr uint32_t kMark = 0xFA2C1717;      // where the node's mesh would be

bool g_listing = false;  // in city_lod::render, before its scene has the node
bool g_boxes = true;     // the frame has the game's boxes
gpu::far_city::View g_view;

// the districts the story has replaced (terrain::set_district_variant). terrain: regions +0, how many +0xC; a region:
// its district's name, an mString (length, characters) at +0x7C, two letters as the packs'; which version +0xC4
void ReadVariants(uint8_t* base) {
    g_view.variants = 0;
    const uint32_t world = X86_MEM32(kWorld), terrain = world ? X86_MEM32(world + 0x1AC) : 0;
    const uint32_t regions = terrain ? X86_MEM32(terrain) : 0, count = regions ? X86_MEM32(terrain + 0xC) : 0;
    for (uint32_t i = 0; i < count && i < 1000 && g_view.variants < 32; i++) {
        const uint32_t region = X86_MEM32(regions + i * 4);
        const uint32_t which = region ? X86_MEM32(region + 0xC4) : 0, name = region ? X86_MEM32(region + 0x80) : 0;
        if (which - 1 > 8 || X86_MEM32(region + 0x7C) != 2 || !name) continue;
        char* to = g_view.variant[g_view.variants++];
        std::memcpy(to, X86_HOST(name), 2);
        to[2] = 0;
        to[3] = char(which);
    }
}

}  // namespace

const float* FarView() { return g_view.m; }  // the last picture's world to screen matrix, for crowd.cpp

// agent knobs "tpx", "tpy", "tpz" and then a new value of "tpgo": the player put there (entity_base.cpp 0x000D2050,
// entity in esi, point in edi, one argument), "tplog 1" says where they are; "tod" 1 to 4: day, night, rain, sunset
X86_EXTERN_FUNC(__imp__sub_000D2050);
X86_EXTERN_FUNC(__imp__sub_00013D00);
extern float g_foe[4];  // suit_damage.cpp
static void Teleport(X86Context& ctx, uint8_t* base) {
    static double done = 0;
    const uint32_t world = X86_MEM32(kWorld), hero = world ? X86_MEM32(world + 0x230) : 0;
    if (!hero) return;
    static int n = 0;
    if (agent::Knob("tplog") && (n++ % 30 == 0 || agent::Knob("tplog") > 1)) {
        float p[3];
        std::memcpy(p, X86_HOST(X86_MEM32(hero + 0x14) + 0x30), sizeof p);
        if (agent::Knob("tplog") > 2) {  // for scripts: the camera's place and direction too
            const uint32_t game = X86_MEM32(0x00507844), cam = game ? X86_MEM32(game + 0x5C) : 0, m = cam ? X86_MEM32(cam + 0x14) : 0;
            float a[8] = {};
            if (m) std::memcpy(a, X86_HOST(m + 0x20), sizeof a);
            if (n % 3 == 0) agent::Out("at %.3f %.3f %.3f ahead %.3f %.3f %.3f from %.3f %.3f %.3f", p[0], p[1], p[2], a[0], a[1], a[2], a[4], a[5], a[6]);
        } else if (agent::Knob("tplog") > 1) LOGI("tplog %.3f %.3f %.3f", p[0], p[1], p[2]);
        else
            agent::Out("player at %.1f %.1f %.1f", p[0], p[1], p[2]);
    }
    // "tpfoe", each new value: beside whoever is nearest of those that can be hurt
    static double foe = 0;
    const bool beside = agent::Knob("tpfoe") != foe;
    foe = agent::Knob("tpfoe");
    if (beside) agent::Out("foe at %.1f %.1f %.1f, %.1f m", g_foe[0], g_foe[1], g_foe[2], g_foe[3]);
    if (beside ? g_foe[3] > 100 : agent::Knob("tpgo") == done) return;
    done = agent::Knob("tpgo");
    const auto kept = ctx;
    ctx.esp -= 64;
    const uint32_t at = ctx.esp + 32;
    float p[3] = {float(agent::Knob("tpx")), float(agent::Knob("tpy")), float(agent::Knob("tpz"))};
    if (beside) p[0] = g_foe[0] + 1.2f, p[1] = g_foe[1] + 0.1f, p[2] = g_foe[2];
    std::memcpy(X86_HOST(at), p, sizeof p);
    ctx.esi = hero;
    ctx.edi = at;
    X86_MEM32(ctx.esp) = 0;  // the argument
    ctx.esp -= 4;            // the return address
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_000D2050(ctx, base);
    ctx = kept;
}

X86_EXTERN_FUNC(__imp__sub_001492F0);
X86_FUNC(sub_001492F0) {  // daynight::frame_advance: the knob's time of day, between two pictures
    __imp__sub_001492F0(ctx, base);
    if (!agent::On()) return;
    static int tod = 0;
    if (const int time = int(agent::Knob("tod")); time != tod && time > 0 && time < 5) {
        tod = time;
        const auto kept = ctx;
        ctx.esp -= 64;
        X86_MEM32(ctx.esp + 4) = uint32_t(time - 1);
        X86_MEM32(ctx.esp) = 0;
        __imp__sub_00013D00(ctx, base);  // us_lighting_switch_time_of_day
        ctx = kept;
    }
}

X86_EXTERN_FUNC(__imp__sub_00147D70);
X86_FUNC(sub_00147D70) {  // city_lod::render(city_lod*)
    if (agent::On()) Teleport(ctx, base);
    g_boxes = !gpu::far_city::Ready();
    const uint32_t lod = X86_MEM32(ctx.esp + 4), city = lod ? X86_MEM32(lod) : 0;
    if (g_boxes || !city) {
        g_listing = city && MomentsStage(base, g_view);  // our node with the game's
        __imp__sub_00147D70(ctx, base);
        g_listing = false;
        return;
    }
    ReadVariants(base);
    const uint16_t buildings = X86_MEM16(city + 0xC);
    X86_MEM16(city + 0xC) = 0;
    g_listing = true;
    __imp__sub_00147D70(ctx, base);
    g_listing = false;
    X86_MEM16(city + 0xC) = buildings;
}

X86_EXTERN_FUNC(__imp__sub_002FF670);
X86_EXTERN_FUNC(__imp__sub_003016C0);
void PhotoModeProjection(float fov, float near_plane, float far_plane);  // photo_mode.cpp
X86_FUNC(sub_003016C0) {  // nglSetPerspectiveMatrix(fov, near, far)
    PhotoModeProjection(X86_MEMF32(ctx.esp + 4), X86_MEMF32(ctx.esp + 8), X86_MEMF32(ctx.esp + 12));
    __imp__sub_003016C0(ctx, base);
    if (!g_listing) return;
    g_listing = false;
    // nglCalculateMatrices(false), otherwise done by the first mesh
    const auto kept = ctx;
    ctx.esp -= 8;
    X86_MEM32(ctx.esp + 4) = 0;
    X86_MEM32(ctx.esp) = 0;
    __imp__sub_002FF670(ctx, base);
    ctx = kept;
    const uint32_t scene = X86_MEM32(kScene), node = (X86_MEM32(kListPos) + 15) & ~15u;
    X86_MEM32(kListPos) = node + 0x18;
    X86_MEM32(node) = kLodNode;
    X86_MEM32(node + 4) = X86_MEM32(scene + 0x304);  // the scene's opaque nodes
    X86_MEM32(node + 8) = 1;
    X86_MEM32(node + 12) = kMark;
    X86_MEM32(node + 16) = X86_MEM32(node + 20) = 0;
    X86_MEM32(scene + 0x304) = node;
    X86_MEM32(scene + 0x30C)++;
}

X86_EXTERN_FUNC(__imp__sub_00017ED0);
X86_FUNC(sub_00017ED0) {  // the boxes' node drawn (thiscall, no arguments)
    const bool mark = X86_MEM32(ctx.ecx + 12) == kMark;
    if (g_boxes && !mark) return __imp__sub_00017ED0(ctx, base);
    if (mark) {
        const uint32_t scene = X86_MEM32(kScene);
        std::memcpy(g_view.m, X86_HOST(scene + 0x190), sizeof g_view.m);
        g_view.time = X86_MEM32(kTimeOfDay);
        g_view.movers = CrowdFar(base, &g_view.moving);
        g_view.within = (HouseWithin() ? 1 : 0) | (HouseLowSeen() ? 2 : 0);
        MomentsStage(base, g_view);
        if (g_boxes) g_view.stage.city = false;
        d3d::FarCity(g_view);
    }
    ctx.esp += 4;
}
