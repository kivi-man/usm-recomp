// The mouse in the game's own menus: the title, the front end, the pause menu and its pages, dialogs, the name entry
// and the unlockables pages. The console game has no pointer, so the mouse works through the controller: pointing at
// a line moves the menu's highlight there with d-pad presses, a click confirms it with A, the button prompts along
// the bottom press their buttons.
//
// What is on screen comes from what the frame draws out of play: the strings (nglListAddString) and quads
// (nglListAddQuad), hooked in src/retail/wide_ui.cpp, where they land on the 640x480 grid after the 16:9 placing.
// Every menu of the game draws its lines in the same three colours, which is what makes this work without knowing
// each menu:
//   0xE6D03F yellow, a fifth or a quarter bigger: the highlighted line     0xC87238 orange: the other lines
//   0x808080 grey: a line that cannot be picked                            other colours: titles, help
// Lines are grouped into rows by height on screen. A row in one colour is one line (a label and its value, a save
// slot's name and date); a row with the yellow and orange both is a row of choices (OKAY! / NO WAY!). The name being
// typed (CREATE NEW PROFILE) is a row of choices too: its letters in one colour, the one being changed twice as big.
// The button prompts are a button picture (the buttons font, one character: '"' A, '%' B, '#' X, '$' Y, '-' start,
// '1' back, '&' and '!' the triggers, '.' and '/' the d-pad) next to its word.
//
// Moving: one d-pad press at a time toward the line pointed at (up/down to another row, left/right in a row of
// choices), each after the highlight has moved from the last; a press that moves nothing, or the line gone, ends it.
// So a dialog over a menu (EXIT GAME's OKAY / NO WAY over the pause menu) takes no presses meant for the menu under
// it, and a click confirms only once the highlight is on the line clicked: never the wrong line.
// Clicks: left on a line moves there and presses A (a letter of the name: moves there only); left on a prompt presses
// its button; right presses B; the wheel presses up and down (on the name: changes the letter). On a page with
// left/right ADJUST (options), a click right of a line's label presses left or right (left or right of the middle of
// the value), and repeats while held: the volume bars and ON/OFF.
// The press start screen (main_menu_start::Update this frame, no lines) takes a click anywhere as start, the
// unlockables pages a click on an icon (see Wheel below).
// Out of play the arrow shows once the mouse moves and the mouse buttons are no controller buttons (core/input.cpp).
//
// Agent mode: "cursor X Y" (grid), "click [left|right] [SECS]", "wheel N" (AGENT.md); knob "mmlog 1" logs what the
// pointer finds and presses, "mmdump" changed dumps the frame's strings and quads to out.txt.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/agent.h"
#include "core/input.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

bool TitleSoon();  // options_page.cpp: COMING SOON is up on the title

namespace {

struct Str {
    float x, y, w, h, scale;
    uint32_t colour, addr, font;
    std::string text;
};

enum class Kind { Other, Hi, Normal, Off };

Kind KindOf(uint32_t colour) {
    switch (colour & 0xFFFFFF) {
        case 0xE6D03F: return Kind::Hi;
        case 0xC87238: return Kind::Normal;
        case 0x808080: return Kind::Off;
        default: return Kind::Other;
    }
}

// a line of a menu: one row, or one choice of a row of choices
struct Unit {
    float x0, y0, x1, y1;
    float label_x1;  // the right end of its first string (a value is right of it)
    int row;
    Kind kind;
    bool pick = false;  // a click only moves the highlight here (a letter of a name), no A
    uint32_t addr;  // the first string's: which line it is from frame to frame
    std::string text;
    float cx() const { return (x0 + x1) / 2; }
    float cy() const { return (y0 + y1) / 2; }
};

struct Prompt {
    float x0, y0, x1, y1;
    uint32_t button;  // input::kMenu*
};

struct Screen {
    std::vector<Unit> units;
    std::vector<Prompt> prompts;
    bool adjust = false;  // the prompts offer left/right
};

std::vector<Str> g_cur, g_last;
struct Rect {
    float x0, y0, x1, y1;
    uint32_t look = 0;  // a hash of its texture and texture coordinates: which picture it shows
};
// the frame's 2D quads out of play, in drawing order
std::vector<Rect> g_quads_cur, g_quads;
double g_dumped = 0;
bool g_title = false, g_title_next = false;  // main_menu_start::Update ran in the frame

uint32_t ButtonOf(char c) {
    switch (c) {
        case '"': return input::kMenuA;
        case '%': return input::kMenuB;
        case '#': return input::kMenuX;
        case '$': return input::kMenuY;
        case '-': return input::kMenuStart;
        case '1': return input::kMenuBack;
        case '&': return input::kMenuLT;
        case '!': return input::kMenuRT;
        case '.': return input::kMenuLeft | input::kMenuRight;  // a d-pad picture: no press of its own
        case '/': return input::kMenuUp | input::kMenuDown;
        default: return 0;
    }
}

bool Overlap(float a0, float a1, float b0, float b1) { return a0 < b1 && b0 < a1; }

Screen Read(const std::vector<Str>& strs) {
    Screen sc;
    // the buttons font draws one character strings only
    std::vector<uint32_t> text_fonts;
    for (const Str& s : strs)
        if (s.text.size() > 1) text_fonts.push_back(s.font);
    auto glyph = [&](const Str& s) {
        if (s.text.size() != 1 || !ButtonOf(s.text[0])) return false;
        for (uint32_t f : text_fonts)
            if (f == s.font) return false;
        return true;
    };
    std::vector<bool> used(strs.size(), false);
    for (size_t g = 0; g < strs.size(); g++) {
        const Str& b = strs[g];
        if (!glyph(b)) continue;
        used[g] = true;
        Prompt p{b.x, b.y, b.x + b.w, b.y + b.h, ButtonOf(b.text[0])};
        for (size_t i = 0; i < strs.size(); i++) {
            const Str& s = strs[i];
            if (i == g || glyph(s) || !Overlap(s.y, s.y + s.h, b.y, b.y + b.h)) continue;
            bool right = s.x >= b.x + b.w - 3 && s.x <= b.x + b.w + 14;  // MOVE after the picture
            bool left = s.x + s.w >= b.x - 14 && s.x + s.w <= b.x + 3;   // ACCEPT= before it
            if (!right && !left) continue;
            used[i] = true;
            p.x0 = std::min(p.x0, s.x), p.x1 = std::max(p.x1, s.x + s.w);
            p.y0 = std::min(p.y0, s.y), p.y1 = std::max(p.y1, s.y + s.h);
        }
        if (p.button == (input::kMenuLeft | input::kMenuRight)) sc.adjust = true;
        if (p.button & ~0x0Fu) sc.prompts.push_back(p);
    }
    // the menu lines, in rows
    std::vector<const Str*> lines;
    for (size_t i = 0; i < strs.size(); i++)
        if (!used[i] && KindOf(strs[i].colour) != Kind::Other && strs[i].w > 0) lines.push_back(&strs[i]);
    std::sort(lines.begin(), lines.end(), [](const Str* a, const Str* b) { return a->y + a->h / 2 < b->y + b->h / 2; });
    std::vector<std::vector<const Str*>> rows;
    for (const Str* s : lines) {
        float c = s->y + s->h / 2;
        if (!rows.empty()) {
            const Str* f = rows.back().front();
            if (std::fabs(c - (f->y + f->h / 2)) < 0.45f * std::min(s->h, f->h)) {
                rows.back().push_back(s);
                continue;
            }
        }
        rows.push_back({s});
    }
    for (size_t r = 0; r < rows.size(); r++) {
        auto& row = rows[r];
        std::sort(row.begin(), row.end(), [](const Str* a, const Str* b) { return a->x < b->x; });
        bool hi = false, other = false;
        for (const Str* s : row) (KindOf(s->colour) == Kind::Hi ? hi : other) = true;
        auto unit = [&](const Str* s) {
            return Unit{s->x, s->y, s->x + s->w, s->y + s->h, s->x + s->w, int(r), KindOf(s->colour), false, s->addr, s->text};
        };
        if (hi && other) {  // a row of choices
            for (const Str* s : row) sc.units.push_back(unit(s));
            continue;
        }
        Unit u = unit(row.front());
        for (const Str* s : row) {
            u.x1 = std::max(u.x1, s->x + s->w);
            u.y0 = std::min(u.y0, s->y), u.y1 = std::max(u.y1, s->y + s->h);
        }
        sc.units.push_back(u);
    }
    // a name being typed (CREATE NEW PROFILE): its letters in one colour, the one being changed twice as big. They
    // are choices of a row too, picked with left/right; the wheel changes the letter (up/down)
    {
        std::vector<const Str*> letters;
        for (size_t i = 0; i < strs.size(); i++)
            if (!used[i] && KindOf(strs[i].colour) == Kind::Other && strs[i].text.size() <= 2 && strs[i].w > 0)
                letters.push_back(&strs[i]);
        std::sort(letters.begin(), letters.end(), [](const Str* a, const Str* b) { return a->x < b->x; });
        std::vector<bool> taken(letters.size(), false);
        for (size_t i = 0; i < letters.size(); i++) {
            if (taken[i]) continue;
            std::vector<const Str*> row;
            for (size_t j = i; j < letters.size(); j++) {
                const Str* a = letters[i];
                const Str* b = letters[j];
                if (!taken[j] && b->font == a->font && b->colour == a->colour &&
                    Overlap(a->y, a->y + a->h, b->y, b->y + b->h)) {
                    taken[j] = true;
                    row.push_back(b);
                }
            }
            if (row.size() < 3) continue;
            const Str* big = row.front();
            for (const Str* l : row) big = l->scale > big->scale ? l : big;
            bool clear = true;
            for (const Str* l : row) clear = clear && (l == big || l->scale * 1.15f <= big->scale);
            if (!clear) continue;
            int r = int(rows.size()) + int(i) + 1000;  // a row of its own
            for (const Str* l : row) {
                Unit u{l->x, l->y, l->x + l->w, l->y + l->h, l->x + l->w, r,
                       l == big ? Kind::Hi : Kind::Normal, true, l->addr, l->text};
                sc.units.push_back(u);
            }
        }
    }
    // ADJUST pages: a row reaches out to the right end of the widest, over its value or volume bar
    if (sc.adjust) {
        float right = 0;
        for (const Unit& u : sc.units) right = std::max(right, u.x1);
        for (Unit& u : sc.units) {
            bool alone = true;
            for (const Unit& o : sc.units) alone = alone && (&o == &u || o.row != u.row);
            if (alone) u.x1 = std::max(u.x1, right);
        }
    }
    return sc;
}

const Unit* Find(const Screen& sc, uint32_t addr, const std::string& text) {
    for (const Unit& u : sc.units)
        if (u.addr == addr && u.text == text) return &u;
    return nullptr;
}

const Unit* At(const Screen& sc, float x, float y) {
    for (const Unit& u : sc.units)
        if (x >= u.x0 - 6 && x < u.x1 + 6 && y >= u.y0 - 2 && y < u.y1 + 2) return &u;
    return nullptr;
}

const Prompt* PromptAt(const Screen& sc, float x, float y) {
    for (const Prompt& p : sc.prompts)
        if (x >= p.x0 - 3 && x < p.x1 + 3 && y >= p.y0 - 2 && y < p.y1 + 2) return &p;
    return nullptr;
}

// the press that brings the highlight toward t: 0 when it is there, ~0u when no highlight to move
uint32_t Toward(const Screen& sc, const Unit& t) {
    if (t.kind == Kind::Hi) return 0;
    const Unit* near = nullptr;
    for (const Unit& u : sc.units) {
        if (u.kind != Kind::Hi) continue;
        if (u.row == t.row) return t.cx() < u.cx() ? input::kMenuLeft : input::kMenuRight;
        if (!near || std::fabs(u.cy() - t.cy()) < std::fabs(near->cy() - t.cy())) near = &u;
    }
    if (!near) return ~0u;
    return t.cy() < near->cy() ? input::kMenuUp : input::kMenuDown;
}

// which lines are highlighted where: changes when a press moved the highlight
std::string Signature(const Screen& sc) {
    std::string s;
    for (const Unit& u : sc.units)
        if (u.kind == Kind::Hi) s += std::to_string(u.addr) + u.text + ";";
    return s;
}

bool MmLog() { return agent::On() && agent::Knob("mmlog") > 0; }

const char* ButtonName(uint32_t b) {
    switch (b) {
        case input::kMenuUp: return "up";
        case input::kMenuDown: return "down";
        case input::kMenuLeft: return "left";
        case input::kMenuRight: return "right";
        case input::kMenuStart: return "start";
        case input::kMenuBack: return "back";
        case input::kMenuA: return "a";
        case input::kMenuB: return "b";
        case input::kMenuX: return "x";
        case input::kMenuY: return "y";
        case input::kMenuLT: return "lt";
        case input::kMenuRT: return "rt";
        default: return "?";
    }
}

// Presses go straight to the game's menu system in the same frame (the hook of FEMenuSystem::UpdateButtonPresses at the
// end of this file). Through the controller each took 0.1 s and more, down and up again. Where no such system runs (the
// press start screen, some dialogs) and for its other buttons they still go through the controller.
bool g_system = false, g_system_ran = false;  // one ran in the last frame, in this one
std::vector<uint32_t> g_direct;
uint32_t SystemButton(uint32_t b) {  // FEMenuSystem's number of the button
    switch (b) {
        case input::kMenuStart: return 2;
        case input::kMenuUp: return 4;
        case input::kMenuDown: return 8;
        case input::kMenuLeft: return 0x10;
        case input::kMenuRight: return 0x20;
        case input::kMenuA: return 0x40;
        case input::kMenuB: return 0x80;
        default: return 0;
    }
}

void Press(uint32_t b, const char* why, int times = 1) {
    const bool direct = g_system && SystemButton(b) && !(agent::On() && agent::Knob("mminject") > 0);
    if (direct) g_direct.insert(g_direct.end(), size_t(times), b);
    else input::InjectPress(b);
    if (MmLog()) agent::Out("mm: press %s x%d (%s)", ButtonName(b), direct ? times : 1, why);
}

// how many lines up or down t is from the highlight
int Steps(const Screen& sc, const Unit& t) {
    const Unit* near = nullptr;
    for (const Unit& u : sc.units)
        if (u.kind == Kind::Hi && (!near || std::fabs(u.cy() - t.cy()) < std::fabs(near->cy() - t.cy()))) near = &u;
    if (!near || near->row == t.row) return 1;
    std::vector<int> rows;
    for (const Unit& u : sc.units)
        if (u.kind == Kind::Normal && !u.pick && (u.row - near->row) * (u.row - t.row) <= 0 && u.row != near->row &&
            std::find(rows.begin(), rows.end(), u.row) == rows.end())
            rows.push_back(u.row);
    return std::clamp(int(rows.size()), 1, 12);
}

// the walk toward a line
struct Walk {
    bool on = false;
    uint32_t then = 0;  // pressed once there: A for a click, left or right for a click on a value
    uint32_t addr = 0;
    std::string text;
    int presses = 0;
    bool waiting = false;  // for the last press to move the highlight
    int wait_frames = 0;
    std::string before;
} g_walk;

void Stop(const char* why) {
    if (g_walk.on && MmLog()) agent::Out("mm: walk to \"%s\" ends: %s", g_walk.text.c_str(), why);
    g_walk = Walk{};
}

void Start(const Unit& u, uint32_t then) {
    if (g_walk.on && g_walk.addr == u.addr && g_walk.text == u.text) {
        if (then) g_walk.then = then;
        return;
    }
    g_walk = Walk{};
    g_walk.on = true;
    g_walk.then = then;
    g_walk.addr = u.addr;
    g_walk.text = u.text;
    if (MmLog()) agent::Out("mm: walk to \"%s\"%s%s", u.text.c_str(), then ? " then " : "", then ? ButtonName(then) : "");
}

void StepWalk(const Screen& sc) {
    if (!g_walk.on) return;
    if (input::InjectBusy()) return;
    std::string sig = Signature(sc);
    if (g_walk.waiting) {
        if (sig == g_walk.before) {
            if (++g_walk.wait_frames > 20) Stop("the highlight did not move");
            return;
        }
        g_walk.waiting = false;
    }
    const Unit* t = Find(sc, g_walk.addr, g_walk.text);
    if (!t) return Stop("the line is gone");
    if (t->kind == Kind::Off) return Stop("a line that cannot be picked");
    uint32_t b = Toward(sc, *t);
    if (b == ~0u) return Stop("no highlight");
    if (b == 0) {
        if (g_walk.then) Press(g_walk.then, "the line clicked");
        return Stop("there");
    }
    if (++g_walk.presses > 24) return Stop("too many presses");
    // all the way at once, and one at a time from there should the menu have gone another way
    Press(b, "toward the line", g_walk.presses == 1 ? Steps(sc, *t) : 1);
    g_walk.waiting = true;
    g_walk.wait_frames = 0;
    g_walk.before = sig;
}

// held on a value: the press again after 0.45 s, then every 0.12 s
struct Hold {
    bool on = false;
    uint32_t button = 0;
    uint32_t addr = 0;
    double next = 0;
} g_hold;

// The unlockables pages (the menu, characters, costumes, covers, landmarks, concept art) draw pictures, no lines: a
// column of icons that turns like a wheel, the chosen one always in the second place from the top. The icons are the
// frame's run of five or more same-size quads at one left edge (the pictures; a frame goes round each). A click on
// the icon in place N turns the wheel N - 2 presses down (or up, for the top one) and opens it with A; each press
// waits for the column to show other pictures (the order of what they show, from texture and texture coordinates),
// and one that turns nothing ends it with no A. The pointer alone does not turn it: the icons move under it.
struct Wheel {
    std::vector<Rect> icons;  // top to bottom
    std::string look;         // what the column shows, top to bottom
};

Wheel FindWheel(const std::vector<Rect>& quads) {
    Wheel best;
    for (size_t i = 0; i < quads.size(); i++) {
        const Rect& a = quads[i];
        float w = a.x1 - a.x0, h = a.y1 - a.y0;
        if (w < 20 || w > 60 || h < 25 || h > 70) continue;
        Wheel wh;
        for (size_t j = i; j < quads.size(); j++) {
            const Rect& b = quads[j];
            if (std::fabs(b.x0 - a.x0) < 1 && std::fabs((b.x1 - b.x0) - w) < 1 && std::fabs((b.y1 - b.y0) - h) < 1)
                wh.icons.push_back(b);
        }
        if (wh.icons.size() > best.icons.size()) best = wh;
    }
    if (best.icons.size() < 5) return Wheel{};
    std::sort(best.icons.begin(), best.icons.end(), [](const Rect& a, const Rect& b) { return a.y0 < b.y0; });
    for (const Rect& r : best.icons) best.look += std::to_string(r.look) + ";";
    return best;
}

struct WheelWalk {
    bool on = false;
    int steps = 0;  // presses left, down positive
    uint32_t then = 0;
    bool waiting = false;
    int wait_frames = 0;
    std::string before;
} g_uwalk;

double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace


// src/retail/wide_ui.cpp calls these
void MenuMouseString(uint8_t* base, uint32_t font, uint32_t text, float x, float y, float w, float h, uint32_t colour,
                     float scale) {
    if (g_cur.size() >= 256) return;
    Str s{x, y, w, h, scale, colour, text, font, {}};
    for (uint32_t i = 0; i < 60; i++) {
        uint8_t c = X86_MEM8(text + i);
        if (!c) break;
        s.text += c >= ' ' && c < 0x7F ? char(c) : '.';
    }
    if (agent::On() && KindOf(colour) == Kind::Hi && s.text.size() > 2) {  // knob "lag"
        static uint32_t was = 0;
        if (was != text) was = text, agent::LagChanged();
    }
    g_cur.push_back(std::move(s));
}

void MenuMouseQuad(float x0, float y0, float x1, float y1, uint32_t look) {
    if (g_quads_cur.size() < 256) g_quads_cur.push_back({x0, y0, x1, y1, look});
}

void MenuMouseFrame(uint8_t* base, bool in_play) {
    g_last.swap(g_cur);
    g_cur.clear();
    g_quads.swap(g_quads_cur);
    g_quads_cur.clear();
    g_title = g_title_next;
    g_system = g_system_ran;
    g_system_ran = false;
    for (uint32_t b : g_direct) input::InjectPress(b);  // nothing took them
    g_direct.clear();
    g_title_next = false;
    double d = agent::Knob("mmdump");
    if (d != g_dumped) {
        g_dumped = d;
        agent::Out("mmdump %zu strings", g_last.size());
        for (const Str& s : g_last)
            agent::Out("  %6.1f %6.1f %6.1f %5.1f s%.2f c%08X a%08X f%08X \"%s\"", s.x, s.y, s.w, s.h, s.scale,
                       s.colour, s.addr, s.font, s.text.c_str());
        agent::Out("quads %zu", g_quads.size());
        for (size_t i = 0; i < g_quads.size(); i++)
            agent::Out("  q%zu %6.1f %6.1f %6.1f %6.1f l%08X", i, g_quads[i].x0, g_quads[i].y0,
                       g_quads[i].x1, g_quads[i].y1, g_quads[i].look);
    }

    const bool menus = !in_play && !app::MenuOpen();
    input::SetPointerMode(menus);
    static uint32_t last_moves = 0;
    input::Pointer p = input::TakePointer();
    const bool moved = p.moves != last_moves;
    last_moves = p.moves;
    if (!menus) {
        Stop("in play");
        g_hold = Hold{};
        return;
    }
    Screen sc = Read(g_last);
    const Wheel wheel = sc.units.empty() ? FindWheel(g_quads) : Wheel{};
    const std::vector<Rect>& icons = wheel.icons;
    if (icons.empty()) g_uwalk = WheelWalk{};
    auto icon_at = [&](float x, float y) {
        for (size_t i = 0; i < icons.size(); i++)
            if (x >= icons[i].x0 - 3 && x < icons[i].x1 + 3 && y >= icons[i].y0 - 3 && y < icons[i].y1 + 3) return int(i);
        return -1;
    };
    auto unlock_to = [&](int place, uint32_t then) {
        if (g_uwalk.on) return;  // still turning: the places are not where they were
        g_uwalk = WheelWalk{true, place - 1, then};
        if (MmLog()) agent::Out("mm: turn the icons %d%s%s", place - 1, then ? " then " : "", then ? ButtonName(then) : "");
    };

    // held on a value
    if (g_hold.on) {
        const Unit* u = p.inside && p.left_held ? At(sc, p.x, p.y) : nullptr;
        if (!u || u->addr != g_hold.addr) {
            g_hold = Hold{};
        } else if (Now() >= g_hold.next && !input::InjectBusy() && !g_walk.on && Toward(sc, *u) == 0) {
            Press(g_hold.button, "held on the value");
            g_hold.next = Now() + 0.12;
        }
    }

    if (p.inside) {
        const Unit* u = At(sc, p.x, p.y);
        const Prompt* pr = u ? nullptr : PromptAt(sc, p.x, p.y);
        const int icon = u || pr ? -1 : icon_at(p.x, p.y);
        if (moved && u && u->kind != Kind::Off && !p.left_held) Start(*u, 0);
        // the icons turn under the pointer as the choice moves: they follow clicks only, not the pointer
        for (uint32_t i = 0; i < p.left_downs; i++) {
            if (pr) {
                Stop("a prompt clicked");
                Press(pr->button, "the prompt clicked");
            } else if (u && u->kind != Kind::Off) {
                bool alone = true;  // one line in its row, not a row of choices
                for (const Unit& o : sc.units) alone = alone && (&o == u || o.row != u->row);
                if (sc.adjust && alone && p.x > u->label_x1 + 10) {  // left or right of the value's middle
                    uint32_t b = p.x < (u->label_x1 + u->x1) / 2 ? input::kMenuLeft : input::kMenuRight;
                    if (Toward(sc, *u) == 0) {
                        Stop("a value clicked");
                        Press(b, "the value clicked");
                    } else {
                        Start(*u, b);
                    }
                    g_hold = Hold{true, b, u->addr, Now() + 0.45};
                } else {
                    Start(*u, u->pick ? 0 : input::kMenuA);
                }
            } else if (g_title && sc.units.empty()) {
                Press(input::kMenuStart, "the title clicked");
            } else if (icon >= 0) {
                unlock_to(icon, input::kMenuA);
            } else if (TitleSoon()) {
                Press(input::kMenuB, "beside COMING SOON");
            }
        }
    }
    for (uint32_t i = 0; i < p.right_downs; i++) {
        Stop("right click");
        Press(input::kMenuB, "right click");
    }
    for (int i = 0; i < std::abs(p.wheel) && i < 8; i++) {
        Stop("wheel");
        Press(p.wheel > 0 ? input::kMenuUp : input::kMenuDown, "wheel");
    }
    StepWalk(sc);

    // the unlockables icons: one press at a time, each once the last has turned the wheel
    if (g_uwalk.on && !input::InjectBusy()) {
        if (g_uwalk.waiting && wheel.look == g_uwalk.before) {
            if (++g_uwalk.wait_frames > 20) {
                if (MmLog()) agent::Out("mm: turning ends: the icons did not move");
                g_uwalk = WheelWalk{};
            }
        } else if (icons.empty()) {
            g_uwalk = WheelWalk{};
        } else if (g_uwalk.steps == 0) {
            if (g_uwalk.then) Press(g_uwalk.then, "the icon clicked");
            g_uwalk = WheelWalk{};
        } else {
            Press(g_uwalk.steps < 0 ? input::kMenuUp : input::kMenuDown, "toward the icon");
            g_uwalk.steps += g_uwalk.steps < 0 ? 1 : -1;
            g_uwalk.waiting = true;
            g_uwalk.wait_frames = 0;
            g_uwalk.before = wheel.look;
        }
    }
}

// main_menu_start::Update (0x001EA960, debug 0x00D26760) ran: the press start screen. Called from its hook in
// src/retail/intro.cpp.
void MenuMouseTitle() { g_title_next = true; }

// FEMenuSystem::UpdateButtonPresses: one press or one release of a controller a frame, handed to the menu by vtable
// +0x34 (button, controller) and +0x38; +0x18: the buttons down, 16 bits a controller
bool g_menu_quiet = false;
X86_EXTERN_FUNC(__imp__sub_001C4540);
X86_FUNC(sub_001C4540) {
    const uint32_t self = ctx.ecx;
    const X86Context kept = ctx;
    // a release did nothing but take the frame of the press after it
    for (int i = 0; i < 8; i++) {
        uint32_t was[4], now[4];
        for (uint32_t k = 0; k < 4; k++) was[k] = X86_MEM32(self + 0x18 + k * 4);
        ctx = kept;
        __imp__sub_001C4540(ctx, base);
        bool released = false;
        for (uint32_t k = 0; k < 4; k++) now[k] = X86_MEM32(self + 0x18 + k * 4), released = released || (was[k] & ~now[k]);
        if (!released) break;
    }
    g_system_ran = true;
    if (g_direct.empty()) return;
    std::vector<uint32_t> presses;
    presses.swap(g_direct);
    const X86Context after = ctx;
    for (size_t i = 0; i < presses.size(); i++) {
        g_menu_quiet = i + 1 < presses.size();  // one sound for them all
        for (uint32_t slot : {0x34u, 0x38u}) {  // down, and up: without it some menus go on as if it were held
            ctx = kept;
            ctx.esp = (ctx.esp - 0x100) & ~15u;
            X86_PUSH32(X86_MEM32(X86_MEM32(0x00518128) + 0x5C) - 1000000);  // the controller in charge
            X86_PUSH32(SystemButton(presses[i]));
            X86_PUSH32(0);
            ctx.ecx = self;
            x86_icall(ctx, base, X86_MEM32(X86_MEM32(self) + slot));
        }
    }
    g_menu_quiet = false;
    ctx = after;
}

// the menus' sound (result, name, volume, pitch): 0x001C504B is its own way out when it plays none
X86_EXTERN_FUNC(__imp__sub_001C5030);
X86_FUNC(sub_001C5030) {
    if (!g_menu_quiet) return __imp__sub_001C5030(ctx, base);
    X86_MEM32(X86_MEM32(ctx.esp + 4)) = 0;
    ctx.esp += 4;
}
