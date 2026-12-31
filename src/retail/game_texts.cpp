// The game's texts in Turkish, and the letters its fonts lack.
//
// The localizer's table (0x001C7B80 makes its offsets addresses, table in eax; g_game_ptr +0x7C) is {char* text[], how
// many, first text}: another language is other addresses. The Turkish lines are read from texts_tr.tsv beside the game's
// data ("number<TAB>text", UTF-8; tools/texts_tr.py writes it). A menu that copied its lines keeps them until it is
// opened again.
//
// The fonts have Ö and Ü, not Ç Ş Ğ İ. Those get four empty characters (nglParseFDF, 0x00306350, font in edi: glyphs of
// 0x1C bytes at +0x28, texture coordinates at +0x4C), each the plain letter, so widths and line breaks are the game's
// own; what makes them Turkish is a mark cut from another letter's picture, drawn by a second pass of the same string
// with a table in which every other letter is empty. Nothing in the font's texture changes, so ui_4k's stays in use.
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"
#include "game_texts.h"
#include "kernel/kernel.h"

using namespace kernel;

namespace {

constexpr uint32_t kGlyph = 0x1C;
// "GAME PROGRESS": the name of the save's folder on the hard disk. In other words the game finds no saves.
constexpr uint32_t kSaveName = 425;

struct Mark {
    uint8_t code, letter, from;  // the new character, its letter, the character the mark is cut from
    float left, top, right, bottom;  // the piece of that one's picture
    int gx, gy;                  // from the pen and the line's top
    float kx, ky;                // its size
    bool over;                   // drawn over the letter, not under it
};
// i_button_icons and the digits are not here: no words in them
constexpr Mark kText[] = {  // cell 24: a black shadow about the letters, which would dull a tail or a dot under them
    {game_texts::kCcedilla, 'C', ',', 0.15f, 0.2f, 0.85f, 1, 1, 15, 0.9f, 0.9f, true},
    {game_texts::kScedilla, 'S', ',', 0.15f, 0.2f, 0.85f, 1, 1, 15, 0.9f, 0.9f, true},
    {game_texts::kGbreve, 'G', 'u', 0, 0, 1, 1, 1, -2, 0.68f, 0.45f, false},
    {game_texts::kIdot, 'I', '.', 0.1f, 0.1f, 0.75f, 0.7f, 3, -1, 1, 1, true},
};
constexpr Mark kTitle[] = {  // cell 34: a white edge about the letters, which would hide a tail under them
    {game_texts::kCcedilla, 'C', ',', 0.1f, 0.2f, 0.9f, 1, 6, 36, 0.8f, 0.7f, true},
    {game_texts::kScedilla, 'S', ',', 0.1f, 0.2f, 0.9f, 1, 5, 36, 0.8f, 0.7f, true},
    {game_texts::kGbreve, 'G', 'O', 0, 0.64f, 1, 1, 7, 2, 0.7f, 0.7f, false},
    {game_texts::kIdot, 'I', '.', 0, 0, 1, 1, 4, 1, 0.8f, 0.8f, false},
};

struct Font {
    uint32_t font = 0, glyphs[2] = {}, coords[2] = {};  // under, over
    bool over = false;
};
std::vector<Font> g_fonts;

void Letters(uint32_t font) {
    const uint32_t cell = R32(font + 0x30), first = R32(font + 0x38), count = R32(font + 0x3C);
    const Mark* marks = cell == 24 ? kText : cell == 34 ? kTitle : nullptr;
    if (!marks || first != 32 || count < game_texts::kGbreve - 32 + 1 || count > 256) return;
    const uint32_t glyphs = R32(font + 0x28), coords = R32(font + 0x4C);
    auto glyph = [&](uint8_t c) { return glyphs + (c - 32u) * kGlyph; };
    auto coord = [&](uint8_t c) { return coords + (c - 32u) * 16; };
    for (int i = 0; i < 4; i++)
        if (R32(glyph(marks[i].code) + 8)) return;  // a font with something there: another version of the game
    const uint32_t block = mem::AllocSystem(count * (kGlyph + 16) * 2);
    if (!block) return;
    Font f;
    f.font = font;
    for (int pass = 0; pass < 2; pass++) {
        f.glyphs[pass] = block + uint32_t(pass) * count * (kGlyph + 16);
        f.coords[pass] = f.glyphs[pass] + count * kGlyph;
    }
    for (int i = 0; i < 4; i++) {
        std::memcpy(HostPtr(glyph(marks[i].code)), HostPtr(glyph(marks[i].letter)), kGlyph);
        std::memcpy(HostPtr(coord(marks[i].code)), HostPtr(coord(marks[i].letter)), 16);
    }
    for (int pass = 0; pass < 2; pass++) {
        std::memcpy(HostPtr(f.glyphs[pass]), HostPtr(glyphs), count * kGlyph);
        std::memset(HostPtr(f.coords[pass]), 0, count * 16);
        for (uint32_t c = 0; c < count; c++)  // the step stays, the picture goes
            for (uint32_t at = 8; at < 0x18; at += 4) W32(f.glyphs[pass] + c * kGlyph + at, 0);
    }
    for (int i = 0; i < 4; i++) {
        const Mark& m = marks[i];
        f.over |= m.over;
        const uint32_t g = f.glyphs[m.over] + (m.code - 32u) * kGlyph, t = f.coords[m.over] + (m.code - 32u) * 16;
        W32(g + 8, uint32_t(float(R32(glyph(m.from) + 8)) * (m.right - m.left) * m.kx + 0.5f));
        W32(g + 12, uint32_t(float(R32(glyph(m.from) + 12)) * (m.bottom - m.top) * m.ky + 0.5f));
        W32(g + 0x10, uint32_t(m.gx));
        W32(g + 0x14, uint32_t(m.gy));
        float uv[4], cut[4];
        std::memcpy(uv, HostPtr(coord(m.from)), 16);
        cut[0] = uv[0] + (uv[2] - uv[0]) * m.left, cut[1] = uv[1] + (uv[3] - uv[1]) * m.top;
        cut[2] = uv[0] + (uv[2] - uv[0]) * m.right, cut[3] = uv[1] + (uv[3] - uv[1]) * m.bottom;
        std::memcpy(HostPtr(t), cut, 16);
    }
    for (Font& old : g_fonts)
        if (old.font == font) { old = f; return; }
    g_fonts.push_back(f);
    LOGI("texts: Turkish letters in the font of %u", cell);
}

// ---- the lines ----

uint32_t g_table = 0;
bool g_turkish = false;
std::vector<uint32_t> g_english, g_lines;  // addresses

std::string Encoded(const std::string& utf8) {
    std::string s;
    for (size_t i = 0; i < utf8.size();) {
        uint32_t u = uint8_t(utf8[i++]);
        if (u >= 0xC0 && u < 0xE0 && i < utf8.size()) u = (u & 0x1F) << 6 | (uint8_t(utf8[i++]) & 0x3F);
        s += char(game_texts::Code(u));
    }
    return s;
}

void Load() {
    const uint32_t n = R32(g_table + 4), text = R32(g_table);
    g_english.assign(n, 0);
    for (uint32_t i = 0; i < n; i++) g_english[i] = R32(text + i * 4);
    g_lines = g_english;
    std::ifstream f(game_texts::File(), std::ios::binary);
    if (!f) return;
    std::map<uint32_t, std::string> lines;
    size_t bytes = 0;
    for (std::string l; std::getline(f, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        const size_t tab = l.find('\t');
        if (tab == std::string::npos || tab == 0 || l[0] < '0' || l[0] > '9') continue;
        const uint32_t i = uint32_t(std::strtoul(l.c_str(), nullptr, 10));
        if (i >= n || i == kSaveName) continue;
        std::string s = Encoded(l.substr(tab + 1));
        // the game writes a line's break as a line feed in some texts and as \n in others
        if (std::strchr(static_cast<const char*>(HostPtr(g_english[i])), '\n'))
            for (size_t at; (at = s.find("\\n")) != std::string::npos;) s.replace(at, 2, "\n");
        bytes += s.size() + 1;
        lines[i] = std::move(s);
    }
    uint32_t at = bytes ? mem::AllocSystem(uint32_t(bytes)) : 0;
    if (!at) return;
    for (const auto& [i, s] : lines) {
        std::memcpy(HostPtr(at), s.c_str(), s.size() + 1);
        g_lines[i] = at;
        at += uint32_t(s.size() + 1);
    }
    LOGI("texts: %zu of %u lines in Turkish", lines.size(), n);
}

void Apply() {
    if (agent::On() && g_table) {  // "textas N*1000+M": line N reads as line M, to see any line in a box at hand
        static int was = 0;
        const int k = int(agent::Knob("textas"));
        if (k != was && k > 0 && uint32_t(k / 1000) < g_lines.size() && uint32_t(k % 1000) < g_lines.size())
            W32(R32(g_table) + uint32_t(k / 1000) * 4, (g_turkish ? g_lines : g_english)[k % 1000]);
        was = k;
    }
    const bool want = app::Get().language == app::kTurkish;
    if (!g_table || want == g_turkish) return;
    g_turkish = want;
    const std::vector<uint32_t>& v = want ? g_lines : g_english;
    for (uint32_t i = 0; i < v.size(); i++) W32(R32(g_table) + i * 4, v[i]);
}

}  // namespace

namespace game_texts {

std::filesystem::path File() { return app::ExeDir() / "assets" / "texts_tr.tsv"; }

void Marks(uint32_t node, bool over, const std::function<void()>& draw) {
    if (!over) Apply();
    const uint32_t font = R32(node + 0x10), text = R32(node + 0x0C);
    if (!text) return;
    for (const Font& f : g_fonts) {
        if (f.font != font || (over && !f.over)) continue;
        const char* s = static_cast<const char*>(HostPtr(text));
        const char set[] = {char(kCcedilla), char(kScedilla), char(kGbreve), char(kIdot), 0};
        if (!std::strpbrk(s, set)) return;
        const uint32_t glyphs = R32(font + 0x28), coords = R32(font + 0x4C);
        W32(font + 0x28, f.glyphs[over]);
        W32(font + 0x4C, f.coords[over]);
        draw();
        W32(font + 0x28, glyphs);
        W32(font + 0x4C, coords);
        return;
    }
}

}  // namespace game_texts

X86_EXTERN_FUNC(__imp__sub_00306350);
X86_FUNC(sub_00306350) {  // nglParseFDF
    const uint32_t font = ctx.edi;
    __imp__sub_00306350(ctx, base);
    if (font) Letters(font);
}

X86_EXTERN_FUNC(__imp__sub_001C7B80);
X86_FUNC(sub_001C7B80) {
    const uint32_t table = ctx.eax;
    __imp__sub_001C7B80(ctx, base);
    g_table = table;
    g_turkish = false;
    Load();
    Apply();
}
