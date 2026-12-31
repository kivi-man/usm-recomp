// The game's 2D (HUD, menus, text) on a 16:9 output (setting ui_layout, the settings menu's Graphics page).
//
// With a widescreen TV the console game draws its 3D at 16:9 but lays its 2D out on the same 640x480 grid as on a
// 4:3 TV, so on the wide picture every quad and letter is a third wider than drawn: an oval Spider-Man head, a wide
// health bar, wide letters. All of it goes through two calls, which take screen positions on that grid:
//   nglListAddQuad(quad)              0x00307AE0  (debug 0x00FDF5B0): 4 corners of 0x14 bytes, x at +0 of each
//   nglListAddString(font, text, x, y, z, colour, scale_x, scale_y)  0x00307070  (debug 0x00FDC2E0)
// Here each one is narrowed to 3/4 (its true shape) and placed:
//   Wide (default): in play, a piece in the left third keeps its distance from the left edge, one in the right third
//     from the right edge, the rest from the middle: the health bar goes to the top left corner, the mini-map to the
//     bottom right. Menus (title, front end, pause, loading) as Centered, so a menu's pieces stay together.
//   Centered: everything about the middle, a 4:3 picture in the middle of the 16:9 one.
//   Stretched: as the console.
// Pieces as wide as the screen (backgrounds, fades, movies, bars across it) stay stretched in every layout.
// Out of play, a piece 40 wide or more that reaches a side of the screen (a menu's backdrop in parts, the pause
// menu's side panels) keeps that side on the screen's side and its other side where the narrowed picture puts it:
// the backdrop fills the 16:9 screen with no seams or gaps and meets the narrowed pieces drawn over it. (Not in play:
// the HUD's pieces at a side, the health bar's back, move with the rest of their widget.)
// The health bar's and the mini-map's frames are meshes, and the mini-map's map a scene in a viewport: placed the
// same way below.
// "In play" is the frame's game state: game::advance_state_running (0x00102220) against the others.
// A string's width for its placing comes from the game's own nglGetStringDimensions (0x00306CF0).
// Agent knob "widelog 1" logs the quads and strings placed (one frame in 30).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

// src/retail/menu_mouse.cpp: the frame's menu strings, where they are drawn, for the mouse
void MenuMouseFrame(uint8_t* base, bool in_play);
void GoalsKeyFrame(bool playing, bool paused);  // goals_key.cpp
void MenuMouseQuad(float x0, float y0, float x1, float y1, uint32_t tex);
void MenuMouseString(uint8_t* base, uint32_t font, uint32_t text, float x, float y, float w, float h, uint32_t colour,
                     float scale);

bool g_wide_ui_piece = false;  // the quads drawn now are a menu's pieces, however wide or near a side (options_page.cpp)

bool g_subtitle_string = false;  // the string drawn now is a subtitle: in the middle, and no menu's (subtitles.cpp)

namespace {

constexpr float kScreenW = 640.0f, kMid = 320.0f;
constexpr float kNarrow = 0.75f;           // (4/3) / (16/9)
constexpr float kFullWidth = 600.0f;       // this wide or wider: a backdrop, left stretched
bool g_in_play = false;
uint32_t g_frame = 0;

enum class Anchor { Left, Mid, Right };

float F(uint8_t* base, uint32_t a) {
    uint32_t u = X86_MEM32(a);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
void SetF(uint8_t* base, uint32_t a, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    X86_MEM32(a) = u;
}

constexpr float kEdge = 2.0f;  // this near a side of the grid, or past it: on the screen's side

float Place(float x, Anchor a) {
    switch (a) {
        case Anchor::Left: return x * kNarrow;
        case Anchor::Right: return kScreenW - (kScreenW - x) * kNarrow;
        default: return kMid + (x - kMid) * kNarrow;
    }
}

// null: leave the piece as the console draws it
bool Active() {
    return app::Widescreen() && app::Get().ui_layout != app::UiLayout::Stretched;
}

// the scene (nglCurScene) draws into a small picture, not the screen: the player's shadow, 256 then 128 across
// (0x00173940). Its quads were narrowed with the interface once, and the shadow lay beside the player's feet
bool Offscreen(uint8_t* base) {
    const uint32_t scene = X86_MEM32(0x004E5B10), target = scene ? X86_MEM32(scene + 0x2F8) : 0;
    return target && X86_MEM32(target + 0x10) - 1 < 256;
}

// the widget drawn now, all of whose pieces go to one place (below); none: each piece by itself
struct Widget {
    const char* name;
    Anchor anchor;
};
const Widget* g_widget = nullptr;

// The points of the big map: the game projects a place in the world to the screen, where the city under them is, and
// lays an icon there. The city fills the 16:9 picture, so the icon's middle stays where it is and only its shape is
// narrowed (sub_001CB6B0 below).
// So do the marks over people in play: the health bars over enemies, the reticle, the threat meters.
bool g_on_world = false;
bool g_world_pivot = false;  // a mark of several pieces: g_world_x is the point they are all set about
bool g_map_draw = false;     // the big map is drawn: its panel is not on the world
float g_world_x = 0;         // the middle of the icon drawn now
float OnWorld(float x) { return g_world_x + (x - g_world_x) * kNarrow; }
bool g_map_panel = false;  // the big map's panel: its slanted comic gutters, out past the screen's sides, are one figure

Anchor AnchorFor(float left, float right) {
    if (!g_in_play || app::Get().ui_layout == app::UiLayout::Centered) return Anchor::Mid;
    if (g_widget) return g_widget->anchor;
    float c = (left + right) * 0.5f;
    if (c < kScreenW / 3) return Anchor::Left;
    if (c > kScreenW * 2 / 3) return Anchor::Right;
    return Anchor::Mid;
}

bool Log() { return agent::On() && agent::Knob("widelog") > 0 && g_frame % 30 == 0; }

}  // namespace

// the frame's game state: in play or not
void PhotoModeFrame(X86Context& ctx, uint8_t* base);  // photo_mode.cpp
void PhotoModeGone(X86Context& ctx, uint8_t* base);
void DeveloperFrame(X86Context& ctx, uint8_t* base);  // developer.cpp
void DeveloperPaused(uint8_t* base);
void SeaFrame();  // ocean.cpp
void PeterFrame(X86Context& ctx, uint8_t* base);  // peter.cpp
void PeterPaused();
void PeterGone();
void DeveloperGone();
#ifdef _WIN32
void MomentsFrame(X86Context& ctx, uint8_t* base);  // story_moments.cpp
void MomentsPaused(X86Context& ctx, uint8_t* base);
void MomentsLoading(X86Context& ctx, uint8_t* base);
void UnmaskedFrame(X86Context& ctx, uint8_t* base);  // unmasked.cpp
void UnmaskedPaused();
void UnmaskedGone();
#else
static void UnmaskedFrame(X86Context&, uint8_t*) {}
static void UnmaskedPaused() {}
static void UnmaskedGone() {}
static void MomentsFrame(X86Context&, uint8_t*) {}
static void MomentsPaused(X86Context&, uint8_t*) {}
static void MomentsLoading(X86Context&, uint8_t*) {}
#endif

X86_EXTERN_FUNC(__imp__sub_00102220);
X86_FUNC(sub_00102220) {  // game::advance_state_running
    PhotoModeGone(ctx, base);
    DeveloperFrame(ctx, base);
    MomentsFrame(ctx, base);
    UnmaskedFrame(ctx, base);
    PeterFrame(ctx, base);
    SeaFrame();
    g_in_play = true;
    g_frame++;
    // not in a cut scene (g_cut_scene_player, +0xE1 or +0xE2): start would skip it
    GoalsKeyFrame(!X86_MEM8(0x00520860 + 0xE1) && !X86_MEM8(0x00520860 + 0xE2), false);
    MenuMouseFrame(base, g_in_play);
    __imp__sub_00102220(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_001020E0);
X86_FUNC(sub_001020E0) {  // game::advance_state_paused
    PhotoModeFrame(ctx, base);
    MomentsPaused(ctx, base);
    DeveloperPaused(base);
    UnmaskedPaused();
    PeterPaused();
    g_in_play = false;
    g_frame++;
    GoalsKeyFrame(false, true);
    MenuMouseFrame(base, g_in_play);
    __imp__sub_001020E0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00101EF0);
X86_FUNC(sub_00101EF0) {  // game::advance_state_load_level (the title and front end run in it too)
    PhotoModeGone(ctx, base);
    MomentsLoading(ctx, base);
    DeveloperGone();
    UnmaskedGone();
    PeterGone();
    g_in_play = false;
    g_frame++;
    GoalsKeyFrame(false, false);
    MenuMouseFrame(base, g_in_play);
    __imp__sub_00101EF0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00101D90);
X86_FUNC(sub_00101D90) {  // game::advance_state_legal
    g_in_play = false;
    __imp__sub_00101D90(ctx, base);
}

// nglListAddQuad(quad): the quad is copied into the frame's list, so its corners are moved for the call and put back.
// The quad: 4 corners of 0x14 bytes (x, y, ...), then its texture at +0x50 (0x64 bytes in all, debug 0x00FDF5B0).
X86_EXTERN_FUNC(__imp__sub_00307AE0);
X86_FUNC(sub_00307AE0) {
    const uint32_t q = X86_MEM32(ctx.esp + 4);
    if (!q || Offscreen(base)) return __imp__sub_00307AE0(ctx, base);
    float x[4], lo = 1e9f, hi = -1e9f, top = 1e9f, bottom = -1e9f;
    for (int i = 0; i < 4; i++) {
        x[i] = F(base, q + i * 0x14);
        lo = std::min(lo, x[i]);
        hi = std::max(hi, x[i]);
        top = std::min(top, F(base, q + i * 0x14 + 4));
        bottom = std::max(bottom, F(base, q + i * 0x14 + 4));
    }
    const bool world = g_on_world && Active();
    bool slanted = false;
    if (g_map_panel && (lo < 0 || hi > kScreenW || top < 0 || bottom > 480))
        for (int i = 0; i < 4; i++) slanted |= x[i] - lo > 1 && hi - x[i] > 1;
    const bool place = Active() && !slanted && (world || g_wide_ui_piece || hi - lo < kFullWidth) && hi > lo;
    const Anchor a = place ? AnchorFor(lo, hi) : Anchor::Mid;
    const bool edge = !world && !g_wide_ui_piece && !g_in_play && hi - lo >= 40 && (lo <= kEdge || hi >= kScreenW - kEdge);
    auto at = [&](float v) { return world ? OnWorld(v) : edge && (v <= kEdge || v >= kScreenW - kEdge) ? v : Place(v, a); };
    if (!g_in_play) {
        // what it shows: each corner's texture coordinates and colour (all but x and y), then the quad's texture and
        // material (+0x50 to +0x60; +0x60 tells the unlockables icons apart)
        uint32_t look = 0;
        for (int i = 0; i < 4; i++)
            for (uint32_t o = 8; o < 0x14; o += 4) look = look * 31 + X86_MEM32(q + i * 0x14 + o);
        for (uint32_t o = 0x50; o < 0x64; o += 4) look = look * 31 + X86_MEM32(q + o);
        MenuMouseQuad(place ? at(lo) : lo, top, place ? at(hi) : hi, bottom, look);
        if (agent::On() && agent::Knob("quadraw") > 0 && hi - lo > 20 && hi - lo < 60 && bottom - top > 25 &&
            bottom - top < 70) {
            std::string d;
            char b[16];
            for (int i = 0; i < 25; i++) std::snprintf(b, sizeof b, " %08X", X86_MEM32(q + i * 4)), d += b;
            agent::Out("quadraw%s", d.c_str());
        }
    }
    if (!place) return __imp__sub_00307AE0(ctx, base);
    for (int i = 0; i < 4; i++) SetF(base, q + i * 0x14, at(x[i]));
    if (Log()) LOGI("wideui: [%s] quad %.0f..%.0f y %.0f..%.0f -> %.0f..%.0f (%s)", g_widget ? g_widget->name : "", lo, hi, top, bottom, at(lo), at(hi),
                    world ? "world" : a == Anchor::Left ? "left" : a == Anchor::Right ? "right" : "mid");
    __imp__sub_00307AE0(ctx, base);
    for (int i = 0; i < 4; i++) SetF(base, q + i * 0x14, x[i]);
}

// nglGetStringDimensions(font, text, &width, &height, scale_x, scale_y), called from here to place a string
X86_EXTERN_FUNC(sub_00306CF0);

void StringSize(X86Context& ctx, uint8_t* base, uint32_t font, uint32_t text, uint32_t sx, uint32_t sy, float& w,
                float& h) {
    X86Context saved = ctx;
    const uint32_t out = ctx.esp - 0x20;  // width, height: below the caller's stack, above what the call uses
    X86_MEM32(out) = 0;
    X86_MEM32(out + 4) = 0;
    ctx.esp -= 0x40;
    X86_PUSH32(sy);
    X86_PUSH32(sx);
    X86_PUSH32(out + 4);
    X86_PUSH32(out);
    X86_PUSH32(text);
    X86_PUSH32(font);
    X86_PUSH32(0);  // return address: the call's ret takes it
    sub_00306CF0(ctx, base);
    w = float(int32_t(X86_MEM32(out)));  // whole pixels, as FEText::GetWidth reads them (fild)
    h = float(int32_t(X86_MEM32(out + 4)));
    ctx = saved;
}

// nglListAddString(font, text, x, y, z, colour, scale_x, scale_y): the arguments are the caller's, put back after.
// Out of play (front end, pause, loading) every string is also noted, where it lands, for the menu mouse.
X86_EXTERN_FUNC(__imp__sub_00307070);
X86_FUNC(sub_00307070) {
    const uint32_t sp = ctx.esp;
    const uint32_t font = X86_MEM32(sp + 4), text = X86_MEM32(sp + 8);
    if (!font || !text || !X86_MEM8(text)) return __imp__sub_00307070(ctx, base);
    const bool active = Active(), note = !g_in_play && !g_subtitle_string;
    const uint32_t raw_x = X86_MEM32(sp + 0xC), raw_sx = X86_MEM32(sp + 0x1C);
    const float x = F(base, sp + 0xC), sx = F(base, sp + 0x1C);
    float w = 0, h = 0;
    const bool wide_play = active && g_in_play && !g_subtitle_string && app::Get().ui_layout == app::UiLayout::Wide;
    if (note || wide_play) StringSize(ctx, base, font, text, raw_sx, X86_MEM32(sp + 0x20), w, h);
    Anchor a = Anchor::Mid;
    if (wide_play) {
        if (w >= kFullWidth) return __imp__sub_00307070(ctx, base);
        a = AnchorFor(x, x + std::max(w, 0.0f));
    }
    if (note)
        MenuMouseString(base, font, text, active ? Place(x, a) : x, F(base, sp + 0x10), active ? w * kNarrow : w, h,
                        X86_MEM32(sp + 0x18), F(base, sp + 0x20));
    if (!active) return __imp__sub_00307070(ctx, base);
    const float at = g_on_world && g_world_pivot ? OnWorld(x) : Place(x, a);
    SetF(base, sp + 0xC, at);
    SetF(base, sp + 0x1C, sx * kNarrow);
    if (Log()) {
        char t[40] = {};
        for (int i = 0; i < 39 && X86_MEM8(text + i); i++) t[i] = char(X86_MEM8(text + i)) >= ' ' ? char(X86_MEM8(text + i)) : '.';
        LOGI("wideui: [%s] text \"%s\" x %.0f -> %.0f (%s)", g_widget ? g_widget->name : "", t, x, at,
             a == Anchor::Left ? "left" : a == Anchor::Right ? "right" : "mid");
    }
    __imp__sub_00307070(ctx, base);
    X86_MEM32(sp + 0xC) = raw_x;
    X86_MEM32(sp + 0x1C) = raw_sx;
}

// Not every piece of the 2D is a quad: the health bar's frame and the mini-map's frame are meshes of a 2D panel,
// PanelMeshSection::Draw (0x001BC7B0) -> nglListAddMesh (0x002F9950: mesh, matrix, params, 0), the matrix a plain
// move on the 640x480 grid (rows: x axis, y axis, z axis, position). Their x column is narrowed and the position
// placed as a quad there. The mini-map's map is a scene of its own (fe_mini_map_widget 0x001CDF30) in a viewport
// on the grid (nglSetViewport 0x00301550: x0, y0, x1, y1 as floats, 458 336 568 426 on the console): placed the same,
// so it stays in its frame. Agent knob "meshlog 1" logs both.
namespace {
int g_mesh_from = 0;  // 1 a panel's mesh, 2 the mini-map's scene
bool MapSyncOff() { return agent::On() && agent::Knob("mapsync") < 0; }  // the points as before, to compare
}
X86_EXTERN_FUNC(__imp__sub_001BC7B0);
X86_FUNC(sub_001BC7B0) {  // PanelMeshSection::Draw
    g_mesh_from = 1;
    __imp__sub_001BC7B0(ctx, base);
    g_mesh_from = 0;
}
X86_EXTERN_FUNC(__imp__sub_002F9950);
void CrowdMesh(uint8_t* base, uint32_t mesh, uint32_t matrix, uint32_t params);  // crowd.cpp
bool HouseHides(uint8_t* base, uint32_t mesh);  // house.cpp
X86_FUNC(sub_002F9950) {  // nglListAddMesh
    if (const uint32_t mesh = X86_MEM32(ctx.esp + 4); mesh && HouseHides(base, mesh)) {
        ctx.esp += 4;  // its return
        return;
    }
    const uint32_t m = X86_MEM32(ctx.esp + 8);
    if (g_mesh_from != 1 && m) CrowdMesh(base, X86_MEM32(ctx.esp + 4), m, X86_MEM32(ctx.esp + 12));
    if (g_mesh_from != 1 || !m || !Active()) return __imp__sub_002F9950(ctx, base);
    float keep[4];
    const uint32_t cells[4] = {0, 4, 8, 12};  // the x of each row
    for (int i = 0; i < 4; i++) keep[i] = F(base, m + cells[i] * 4);
    const float px = keep[3];
    const Anchor a = AnchorFor(px, px);
    for (int i = 0; i < 3; i++) SetF(base, m + cells[i] * 4, keep[i] * kNarrow);
    SetF(base, m + 12 * 4, !g_on_world ? Place(px, a) : g_world_pivot ? OnWorld(px) : px);
    if (agent::On() && agent::Knob("meshlog") > 0)
        LOGI("wideui: [%s] panel mesh at %.1f, %.1f -> %.1f", g_widget ? g_widget->name : "", px, F(base, m + 13 * 4), Place(px, a));
    __imp__sub_002F9950(ctx, base);
    for (int i = 0; i < 4; i++) SetF(base, m + cells[i] * 4, keep[i]);
}
X86_EXTERN_FUNC(__imp__sub_001CDF30);
X86_FUNC(sub_001CDF30) {  // fe_mini_map_widget: the map's own scene, its points and its frame, one place for all
    static constexpr Widget kMap{"mini-map", Anchor::Right};
    const Widget* const outer = g_widget;
    g_widget = &kMap;
    g_mesh_from = 2;
    __imp__sub_001CDF30(ctx, base);
    g_mesh_from = 0;
    g_widget = outer;
}
// nglProjectPoint(out, in). The mini-map's points (fe_mini_map_dot::Update 0x001CC650) are projected in the map's scene,
// whose viewport is already placed (below), then held inside the ring of the console's viewport and drawn as quads, which
// are placed too: they were placed twice. So here they go back to the console's grid.
X86_EXTERN_FUNC(__imp__sub_00302790);
X86_FUNC(sub_00302790) {
    const uint32_t out = X86_MEM32(ctx.esp + 4);
    __imp__sub_00302790(ctx, base);
    if (g_mesh_from != 2 || !Active() || MapSyncOff()) return;
    const float origin = Place(0, AnchorFor(0, 0)), x = F(base, out);
    SetF(base, out, (x - origin) / kNarrow);
}
// IGOZoomOutMap::Draw: the big map's panel (PanelFile::Draw 0x001BE900: frame, legend, buttons) goes with the menus, its
// points (zoom_map_ui::Draw 0x001E8770: missions, the player; then the IGOZoomPOIs) lie on the city.
X86_EXTERN_FUNC(__imp__sub_001CB6B0);
X86_FUNC(sub_001CB6B0) {
    g_map_draw = true;
    g_on_world = !MapSyncOff();
    __imp__sub_001CB6B0(ctx, base);
    g_on_world = g_map_draw = false;
}
X86_EXTERN_FUNC(__imp__sub_001BE900);
X86_FUNC(sub_001BE900) {  // PanelFile::Draw
    if (!g_map_draw) return __imp__sub_001BE900(ctx, base);
    const bool outer = g_on_world;
    g_map_panel = outer;
    g_on_world = false;
    __imp__sub_001BE900(ctx, base);
    g_on_world = outer;
    g_map_panel = false;
}
// The marks in play. thug_health::draw: a bar's pieces share one middle; targeting_reticle::draw: each corner has a
// projected point of its own.
X86_EXTERN_FUNC(__imp__sub_001D4340);
X86_FUNC(sub_001D4340) {
    g_on_world = !MapSyncOff();
    __imp__sub_001D4340(ctx, base);
    g_on_world = false;
}
X86_EXTERN_FUNC(__imp__sub_001E50E0);
X86_FUNC(sub_001E50E0) {
    g_on_world = !MapSyncOff();
    __imp__sub_001E50E0(ctx, base);
    g_on_world = false;
}
// threat_assessment_meters::draw: up to four, each of six pieces set about the point calculate_screen_pos (0x001CEFB0:
// this, out, ...) gives. While the panel comes in or goes by its own animation no point is asked for: placed as the HUD.
X86_EXTERN_FUNC(__imp__sub_001CEFB0);
X86_FUNC(sub_001CEFB0) {
    const uint32_t out = X86_MEM32(ctx.esp + 8);
    __imp__sub_001CEFB0(ctx, base);
    if (MapSyncOff()) return;
    g_on_world = g_world_pivot = true;
    g_world_x = F(base, out);
}
X86_EXTERN_FUNC(__imp__sub_001D09E0);
X86_FUNC(sub_001D09E0) {
    __imp__sub_001D09E0(ctx, base);
    g_on_world = g_world_pivot = false;
}
X86_EXTERN_FUNC(__imp__sub_001BD5C0);
X86_FUNC(sub_001BD5C0) {  // PanelQuad::Draw: an icon of one or more quads (+0x20 how many, +0x24 them, each at +0x14)
    if (g_on_world && !g_world_pivot) {
        float lo = 1e9f, hi = -1e9f;
        const uint32_t n = X86_MEM32(ctx.ecx + 0x20), list = X86_MEM32(ctx.ecx + 0x24);
        for (uint32_t i = 0; i < n && i < 64; i++)
            for (uint32_t k = 0; k < 4; k++) {
                const float x = F(base, X86_MEM32(list + i * 4) + 0x14 + k * 0x14);
                lo = std::min(lo, x), hi = std::max(hi, x);
            }
        g_world_x = (lo + hi) * 0.5f;
    }
    __imp__sub_001BD5C0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00301550);
X86_FUNC(sub_00301550) {  // nglSetViewport(x0, y0, x1, y1)
    const uint32_t sp = ctx.esp;
    const float x0 = F(base, sp + 4), x1 = F(base, sp + 12);
    if (g_mesh_from != 2 || !Active() || x1 - x0 >= kFullWidth) return __imp__sub_00301550(ctx, base);
    const Anchor a = AnchorFor(x0, x1);
    SetF(base, sp + 4, Place(x0, a));
    SetF(base, sp + 12, Place(x1, a));
    if (agent::On() && agent::Knob("meshlog") > 0)
        LOGI("wideui: mini-map viewport %.0f..%.0f -> %.0f..%.0f", x0, x1, Place(x0, a), Place(x1, a));
    __imp__sub_00301550(ctx, base);
    SetF(base, sp + 4, x0);
    SetF(base, sp + 12, x1);
}

// A widget wider than a third of the screen is made of pieces that by themselves would go to different places: the
// message box at the bottom left (47..433) has its frame as a mesh whose origin is its right end (440), its fill in the
// middle and its spider and first words on the left, so in the Wide layout the frame lay beside the fill. Its pieces,
// and those of the other wide widgets, go to one place each.
#define USM_WIDGET(func, label, where)                     \
    X86_EXTERN_FUNC(__imp__##func);                        \
    X86_FUNC(func) {                                       \
        static constexpr Widget kWidget{label, where};     \
        const Widget* const outer = g_widget;              \
        g_widget = &kWidget;                               \
        __imp__##func(ctx, base);                          \
        g_widget = outer;                                  \
    }
USM_WIDGET(sub_001D1E60, "message", Anchor::Left)  // fe_mission_text::Draw, panel text_box_small
USM_WIDGET(sub_001D1AB0, "race", Anchor::Mid)      // fe_distance_race's drawing, panel race_meter
USM_WIDGET(sub_001D1570, "chase", Anchor::Mid)     // fe_distance_chase::Draw
USM_WIDGET(sub_001D3AF0, "track", Anchor::Right)   // fe_track_and_field::Draw
USM_WIDGET(sub_001FCF60, "timer", Anchor::Mid)     // fe_timer_widget::Draw
USM_WIDGET(sub_001D2A70, "dialog", Anchor::Mid)    // fe_dialog_text::Draw, panel text_box_big
#undef USM_WIDGET

// Agent knob "hudshow N", to look at widgets without playing up to them: 1 the message box, shown with a text the way the
// script does it (0x00222C24), 2 the race meter, 4 the chase meter, 8 fe_track_and_field, 16 the timer: their "shown" byte.
X86_EXTERN_FUNC(sub_00046940);  // mString: initialize(eax: text, this, length or -1)
X86_EXTERN_FUNC(sub_001D2070);  // the message box's text (widget, mString by value)
X86_EXTERN_FUNC(sub_001D1ED0);  // shows or hides it (cl, widget)
X86_EXTERN_FUNC(__imp__sub_001C8750);
X86_FUNC(sub_001C8750) {  // IGOFrontEnd::Draw(this)
    const uint32_t igo = X86_MEM32(ctx.esp + 4), show = agent::On() ? uint32_t(agent::Knob("hudshow")) : 0;
    static uint32_t last = 0;
    if (const uint32_t box = igo ? X86_MEM32(igo + 0x20) : 0; box && ((show ^ last) & 1)) {
        const X86Context kept = ctx;
        ctx.esp = (ctx.esp - 0x200) & ~15u;
        if (show & 1) {
            static const char kText[] = "PRESS \"B\" TO PUT DOWN THE CIVILIAN!";
            const uint32_t text = ctx.esp + 0x100;
            for (uint32_t i = 0; i < sizeof kText; i++) X86_MEM8(text + i) = uint8_t(kText[i]);
            ctx.esp -= 16;
            const uint32_t str = ctx.esp;
            X86_MEM32(str) = X86_MEM32(str + 4) = X86_MEM32(str + 12) = 0;
            X86_MEM32(str + 8) = X86_MEM32(0x004BF668);
            X86_MEM32(0x00507320)++;  // strings alive
            ctx.eax = text;
            X86_PUSH32(0xFFFFFFFFu);
            X86_PUSH32(str);
            X86_PUSH32(0);
            sub_00046940(ctx, base);
            ctx.esp = str;
            X86_PUSH32(box);
            X86_PUSH32(0);
            sub_001D2070(ctx, base);
        }
        ctx.esp = (kept.esp - 0x200) & ~15u;
        X86_PUSH32(box);
        ctx.ecx = show & 1;
        X86_PUSH32(0);
        sub_001D1ED0(ctx, base);
        ctx = kept;
    }
    last = show;
    if (!(show & ~1u) || !igo) return __imp__sub_001C8750(ctx, base);
    struct { uint32_t bit, widget, flag, at; uint8_t kept; } all[] = {
        {2, 0x1C, 0xC0}, {4, 0x18, 0x6C}, {8, 0x14, 0x4C}, {16, 0, 0x2A}};
    for (auto& w : all) {
        const uint32_t o = show & w.bit ? X86_MEM32(igo + w.widget) : 0;
        if (!o) continue;
        w.at = o + w.flag;
        w.kept = X86_MEM8(w.at);
        X86_MEM8(w.at) = 1;
    }
    __imp__sub_001C8750(ctx, base);
    for (auto& w : all)
        if (w.at) X86_MEM8(w.at) = w.kept;
}
