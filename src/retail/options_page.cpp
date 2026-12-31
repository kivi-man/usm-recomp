// The pause menu's OPTIONS page with every setting of this build in it: the game's own page, its panel, title, red
// highlight, volume bars, button prompts and sounds, with our lines in place of its seven. First a list of pages
// (sound, display, graphics, controls, language, game), each opening on the same panel; the game's own options are
// lines of the sound and controls pages. The settings and their texts come from sdk/runtime/app/menu.cpp (GamePage*).
//
// pause_menu_options_display (debug fe_pause_menu_options_display.cpp), what is used of it:
//   +0x80 +0x84 the title bar's box, +0x88 +0x8C the highlight, +0x90.. +0x94 a volume bar's box and its ten strokes
//   +0x98..+0xBC (the music's follow, +0xC0..+0xEC): PanelQuads; +0xF0..+0x12C texts: [0] GAME SOUND, [3] CONTROLLER
//   VIBRATION, [8] its ON/OFF, [14] the title, [15] AUDIO LEVELS; +0x148 the options (pause_menu_options_hookup:
//   +0 sound, +4 music, +8 their top), +0x158 the chosen line, +0x15C the one before
//   vtable 0x00478B28: Draw +0x18, OnStart +0x38, OnUp, OnDown, OnLeft, OnRight, OnCross, OnTriangle (back) +0x50
// Its Draw (0x001DC1F0) puts the highlight at text [chosen]'s height. So: the texts and bars are hidden, text [0] is
// moved to our line's height for the call, and our lines are drawn after it with nglListAddString in the game's
// colours, which the menu mouse (menu_mouse.cpp) reads as it reads the game's.
// The title screen's list (main_menu_options, debug fe_main_menu_options.cpp: CONTINUE, CREATE NEW PROFILE, LOAD
// SAVED GAME, GAME CREDITS) gets a fifth line, SETTINGS, and the same pages in its own box, made bigger for them. The
// game's own options are not there: they belong to a loaded game. What is used of it:
//   +0xB8 +0xBC the highlight, +0xC0..+0xC8 the box (frame, picture, outline): PanelQuads; +0xD0 the title, +0xD4 +0xD8
//   the prompts, +0xF8..+0x104 the four lines: texts; +0xF0 the box's animation, +0x2D set while it runs; +0x108 +0x10A
//   the chosen line and the one before (16 bits); vtable 0x00478C88, buttons as above, no OnLeft, OnRight, OnTriangle
//
// Once the last scene of the story was seen, DLC: KRAVEN'S LAST HUNT stands between GAME CREDITS and SETTINGS. There is no such game
// yet: StartKravensLastHunt() is where it would begin, now it says COMING SOON.
//
// Changes apply at once; the game's "save the changes?" question is not asked (0x001DD190 answers "nothing changed").
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "app/app.h"
#include "app/photo.h"
#include "core/input.h"
#include "core/log.h"
#include "game_texts.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"

extern bool g_wide_ui_piece;  // wide_ui.cpp: what is drawn is no backdrop  // menu_mouse.cpp
void StringSize(X86Context& ctx, uint8_t* base, uint32_t font, uint32_t text, uint32_t sx, uint32_t sy, float& w, float& h);  // wide_ui.cpp
X86_EXTERN_FUNC(sub_00307070);  // nglListAddString
X86_EXTERN_FUNC(sub_001DCBF0);  // pause_menu_options_hookup: a line stepped up or toggled, with its sound
X86_EXTERN_FUNC(sub_001DCE00);  // stepped down
X86_EXTERN_FUNC(sub_00118B20);  // string_hash(eax text) -> [edi]
X86_EXTERN_FUNC(sub_001C5030);  // plays a sound: result, hash, volume, pitch

// developer.cpp: F4 brings the pause menu, which goes on to this page
bool DeveloperOpening();
void DeveloperOpened();
void DeveloperReopen();  // from the pause menu
std::vector<app::PageLine> DeveloperLines(uint8_t* base);
int DeveloperStep(X86Context& ctx, uint8_t* base, int line, int d);
bool DeveloperDlcLine();             // the DLC's line on the title before its time
bool StoryEnded(bool now = false);  // story_moments.cpp: the last scene was seen, in any slot
void PhotoModeOpen(uint8_t* base, float reach);  // photo_mode.cpp

namespace {

constexpr uint32_t kHi = 0xFFE6D03F, kNormal = 0xFFC87238, kText = 0xFFC8C8C8, kWarn = 0xFFE04030;
constexpr int kTexts = 16, kSlots = 128;
constexpr uint32_t kClone = 0x100;  // room for a copy of a text of the game's: three, after the slots
constexpr float kHelpStep = 11.5f, kHelpScale = 0.62f;
constexpr const char *kMove = "FE_PS_UDScroll", *kToggled = "FE_PS_Toggle", *kInto = "FE_MM_ACCEPT", *kBack = "FE_OP_BACK";

struct Line {
    app::PageLine p;
    int ours = -1;    // the settings page's line
    int games = -1;   // the game's option: 0 sound, 1 music, 3 vibration, 4 5 the camera, 6 the controller picture
    int page = -1;    // opens this page
    bool Pick() const { return p.kind != app::PageLine::kHeader && p.kind != app::PageLine::kNote; }
};

struct Page {
    int id;
    const char *name, *help;
};
constexpr int kDeveloper = 100;  // developer.cpp
constexpr Page kPages[] = {
    {app::kPageAudio, "Audio", "Volume of the sound, the music and everything."},
    {app::kPageDisplay, "Display", "Fullscreen or window, resolution, V-Sync."},
    {app::kPageGraphics, "Graphics", "Sharpness, textures, the distant city, the layout on wide screens."},
    {app::kPageControls, "Controls", "Vibration, camera, mouse and every key."},
    {app::kPageVideo, "Video recording", "Record your play: quality, microphone, folder. The key starts and ends it."},
    {app::kPageLanguage, "Language", "The language of the game and of these pages."},
    {app::kPageGame, "Game", "Intro movies, and everything back to its default."},
    {kDeveloper, "Developer", "Places, missions, invulnerability, time of day, free camera."},
};

int g_page = -1, g_sel = 0, g_top = 0;  // -1: the list of pages
bool g_title = false;                   // the pages are up on the title screen
enum Own { kGames, kDlc, kSettings };    // the title's lines: the game's four, ours
Own g_own = kGames;                     // the chosen one is this of ours
bool g_dlc = false;                     // the DLC's line is there
bool g_soon = false;                    // COMING SOON is up
uint32_t g_soon_at = 0;                 // the picture in which that last changed: a button comes twice
int g_fly = 0;                          // the free camera: 1 opens with the pause menu, 2 back to the Developer page after it
int g_developer_sel = 0;
uint32_t g_mem = 0;                     // our texts in guest memory, kSlots bytes each

float F(uint8_t* base, uint32_t a) { return X86_MEMF32(a); }
uint32_t Bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

// a function of the game's, ctx left as it was
template <class Fn, class... A> void Call(X86Context& ctx, uint8_t* base, Fn f, uint32_t ecx, A... args) {
    const X86Context kept = ctx;
    const uint32_t a[] = {uint32_t(args)..., 0};
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    for (size_t i = 0; i < sizeof...(args); i++) X86_MEM32(ctx.esp + 4 + uint32_t(i) * 4) = a[i];
    X86_MEM32(ctx.esp) = 0;
    ctx.ecx = ecx;
    f(ctx, base);
    ctx = kept;
}
template <class... A> void Virtual(X86Context& ctx, uint8_t* base, uint32_t self, uint32_t slot, A... args) {
    const uint32_t f = X86_MEM32(X86_MEM32(self) + slot);
    Call(ctx, base, [f](X86Context& c, uint8_t* b) { x86_icall(c, b, f); }, self, args...);
}

void Memory() {
    if (!g_mem) g_mem = mem::AllocSystem(kSlots * 160 + kClone * 3);
}
uint32_t Slot(int i) { return g_mem + uint32_t(i) * kSlots; }
// slots: 0 and 1 scratch, 2.. help and titles, 16.. two for each line
void Put(uint8_t* base, uint32_t at, const std::string& s) {
    const size_t n = std::min(s.size(), size_t(kSlots - 1));
    for (size_t i = 0; i < n; i++) X86_MEM8(at + uint32_t(i)) = uint8_t(s[i]);
    X86_MEM8(at + uint32_t(n)) = 0;
}

void Sound(X86Context& ctx, uint8_t* base, const char* name) {
    Put(base, Slot(0), name);
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    X86_MEM32(ctx.esp) = 0;
    ctx.eax = Slot(0);
    ctx.edi = Slot(1);
    sub_00118B20(ctx, base);
    ctx = kept;
    Call(ctx, base, sub_001C5030, 0, Slot(1) + 8, X86_MEM32(Slot(1)), Bits(1), Bits(1));
}

// ---- text ----

// in the characters of the game's fonts (Ç Ş Ğ İ: game_texts.cpp)
std::string Code(const std::string& utf8) {
    std::string s;
    for (size_t i = 0; i < utf8.size();) {
        uint32_t u = uint8_t(utf8[i++]);
        const int more = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
        if (more) u &= 0x3Fu >> more;
        for (int k = 0; k < more && i < utf8.size(); k++) u = u << 6 | (uint8_t(utf8[i++]) & 0x3F);
        s += char(game_texts::Code(u));
    }
    return s;
}

uint32_t FontOf(uint8_t* base, uint32_t text) {
    const uint32_t i = X86_MEM32(text + 0x18);
    return i > 4 ? 0 : X86_MEM32(0x004E1FE4 + i * 4);
}

float Width(X86Context& ctx, uint8_t* base, uint32_t font, const std::string& s, float scale, float* height = nullptr) {
    if (s.empty()) return 0;
    Put(base, Slot(0), s);
    float w = 0, h = 0;
    StringSize(ctx, base, font, Slot(0), Bits(scale), Bits(scale), w, h);
    if (height) *height = h;
    return w;
}

enum Align { kLeft, kRight, kCentre };
// y: the middle of the line
void Draw(X86Context& ctx, uint8_t* base, uint32_t font, int slot, const std::string& s, float x, float y, float z, float scale,
          uint32_t colour, Align align) {
    if (!font || s.empty()) return;
    float h = 0;
    const float w = Width(ctx, base, font, s, scale, &h);
    if (align != kLeft) x -= align == kRight ? w : w / 2;
    y -= h / 2;
    Put(base, Slot(slot), s);
    Call(ctx, base, sub_00307070, 0, font, Slot(slot), Bits(x), Bits(y), Bits(z), colour, Bits(scale), Bits(scale));
}

// ---- the lines ----

bool GameOption(uint8_t* base, int i) {
    if (i == 3) return !(X86_MEM32(X86_MEM32(0x00518128) + 0x24) >> 1 & 1);  // the rumble manager's "off" bit
    return X86_MEM8(X86_MEM32(X86_MEM32(0x00507844) + 0xC0) + 0x3D0 + uint32_t(i)) != 0;
}

std::vector<Line> Lines(uint8_t* base, uint32_t self) {  // self: the pause menu's page
    using P = app::PageLine;
    std::vector<Line> v;
    if (g_page < 0) {
        for (const Page& p : kPages)
            if (p.id != kDeveloper) v.push_back({{P::kAction, app::MenuText(p.name), "", app::MenuText(p.help)}, -1, -1, p.id});
        return v;
    }
    auto game = [&](int i, const char* label, const char* help) {
        P p{i < 2 ? P::kSlider : i == 6 ? P::kAction : P::kToggle, app::MenuText(label), "", app::MenuText(help)};
        const uint32_t o = X86_MEM32(self + 0x148);
        if (i < 2) p.fill = float(X86_MEM32(o + uint32_t(i) * 4)) / float(std::max(1u, X86_MEM32(o + 8)));
        else p.value = app::MenuText(i == 6 ? "VIEW" : GameOption(base, i) ? "ON" : "OFF");
        v.push_back({p, -1, i, -1});
    };
    if (g_page == app::kPageAudio && !g_title) {
        game(0, "Game sound", "Effects and voices.");
        game(1, "Music", "The score behind the action.");
    }
    if (g_page == app::kPageControls && !g_title) {
        game(3, "Controller vibration", "The controller shakes on hits and landings.");
        game(4, "Invert stick horizontally", "The controller's stick turns the camera the other way. Kept when the game is saved.");
        game(5, "Invert stick vertically", "Up and down of the controller's stick swap. Kept when the game is saved.");
        game(6, "Controller setup", "What each button of the controller does.");
    }
    const std::vector<P> ours = g_page == kDeveloper ? DeveloperLines(base) : app::GamePageLines(g_page, !g_title);
    for (size_t i = 0; i < ours.size(); i++) {
        // the bar over the page names it, and a heading that only repeats its line says nothing
        if (ours[i].kind == P::kHeader && (i == 0 || (i + 1 < ours.size() && ours[i + 1].label == ours[i].label))) continue;
        v.push_back({ours[i], int(i), -1, -1});
    }
    return v;
}

int Clamp(const std::vector<Line>& v) {
    g_sel = std::clamp(g_sel, 0, std::max(0, int(v.size()) - 1));
    while (g_sel < int(v.size()) - 1 && !v[size_t(g_sel)].Pick()) g_sel++;
    return g_sel;
}

int IndexOf(int page) {
    int i = 0;
    while (i < int(std::size(kPages)) - 1 && kPages[i].id != page) i++;
    return i;
}
void Open(int page, int sel) { g_page = page, g_sel = sel, g_top = 0; }

// ---- the page's panel ----

struct Quad {
    float x[4], y[4];
};
void SetShown(uint8_t* base, uint32_t o, bool on) { X86_MEM8(o + 0x10) = uint8_t((X86_MEM8(o + 0x10) & ~4) | (on ? 4 : 0)); }

// a stretch of the page's quads: x and y each times a number, and moved
struct Fit {
    float sx = 1, dx = 0, sy = 1, dy = 0;
};
Quad Corners(X86Context& ctx, uint8_t* base, uint32_t q) {
    const uint32_t xs = Slot(0), ys = xs + 16;
    Virtual(ctx, base, q, 0xA4, xs, ys);
    Quad c;
    for (uint32_t i = 0; i < 4; i++) c.x[i] = F(base, xs + i * 4), c.y[i] = F(base, ys + i * 4);
    return c;
}

// draws the page's quads once more, elsewhere, whatever they are shown as
void DrawFit(X86Context& ctx, uint8_t* base, const std::vector<uint32_t>& quads, const Fit& f) {
    const uint32_t xs = Slot(0), ys = xs + 16;
    for (uint32_t q : quads) {
        const uint8_t flags = X86_MEM8(q + 0x10);
        const Quad was = Corners(ctx, base, q);
        auto put = [&](const Fit& t) {
            for (uint32_t i = 0; i < 4; i++)
                X86_MEMF32(xs + i * 4) = was.x[i] * t.sx + t.dx, X86_MEMF32(ys + i * 4) = was.y[i] * t.sy + t.dy;
            Virtual(ctx, base, q, 0x94, xs, ys);
        };
        put(f);
        SetShown(base, q, true);
        Virtual(ctx, base, q, 0x58);
        X86_MEM8(q + 0x10) = flags;
        put({});
    }
}

// where the lines go, and in what
struct Look {
    uint32_t font;
    float z, left, right, first, step, help;
    int rows;
    float bar_y = 0;                                // the page's name and place, 0: not drawn
    float sound_y = 0, bar_end = 0;                 // the game's volume bar: its line, where a label before it ends
    std::vector<uint32_t> heading, strokes;         // PanelQuads: a heading's bar, a volume bar's box (2) and strokes
};

const char* PageName(const char* list) {
    for (const Page& p : kPages)
        if (p.id == g_page) return p.name;
    return list;
}

// the chosen line in view, with the one before and after it
void Scroll(const std::vector<Line>& v, int rows) {
    Clamp(v);
    g_top = std::clamp(g_top, std::max(0, g_sel - rows + 2), std::max(0, g_sel - 1));
    g_top = std::clamp(g_top, 0, std::max(0, int(v.size()) - rows));
}

void DrawLines(X86Context& ctx, uint8_t* base, const Look& k, const std::vector<Line>& v) {
    const uint32_t font = k.font;
    const float z = k.z, left = k.left, right = k.right;
    const int n = int(v.size());
    if (n > k.rows)
        Draw(ctx, base, font, 4, Code(std::to_string(g_sel + 1) + " / " + std::to_string(n)), right, k.bar_y, z, 0.8f, kText, kRight);

    for (int i = g_top; i < std::min(n, g_top + k.rows); i++) {
        const app::PageLine& p = v[size_t(i)].p;
        const float y = k.first + float(i - g_top) * k.step;
        const int slot = 16 + i * 2;
        const std::string label = Code(p.label), value = Code(p.value);
        if (p.kind == app::PageLine::kHeader) {
            DrawFit(ctx, base, k.heading, {.dy = y - k.bar_y});
            Draw(ctx, base, font, slot, label, left, y, z, 0.9f, kText, kLeft);
            continue;
        }
        if (p.kind == app::PageLine::kNote) {
            const float w = Width(ctx, base, font, label, kHelpScale);
            Draw(ctx, base, font, slot, label, left, y, z, kHelpScale * std::min(1.0f, (right - left) / std::max(w, 1.0f)), kText, kLeft);
            continue;
        }
        const bool sel = i == g_sel;
        const uint32_t colour = sel ? kHi : kNormal;
        float end = right;
        if (p.kind == app::PageLine::kSlider) {
            const int strokes = std::clamp(int(std::lround(p.fill * 10)), 0, 10);
            if (!k.strokes.empty()) {
                DrawFit(ctx, base, {k.strokes.begin(), k.strokes.begin() + 2 + strokes}, {.dy = y - k.sound_y});
                end = k.bar_end;
            } else {  // the title screen has no such bar: ten slashes of the font
                const std::string full(size_t(strokes), '/'), rest(size_t(10 - strokes), '/');
                const float whole = Width(ctx, base, font, "//////////", 1.1f), some = Width(ctx, base, font, full, 1.1f);
                Draw(ctx, base, font, 128 + (i - g_top) * 2, full, right - whole, y, z, 1.1f, colour, kLeft);
                Draw(ctx, base, font, 129 + (i - g_top) * 2, rest, right - whole + some, y, z, 1.1f, 0xFF302838, kLeft);
                end = right - whole - 12;
            }
        }
        // as big as the game writes it, less where the line is too long
        const float gap = p.value.empty() ? 0 : 18, room = end - left - gap;
        const float w = Width(ctx, base, font, label, 1) + Width(ctx, base, font, value, 1);
        const float scale = std::min(sel ? 1.2f : 1.0f, room / std::max(w, 1.0f));
        Draw(ctx, base, font, slot, label, left, y, z, scale, colour, kLeft);
        Draw(ctx, base, font, slot + 1, value, end, y, z, scale, p.warn && !sel ? kWarn : colour, kRight);
    }

    // what the chosen line does, at most three lines
    if (g_sel >= n) return;
    std::vector<std::string> rows{""};
    const std::string& help = v[size_t(g_sel)].p.help;
    for (size_t i = 0; i < help.size();) {
        size_t e = help.find(' ', i);
        if (e == std::string::npos) e = help.size();
        const std::string word = help.substr(i, e - i), longer = rows.back().empty() ? word : rows.back() + " " + word;
        if (!rows.back().empty() && Width(ctx, base, font, Code(longer), kHelpScale) > right - left) rows.push_back(word);
        else rows.back() = longer;
        i = e + 1;
    }
    for (size_t i = 0; i < rows.size() && i < 3; i++)
        Draw(ctx, base, font, 5 + int(i), Code(rows[i]), left, k.help + float(i) * kHelpStep, z, kHelpScale, kText, kLeft);
}

}  // namespace
X86_EXTERN_FUNC(__imp__sub_001DBE00);  // the page's own back
namespace {

// a button on the chosen line. d: -1 left, 1 right, 0 A. false: the game's page does it
bool Press(X86Context& ctx, uint8_t* base, uint32_t self, int d) {
    const std::vector<Line> v = Lines(base, self);
    const Line& l = v[size_t(Clamp(v))];
    if (!l.Pick()) return true;
    if (l.page >= 0) {
        if (d < 0) return true;
        Open(l.page, 0);
        Sound(ctx, base, kInto);
    } else if (l.games == 6) {  // left does nothing, right or A opens it
        return d < 0;
    } else if (l.games >= 0) {
        Call(ctx, base, d < 0 ? sub_001DCE00 : sub_001DCBF0, X86_MEM32(self + 0x148), l.games);
    } else if (g_page == kDeveloper) {
        const int then = DeveloperStep(ctx, base, l.ours, d);
        Sound(ctx, base, then ? "FE_PS_Accept" : kToggled);
        if (then == 1) Virtual(ctx, base, self, 0x38, 0);  // OnStart: the game goes on
#ifdef _WIN32
        if (then == 2) {  // the world is not drawn behind this page: back to the pause menu first, which opens it
            g_fly = 1;
            Call(ctx, base, __imp__sub_001DBE00, self, 0);
        }
#endif
    } else if (l.p.kind == app::PageLine::kSlider ? d != 0 : l.p.kind != app::PageLine::kAction || d == 0) {
        app::GamePageStep(g_page, l.ours, d);
        Sound(ctx, base, kToggled);
    }
    return true;
}

void Move(X86Context& ctx, uint8_t* base, uint32_t self, int d) {
    const std::vector<Line> v = Lines(base, self);
    const int n = int(v.size());
    Clamp(v);
    for (int k = 0; k < n; k++) {
        g_sel = (g_sel + d + n) % n;
        if (v[size_t(g_sel)].Pick()) break;
    }
    Sound(ctx, base, kMove);
}

}  // namespace

// ---- the pause menu ----

// pause_menu_root (debug fe_pause_menu_root.cpp): nine texts at +0x78, the chosen one +0xB0, the one before +0xB4. The
// ninth (the switch between Spider-Man and Venom) is not there until the story is finished. PHOTO MODE is a tenth
// under them: a copy of the eighth, which stands in for the ninth while it is the chosen one, so that the game's own
// highlight goes to it.
void GoalsKeyRoot(int line, bool open);  // goals_key.cpp
void GoalsKeyPicked(int line);
X86_EXTERN_FUNC(sub_001D4CA0);      // the highlight from line [+0xB4] to [+0xB0] (esi this)
X86_EXTERN_FUNC(sub_00187DF0);      // mission_manager::is_story_active: al, the ninth is not there
namespace {
bool g_photo_line = false;  // PHOTO MODE is the chosen one, [+0xB0] 8
#ifdef _WIN32
constexpr bool kPhoto = true;
#else
constexpr bool kPhoto = false;
#endif
uint32_t PhotoText() { return g_mem + 160 * kSlots + kClone; }
// no dialog up
bool RootIdle(uint8_t* base, uint32_t self) { return !X86_MEM32(self + 0x30) && !X86_MEM8(self + 0x2C) && !X86_MEM8(self + 0xF8); }
bool Ninth(X86Context& ctx, uint8_t* base) {
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    X86_MEM32(ctx.esp) = 0;
    sub_00187DF0(ctx, base);
    const bool there = !(ctx.eax & 0xFF);
    ctx = kept;
    return there;
}
void PlacePhoto(uint8_t* base, uint32_t self, bool ninth) {
    Memory();
    const uint32_t before = X86_MEM32(self + 0x90), last = X86_MEM32(self + 0x94), t = PhotoText();
    if (!X86_MEM32(t)) {
        std::memcpy(X86_HOST(t), X86_HOST(last), 0xA0);
        X86_MEM32(t + 0x4C) = kNormal;
    }
    X86_MEM32(t + 4) = X86_MEM32(last + 4);
    X86_MEM32(t + 0x34) = X86_MEM32(last + 0x34);
    X86_MEMF32(t + 0x38) = F(base, last + 0x38) + (F(base, last + 0x38) - F(base, before + 0x38)) * (ninth ? 2 : 1);
}
// to PHOTO MODE, or (from) away from it: the colours and sizes of both lines
void PhotoHighlight(X86Context& ctx, uint8_t* base, uint32_t self) {
    const uint32_t slot = self + 0x78 + 8 * 4, own = X86_MEM32(slot);
    X86_MEM32(slot) = PhotoText();
    X86_MEM32(self + 0xB0) = 8;
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    X86_MEM32(ctx.esp) = 0;
    ctx.esi = self;
    sub_001D4CA0(ctx, base);
    ctx = kept;
    X86_MEM32(slot) = own;
}
// the options line becomes the chosen one, and A on it
void ToOptions(X86Context& ctx, uint8_t* base, uint32_t self) {
    if (g_photo_line || X86_MEM32(self + 0xB0) != 3) {
        g_photo_line = false;
        X86_MEM32(self + 0xB0) = 3;
        const X86Context kept = ctx;
        ctx.esp = (ctx.esp - 0x100) & ~15u;
        X86_MEM32(ctx.esp) = 0;
        ctx.esi = self;
        sub_001D4CA0(ctx, base);
        ctx = kept;
    }
    if (!input::InjectBusy()) input::InjectPress(input::kMenuA);
}
// true: done here. False: the game's own, from the line before or after ours
bool RootMove(X86Context& ctx, uint8_t* base, uint32_t self, int d) {
    if (!kPhoto || !app::GamePages() || !RootIdle(base, self)) return false;
    const uint32_t at = X86_MEM32(self + 0xB0), last = Ninth(ctx, base) ? 8 : 7;
    if (g_photo_line) {
        g_photo_line = false;
        X86_MEM32(self + 0xB0) = d < 0 ? 9 : 8;  // it steps to the last or the first of its own
        return false;
    }
    if (at != (d < 0 ? 0 : last)) return false;
    PlacePhoto(base, self, last == 8);
    PhotoHighlight(ctx, base, self);
    g_photo_line = true;
    Sound(ctx, base, kMove);
    return true;
}
}  // namespace

X86_EXTERN_FUNC(__imp__sub_001D4FD0);  // OnUp
X86_FUNC(sub_001D4FD0) {
    const uint32_t self = ctx.ecx;
    if (!RootMove(ctx, base, self, -1)) return __imp__sub_001D4FD0(ctx, base);
    ctx.esp += 8;  // ret 4
}
X86_EXTERN_FUNC(__imp__sub_001D50C0);  // OnDown
X86_FUNC(sub_001D50C0) {
    const uint32_t self = ctx.ecx;
    if (!RootMove(ctx, base, self, 1)) return __imp__sub_001D50C0(ctx, base);
    ctx.esp += 8;
}

X86_EXTERN_FUNC(__imp__sub_001D5EE0);  // Draw
X86_FUNC(sub_001D5EE0) {
    const uint32_t self = ctx.ecx;
    if (RootIdle(base, self)) {
        const uint32_t c = X86_MEM32(X86_MEM32(self + 0x78) + 0x4C) & 0xFFFFFF;  // grey in a mission: the page is shut
        GoalsKeyRoot(g_photo_line ? 8 : int(X86_MEM32(self + 0xB0)), c != 0x808080);
    }
    if (!kPhoto || !app::GamePages()) return __imp__sub_001D5EE0(ctx, base);
#ifdef _WIN32
    if (g_fly == 1 && RootIdle(base, self)) g_fly = 2, PhotoModeOpen(base, 600);
    else if (g_fly == 2 && !app::photo::On()) g_fly = 0, DeveloperReopen();
#endif
    if (DeveloperOpening() && RootIdle(base, self)) ToOptions(ctx, base, self);
    if (g_photo_line && X86_MEM32(self + 0xB0) != 8) g_photo_line = false;  // the menu was opened anew
    const X86Context kept = ctx;
    const bool ninth = Ninth(ctx, base);
    PlacePhoto(base, self, ninth);
    const uint32_t t = PhotoText(), slot = self + 0x78 + 8 * 4, own = X86_MEM32(slot);
    if (g_photo_line) {
        X86_MEM32(slot) = t;
        SetShown(base, t, false);
    }
    __imp__sub_001D5EE0(ctx, base);
    const X86Context after = ctx;
    ctx = kept;
    X86_MEM32(slot) = own;
    if (g_photo_line && ninth) Virtual(ctx, base, own, 0x54);
    const uint32_t flags = X86_MEM8(t + 0x64);
    Draw(ctx, base, FontOf(base, t), 7, Code(app::MenuText("Photo mode")), F(base, t + 0x34), F(base, t + 0x38), F(base, t + 8),
         g_photo_line ? 1.2f : 1.0f, g_photo_line ? kHi : kNormal, flags & 0x20 ? kRight : flags & 0x10 ? kLeft : kCentre);
    ctx = after;
}

// OnCross (debug 0x00D01F10), one argument. Line 3, options: our list from its top
X86_EXTERN_FUNC(__imp__sub_001D52F0);
X86_FUNC(sub_001D52F0) {
    const uint32_t self = ctx.ecx;
    if (RootIdle(base, self)) {
#ifdef _WIN32
        if (g_photo_line) {
            Sound(ctx, base, "FE_PS_Accept");
            PhotoModeOpen(base, 60);
            ctx.esp += 8;  // ret 4
            return;
        }
#endif
        if (X86_MEM32(self + 0xB0) == 3) {
            Open(-1, 0);
            if (DeveloperOpening()) Open(kDeveloper, g_developer_sel), DeveloperOpened();
        }
        GoalsKeyPicked(int(X86_MEM32(self + 0xB0)));
    }
    __imp__sub_001D52F0(ctx, base);
}

// the pause menu's page
namespace {
Look PauseLook(uint8_t* base, uint32_t self) {
    auto text = [&](uint32_t i) { return X86_MEM32(self + 0xF0 + i * 4); };
    Look k{FontOf(base, text(3)), F(base, text(0) + 8), F(base, text(3) + 0x34), F(base, text(11) + 0x34), 202, 23, 387, 8};
    k.bar_y = F(base, text(15) + 0x38);
    k.sound_y = F(base, text(0) + 0x38);
    k.bar_end = F(base, text(0) + 0x34);  // the game's label ends there, before the bar
    k.heading = {X86_MEM32(self + 0x80), X86_MEM32(self + 0x84)};
    for (uint32_t a = 0x90; a <= 0xBC; a += 4) k.strokes.push_back(X86_MEM32(self + a));
    return k;
}
// a text of the game's with other words
void DrawAs(X86Context& ctx, uint8_t* base, uint32_t t, int slot, const std::string& words, float x, float y) {
    const uint32_t flags = X86_MEM8(t + 0x64);
    Draw(ctx, base, FontOf(base, t), slot, Code(words), x, y, F(base, t + 8), F(base, t + 0x3C), kText,
         flags & 0x20 ? kRight : flags & 0x10 ? kLeft : kCentre);
}
}  // namespace

X86_EXTERN_FUNC(__imp__sub_001DC1F0);  // Draw
X86_FUNC(sub_001DC1F0) {
    if (!app::GamePages()) return __imp__sub_001DC1F0(ctx, base);
    const uint32_t self = ctx.ecx;
    Memory();
    g_title = false;
    app::GamePageTick();
    const std::vector<Line> v = Lines(base, self);
    const Look k = PauseLook(base, self);
    Scroll(v, k.rows);

    // hidden for the call: every text, the volume bars
    std::vector<std::pair<uint32_t, uint8_t>> flags;
    auto hide = [&](uint32_t o) {
        if (!o) return;
        flags.push_back({o, X86_MEM8(o + 0x10)});
        SetShown(base, o, false);
    };
    for (uint32_t i = 0; i < kTexts; i++) hide(X86_MEM32(self + 0xF0 + i * 4));
    for (uint32_t a = 0x90; a <= 0xEC; a += 4) hide(X86_MEM32(self + a));
    const uint32_t first = X86_MEM32(self + 0xF0), chosen = X86_MEM32(self + 0x158), y = X86_MEM32(first + 0x38);
    X86_MEMF32(first + 0x38) = k.first + float(g_sel - g_top) * k.step;
    X86_MEM32(self + 0x158) = 0;
    const X86Context kept = ctx;
    __imp__sub_001DC1F0(ctx, base);
    const X86Context after = ctx;
    ctx = kept;
    X86_MEM32(self + 0x158) = chosen;
    X86_MEM32(first + 0x38) = y;
    for (auto& [o, f] : flags) X86_MEM8(o + 0x10) = f;
    const uint32_t t = X86_MEM32(self + 0xF0 + 14 * 4);
    DrawAs(ctx, base, t, 2, app::MenuText("Options"), F(base, t + 0x34), F(base, t + 0x38));
    Draw(ctx, base, k.font, 3, Code(app::MenuText(PageName("Choose a page"))), k.left, k.bar_y, k.z, 1, kText, kLeft);
    DrawLines(ctx, base, k, v);
    ctx = after;
}

// the controller picture: line 6 of the game's page, A on it
X86_EXTERN_FUNC(__imp__sub_001DB600);
static void Picture(X86Context& ctx, uint8_t* base, uint32_t self) {
    const uint32_t chosen = X86_MEM32(self + 0x158);
    X86_MEM32(self + 0x158) = 6;
    __imp__sub_001DB600(ctx, base);
    X86_MEM32(self + 0x158) = chosen;
}

#define PAGE_BUTTON(name, ...)                                        \
    X86_EXTERN_FUNC(__imp__##name);                                   \
    X86_FUNC(name) {                                                  \
        const uint32_t self = ctx.ecx;                                \
        if (!app::GamePages() || !g_mem) return __imp__##name(ctx, base); \
        __VA_ARGS__;                                                  \
        ctx.esp += 8;  /* ret 4 */                                    \
    }
PAGE_BUTTON(sub_001DBC10, Move(ctx, base, self, -1))
PAGE_BUTTON(sub_001DBD00, Move(ctx, base, self, 1))
PAGE_BUTTON(sub_001DB9B0, Press(ctx, base, self, -1))
PAGE_BUTTON(sub_001DB600, if (!Press(ctx, base, self, 0)) return Picture(ctx, base, self))
PAGE_BUTTON(sub_001DBAE0, if (!Press(ctx, base, self, 1)) return Picture(ctx, base, self))
// back: to the list, from the list to the pause menu; from the Developer page to play
PAGE_BUTTON(sub_001DBE00, if (g_page < 0) return __imp__sub_001DBE00(ctx, base);
    if (g_page == kDeveloper) { Virtual(ctx, base, self, 0x38, 0); ctx.esp += 8; return; }
    Open(-1, IndexOf(g_page));
    Sound(ctx, base, kBack))

X86_EXTERN_FUNC(__imp__sub_001DB390);  // the page goes
X86_FUNC(sub_001DB390) {
    if (g_page == kDeveloper) g_developer_sel = g_sel;
    app::GamePageLeave();
    __imp__sub_001DB390(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_001DD190);  // did the options change? al
X86_FUNC(sub_001DD190) {
    if (!app::GamePages()) return __imp__sub_001DD190(ctx, base);
    ctx.eax &= ~0xFFu;
    ctx.esp += 4;
}

// ---- the title screen ----

namespace {

constexpr uint32_t kTitleMenu = 0x00478C88;  // main_menu_options::vftable
uint32_t OwnText(Own o) { return g_mem + 160 * kSlots + (o == kDlc ? 2 * kClone : 0); }
bool Idle(uint8_t* base, uint32_t self) { return !X86_MEM8(X86_MEM32(self + 0xF0) + 0x2D) && !X86_MEM8(self + 0x10C); }

// our lines are copies of the fourth, each one line lower, for the game's highlight to go to; the words are ours
void PlaceOwn(uint8_t* base, uint32_t self, bool fresh) {
    Memory();
    const uint32_t third = X86_MEM32(self + 0x100), fourth = X86_MEM32(self + 0x104);
    for (const Own o : {kDlc, kSettings}) {
        const uint32_t t = OwnText(o);
        if (fresh || !X86_MEM32(t)) std::memcpy(X86_HOST(t), X86_HOST(fourth), 0xA0);
        X86_MEM32(t + 4) = X86_MEM32(fourth + 4);  // fades and moves with it
        X86_MEM32(t + 0x34) = X86_MEM32(fourth + 0x34);
        const float step = F(base, fourth + 0x38) - F(base, third + 0x38);
        X86_MEMF32(t + 0x38) = F(base, fourth + 0x38) + step * (o == kSettings && g_dlc ? 2 : 1);
    }
}

// the game's highlight from one line's text to another's: main_menu_options::update_selected (0x001EF310, eax this)
X86_EXTERN_FUNC(sub_001EF310);
void Highlight(X86Context& ctx, uint8_t* base, uint32_t self, uint32_t from, uint32_t to) {
    const uint32_t a = X86_MEM32(self + 0xF8), b = X86_MEM32(self + 0xFC);
    const uint32_t chosen = X86_MEM32(self + 0x108);
    X86_MEM32(self + 0xF8) = from, X86_MEM32(self + 0xFC) = to, X86_MEM32(self + 0x108) = 1;  // 1 now, 0 before
    const X86Context kept = ctx;
    ctx.esp = (ctx.esp - 0x100) & ~15u;
    X86_MEM32(ctx.esp) = 0;
    ctx.eax = self;
    sub_001EF310(ctx, base);
    ctx = kept;
    X86_MEM32(self + 0xF8) = a, X86_MEM32(self + 0xFC) = b, X86_MEM32(self + 0x108) = chosen;
}

// COMING SOON comes or goes; false: it was not up, or is not to come
bool Soon(X86Context& ctx, uint8_t* base, bool up) {
    const uint32_t now = X86_MEM32(0x004E5E94);
    if (g_soon == up) return false;
    if (now != g_soon_at) g_soon = up, g_soon_at = now, Sound(ctx, base, up ? "FE_MO_Accept" : kBack);
    return true;
}
// A on DLC: KRAVEN'S LAST HUNT. Where that game will begin one day; nothing is started or loaded now
void StartKravensLastHunt(X86Context& ctx, uint8_t* base) { Soon(ctx, base, true); }

constexpr const char* kDlcName = "DLC: KRAVEN'S LAST HUNT";  // in every language

// in the list's own box, empty but for this
void DrawSoon(X86Context& ctx, uint8_t* base, uint32_t self) {
    const uint32_t line = X86_MEM32(self + 0xF8), font = FontOf(base, line), buttons = X86_MEM32(0x004E1FE4 + 3 * 4);
    const Quad box = Corners(ctx, base, X86_MEM32(self + 0xC8));
    const float x0 = *std::min_element(box.x, box.x + 4), x1 = *std::max_element(box.x, box.x + 4), y1 = *std::max_element(box.y, box.y + 4);
    const float y = F(base, X86_MEM32(self + 0x100) + 0x38), z = F(base, line + 8), middle = (x0 + x1) / 2;
    Draw(ctx, base, font, 7, kDlcName, middle, y - 30, z, 1.2f, kText, kCentre);
    Draw(ctx, base, font, 8, Code(app::MenuText("Coming soon")), middle, y + 12, z, 1.7f, kHi, kCentre);
    const std::string back = Code(app::MenuText("Go back"));
    const float w = Width(ctx, base, font, back, 0.8f), x = x1 - 24 - w;
    Draw(ctx, base, font, 9, back, x, y1 - 24, z, 0.8f, kText, kLeft);
    Draw(ctx, base, buttons, 10, "%", x - 4, y1 - 27, z, 0.8f, 0xFFFFFFFF, kRight);
}

// up or down in the game's list; true: to or from a line of ours, done here
bool TitleMove(X86Context& ctx, uint8_t* base, uint32_t self, int d) {
    if (!Idle(base, self)) return true;
    if (Soon(ctx, base, false) || X86_MEM32(0x004E5E94) == g_soon_at) return true;  // the press that closed it does no more
    if (g_title) {
        Move(ctx, base, 0, d);
        return true;
    }
    const int n = g_dlc ? 6 : 5, at = g_own == kSettings ? n - 1 : g_own == kDlc ? 4 : int(X86_MEM16(self + 0x108)), to = (at + d + n) % n;
    if (at < 4 && to < 4) return false;
    PlaceOwn(base, self, false);
    auto own = [&](int i) { return i < 4 ? kGames : i == n - 1 ? kSettings : kDlc; };
    auto text = [&](int i) { return i < 4 ? X86_MEM32(self + 0xF8 + uint32_t(i) * 4) : OwnText(own(i)); };
    Highlight(ctx, base, self, text(at), text(to));
    g_own = own(to);
    if (g_own == kGames) X86_MEM16(self + 0x108) = uint16_t(to);
    Sound(ctx, base, "FE_MO_UDScroll");
    return true;
}

void TitleBack(X86Context& ctx, uint8_t* base) {
    if (g_page < 0) {
        g_title = false;
        app::GamePageLeave();
    } else {
        Open(-1, IndexOf(g_page));
    }
    Sound(ctx, base, kBack);
}

// the box, bigger, with the page in it
void DrawTitlePages(X86Context& ctx, uint8_t* base, uint32_t self, const std::vector<Line>& v) {
    const uint32_t line = X86_MEM32(self + 0xF8), title = X86_MEM32(self + 0xD0), hi = X86_MEM32(self + 0xB8);
    const Quad box = Corners(ctx, base, X86_MEM32(self + 0xC8));  // the outline
    const float x0 = *std::min_element(box.x, box.x + 4), x1 = *std::max_element(box.x, box.x + 4);
    const float y0 = *std::min_element(box.y, box.y + 4), y1 = *std::max_element(box.y, box.y + 4);
    const float nx0 = x0 - 75, nx1 = x1 + 35, ny1 = 466;
    Fit f;
    f.sx = (nx1 - nx0) / (x1 - x0), f.dx = nx0 - x0 * f.sx;
    f.sy = (ny1 - y0) / (y1 - y0), f.dy = y0 - y0 * f.sy;
    g_wide_ui_piece = true;
    DrawFit(ctx, base, {X86_MEM32(self + 0xC0), X86_MEM32(self + 0xC4), X86_MEM32(self + 0xC8)}, f);

    Look k{FontOf(base, line), F(base, line + 8), nx0 + 24, nx1 - 26, y0 + 36, 22, y0 + 187, 7};
    k.bar_y = y0 + 14;
    Scroll(v, k.rows);
    const Quad h = Corners(ctx, base, hi);
    const float at = (*std::min_element(h.y, h.y + 4) + *std::max_element(h.y, h.y + 4)) / 2;
    DrawFit(ctx, base, {hi, X86_MEM32(self + 0xBC)}, {f.sx, f.dx, 1, k.first + float(g_sel - g_top) * k.step - at});
    g_wide_ui_piece = false;
    DrawAs(ctx, base, title, 2, app::MenuText(PageName("Settings")), F(base, title + 0x34), F(base, title + 0x38));
    DrawLines(ctx, base, k, v);

    // the prompts, a picture of the buttons' font and its word: the menu mouse presses them
    const uint32_t buttons = X86_MEM32(0x004E1FE4 + 3 * 4);
    float x = k.left;
    int slot = 8;
    for (const auto& [picture, word] : {std::pair{"/", "Move"}, {".", "Adjust"}, {"\"", "Select"}, {"%", "Back"}}) {
        const std::string w = app::MenuText(word[0] == 'B' ? "Go back" : word);
        Draw(ctx, base, buttons, slot++, {picture, {}}, x, ny1 - 19, k.z, 0.8f, 0xFFFFFFFF, kLeft);
        x += Width(ctx, base, buttons, picture, 0.8f);
        Draw(ctx, base, k.font, slot++, Code(w), x, ny1 - 16, k.z, 0.8f, kText, kLeft);
        x += Width(ctx, base, k.font, Code(w), 0.8f) + 22;
    }
}

}  // namespace

bool TitleSoon() { return g_soon; }

X86_EXTERN_FUNC(__imp__sub_001EEDC0);  // main_menu_options::OnActivate: the list comes, on the game's own line
X86_FUNC(sub_001EEDC0) {
    const uint32_t self = ctx.ecx;
    g_title = g_soon = false, g_own = kGames, g_dlc = StoryEnded() || DeveloperDlcLine();
    __imp__sub_001EEDC0(ctx, base);
    if (!app::GamePages()) return;
    PlaceOwn(base, self, true);
    for (const Own o : {kDlc, kSettings}) {
        X86_MEM32(OwnText(o) + 0x4C) = kNormal;
        X86_MEM32(OwnText(o) + 0x3C) = X86_MEM32(OwnText(o) + 0x40) = X86_MEM32(self + 0x2C);
    }
}

X86_EXTERN_FUNC(__imp__sub_001EF780);  // Draw
X86_FUNC(sub_001EF780) {
    const uint32_t self = ctx.ecx;
    if (!app::GamePages() || !g_mem) return __imp__sub_001EF780(ctx, base);
    const X86Context kept = ctx;
    if (!g_title && !g_soon) {
        PlaceOwn(base, self, false);
        __imp__sub_001EF780(ctx, base);
        const X86Context after = ctx;
        ctx = kept;
        for (const Own o : {kDlc, kSettings}) {
            if (!(X86_MEM8(X86_MEM32(self + 0x104) + 0x10) & 4) || (o == kDlc && !g_dlc)) continue;
            const uint32_t t = OwnText(o), alpha = uint32_t(std::lround(std::clamp(F(base, t + 4), 0.0f, 1.0f) * 255));
            Draw(ctx, base, FontOf(base, t), o == kDlc ? 8 : 7, o == kDlc ? kDlcName : Code(app::MenuText("Settings")), F(base, t + 0x34), F(base, t + 0x38), F(base, t + 8),
                 F(base, t + 0x3C), ((g_own == o ? kHi : kNormal) & 0xFFFFFF) | alpha << 24, kLeft);
        }
        ctx = after;
        return;
    }
    if (!g_soon) app::GamePageTick();
    const std::vector<Line> v = g_soon ? std::vector<Line>{} : Lines(base, 0);
    std::vector<std::pair<uint32_t, uint8_t>> flags;
    for (uint32_t a : {0xB8, 0xBC, 0xC0, 0xC4, 0xC8, 0xD0, 0xD4, 0xD8, 0xF8, 0xFC, 0x100, 0x104}) {
        if (g_soon && a >= 0xC0 && a <= 0xC8) continue;  // the box stays
        const uint32_t o = X86_MEM32(self + a);
        flags.push_back({o, X86_MEM8(o + 0x10)});
        SetShown(base, o, false);
    }
    __imp__sub_001EF780(ctx, base);
    const X86Context after = ctx;
    ctx = kept;
    for (auto& [o, was] : flags) X86_MEM8(o + 0x10) = was;
    if (g_soon) DrawSoon(ctx, base, self);
    else DrawTitlePages(ctx, base, self, v);
    ctx = after;
}

#define TITLE_BUTTON(name, handled)                                   \
    X86_EXTERN_FUNC(__imp__##name);                                   \
    X86_FUNC(name) {                                                  \
        const uint32_t self = ctx.ecx;                                \
        if (!app::GamePages() || !g_mem || !(handled)) return __imp__##name(ctx, base); \
        ctx.esp += 8;  /* ret 4 */                                    \
    }
TITLE_BUTTON(sub_001EF470, TitleMove(ctx, base, self, -1))
TITLE_BUTTON(sub_001EF550, TitleMove(ctx, base, self, 1))

X86_EXTERN_FUNC(__imp__sub_001EF630);  // A
X86_FUNC(sub_001EF630) {
    const uint32_t self = ctx.ecx;
    if (!g_title && g_own == kGames) return __imp__sub_001EF630(ctx, base);
    if (Idle(base, self)) {
        if (g_title) {
            Press(ctx, base, 0, 0);
        } else if (g_own == kDlc) {
            if (!Soon(ctx, base, false)) StartKravensLastHunt(ctx, base);
        } else {
            g_title = true;
            Open(-1, 0);
            Sound(ctx, base, "FE_MO_Accept");
        }
    }
    ctx.esp += 8;  // ret 4
}

// FEMenu::OnAnyButtonPress(controller's time, button): the title's list has no left, right and back of its own.
// 2 start, 0x10 left, 0x20 right, 0x80 back
X86_EXTERN_FUNC(__imp__sub_001C4340);
X86_FUNC(sub_001C4340) {
    const uint32_t self = ctx.ecx, button = X86_MEM32(ctx.esp + 8);
    if (g_soon && X86_MEM32(self) == kTitleMenu && Idle(base, self)) Soon(ctx, base, false);  // any button
    if (g_title && X86_MEM32(self) == kTitleMenu && Idle(base, self)) {
        if (button == 0x10 || button == 0x20) Press(ctx, base, 0, button == 0x10 ? -1 : 1);
        if (button == 0x80 || button == 2) TitleBack(ctx, base);
    }
    ctx.ecx = self;
    __imp__sub_001C4340(ctx, base);
}
