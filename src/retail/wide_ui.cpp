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
void MenuMouseQuad(float x0, float y0, float x1, float y1, uint32_t tex);
void MenuMouseString(uint8_t* base, uint32_t font, uint32_t text, float x, float y, float w, float h, uint32_t colour,
                     float scale);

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

Anchor AnchorFor(float left, float right) {
    if (!g_in_play || app::Get().ui_layout == app::UiLayout::Centered) return Anchor::Mid;
    float c = (left + right) * 0.5f;
    if (c < kScreenW / 3) return Anchor::Left;
    if (c > kScreenW * 2 / 3) return Anchor::Right;
    return Anchor::Mid;
}

bool Log() { return agent::On() && agent::Knob("widelog") > 0 && g_frame % 30 == 0; }

}  // namespace

// the frame's game state: in play or not
X86_EXTERN_FUNC(__imp__sub_00102220);
X86_FUNC(sub_00102220) {  // game::advance_state_running
    g_in_play = true;
    g_frame++;
    MenuMouseFrame(base, g_in_play);
    __imp__sub_00102220(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_001020E0);
X86_FUNC(sub_001020E0) {  // game::advance_state_paused
    g_in_play = false;
    g_frame++;
    MenuMouseFrame(base, g_in_play);
    __imp__sub_001020E0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00101EF0);
X86_FUNC(sub_00101EF0) {  // game::advance_state_load_level (the title and front end run in it too)
    g_in_play = false;
    g_frame++;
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
    if (!q) return __imp__sub_00307AE0(ctx, base);
    float x[4], lo = 1e9f, hi = -1e9f, top = 1e9f, bottom = -1e9f;
    for (int i = 0; i < 4; i++) {
        x[i] = F(base, q + i * 0x14);
        lo = std::min(lo, x[i]);
        hi = std::max(hi, x[i]);
        top = std::min(top, F(base, q + i * 0x14 + 4));
        bottom = std::max(bottom, F(base, q + i * 0x14 + 4));
    }
    const bool place = Active() && hi - lo < kFullWidth && hi > lo;
    const Anchor a = place ? AnchorFor(lo, hi) : Anchor::Mid;
    const bool edge = !g_in_play && hi - lo >= 40 && (lo <= kEdge || hi >= kScreenW - kEdge);
    auto at = [&](float v) { return edge && (v <= kEdge || v >= kScreenW - kEdge) ? v : Place(v, a); };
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
    if (Log()) LOGI("wideui: quad %.0f..%.0f y %.0f..%.0f -> %.0f..%.0f (%s)", lo, hi, top, bottom, at(lo), at(hi),
                    a == Anchor::Left ? "left" : a == Anchor::Right ? "right" : "mid");
    __imp__sub_00307AE0(ctx, base);
    for (int i = 0; i < 4; i++) SetF(base, q + i * 0x14, x[i]);
}

// nglGetStringDimensions(font, text, &width, &height, scale_x, scale_y), called from here to place a string
X86_EXTERN_FUNC(sub_00306CF0);

namespace {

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

}  // namespace

// nglListAddString(font, text, x, y, z, colour, scale_x, scale_y): the arguments are the caller's, put back after.
// Out of play (front end, pause, loading) every string is also noted, where it lands, for the menu mouse.
X86_EXTERN_FUNC(__imp__sub_00307070);
X86_FUNC(sub_00307070) {
    const uint32_t sp = ctx.esp;
    const uint32_t font = X86_MEM32(sp + 4), text = X86_MEM32(sp + 8);
    if (!font || !text || !X86_MEM8(text)) return __imp__sub_00307070(ctx, base);
    const bool active = Active(), note = !g_in_play;
    const uint32_t raw_x = X86_MEM32(sp + 0xC), raw_sx = X86_MEM32(sp + 0x1C);
    const float x = F(base, sp + 0xC), sx = F(base, sp + 0x1C);
    float w = 0, h = 0;
    const bool wide_play = active && g_in_play && app::Get().ui_layout == app::UiLayout::Wide;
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
    SetF(base, sp + 0xC, Place(x, a));
    SetF(base, sp + 0x1C, sx * kNarrow);
    if (Log()) {
        char t[40] = {};
        for (int i = 0; i < 39 && X86_MEM8(text + i); i++) t[i] = char(X86_MEM8(text + i)) >= ' ' ? char(X86_MEM8(text + i)) : '.';
        LOGI("wideui: text \"%s\" x %.0f -> %.0f (%s)", t, x, Place(x, a),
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
}
X86_EXTERN_FUNC(__imp__sub_001BC7B0);
X86_FUNC(sub_001BC7B0) {  // PanelMeshSection::Draw
    g_mesh_from = 1;
    __imp__sub_001BC7B0(ctx, base);
    g_mesh_from = 0;
}
X86_EXTERN_FUNC(__imp__sub_002F9950);
X86_FUNC(sub_002F9950) {  // nglListAddMesh
    const uint32_t m = X86_MEM32(ctx.esp + 8);
    if (g_mesh_from != 1 || !m || !Active()) return __imp__sub_002F9950(ctx, base);
    float keep[4];
    const uint32_t cells[4] = {0, 4, 8, 12};  // the x of each row
    for (int i = 0; i < 4; i++) keep[i] = F(base, m + cells[i] * 4);
    const float px = keep[3];
    const Anchor a = AnchorFor(px, px);
    for (int i = 0; i < 3; i++) SetF(base, m + cells[i] * 4, keep[i] * kNarrow);
    SetF(base, m + 12 * 4, Place(px, a));
    if (agent::On() && agent::Knob("meshlog") > 0)
        LOGI("wideui: panel mesh at %.1f, %.1f -> %.1f", px, F(base, m + 13 * 4), Place(px, a));
    __imp__sub_002F9950(ctx, base);
    for (int i = 0; i < 4; i++) SetF(base, m + cells[i] * 4, keep[i]);
}
X86_EXTERN_FUNC(__imp__sub_001CDF30);
X86_FUNC(sub_001CDF30) {  // fe_mini_map_widget: the map's own scene
    g_mesh_from = 2;
    __imp__sub_001CDF30(ctx, base);
    g_mesh_from = 0;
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
