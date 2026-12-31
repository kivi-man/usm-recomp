// The game's heading font drawn from a TrueType file, assets/fonts/title.ttf, at the size of the screen.
//
// The disc's heading font (cell 34, atlas in the GAME pack) is Damn Noisy Kids by Blambot with a black edge, a white
// one about it and an orange gradient over the line, in 34 pixel cells and without Ç Ş Ğ İ. With a font file those
// letters come from it like all the others. Measured on the disc's atlas against the font's outlines, in the pixels of
// a cell: capitals kCap high on a baseline at kBaseline, the colour kFill beyond the outline, black to kBlack, white to
// kWhite, the gradient by the line's row, not by the letter.
//
// As button_pictures.cpp does it: only the font's texture, glyphs and coordinates are changed, and only while a string
// draws. Steps (and so widths, line breaks and places) stay the game's own. A string with a character the file lacks
// is drawn as the game would.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "game_texts.h"
#include "gpu/texture.h"
#include "kernel/kernel.h"

#if __has_include("imstb_truetype.h")
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "imstb_truetype.h"
#pragma clang diagnostic pop

using namespace kernel;

namespace {

constexpr uint32_t kGlyph = 0x1C;
constexpr float kCap = 20.96f, kBaseline = 37.1f, kFill = 0.23f, kBlack = 2.1f, kWhite = 5.85f, kEdge = 7;

struct Letter {
    int glyph = 0;                // in the file, 0 none
    float x = 0, squeeze = 1;     // the outline's origin from the pen, and its width
    int gx = 0, gy = 0, gw = 0, gh = 0;  // the picture's place about the pen, in cell pixels
    int ax = 0, ay = 0;           // and in the atlas
    std::vector<uint32_t> px;     // gw x gh times the scale, ABGR
};

std::vector<uint8_t> g_file;
stbtt_fontinfo g_info;
int g_state = 0;  // 1 a font file is there, -1 none
int g_scale = 0;  // the atlas's pixels for one of the cell's
uint32_t g_font = 0, g_texture = 0, g_header = 0, g_data = 0, g_glyphs = 0, g_coords = 0, g_w = 0, g_h = 0;
bool g_has[256] = {};

uint32_t Unicode(int code) {
    switch (code) {
        case game_texts::kScedilla: return 0x15E;
        case game_texts::kGbreve: return 0x11E;
        case game_texts::kIdot: return 0x130;
        default: return uint32_t(code);
    }
}
int Plain(int code) {  // whose place in the game's cell a letter takes
    switch (code) {
        case game_texts::kCcedilla: return 'C';
        case game_texts::kScedilla: return 'S';
        case game_texts::kGbreve: return 'G';
        case game_texts::kIdot: return 'I';
        case 0xD6: return 'O';
        case 0xDC: return 'U';
        default: return code;
    }
}

// the line's colour at a row of the cell
void Gradient(float y, float* rgb) {
    static constexpr float k[][4] = {{8, 176, 59, 30}, {15, 212, 73, 33}, {20, 222, 77, 33}, {24, 237, 114, 46}, {28, 245, 170, 56}, {31, 247, 178, 57}, {38, 239, 178, 66}};
    constexpr int n = int(std::size(k));
    int i = 0;
    while (i < n - 2 && y > k[i + 1][0]) i++;
    const float t = std::clamp((y - k[i][0]) / (k[i + 1][0] - k[i][0]), 0.0f, 1.0f);
    for (int c = 0; c < 3; c++) rgb[c] = k[i][c + 1] + (k[i + 1][c + 1] - k[i][c + 1]) * t;
}

// squared distances to the nearest 0 of f, along one line (Felzenszwalb and Huttenlocher)
void Nearest(const float* f, float* d, int n, std::vector<int>& v, std::vector<float>& z) {
    int k = 0;
    v[0] = 0, z[0] = -1e20f, z[1] = 1e20f;
    for (int q = 1; q < n; q++) {
        float s;
        while (true) {
            const int p = v[size_t(k)];
            s = ((f[q] + float(q) * float(q)) - (f[p] + float(p) * float(p))) / float(2 * q - 2 * p);
            if (s > z[size_t(k)] || k == 0) break;
            k--;
        }
        if (s <= z[size_t(k)]) s = z[size_t(k)];
        k++;
        v[size_t(k)] = q, z[size_t(k)] = s, z[size_t(k) + 1] = 1e20f;
    }
    k = 0;
    for (int q = 0; q < n; q++) {
        while (z[size_t(k) + 1] < float(q)) k++;
        const float t = float(q - v[size_t(k)]);
        d[q] = t * t + f[v[size_t(k)]];
    }
}

// one letter: its outline at twice the atlas's scale, the distance from it, the three colours by that
void Paint(Letter& l, float em, int scale) {
    const int s = scale * 2, w = l.gw * s, h = l.gh * s;
    std::vector<uint8_t> cover(size_t(w) * h);
    int x0, y0, x1, y1;
    const float fx = em * l.squeeze * float(s), fy = em * float(s);
    const float sx = (l.x - float(l.gx)) * float(s), sy = (kBaseline - float(l.gy)) * float(s);
    const float px = sx - std::floor(sx), py = sy - std::floor(sy);
    stbtt_GetGlyphBitmapBoxSubpixel(&g_info, l.glyph, fx, fy, px, py, &x0, &y0, &x1, &y1);
    const int ox = std::max(0, int(std::floor(sx)) + x0), oy = std::max(0, int(std::floor(sy)) + y0);
    const int gw = std::min(x1 - x0, w - ox), gh = std::min(y1 - y0, h - oy);
    if (gw > 0 && gh > 0) stbtt_MakeGlyphBitmapSubpixel(&g_info, cover.data() + size_t(oy) * w + ox, gw, gh, w, fx, fy, px, py, l.glyph);
    std::vector<float> d(size_t(w) * h), line(size_t(std::max(w, h))), out(line.size());
    for (size_t i = 0; i < d.size(); i++) d[i] = cover[i] >= 128 ? 0.0f : 1e9f;
    std::vector<int> v(line.size() + 1);
    std::vector<float> z(line.size() + 2);
    for (int x = 0; x < w; x++) {
        for (int y = 0; y < h; y++) line[size_t(y)] = d[size_t(y) * w + x];
        Nearest(line.data(), out.data(), h, v, z);
        for (int y = 0; y < h; y++) d[size_t(y) * w + x] = out[size_t(y)];
    }
    for (int y = 0; y < h; y++) {
        std::copy_n(d.data() + size_t(y) * w, w, line.data());
        Nearest(line.data(), d.data() + size_t(y) * w, w, v, z);
    }
    const int aw = l.gw * scale, ah = l.gh * scale;
    l.px.assign(size_t(aw) * ah, 0);
    for (int y = 0; y < ah; y++) {
        float fill[3];
        Gradient(float(l.gy) + (float(y) + 0.5f) / float(scale), fill);
        for (int x = 0; x < aw; x++) {
            float a[3] = {};  // colour, black and white about it: how much of the pixel each covers
            for (int k = 0; k < 4; k++) {
                const float far_ = std::sqrt(d[size_t(y * 2 + (k >> 1)) * w + x * 2 + (k & 1)]) - 0.5f;
                static constexpr float reach[] = {kFill, kBlack, kWhite};
                for (int c = 0; c < 3; c++) a[c] += std::clamp(reach[c] * float(s) - far_ + 0.5f, 0.0f, 1.0f) / 4;
            }
            uint32_t p = uint32_t(a[2] * 255 + 0.5f) << 24;
            static constexpr float black[] = {16, 4, 0}, white[] = {219, 216, 219};
            for (int c = 0; c < 3; c++) {
                const float v3 = white[c] + (black[c] - white[c]) * a[1];
                p |= uint32_t(v3 + (fill[c] - v3) * a[0] + 0.5f) << (c * 8);
            }
            l.px[size_t(y) * aw + x] = p;
        }
    }
}

bool Loaded() {
    if (g_state) return g_state > 0;
    g_state = -1;
    const auto path = app::ExeDir() / "assets" / "fonts" / "title.ttf";
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    g_file.assign(std::istreambuf_iterator<char>(f), {});
    const int at = g_file.size() > 1024 ? stbtt_GetFontOffsetForIndex(g_file.data(), 0) : -1;
    if (at < 0 || !stbtt_InitFont(&g_info, g_file.data(), at) || !stbtt_FindGlyphIndex(&g_info, 'H')) {
        LOGW("title font: assets/fonts/title.ttf cannot be used, the game's stays");
        return false;
    }
    g_state = 1;
    return true;
}

bool Make(uint32_t font, int scale) {
    const uint32_t texture = R32(font + 0x24), header = texture ? R32(texture + 0x30) : 0;
    const uint32_t count = R32(font + 0x3C), glyphs = R32(font + 0x28);
    if (!header || R32(font + 0x38) != 32 || count > 224) return false;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBox(&g_info, stbtt_FindGlyphIndex(&g_info, 'H'), &x0, &y0, &x1, &y1);
    if (y1 <= 0) return false;
    const float em = kCap / float(y1);  // cell pixels for one of the font's units
    std::vector<Letter> letters(count);
    for (uint32_t i = 1; i < count; i++) {
        Letter& l = letters[i];
        const int code = int(i) + 32, plain = Plain(code) - 32;
        const uint32_t g = glyphs + uint32_t(plain) * kGlyph;
        const int gw = int(R32(g + 8));
        l.glyph = gw ? stbtt_FindGlyphIndex(&g_info, int(Unicode(code))) : 0;
        const int base = l.glyph ? stbtt_FindGlyphIndex(&g_info, plain + 32) : 0;
        if (!base || !stbtt_GetGlyphBox(&g_info, base, &x0, &y0, &x1, &y1) || x1 <= x0) { l.glyph = 0; continue; }
        // in the middle of the game's letter, and no wider
        l.squeeze = std::min(1.0f, (float(gw) - 13.5f) / (float(x1 - x0) * em));
        l.x = float(int(R32(g + 0x10))) + float(gw) / 2 + 0.94f - float(x0 + x1) / 2 * em * l.squeeze;
        stbtt_GetGlyphBox(&g_info, l.glyph, &x0, &y0, &x1, &y1);
        l.gx = int(std::floor(l.x + float(x0) * em * l.squeeze - kEdge));
        l.gw = int(std::ceil(l.x + float(x1) * em * l.squeeze + kEdge)) - l.gx;
        l.gy = int(std::floor(kBaseline - float(y1) * em - kEdge));
        l.gh = int(std::ceil(kBaseline - float(y0) * em + kEdge)) - l.gy;
    }
    // places: rows of letters; the smallest atlas they fit
    uint32_t w = 0, h = 0;
    for (uint32_t log = 10; log <= 11 && !h; log++) {
        w = 2u << log;
        uint32_t x = 0, y = 0, row = 0;
        for (Letter& l : letters) {
            if (!l.glyph) continue;
            const uint32_t lw = uint32_t(l.gw * scale) + 2, lh = uint32_t(l.gh * scale) + 2;
            if (x + lw > w) x = 0, y += row, row = 0;
            l.ax = int(x) + 1, l.ay = int(y) + 1;
            x += lw, row = std::max(row, lh);
        }
        if (y + row <= 1u << log) h = 1u << log;
    }
    if (!h) return false;
    if (g_w != w) {
        if (g_data) mem::FreeContiguous(g_data);
        g_data = mem::AllocContiguousHost(w * h * 4, 0x1000);
        g_w = g_data ? w : 0, g_h = h;
        if (!g_data) return false;
    }
    if (!g_header) {
        g_header = mem::AllocSystem(0x20 + 0x80 + 256 * (16 + kGlyph));
        if (!g_header) return false;
        g_texture = g_header + 0x20, g_coords = g_header + 0xA0, g_glyphs = g_coords + 256 * 16;
    }
    std::atomic<size_t> next = 0;
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u); t++)
        pool.emplace_back([&] {
            for (size_t i; (i = next++) < letters.size();)
                if (letters[i].glyph) Paint(letters[i], em, scale);
        });
    for (std::thread& t : pool) t.join();

    // A8R8G8B8 in Morton order: the bits of x and y in turn, then x's last
    int bits = 0;
    while (1u << bits < h) bits++;
    auto spread = [bits](uint32_t v) {
        uint32_t r = 0;
        for (int b = 0; b < bits; b++) r |= (v >> b & 1) << (2 * b);
        return r;
    };
    uint32_t* out = static_cast<uint32_t*>(HostPtr(g_data));
    std::memset(out, 0, size_t(w) * h * 4);
    std::memcpy(HostPtr(g_glyphs), HostPtr(glyphs), count * kGlyph);
    std::memset(HostPtr(g_coords), 0, 256 * 16);
    std::memset(g_has, 0, sizeof g_has);
    g_has[32] = true;
    int made = 0;
    for (uint32_t i = 0; i < count; i++) {
        const Letter& l = letters[i];
        const uint32_t g = g_glyphs + i * kGlyph;
        W32(g + 8, uint32_t(l.gw)), W32(g + 12, uint32_t(l.gh)), W32(g + 0x10, uint32_t(l.gx)), W32(g + 0x14, uint32_t(l.gy));
        if (!l.glyph) continue;
        g_has[i + 32] = true, made++;
        const int aw = l.gw * scale, ah = l.gh * scale;
        for (int y = 0; y < ah; y++)
            for (int x = 0; x < aw; x++) {
                const uint32_t p = l.px[size_t(y) * aw + x], X = uint32_t(l.ax + x), Y = uint32_t(l.ay + y);
                out[spread(X) | spread(Y) << 1 | (X >> bits) << (2 * bits)] = (p & 0xFF00FF00) | (p & 0xFF) << 16 | (p >> 16 & 0xFF);
            }
        const float uv[4] = {float(l.ax) / float(w), float(l.ay) / float(h), float(l.ax + aw) / float(w), float(l.ay + ah) / float(h)};
        std::memcpy(HostPtr(g_coords + i * 16), uv, 16);
    }
    std::memcpy(HostPtr(g_header), HostPtr(header), 0x14);
    W32(g_header + 4, mem::PhysicalFromVirtual(g_data));
    W32(g_header + 12, (R32(header + 12) & 0xFF) | 0x06 << 8 | 1 << 16 | uint32_t(bits + 1) << 20 | uint32_t(bits) << 24);
    W32(g_header + 16, 0);
    std::memcpy(HostPtr(g_texture), HostPtr(texture), 0x74);
    W32(g_texture + 0x10, w);
    W32(g_texture + 0x14, h);
    W32(g_texture + 0x30, g_header);
    gpu::MarkDirty(g_header);
    LOGI("title font: %d letters from title.ttf, %d times the game's size (%ux%u)", made, scale, w, h);
    return true;
}

}  // namespace

bool game_texts::Title(uint32_t node, const std::function<void()>& draw) {
    const uint32_t font = R32(node + 0x10), text = R32(node + 0x0C);
    if (!font || !text || R32(font + 0x30) != 34 || !Loaded()) return false;
    // half again the screen's size: headings are drawn a little larger than the cell, and linear filtering takes no more
    static int failed = 0;
    const int scale = std::clamp(int(std::ceil(app::RenderScale(480) * 1.5f)), 3, 7);
    if (scale != failed && (scale != g_scale || font != g_font)) {
        int made = scale;
        while (made >= 3 && !Make(font, made)) made--;
        if (made < 3) failed = scale, g_font = 0;
        else g_scale = scale, g_font = font;
    }
    if (g_font != font) return false;
    for (const uint8_t* s = static_cast<const uint8_t*>(HostPtr(text)); *s; s++)
        if (*s >= 32 && !g_has[*s]) return false;
    const uint32_t texture = R32(font + 0x24), glyphs = R32(font + 0x28), coords = R32(font + 0x4C);
    W32(font + 0x24, g_texture), W32(font + 0x28, g_glyphs), W32(font + 0x4C, g_coords);
    draw();
    W32(font + 0x24, texture), W32(font + 0x28, glyphs), W32(font + 0x4C, coords);
    return true;
}

#else
bool game_texts::Title(uint32_t, const std::function<void()>&) { return false; }
#endif
