// The button pictures in the game's text (menus, tutorials, the HUD) follow the device in use: Xbox, PlayStation or
// keyboard and mouse (input::Pictures, sdk/runtime/core/button_art.cpp draws them).
//
// The game writes a button as a character of its own font, i_button_icons (cell height 29, characters 32 to 62:
// '"' A, '%' B, '#' X, '$' Y, '&' and '!' the triggers...). A string's draw node (vtable 0x004427B8, its Render
// 0x00311400) takes the letters' places in the atlas from the font as it draws:
//   font +0x24 nglTexture (+0x10 width, +0x14 height, +0x30 the D3DTexture), +0x28 the characters (0x1C bytes each:
//   x, y, gw, gh, gx, gy, advance), +0x30 cell height, +0x38 first character, +0x3C how many,
//   +0x4C their texture coordinates (4 floats each: left, top, right, bottom)
// For another device the node is drawn with the font's texture and coordinates pointed at an atlas made here, six
// times as fine, and put back after. Sizes and advances stay the game's, so no text moves, and nothing the game owns
// changes. Characters without a picture of their own there (the d-pad on a PlayStation controller) keep the game's.
#include <algorithm>
#include <cstring>
#include <vector>

#include "core/button_art.h"
#include "core/log.h"
#include "game_texts.h"
#include "gpu/texture.h"
#include "kernel/kernel.h"

void UsmDecodeDxt3(const uint8_t* block, uint32_t* out, int pitch);  // src/common/menu_skin.cpp

namespace {

using namespace kernel;

constexpr uint32_t kW = 2048, kH = 1024, kSlot = 256, kScale = 6;

struct Set {
    uint32_t texture = 0;  // nglTexture, 0 until made
    uint32_t coords = 0;
    uint32_t header = 0, data = 0;
    uint32_t keys = 0;     // button_art::KeysHash when drawn
    uint32_t source = 0;   // the game's atlas it was made from
    bool failed = false;
};
Set g_sets[3];

bool ButtonFont(uint32_t font) {
    return font && R32(font + 0x24) && R32(font + 0x30) == 29 && R32(font + 0x38) == button_art::kFirst &&
           R32(font + 0x3C) == button_art::kCount;
}

// the game's atlas, DXT3
bool GameAtlas(uint32_t header, std::vector<uint32_t>& px, int& w, int& h) {
    gpu::TextureDesc d;
    if (!gpu::Describe(header, d) || d.format != 0x0E || d.width > 1024 || d.height > 1024) return false;
    w = int(d.width), h = int(d.height);
    px.assign(size_t(w) * h, 0);
    for (int y = 0; y + 4 <= h; y += 4)
        for (int x = 0; x + 4 <= w; x += 4)
            UsmDecodeDxt3(GuestByte(d.data + uint32_t(y / 4 * (w / 4) + x / 4) * 16), px.data() + size_t(y) * w + x, w);
    return true;
}

// one of the game's pictures, enlarged
void Enlarge(const std::vector<uint32_t>& src, int w, int h, int sx, int sy, int gw, int gh, std::vector<uint32_t>& out,
             int ox, int oy) {
    for (int j = 0; j < gh * int(kScale); j++)
        for (int i = 0; i < gw * int(kScale); i++) {
            const float fx = (i + 0.5f) / kScale - 0.5f, fy = (j + 0.5f) / kScale - 0.5f;
            const int x0 = int(fx + 1) - 1, y0 = int(fy + 1) - 1;
            float acc[4] = {};
            for (int k = 0; k < 4; k++) {
                const int x = x0 + (k & 1), y = y0 + (k >> 1);
                if (x < 0 || y < 0 || x >= gw || y >= gh || sx + x >= w || sy + y >= h) continue;
                const float tx = fx - x0, ty = fy - y0;
                const uint32_t p = src[size_t(sy + y) * w + sx + x];
                const float a = float(p >> 24) * ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty);
                for (int c = 0; c < 3; c++) acc[c] += float(p >> (c * 8) & 255) * a;
                acc[3] += a;
            }
            if (acc[3] <= 0) continue;
            uint32_t p = uint32_t(std::min(acc[3], 255.0f)) << 24;
            for (int c = 0; c < 3; c++) p |= uint32_t(std::min(acc[c] / acc[3], 255.0f)) << (c * 8);
            out[size_t(oy + j) * kW + ox + i] = p;
        }
}

bool Make(Set& s, input::Device device, uint32_t font) {
    const uint32_t texture = R32(font + 0x24), game_header = R32(texture + 0x30), glyphs = R32(font + 0x28);
    if (!game_header) return false;
    std::vector<uint32_t> game;
    int w = 0, h = 0;
    if (!GameAtlas(game_header, game, w, h)) return false;
    if (!s.data) {
        s.data = mem::AllocContiguousHost(kW * kH * 4, 0x1000);
        const uint32_t block = mem::AllocSystem(0x20 + 0x80 + button_art::kCount * 16);
        if (!s.data || !block) return false;
        s.header = block;
        s.texture = block + 0x20;
        s.coords = block + 0xA0;
    }
    std::vector<uint32_t> px(size_t(kW) * kH, 0);
    int slot = 0;
    for (int i = 0; i < button_art::kCount; i++) {
        const uint32_t g = glyphs + uint32_t(i) * 0x1C;
        const int gx = int(R32(g)), gy = int(R32(g + 4)), gw = int(R32(g + 8)), gh = int(R32(g + 12));
        float uv[4] = {0, 0, 0, 0};  // the space: nothing
        const int slots = gw > 40 ? 2 : 1;
        if (i > 0 && gw > 0 && gh > 0 && gw < 80 && gh < 42 && slot + slots <= int(kW / kSlot * (kH / kSlot))) {
            const int x = slot % int(kW / kSlot) * int(kSlot) + 24, y = slot / int(kW / kSlot) * int(kSlot) + 24;
            slot += slots;
            if (!button_art::Draw(device, button_art::kFirst + i, px, kW, kH, x, y, kScale))
                Enlarge(game, w, h, gx, gy, gw, gh, px, x, y);
            // the game's coordinates start a texel before the picture's rectangle (nglParseFDF): the same here
            uv[0] = float(x - int(kScale)) / kW, uv[1] = float(y - int(kScale)) / kH;
            uv[2] = uv[0] + float(gw * int(kScale)) / kW, uv[3] = uv[1] + float(gh * int(kScale)) / kH;
        }
        std::memcpy(HostPtr(s.coords + uint32_t(i) * 16), uv, 16);
    }
    // A8R8G8B8 in Morton order: 10 bits of x and y in turn, then x's last
    auto spread = [](uint32_t v) {
        uint32_t r = 0;
        for (uint32_t b = 0; b < 10; b++) r |= (v >> b & 1) << (2 * b);
        return r;
    };
    uint32_t* out = static_cast<uint32_t*>(HostPtr(s.data));
    for (uint32_t y = 0; y < kH; y++)
        for (uint32_t x = 0; x < kW; x++) {
            const uint32_t p = px[size_t(y) * kW + x];
            out[spread(x) | spread(y) << 1 | (x >> 10) << 20] =
                (p & 0xFF00FF00) | (p & 0xFF) << 16 | (p >> 16 & 0xFF);
        }
    // the game's header and texture with this one's data, format and size
    std::memcpy(HostPtr(s.header), HostPtr(game_header), 0x14);
    W32(s.header + 4, mem::PhysicalFromVirtual(s.data));
    W32(s.header + 12, (R32(game_header + 12) & 0xFF) | 0x06 << 8 | 1 << 16 | 11 << 20 | 10 << 24);
    W32(s.header + 16, 0);
    std::memcpy(HostPtr(s.texture), HostPtr(texture), 0x74);
    W32(s.texture + 0x10, kW);
    W32(s.texture + 0x14, kH);
    W32(s.texture + 0x30, s.header);
    gpu::MarkDirty(s.header);
    s.keys = button_art::KeysHash();
    s.source = game_header;
    return true;
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_00311400);
X86_FUNC(sub_00311400) {  // nglStringNode::Render, this in ecx
    const uint32_t font = R32(ctx.ecx + 0x10);
    if (!ButtonFont(font)) {
        const uint32_t node = ctx.ecx;
        auto draw = [&]() {
            const X86Context kept = ctx;
            __imp__sub_00311400(ctx, base);
            ctx = kept;
        };
        if (!game_texts::Title(node, draw)) {
            game_texts::Marks(node, false, draw);
            draw();
            game_texts::Marks(node, true, draw);
        }
        ctx.esp += 4;  // its ret
        return;
    }
    const input::Device device = input::Pictures();
    static int shown = -1;
    if (shown != int(device)) {
        static const char* const kNames[] = {"Xbox", "PlayStation", "keyboard and mouse"};
        shown = int(device);
        LOGI("buttons: %s pictures", kNames[shown]);
    }
    if (device == input::Device::Xbox) return __imp__sub_00311400(ctx, base);
    Set& s = g_sets[int(device)];
    const bool stale = s.source != R32(R32(font + 0x24) + 0x30) ||
                       (device == input::Device::Keyboard && s.keys != button_art::KeysHash());
    if (stale && !s.failed && !Make(s, device, font)) {
        s.failed = true;
        LOGW("buttons: no pictures made, the game's stay");
    }
    if (s.failed) return __imp__sub_00311400(ctx, base);
    const uint32_t texture = R32(font + 0x24), coords = R32(font + 0x4C);
    W32(font + 0x24, s.texture);
    W32(font + 0x4C, s.coords);
    __imp__sub_00311400(ctx, base);
    W32(font + 0x24, texture);
    W32(font + 0x4C, coords);
}
