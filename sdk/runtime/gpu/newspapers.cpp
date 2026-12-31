#include "gpu/newspapers.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <string>

#include "core/log.h"
#include "gpu/far_city.h"

namespace gpu::newspapers {
namespace {

struct Page {
    const wchar_t *date, *head[2], *sub;
    std::initializer_list<const wchar_t*> body;
    const wchar_t *side, *more, *under;
};

const Page kPages[2][3] = {
    {{L"NEW YORK  •  LATE CITY EDITION  •  No. 21,406", {L"WHERE IS THE", L"BLACK SPIDER-MAN?"}, L"Not seen for weeks. The city is without a guardian for the second time.",
      {L"There has been no word for three weeks of the Spider-Man in black, who appeared after the death of Peter Parker. He was last seen above Brooklyn, alone. There is no sign of a fight, and none of a farewell. “It is not as if he ran,” a police spokesman said. “It is as if he had never been.”",
       L"A child who watched for him at the window every night tells it differently: “He was swinging. Then the web was empty.”"},
      L"DAILY BUGLE CLOSES", L"The paper lost its building and its staff in the Ultimatum flood. Years of effort could not keep it alive. The front page of its last issue was printed blank.",
      L"Brooklyn: all that is left is a torn web."},
     {L"NEW YORK  •  LATE CITY EDITION  •  No. 21,419", {L"PETER PARKER IS DEAD.", L"WHO IS THIS?"}, L"The same costume, but a far bigger man inside it.",
      {L"The whole city was at his funeral. Yet last night in Queens at least twelve people saw someone in the red and blue costume. They all say the same: this man was very big.",
       L"“Peter was a skinny kid,” says a neighbor who knew him for years. “This one’s shoulders would not fit through a door. The costume looked ready to tear on him.”",
       L"“I thanked him and he did not answer,” says a woman he helped. “Peter would have made a joke. This one bent down, smelled me, and left.”",
       L"Police do not know where the costume came from. Asked if the grave will be opened, they gave no answer."},
      L"ONE DAY, TWO MEMORIES", L"Hundreds of people say that the flood never happened. Doctors cannot explain it.", L"Left, Peter Parker. Right, last night."},
     {L"NEW YORK  •  MORNING EXTRA  •  No. 21,420", {L"SPIDER-MAN", L"KILLED THE GOBLIN"}, L"He used no web. He did it with his bare hands.",
      {L"The Green Goblin, back after years, was found dead before dawn. Witnesses say the fight was short. “The Goblin was running from him,” says a worker who saw it. “I never saw a thing like that in my life.”",
       L"When the Goblin went down, the fight was over. “He could have stopped. He did not stop. Then he stood over him and waited, as if he was studying his prey.”",
       L"No web was found at the scene. There were only the prints of bare feet.",
       L"Peter Parker never killed anyone. Now the city asks one question: who is under the mask?"},
      L"WORLDS WERE TO COLLIDE. THEY DID NOT.", L"The sky turned red, a second Earth appeared, then all was as before. Scientists do not know why.", L"The scene before dawn, taken by a witness."}},
    {{L"NEW YORK  •  ŞEHİR BASKISI  •  SAYI 21.406", {L"SİYAH ÖRÜMCEK ADAM", L"NEREDE?"}, L"Haftalardır gören yok. Şehir ikinci kez koruyucusuz kaldı.",
      {L"Peter Parker’ın ölümünden sonra ortaya çıkan siyah kostümlü Örümcek Adam’dan üç haftadır haber alınamıyor. En son Brooklyn üzerinde, tek başına görüldü. Ne bir çatışma izi var ne de bir veda. Polis sözcüsü, “Kaçmış gibi değil. Sanki hiç var olmamış gibi” dedi.",
       L"Onu her gece penceresinden izleyen bir çocuk ise başka bir şey anlatıyor: “Sallanıyordu. Sonra ağ boş kaldı.”"},
      L"DAILY BUGLE KAPANDI", L"Ultimatum selinde binasını ve çalışanlarını kaybeden gazete, yıllar süren çabaya rağmen ayakta kalamadı. Son sayının ilk sayfası boş basıldı.",
      L"Brooklyn: Geride yalnızca kopuk bir ağ kaldı."},
     {L"NEW YORK  •  ŞEHİR BASKISI  •  SAYI 21.419", {L"PETER PARKER ÖLDÜ.", L"BU KİM?"}, L"Aynı kostüm, ama içindeki çok daha iri.",
      {L"Bütün şehir onun cenazesindeydi. Ama dün gece Queens’te en az on iki kişi, kırmızı mavi kostümlü birini gördü. Hepsi aynı şeyi söylüyor: Bu adam çok büyüktü.",
       L"“Peter zayıf bir çocuktu” diyor onu yıllarca tanıyan bir komşu. “Bunun omuzları kapıdan sığmaz. Kostüm üstünde yırtılacak gibi duruyordu.”",
       L"Yardım ettiği bir kadın, “Teşekkür ettim, cevap vermedi” diye anlatıyor. “Peter olsa şaka yapardı. Bu eğildi, beni kokladı ve gitti.”",
       L"Polis, kostümün nereden geldiğini bilmiyor. Mezarın açılıp açılmayacağı sorusunu ise yanıtsız bıraktı."},
      L"AYNI GÜN, İKİ FARKLI ANI", L"Yüzlerce kişi selin hiç yaşanmadığını söylüyor. Doktorlar açıklayamıyor.", L"Solda Peter Parker. Sağda, dün gece."},
     {L"NEW YORK  •  SABAH BASKISI  •  SAYI 21.420", {L"ÖRÜMCEK ADAM", L"GOBLIN’İ ÖLDÜRDÜ"}, L"Ağ kullanmadı. Çıplak elle yaptı.",
      {L"Yıllar sonra dönen Green Goblin, sabaha karşı ölü bulundu. Tanıklara göre kavga kısa sürdü. “Goblin ondan kaçıyordu” diyor olayı gören bir işçi. “Hayatımda böyle bir şey görmedim.”",
       L"Goblin yere düştüğünde kavga bitmişti. “Durabilirdi. Durmadı. Sonra başında dikilip bekledi, sanki avını inceliyordu.”",
       L"Olay yerinde ağ bulunmadı. Yalnızca çıplak ayak izleri vardı.",
       L"Peter Parker kimseyi öldürmemişti. Şehir şimdi aynı soruyu soruyor: Maskenin altında kim var?"},
      L"DÜNYALAR ÇARPIŞACAKTI, ÇARPIŞMADI", L"Gökyüzü kızardı, ikinci bir Dünya göründü, sonra her şey eski hâline döndü. Bilim insanları nedenini bilmiyor.", L"Sabaha karşı, bir tanığın çektiği fotoğraf."}}};

// a grey picture, 0 black to 1 white
struct Shot {
    int w = 0, h = 0;
    std::vector<float> at;
    float get(float x, float y) const {
        x = std::clamp(x, 0.0f, float(w) - 1.001f), y = std::clamp(y, 0.0f, float(h) - 1.001f);
        const int i = int(x), j = int(y);
        const float u = x - float(i), v = y - float(j), *p = &at[size_t(j * w + i)];
        return (p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[w] * (1 - u) + p[w + 1] * u) * v;
    }
};

std::vector<Shot> Read() {
    std::vector<Shot> out;
    std::ifstream f(far_city::Beside("papers.bin"), std::ios::binary);
    char sign[4] = {};
    uint32_t many = 0;
    if (!f.read(sign, 4) || std::memcmp(sign, "PAP1", 4) || !f.read(reinterpret_cast<char*>(&many), 4) || many != 4) return {};
    for (uint32_t k = 0; k < many; k++) {
        uint32_t size[2] = {};
        if (!f.read(reinterpret_cast<char*>(size), 8) || size[0] < 2 || size[1] < 2 || size[0] > 4096 || size[1] > 4096) return {};
        std::vector<uint8_t> b(size_t(size[0]) * size[1]);
        if (!f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size()))) return {};
        Shot s{int(size[0]), int(size[1]), {}};
        for (const uint8_t c : b) s.at.push_back(float(c) / 255);
        out.push_back(std::move(s));
    }
    return out;
}

uint32_t Mixed(uint32_t x) { return x = (x ^ (x >> 15)) * 2246822519u, x = (x ^ (x >> 13)) * 3266489917u, x ^ (x >> 16); }
float Any(uint32_t a, uint32_t b) { return float(Mixed(a * 7919 + b * 104729 + 17) & 0xFFFF) / 65535.0f; }

// without the file: out of focus, by night, shapes that can only just be told
Shot Drawn(int kind) {
    Shot s{kind == 0 || kind == 3 ? 900 : 520, 540, {}};
    const bool day = kind == 1;
    s.at.assign(size_t(s.w * s.h), day ? 0.82f : 0.20f);
    auto box = [&](int x, int y, int w, int h, float c) {
        for (int j = std::max(y, 0); j < std::min(y + h, s.h); j++)
            for (int i = std::max(x, 0); i < std::min(x + w, s.w); i++) s.at[size_t(j * s.w + i)] = c;
    };
    auto limb = [&](float ax, float ay, float ra, float bx, float by, float rb, float c) {  // round at both ends, as thick as that there
        const float dx = bx - ax, dy = by - ay, l = std::max(dx * dx + dy * dy, 1e-3f);
        for (int j = 0; j < s.h; j++)
            for (int i = 0; i < s.w; i++) {
                const float t = std::clamp(((float(i) - ax) * dx + (float(j) - ay) * dy) / l, 0.0f, 1.0f);
                if (std::hypot(float(i) - ax - dx * t, float(j) - ay - dy * t) < ra + (rb - ra) * t) s.at[size_t(j * s.w + i)] = c;
            }
    };
    auto soft = [&](int r) {
        for (int turn = 0; turn < 2; turn++) {
            std::vector<float> o = s.at;
            for (int j = 0; j < s.h; j++)
                for (int i = 0; i < s.w; i++) {
                    float sum = 0;
                    for (int k = -r; k <= r; k++) sum += turn ? s.at[size_t(std::clamp(j + k, 0, s.h - 1) * s.w + i)] : s.at[size_t(j * s.w + std::clamp(i + k, 0, s.w - 1))];
                    o[size_t(j * s.w + i)] = sum / float(2 * r + 1);
                }
            s.at = o;
        }
    };
    for (uint32_t k = 0; k < 16; k++) {
        const int x = int(Any(k, 1) * float(s.w + 80)) - 80, w = 70 + int(90 * Any(k, 2)), top = 60 + int(230 * Any(k, 3));
        box(x, top, w, s.h, (day ? 0.40f : 0.04f) + 0.14f * Any(k, 4));
        for (int j = top + 14; j < s.h; j += 24)
            for (int i = x + 9; i < x + w - 12; i += 19)
                if (day || Any(uint32_t(i * 31), uint32_t(j)) < 0.22f) box(i, j, 8, 12, day ? 0.28f : 0.45f + 0.5f * Any(uint32_t(i), uint32_t(j)));
    }
    soft(4);
    const float floor_ = kind == 3 ? 0.36f : 0.44f;
    if (kind != 1) box(0, kind == 3 ? 330 : 455, s.w, s.h, floor_);
    if (kind == 3) box(420, 330, 90, 210, 0.85f), box(640, 330, 90, 210, 0.85f), soft(7);
    if (kind == 0) {
        for (int k = 0; k < 40; k++) {
            const float a = float(k) / 40, b = float(k + 1) / 40;
            limb(140 + 330 * std::pow(a, 0.8f), 340 * a, 3.2f, 140 + 330 * std::pow(b, 0.8f), 340 * b, 3.2f, 0.95f);
        }
        for (uint32_t k = 0; k < 7; k++) limb(470, 340, 1.8f, 480 + 60 * Any(k, 9), 365 + 50 * Any(k, 8), 0.8f, 0.92f);
    } else if (kind == 3) {
        const float c = 0.035f, g = 0.24f;  // he is a big man, and what he stands behind is half as long again
        limb(400, 164, 16, 400, 172, 15, c), limb(372, 204, 19, 428, 204, 19, c), limb(400, 212, 34, 400, 276, 23, c), limb(388, 290, 21, 376, 420, 11, c), limb(412, 290, 21, 426, 420, 11, c);
        limb(364, 208, 15, 352, 262, 11, c), limb(352, 262, 11, 354, 312, 8, c), limb(436, 208, 15, 448, 262, 11, c), limb(448, 262, 11, 446, 312, 8, c);
        limb(120, 440, 26, 290, 405, 42, g), limb(290, 405, 56, 420, 400, 70, g), limb(420, 400, 72, 610, 385, 92, g), limb(740, 370, 48, 748, 372, 46, g);
        limb(752, 330, 14, 800, 296, 3, g), limb(770, 372, 14, 824, 358, 3, g), limb(620, 430, 46, 700, 480, 34, g), limb(700, 480, 32, 610, 516, 24, g);
    } else if (kind == 1) {  // on his line, above the street
        const float c = 0.16f;
        limb(356, 176, 2, 470, -40, 2, 0.12f), limb(268, 210, 21, 266, 222, 18, c), limb(256, 244, 20, 226, 318, 14, c);
        limb(270, 240, 11, 316, 208, 8, c), limb(316, 208, 8, 356, 176, 6, c), limb(242, 246, 10, 222, 292, 8, c), limb(222, 292, 8, 254, 316, 5, c);
        limb(218, 322, 15, 160, 346, 11, c), limb(160, 346, 11, 170, 420, 7, c), limb(170, 422, 7, 176, 442, 5, c), limb(230, 324, 15, 238, 398, 11, c), limb(238, 398, 11, 262, 456, 7, c);
    } else {  // at the edge of a roof, low, one fist down
        const float c = 0.05f, x = 250;
        limb(x, 218, 27, x, 236, 24, c), limb(x - 66, 268, 36, x + 66, 268, 36, c), limb(x, 280, 60, x, 340, 46, c);
        limb(x - 74, 272, 31, x - 82, 366, 22, c), limb(x - 82, 366, 22, x - 62, 446, 16, c), limb(x + 74, 272, 31, x + 100, 350, 22, c), limb(x + 100, 350, 22, x + 82, 410, 15, c);
        limb(x - 24, 356, 36, x - 128, 336, 28, c), limb(x - 128, 336, 27, x - 118, 444, 16, c), limb(x + 24, 356, 36, x + 130, 334, 28, c), limb(x + 130, 334, 27, x + 124, 444, 16, c);
    }
    soft(2);
    for (int i = 0; i < s.w * s.h; i++) s.at[size_t(i)] += 0.06f * (Any(uint32_t(i), 77) - 0.5f);
    return s;
}

struct Canvas {
    HDC dc = nullptr;
    HBITMAP map = nullptr;
    uint32_t* bits = nullptr;
    HGDIOBJ was = nullptr;

    Canvas() {
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), kWide, -kTall, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        dc = CreateCompatibleDC(nullptr);
        map = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0);
        if (map) was = SelectObject(dc, map);
        SetBkMode(dc, TRANSPARENT), SetTextColor(dc, RGB(12, 12, 12));
    }
    ~Canvas() {
        if (map) SelectObject(dc, was), DeleteObject(map);
        DeleteDC(dc);
    }
    Canvas(const Canvas&) = delete;

    struct Type {  // a font while it is there
        HDC dc;
        HFONT f;
        HGDIOBJ old;
        int tall;
        Type(HDC d, const wchar_t* name, int size, int weight, bool lean = false) : dc(d), tall(size) {
            f = CreateFontW(-size, 0, 0, 0, DWORD(weight), lean, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, 0, ANTIALIASED_QUALITY, 0, name);
            old = SelectObject(dc, f);
        }
        ~Type() { SelectObject(dc, old), DeleteObject(f); }
        Type(const Type&) = delete;
        int wide(const std::wstring& s) const {
            SIZE z{};
            GetTextExtentPoint32W(dc, s.c_str(), int(s.size()), &z);
            return z.cx;
        }
        int rise() const {  // from the top of what it writes to the foot of its letters
            TEXTMETRICW m{};
            GetTextMetricsW(dc, &m);
            return m.tmAscent;
        }
        void put(int x, int foot, const std::wstring& s) const { TextOutW(dc, x, foot - rise(), s.c_str(), int(s.size())); }
    };

    void box(int x, int y, int w, int h, int grey = 14) {
        const RECT r{x, y, x + w, y + h};
        const HBRUSH b = CreateSolidBrush(RGB(grey, grey, grey));
        FillRect(dc, &r, b), DeleteObject(b);
    }
    // one line as large as goes in, in the middle; how high it is
    int line(const std::wstring& s, const wchar_t* font, int weight, int x, int wide, int most, bool lean, int foot, float letters, bool draw = true) {
        int size = most;
        while (size > 12 && Type(dc, font, size, weight, lean).wide(s) > wide) size -= 2;
        const Type t(dc, font, size, weight, lean);
        if (draw) t.put(x + (wide - t.wide(s)) / 2, foot, s);
        return int(float(size) * letters);
    }
    struct Row {
        std::vector<std::wstring> words;
        int in = 0, wide = 0;  // from the left; its words without the gaps
    };
    static std::vector<Row> rows(const Type& t, const std::vector<std::wstring>& text, int wide, int in) {
        std::vector<Row> out;
        const int gap = t.wide(L" ");
        for (const auto& s : text) {
            Row r;
            r.in = in;
            for (size_t a = 0; a < s.size();) {
                const size_t b = std::min(s.find(L' ', a), s.size());
                const std::wstring w = s.substr(a, b - a);
                const int l = t.wide(w);
                if (!r.words.empty() && r.in + r.wide + l + gap * int(r.words.size()) > wide) out.push_back(r), r = {};
                r.words.push_back(w), r.wide += l, a = b + 1;
            }
            out.push_back(r);
        }
        return out;
    }
    static void row(const Type& t, const Row& r, int x, int foot) {
        for (int at = x + r.in; const auto& w : r.words) t.put(at, foot, w), at += t.wide(w) + t.wide(L" ");
    }
    // columns of text, as large as goes in there; how high they are
    int columns(const std::vector<std::wstring>& text, const wchar_t* font, int x, int y, int wide, int high, int many, int gap, int most, bool draw = true) {
        const int each = (wide - gap * (many - 1)) / many;
        for (int size = most; size >= 14; size--) {
            const Type t(dc, font, size, FW_NORMAL);
            const int step = int(float(size) * 1.24f), in_one = high / step;
            const auto all = rows(t, text, each, many > 1 ? size : 0);
            if (int(all.size()) > in_one * many && size > 14) continue;
            const int use = std::min(in_one, (int(all.size()) + many - 1) / many);
            for (size_t i = 0; i < all.size(); i++) if (draw) row(t, all[i], x + int(i) / use * (each + gap), y + int(i) % use * step + int(float(size) * 0.95f));
            for (int k = 1; draw && k < many; k++) box(x + k * (each + gap) - gap / 2 - 1, y, 2, use * step, 70);
            return use * step;
        }
        return 0;
    }
    // a photograph in the dots it is printed with
    void photo(const Shot& s, int x, int y, int w, int h) {
        GdiFlush();
        const float k = std::min(float(s.w) / float(w), float(s.h) / float(h)), x0 = (float(s.w) - k * float(w)) / 2, y0 = (float(s.h) - k * float(h)) / 2;
        constexpr float kTurn = 0.7854f, kDot = 6.2832f / 5.8f;
        const float c = std::cos(kTurn) * kDot, n = std::sin(kTurn) * kDot;
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                const float g = std::clamp(s.get(x0 + k * (float(i) + 0.5f) - 0.5f, y0 + k * (float(j) + 0.5f) - 0.5f), 0.0f, 1.0f);
                const float fx = float(i), fy = float(j), dots = 0.5f + 0.25f * (std::cos(fx * c + fy * n) + std::cos(fy * c - fx * n));
                const float print = std::clamp((g * 1.04f - 0.02f - dots) * 3.2f + 0.5f, 0.0f, 1.0f), v = 0.55f * print + 0.45f * g;
                const uint32_t b = uint32_t(26 + std::pow(v, 0.85f) * 219);
                bits[(y + j) * kWide + x + i] = b | b << 8 | b << 16;
            }
        for (const int e : {0, 1}) box(x - 2, y - 2 + e * (h + 2), w + 4, 2), box(x - 2 + e * (w + 2), y - 2, 2, h + 4);
    }
};

}  // namespace

std::vector<uint8_t> Make(bool turkish) {
    std::vector<uint8_t> out(size_t(kWide * kTall) * 3, 235);
    Canvas c;
    if (!c.map || !c.bits) return out;
    std::vector<Shot> shots = Read();
    if (shots.empty()) {
        LOGI("newspapers: no assets/papers.bin, simple pictures");
        for (int k = 0; k < 4; k++) shots.push_back(Drawn(k));
    }
    constexpr int kEdge = 100, kIn = kWide - 2 * kEdge;
    for (int page = 0; page < 3; page++) {
        const Page& p = kPages[turkish][page];
        c.box(0, 0, kWide, kTall, 242);
        // the name, the line with the date
        c.line(L"DAILY GLOBE", L"Times New Roman", FW_BOLD, kEdge, kIn, 168, false, 188, 0.66f);
        c.box(kEdge, 208, kIn, 6), c.box(kEdge, 218, kIn, 2);
        c.line(p.date, L"Georgia", FW_NORMAL, kEdge, kIn, 30, false, 252, 0.7f);
        c.box(kEdge, 266, kIn, 2);
        int y = turkish ? 288 : 300;
        for (const wchar_t* s : p.head) {
            const int high = c.line(s, L"Impact", FW_NORMAL, kEdge, kIn, 214, false, 0, turkish ? 1.0f : 0.84f, false);  // with the dots over Turkish capitals
            y += high;
            c.line(s, L"Impact", FW_NORMAL, kEdge, kIn, 214, false, y, 1), y += turkish ? 22 : 26;
        }
        y += 40;
        y += c.line(p.sub, L"Georgia", FW_BOLD, kEdge, kIn, 62, true, y + 14, 0.5f) + 12;
        // the photograph, what else happened beside it
        constexpr int kPhoto = 910;
        const std::vector<std::wstring> body(p.body.begin(), p.body.end());
        const int left = kTall - 96 - y, text = c.columns(body, L"Georgia", kEdge, 0, kIn, left - 560, 3, 40, 44, false), high = std::min(left - text - 76, 660), beside = kEdge + kPhoto + 30, narrow = kWide - kEdge - beside;
        if (page == 1) c.photo(shots[1], kEdge, y, kPhoto / 2 - 6, high), c.photo(shots[2], kEdge + kPhoto / 2 + 6, y, kPhoto / 2 - 6, high);
        else c.photo(shots[page ? 3 : 0], kEdge, y, kPhoto, high);
        c.box(beside, y - 2, narrow, 8);
        int s = y + 24;
        {
            int size = 58;
            for (;; size -= 2) {  // three lines at the most, no word too wide
                const Canvas::Type t(c.dc, L"Impact", size, FW_NORMAL);
                const auto rows = Canvas::rows(t, {p.side}, narrow, 0);
                bool fits = rows.size() <= 4;
                for (const auto& r : rows) fits &= r.wide <= narrow;
                if (!fits && size > 20) continue;
                for (const auto& r : rows) s += int(float(size) * (turkish ? 1.12f : 1.02f)), Canvas::row(t, r, beside, s);
                break;
            }
        }
        c.columns({p.more}, L"Georgia", beside, s + 22, narrow, y + high - s - 22, 1, 0, 42);
        y += high + 34;
        {
            const Canvas::Type t(c.dc, L"Georgia", 27, FW_NORMAL, true);
            t.put(kEdge, y, p.under);
        }
        y += 22;
        c.box(kEdge, y, kIn, 2), y += 20;
        c.columns(body, L"Georgia", kEdge, y, kIn, kTall - 70 - y, 3, 40, 44);
        GdiFlush();
        for (int i = 0; i < kWide * kTall; i++) out[size_t(page) * kWide * kTall + size_t(i)] = uint8_t(c.bits[i] & 255);
    }
    return out;
}

}  // namespace gpu::newspapers
#endif
