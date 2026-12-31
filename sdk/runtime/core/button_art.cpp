// Button pictures: see button_art.h. Every picture is laid out on the game's 28x28 font cell (ink from 2 to 26, a
// black outline, as the game's own) and drawn from distances to simple shapes, so it is sharp at any scale.
#include "core/button_art.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "app/app.h"
#include "core/agent.h"

namespace input {

Device Pictures() {
    if (agent::On())
        if (int k = int(agent::Knob("padart")); k >= 1 && k <= 3) return Device(k - 1);
    switch (app::Get().button_pictures) {
        case 1: return Device::Xbox;
        case 2: return Device::PlayStation;
        case 3: return Device::Keyboard;
        default: return ActiveDevice();
    }
}

}  // namespace input

namespace button_art {

namespace {

struct Colour {
    float r, g, b;
};
constexpr Colour kBlack{0, 0, 0}, kDark{58, 58, 62}, kEdge{150, 150, 156}, kInk{226, 226, 230}, kHot{226, 62, 52};

float Box(float x, float y, float cx, float cy, float hw, float hh, float r) {  // rounded rectangle
    float dx = std::fabs(x - cx) - hw + r, dy = std::fabs(y - cy) - hh + r;
    return std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) + std::min(std::max(dx, dy), 0.0f) - r;
}
float Segment(float x, float y, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
    float t = l > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l, 0.0f, 1.0f) : 0;
    return std::hypot(x - ax - t * dx, y - ay - t * dy);
}

struct Canvas {
    std::vector<uint32_t>& px;
    int w, h, ox, oy;
    float scale;

    // paints where the distance (font pixels) is under 0, over an area of the cell
    template <typename F>
    void Fill(Colour c, F dist, float x0 = 0, float y0 = 0, float x1 = kCell, float y1 = kCell) {
        const int n = int(std::lround(kCell * scale));
        const int ax = std::max(0, int(x0 * scale)), bx = std::min(n, int(std::ceil(x1 * scale)));
        const int ay = std::max(0, int(y0 * scale)), by = std::min(n, int(std::ceil(y1 * scale)));
        for (int j = ay; j < by; j++)
            for (int i = ax; i < bx; i++) {
                const int X = ox + i, Y = oy + j;
                if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                const float a = std::clamp(0.5f - dist((i + 0.5f) / scale, (j + 0.5f) / scale) * scale, 0.0f, 1.0f);
                if (a <= 0) continue;
                uint32_t& p = px[size_t(Y) * w + X];
                const float pa = float(p >> 24) / 255.0f, out = a + pa * (1 - a);
                auto mix = [&](float s, int shift) {
                    const float d = float(p >> shift & 255);
                    return uint32_t(std::clamp((s * a + d * pa * (1 - a)) / out + 0.5f, 0.0f, 255.0f)) << shift;
                };
                p = mix(c.r, 0) | mix(c.g, 8) | mix(c.b, 16) | uint32_t(out * 255.0f + 0.5f) << 24;
            }
    }
    void Line(Colour c, float ax, float ay, float bx, float by, float width) {
        const float m = width / 2 + 1;
        Fill(c, [=](float x, float y) { return Segment(x, y, ax, ay, bx, by) - width / 2; }, std::min(ax, bx) - m,
             std::min(ay, by) - m, std::max(ax, bx) + m, std::max(ay, by) + m);
    }
    void Disc() {
        Fill(kBlack, [](float x, float y) { return std::hypot(x - 14, y - 14) - 12; });
        Fill(kDark, [](float x, float y) { return std::hypot(x - 14, y - 14) - 10.6f; });
    }
    void Cap(float hw, float hh, float r) {  // a key or shoulder button
        Fill(kBlack, [=](float x, float y) { return Box(x, y, 14, 14, hw, hh, r); });
        Fill(kEdge, [=](float x, float y) { return Box(x, y, 14, 14, hw - 1.2f, hh - 1.2f, r - 1); });
        Fill(kDark, [=](float x, float y) { return Box(x, y, 14, 14, hw - 2.1f, hh - 2.1f, r - 1.6f); });
    }
};

// letters as strokes on a grid 4 wide and 6 high: two digits a point, '|' between strokes
const char* Strokes(char c) {
    switch (c) {
        case 'A': return "060210304246|0444";
        case 'B': return "06003041423303|3344453606";
        case 'C': return "4130100105163645";
        case 'D': return "00304145360600";
        case 'E': return "40000646|0333";
        case 'F': return "400006|0333";
        case 'G': return "413010010516364323";
        case 'H': return "0006|4046|0343";
        case 'I': return "2026";
        case 'J': return "4045361605";
        case 'K': return "0006|4004|1346";
        case 'L': return "000646";
        case 'M': return "0600234046";
        case 'N': return "06004640";
        case 'O': case '0': return "103041453616050110";
        case 'P': return "06003041423303";
        case 'Q': return "103041453616050110|2446";
        case 'R': return "06003041423303|2346";
        case 'S': return "413010010213334445361605";
        case 'T': return "0040|2026";
        case 'U': return "000516364540";
        case 'V': return "002640";
        case 'W': return "0016233640";
        case 'X': return "0046|4006";
        case 'Y': return "002340|2326";
        case 'Z': return "00400646";
        case '1': return "112026";
        case '2': return "01103041420646";
        case '3': return "0110304142334445361605|1333";
        case '4': return "36300444";
        case '5': return "4000023243453606";
        case '6': return "4130100105163645443303";
        case '7': return "004026";
        case '8': return "103041423313020110|1304051636454433";
        case '9': return "0516364541301001021343";
        case '-': return "1333";
        case '=': return "0242|0444";
        case '+': return "2125|0343";
        case ',': return "2517";
        case '.': return "2626";
        case ';': return "2222|2517";
        case '\'': return "2022";
        case '"': return "1012|3032";
        case '`': return "1021";
        case '[': return "30101636";
        case ']': return "10303616";
        case '/': return "4006";
        case '\\': return "0046";
        case '<': return "410345";
        case '*': return "2125|0244|4204";
        default: return nullptr;
    }
}

// a letter: its base stroke letter, and a mark (Turkish and German keyboards name keys with them)
struct Letter {
    char base;
    char mark;  // 0, 'b' breve, ':' two dots, '.' one dot, ',' cedilla
};
std::vector<Letter> Letters(const std::string& s) {
    std::vector<Letter> out;
    for (size_t i = 0; i < s.size(); i++) {
        const uint8_t c = uint8_t(s[i]);
        if (c < 0x80) {
            const char u = char(c >= 'a' && c <= 'z' ? c - 32 : c);
            if (Strokes(u)) out.push_back({u, 0});
            continue;
        }
        if ((c & 0xE0) != 0xC0 || i + 1 >= s.size()) continue;
        const uint32_t cp = (c & 31u) << 6 | (uint8_t(s[++i]) & 63u);
        switch (cp) {
            case 0x11E: case 0x11F: out.push_back({'G', 'b'}); break;
            case 0x15E: case 0x15F: out.push_back({'S', ','}); break;
            case 0x130: out.push_back({'I', '.'}); break;
            case 0x131: out.push_back({'I', 0}); break;
            case 0xC4: case 0xE4: out.push_back({'A', ':'}); break;
            case 0xD6: case 0xF6: out.push_back({'O', ':'}); break;
            case 0xDC: case 0xFC: out.push_back({'U', ':'}); break;
            case 0xC7: case 0xE7: out.push_back({'C', ','}); break;
        }
    }
    return out;
}

// text centred at cx, cy, as big as fits in max_w x max_h
void Text(Canvas& c, const std::string& s, float cx, float cy, float max_w, float max_h, Colour col = kInk) {
    const std::vector<Letter> ls = Letters(s);
    if (ls.empty()) return;
    bool marked = false;
    for (const Letter& l : ls) marked = marked || l.mark;
    const float n = float(ls.size()), adv = 5.7f;           // grid units from letter to letter
    const float gw = n * adv - (adv - 4) + 1.2f, gh = marked ? 9.6f : 7.2f;  // with the stroke's width
    const float ky = std::min(max_h / gh, max_w / gw * 1.5f);  // narrow letters before small ones
    const float kx = std::min(ky, max_w / gw);
    const float stroke = std::clamp(1.35f * std::min(kx, ky), 1.0f, 2.4f);
    float x = cx - (n * adv - (adv - 4)) * kx / 2;
    const float y = cy - 3 * ky + (marked ? 0.4f : 0);
    for (const Letter& l : ls) {
        auto P = [&](float gx, float gy, float& ox, float& oy) { ox = x + gx * kx, oy = y + gy * ky; };
        auto line = [&](float ax, float ay, float bx, float by) {
            float a, b, d, e;
            P(ax, ay, a, b), P(bx, by, d, e);
            c.Line(col, a, b, d, e, stroke);
        };
        for (const char* p = Strokes(l.base); *p;) {
            float lx = float(p[0] - '0'), ly = float(p[1] - '0');
            for (p += 2; *p && *p != '|'; p += 2) {
                line(lx, ly, float(p[0] - '0'), float(p[1] - '0'));
                lx = float(p[0] - '0'), ly = float(p[1] - '0');
            }
            if (*p == '|') p++;
        }
        if (l.mark == 'b') line(1, -2.1f, 2, -1.5f), line(2, -1.5f, 3, -2.1f);
        if (l.mark == ':') line(1, -1.7f, 1, -1.7f), line(3, -1.7f, 3, -1.7f);
        if (l.mark == '.') line(2, -1.7f, 2, -1.7f);
        if (l.mark == ',') line(2, 6.6f, 1.6f, 7.8f);
        x += adv * kx;
    }
}

// ---- PlayStation ----

bool PlayStation(Canvas& c, int ch) {
    constexpr float kWide = 2.3f;
    switch (ch) {
        case 34: {  // A: cross
            c.Disc();
            const Colour k{124, 170, 236};
            c.Line(k, 9.4f, 9.4f, 18.6f, 18.6f, kWide);
            c.Line(k, 18.6f, 9.4f, 9.4f, 18.6f, kWide);
            return true;
        }
        case 37:  // B: circle
            c.Disc();
            c.Fill({236, 84, 84}, [](float x, float y) { return std::fabs(std::hypot(x - 14, y - 14) - 5.4f) - kWide / 2; });
            return true;
        case 35: {  // X: square
            c.Disc();
            c.Fill({226, 128, 190}, [](float x, float y) { return std::fabs(Box(x, y, 14, 14, 4.9f, 4.9f, 0.3f)) - kWide / 2; });
            return true;
        }
        case 36: {  // Y: triangle
            c.Disc();
            const Colour k{64, 200, 160};
            c.Line(k, 14, 7.6f, 19.6f, 17.2f, kWide);
            c.Line(k, 19.6f, 17.2f, 8.4f, 17.2f, kWide);
            c.Line(k, 8.4f, 17.2f, 14, 7.6f, kWide);
            return true;
        }
        case 38: c.Cap(12.4f, 10.5f, 5); Text(c, "L2", 14, 14, 15, 11); return true;
        case 33: c.Cap(12.4f, 10.5f, 5); Text(c, "R2", 14, 14, 15, 11); return true;
        case 39: c.Cap(12.4f, 8, 4); Text(c, "L1", 14, 14, 15, 9); return true;  // white: the left shoulder
        case 40: c.Cap(12.4f, 8, 4); Text(c, "R1", 14, 14, 15, 9); return true;  // black: the right shoulder
        case 45:  // start: Options, three lines
            c.Disc();
            for (int i = -1; i <= 1; i++) c.Line(kInk, 9.2f, 14 + i * 3.7f, 18.8f, 14 + i * 3.7f, 1.7f);
            return true;
        case 49:  // back: Share / Create, an arrow out of a tray
            c.Disc();
            c.Line(kInk, 14, 8, 14, 15.4f, 1.7f);
            c.Line(kInk, 14, 7.8f, 11.2f, 10.6f, 1.7f);
            c.Line(kInk, 14, 7.8f, 16.8f, 10.6f, 1.7f);
            c.Line(kInk, 9, 14.4f, 9, 18.8f, 1.7f);
            c.Line(kInk, 9, 18.8f, 19, 18.8f, 1.7f);
            c.Line(kInk, 19, 18.8f, 19, 14.4f, 1.7f);
            return true;
        default: return false;  // the d-pad and the sticks are the same on both
    }
}

// ---- keyboard and mouse ----

#ifndef __ANDROID__
void Arrow(Canvas& c, float cx, float cy, int dx, int dy, float r) {
    const float tx = cx + dx * r, ty = cy + dy * r;
    c.Line(kInk, cx - dx * r, cy - dy * r, tx, ty, 2);
    const float a = r * 0.9f;
    c.Line(kInk, tx, ty, tx - dx * a + dy * a, ty - dy * a + dx * a, 2);
    c.Line(kInk, tx, ty, tx - dx * a - dy * a, ty - dy * a - dx * a, 2);
}

// a mouse with a button lit: 1 left, 2 right, 3 the wheel, 0 none
void Mouse(Canvas& c, int button) {
    auto body = [](float x, float y, float in) { return Box(x, y, 14, 14, 8.6f - in, 12 - in, 8 - in); };
    c.Fill(kBlack, [&](float x, float y) { return body(x, y, 0); });
    c.Fill(kEdge, [&](float x, float y) { return body(x, y, 1.2f); });
    c.Fill(kDark, [&](float x, float y) { return body(x, y, 2.1f); });
    if (button == 1) c.Fill(kHot, [&](float x, float y) { return std::max(body(x, y, 2.1f), std::max(x - 14, y - 12.6f)); });
    if (button == 2) c.Fill(kHot, [&](float x, float y) { return std::max(body(x, y, 2.1f), std::max(14 - x, y - 12.6f)); });
    c.Line(kEdge, 7.4f, 13, 20.6f, 13, 0.9f);
    c.Line(kEdge, 14, 4.2f, 14, 13, 0.9f);
    c.Line(kBlack, 14, 7, 14, 10, 4);
    c.Line(button == 3 ? kHot : kEdge, 14, 7, 14, 10, 2.4f);
}

std::string Short(std::string s) {
    static const char* const kShort[][2] = {
        {"Backspace", "Bksp"}, {"Left Shift", "Shift"}, {"Right Shift", "Shift"}, {"Left Ctrl", "Ctrl"},
        {"Right Ctrl", "Ctrl"}, {"Left Alt", "Alt"},    {"Right Alt", "Alt"},     {"Caps Lock", "Caps"},
        {"Insert", "Ins"},      {"Delete", "Del"},      {"Page Up", "PgUp"},      {"Page Down", "PgDn"},
    };
    for (auto& k : kShort)
        if (s == k[0]) return k[1];
    if (s.rfind("Num ", 0) == 0) return "N" + s.substr(4);
    while (Letters(s).size() > 5) s.pop_back();
    return s;
}

bool Key(Canvas& c, app::KeyAction a) {
    const uint32_t vk = app::Get().keys.vk[a];
    if (!vk) return false;
    const std::string name = app::KeyName(vk);
    if (name == "Mouse 1" || name == "Mouse 2" || name == "Mouse 3") {
        Mouse(c, name.back() - '0');
        return true;
    }
    if (name == "Mouse 4" || name == "Mouse 5") {
        Mouse(c, 0);
        Text(c, name.substr(6), 14, 18.6f, 8, 7.5f);
        return true;
    }
    const int dx = (name == "Right") - (name == "Left"), dy = (name == "Down") - (name == "Up");
    const std::string s = Short(name);
    if (!dx && !dy && Letters(s).empty()) return false;
    c.Cap(12, 12, 4);
    if (dx || dy) Arrow(c, 14, 14, dx, dy, 5);
    else Text(c, s, 14, 14, 17.2f, 12.5f);
    return true;
}

// several directions on one cap: small arrows for the arrow keys, else the keys' letters in place
bool Keys(Canvas& c, app::KeyAction up, app::KeyAction down, app::KeyAction left, app::KeyAction right, bool vertical,
          bool horizontal) {
    struct Side {
        app::KeyAction a;
        int dx, dy;
        bool on;
    } sides[] = {{up, 0, -1, vertical}, {down, 0, 1, vertical}, {left, -1, 0, horizontal}, {right, 1, 0, horizontal}};
    for (const Side& s : sides)
        if (s.on && !app::Get().keys.vk[s.a]) return false;
    c.Cap(12, 12, 4);
    for (const Side& s : sides) {
        if (!s.on) continue;
        const std::string name = app::KeyName(app::Get().keys.vk[s.a]);
        const float x = 14 + s.dx * 5.3f, y = 14 + s.dy * 5.3f;
        const bool arrow = name == "Up" || name == "Down" || name == "Left" || name == "Right" || Letters(name).size() != 1;
        if (arrow) {  // a filled triangle
            c.Fill(kInk, [=](float px, float py) {
                const float along = (px - x) * s.dx + (py - y) * s.dy, across = std::fabs((px - x) * s.dy + (py - y) * s.dx);
                return std::max(-along - 2.6f, (along - 2.6f) * 0.6f + across * 0.8f);
            });
        } else {
            Text(c, name, x, y, 6, 7);
        }
    }
    return true;
}

bool Keyboard(Canvas& c, int ch) {
    using namespace app;
    switch (ch) {
        case 33: return Key(c, kKeyRT);
        case 34: return Key(c, kKeyA);
        case 35: return Key(c, kKeyX);
        case 36: return Key(c, kKeyY);
        case 37: return Key(c, kKeyB);
        case 38: return Key(c, kKeyLT);
        case 39: return Key(c, kKeyWhite);
        case 40: return Key(c, Get().keys.vk[kKeyBlack] ? kKeyBlack : kKeyMask);  // the one place that shows it: the mask
        case 41: return Key(c, kKeyDUp);
        case 42: return Key(c, kKeyDRight);
        case 43: return Key(c, kKeyDLeft);
        case 44: return Key(c, kKeyDDown);
        case 45: return Key(c, kKeyStart);
        case 46: return Keys(c, kKeyDUp, kKeyDDown, kKeyDLeft, kKeyDRight, false, true);
        case 47: return Keys(c, kKeyDUp, kKeyDDown, kKeyDLeft, kKeyDRight, true, false);
        case 48: return Keys(c, kKeyDUp, kKeyDDown, kKeyDLeft, kKeyDRight, true, true);
        case 49: return Key(c, kKeyBack);
        case 50: return Keys(c, kKeyUp, kKeyDown, kKeyLeft, kKeyRight, true, true);  // the left stick
        case 51: Mouse(c, 0); return true;                                           // the right stick: the camera
        case 52: return Key(c, kKeyLThumb);
        case 53: return Key(c, kKeyRThumb);
        default: return false;
    }
}
#else
bool Keyboard(Canvas&, int) { return false; }
#endif

}  // namespace

bool Draw(input::Device device, int ch, std::vector<uint32_t>& px, int w, int h, int x, int y, float scale) {
    Canvas c{px, w, h, x, y, scale};
    if (device == input::Device::PlayStation) return PlayStation(c, ch);
    if (device == input::Device::Keyboard) return Keyboard(c, ch);
    return false;
}

uint32_t KeysHash() {
    uint32_t h = 2166136261u;
    for (uint32_t vk : app::Get().keys.vk) h = (h ^ vk) * 16777619u;
    return h;
}

}  // namespace button_art
