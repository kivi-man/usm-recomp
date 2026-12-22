// The settings menu in the game's own look: the game's bitmap fonts, read from the player's game files when the menu
// is set up (nothing of the game is kept in this executable).
//
// The fonts sit in the GAME pack of data/packs/amalga_xb.pak (pack table at 0x38, 80-byte entries: offset at +8,
// size at +12, name at +0x30). Each is a text table ("; font file", the .FDF: per character its rectangle in the
// atlas, advance and offset) and a DXT3 atlas (a DDS) of grey letters with a black outline, which the game colours
// as it draws. tools/font_extract.py reads the same; NOTES.md "Game fonts" has the four fonts.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/button_art.h"
#include "core/log.h"
#include "kernel/disc.h"

// one 4x4 DXT3 block: 4-bit alpha, then the colour block always in its four-colour form
void UsmDecodeDxt3(const uint8_t* blk, uint32_t* out, int pitch) {
    uint16_t c0, c1;
    std::memcpy(&c0, blk + 8, 2);
    std::memcpy(&c1, blk + 10, 2);
    auto rgb = [](uint16_t c, int* o) {
        o[0] = (c >> 11 & 31) * 255 / 31;
        o[1] = (c >> 5 & 63) * 255 / 63;
        o[2] = (c & 31) * 255 / 31;
    };
    int p[4][3];
    rgb(c0, p[0]);
    rgb(c1, p[1]);
    for (int k = 0; k < 3; k++) {
        p[2][k] = (2 * p[0][k] + p[1][k]) / 3;
        p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
    }
    uint32_t idx;
    std::memcpy(&idx, blk + 12, 4);
    for (int i = 0; i < 16; i++) {
        int a = (blk[i / 2] >> ((i & 1) * 4) & 15) * 17;
        const int* c = p[idx >> (i * 2) & 3];
        out[(i / 4) * pitch + i % 4] = uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16 | uint32_t(a) << 24;
    }
}

namespace {

namespace fs = std::filesystem;

constexpr const char* kPak = "data\\packs\\amalga_xb.pak";

struct FontPlace {
    int cell, count;    // the FDF's cellheight and numglyphs: which table
    uint32_t atlas;     // the atlas's DDS inside the GAME pack
    bool buttons;       // button pictures: codes 32..62 are pictures, not letters
};
constexpr FontPlace kText{24, 215, 0xA1680, false};
constexpr FontPlace kTitle{34, 189, 0xF0780, false};
constexpr FontPlace kButtons{29, 31, 0xCB000, true};

// the pak's bytes at a place: from assets beside the executable (or a folder above it), or from the mounted disc
class Pak {
public:
    bool Open() {
        fs::path dir = app::ExeDir();
        std::error_code ec;
        for (int i = 0; i < 6; i++) {
            fs::path p = dir / "assets" / "data" / "packs" / "amalga_xb.pak";
            if (fs::is_regular_file(p, ec)) {
                file_.open(p, std::ios::binary);
                if (file_) return true;
            }
            if (!dir.has_parent_path() || dir.parent_path() == dir) break;
            dir = dir.parent_path();
        }
        if (const kernel::Disc* d = kernel::MountedDisc()) {
            disc_ = d;
            entry_ = d->Find(kPak);
            return entry_ != nullptr;
        }
        return false;
    }
    bool Read(uint64_t at, void* out, uint32_t len) {
        if (disc_) return disc_->Read(*entry_, at, out, len) == len;
        file_.clear();
        file_.seekg(std::streamoff(at));
        file_.read(static_cast<char*>(out), len);
        return uint32_t(file_.gcount()) == len;
    }

private:
    std::ifstream file_;
    const kernel::Disc* disc_ = nullptr;
    const kernel::Disc::Entry* entry_ = nullptr;
};

uint32_t U32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}

bool Atlas(const std::vector<uint8_t>& pack, uint32_t at, app::BitmapFont& f) {
    if (at + 128 > pack.size() || std::memcmp(pack.data() + at, "DDS ", 4) != 0) return false;
    f.height = int(U32(pack, at + 12));
    f.width = int(U32(pack, at + 16));
    if (std::memcmp(pack.data() + at + 84, "DXT3", 4) != 0 || f.width <= 0 || f.height <= 0 || f.width > 2048 ||
        f.height > 2048)
        return false;
    size_t bytes = size_t(f.width / 4) * (f.height / 4) * 16;
    if (at + 128 + bytes > pack.size()) return false;
    f.rgba.assign(size_t(f.width) * f.height, 0);
    const uint8_t* src = pack.data() + at + 128;
    for (int by = 0; by < f.height / 4; by++)
        for (int bx = 0; bx < f.width / 4; bx++, src += 16)
            UsmDecodeDxt3(src, f.rgba.data() + size_t(by * 4) * f.width + bx * 4, f.width);
    return true;
}

// the FDF with this cell height and glyph count
// the font tables' characters are Windows-1252: 0x80 to 0x9F hold the curly quotes, dashes, the euro and so on
uint32_t Cp1252(uint8_t c) {
    static const uint16_t k80[32] = {0x20AC, 0x81,   0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
                                     0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8D,   0x017D, 0x8F,
                                     0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
                                     0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D,   0x017E, 0x0178};
    return c >= 0x80 && c < 0xA0 ? k80[c - 0x80] : c;
}

bool Table(const std::vector<uint8_t>& pack, const FontPlace& place, app::BitmapFont& f) {
    static const char kMark[] = "; font file";
    const char* base = reinterpret_cast<const char*>(pack.data());
    for (size_t at = 0; at + sizeof kMark < pack.size(); at++) {
        if (std::memcmp(base + at, kMark, sizeof kMark - 1) != 0) continue;
        size_t end = at;
        while (end < pack.size() && (base[end] == '\r' || base[end] == '\n' || base[end] == '\t' ||
                                     (base[end] >= 0x20 && base[end] < 0x7F)))
            end++;
        std::string text(base + at, end - at);
        int cell = 0, ascent = 0, first = 0, count = 0;
        size_t h = text.find("cellheight");
        if (h == std::string::npos ||
            std::sscanf(text.c_str() + h, "cellheight %d ascent %d firstglyph %d numglyphs %d", &cell, &ascent,
                        &first, &count) != 4 ||
            cell != place.cell || count != place.count)
            continue;
        f.cell = cell;
        f.ascent = ascent;
        size_t line = text.find('\n', h);
        while (line != std::string::npos) {
            int c, x, y, w, gx, gy, gw, gh;
            if (std::sscanf(text.c_str() + line + 1, " %d x %d y %d w %d gx %d gy %d gw %d gh %d", &c, &x, &y, &w, &gx,
                            &gy, &gw, &gh) == 8 &&
                c >= 32 && c < 256) {
                uint32_t ch;
                if (place.buttons) {
                    ch = 0xE000 + uint32_t(c);
                } else {
                    ch = Cp1252(uint8_t(c));
                }
                f.glyphs.push_back({ch, std::max(0, x), std::max(0, y), gw, gh, w, gx, gy});
            }
            line = text.find('\n', line + 1);
        }
        return !f.glyphs.empty();
    }
    return false;
}

bool Font(const std::vector<uint8_t>& pack, const FontPlace& place, app::BitmapFont& f, const char* name) {
    if (Table(pack, place, f) && Atlas(pack, place.atlas, f)) return true;
    LOGW("menu skin: the game's %s font was not found in %s", name, kPak);
    return false;
}

// the PlayStation pictures under the game's atlas, at 0x100 past the characters they stand in for
void AddPlayStation(app::BitmapFont& f) {
    const std::vector<app::BitmapFont::Glyph> game = f.glyphs;
    const int columns = f.width / 32;
    int n = 0;
    for (const auto& g : game) {
        const int x = n % columns * 32 + 2, y = f.height + 2;
        std::vector<uint32_t> cell(32 * 32, 0);
        if (g.ch < 0xE000 || !button_art::Draw(input::Device::PlayStation, int(g.ch - 0xE000), cell, 32, 32, 2, 2, 1)) continue;
        if (n % columns == 0) f.rgba.resize(f.rgba.size() + size_t(f.width) * 32, 0);
        const int row = n / columns * 32;
        for (int j = 0; j < 32; j++)
            std::copy_n(cell.data() + j * 32, 32, f.rgba.data() + size_t(f.height + row + j) * f.width + x - 2);
        f.glyphs.push_back({g.ch + 0x100, x, y + row, button_art::kCell, button_art::kCell, g.adv, g.gx, g.gy});
        n++;
    }
    f.height = int(f.rgba.size() / size_t(f.width));
}

bool LoadSkin(app::MenuSkin& skin) {
    Pak pak;
    if (!pak.Open()) {
        LOGW("menu skin: %s not found, the menu uses the system font", kPak);
        return false;
    }
    std::vector<uint8_t> head(8);
    if (!pak.Read(0, head.data(), 8)) return false;
    uint32_t count = std::min<uint32_t>(U32(head, 4), 4096);  // 589 packs on the disc
    head.resize(0x38 + size_t(80) * count);
    if (!pak.Read(0, head.data(), uint32_t(head.size()))) return false;
    for (uint32_t i = 0; i < count; i++) {
        size_t e = 0x38 + i * 80;
        if (std::strncmp(reinterpret_cast<const char*>(head.data() + e + 0x30), "GAME", 32) != 0) continue;
        uint32_t off = U32(head, e + 8), size = U32(head, e + 12);
        if (size == 0 || size > 64u << 20) return false;
        std::vector<uint8_t> pack(size);
        if (!pak.Read(off, pack.data(), size)) return false;
        bool ok = Font(pack, kText, skin.text, "text") && Font(pack, kTitle, skin.title, "heading");
        if (ok && Font(pack, kButtons, skin.buttons, "button")) {
            AddPlayStation(skin.buttons);
            skin.a = 0xE000 + 34;
            skin.x = 0xE000 + 35;
            skin.y = 0xE000 + 36;
            skin.b = 0xE000 + 37;
            skin.start = 0xE000 + 45;
            skin.leftright = 0xE000 + 46;
            skin.updown = 0xE000 + 47;
            skin.back = 0xE000 + 49;
            skin.lt = 0xE000 + 38;
            skin.rt = 0xE000 + 33;
        }
        if (ok) LOGI("menu skin: the game's fonts loaded");
        return ok;
    }
    LOGW("menu skin: no GAME pack in %s", kPak);
    return false;
}

}  // namespace

bool UsmMenuSkin(app::MenuSkin& skin) { return LoadSkin(skin); }
