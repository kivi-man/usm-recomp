// usm-recomp: the settings menu, drawn over the game in the game's own look when the game gives its fonts
// (GameInfo::menu_skin): its comic letters, its heading font and its button pictures, slanted red bars, a framed
// speed-line panel and a prompt bar along the bottom, all laid out on the game's 480-line grid and scaled with the
// window. F1, or Back and Start together, opens and closes it; while it is up the game gets no input.
//
// Controls: d-pad or stick up/down picks a line, left/right changes it, A changes or confirms, LT/RT turn the page,
// B or Start closes. Keyboard: arrows, Enter, Tab / Shift+Tab, Esc. Mouse: point, click (right click steps back),
// wheel scrolls, the page names and the prompt bar are buttons.
//
// Every change applies at once where the runtime can (display mode and size, v-sync, frame cap, render scale,
// filtering, the 2D layout, volume, mouse and keys) and is written to settings.toml when the menu closes; the game
// language applies at the next launch.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "app/app.h"
#include "app/films_hd.h"
#include "app/story_moments.h"
#include "app/menu_look.h"
#include "app/photo.h"
#include "app/recorder.h"
#include "audio/microphone.h"
#include "core/agent.h"
#include "core/button_art.h"
#include "gpu/far_city.h"
#include "gpu/sea.h"
#include "gpu/ui_pack.h"
#include "core/input.h"
#include "core/log.h"

namespace app {

namespace {

std::atomic<bool> g_open{false};
// the pages are also shown inside the game's own menu (GamePage* below, on the game's thread): one at a time
std::recursive_mutex g_lock;
bool g_in_game = false;             // the items being built are for the game's menu
std::atomic<bool> g_grab{false};    // a key binding is waiting there: the game gets no input until every key is up
double g_changed = 0, g_fps = 0;
bool g_was_open = false;
// the mouse's clicks count once the menu has been open a moment and every mouse button was let go: the click that
// opened it (the pause menu's OPTIONS) or a second click of a double click lands on no line of this menu
bool g_clicks_off = false;
double g_opened_at = 0;
bool Clicked(int b) { return !g_clicks_off && ImGui::IsMouseClicked(b); }
bool Dragging(int b) { return !g_clicks_off && ImGui::IsMouseDragging(b); }
bool g_dirty = false;
int g_tab = 0, g_sel = 0, g_scroll = 0;
std::atomic<int> g_capture{-1};  // the key action waiting for a key, -1 none
uint64_t g_captured = 0;       // when the last one had its key
bool g_capture_armed = false;  // every key was up since the capture started
bool g_swallow_esc = false;    // the Esc that ended a capture does not close the menu

// ---- fonts ----

}  // namespace
namespace look {
MenuFont g_text, g_title, g_buttons;
MenuSkin g_skin;
}  // namespace look
using namespace look;
namespace {
bool g_have_skin = false;
ImFont* g_system = nullptr;

// a glyph in ImGui's atlas made from pieces of a game atlas: copied as is, or a base letter and an accent from
// another letter (the Turkish letters the game's fonts lack)
struct Stamp {
    const BitmapFont* src;
    int sx, sy, sw, sh;  // in the source atlas
    float dx, dy, scale;  // where in the glyph, and how big
};
struct PendingGlyph {
    int rect;
    std::vector<Stamp> stamps;
};
std::vector<PendingGlyph> g_pending;

// the inked part of a glyph's rectangle (alpha over a quarter), relative to the rectangle
bool Ink(const BitmapFont& f, const BitmapFont::Glyph& g, int& x0, int& y0, int& x1, int& y1) {
    x0 = y0 = 1 << 20;
    x1 = y1 = -1;
    for (int y = 0; y < g.gh; y++)
        for (int x = 0; x < g.gw; x++) {
            int ax = g.x + x, ay = g.y + y;
            if (ax >= f.width || ay >= f.height) continue;
            if ((f.rgba[size_t(ay) * f.width + ax] >> 24) > 64) {
                x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
            }
        }
    return x1 > x0;
}

ImFont* AddBitmapFont(const BitmapFont& bf, bool spacing_fix) {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg;
    cfg.SizePixels = float(bf.cell);
    static const ImWchar kSpace[] = {0x20, 0x20, 0};
    cfg.GlyphRanges = kSpace;
    std::snprintf(cfg.Name, sizeof cfg.Name, "game font %d", bf.cell);
    ImFont* font = io.Fonts->AddFontDefault(&cfg);
    // letters with ink only: some table entries (Ç) are blank in the atlas
    std::map<uint32_t, const BitmapFont::Glyph*> have;
    for (const auto& g : bf.glyphs) {
        int a, b, c, d;
        if (g.ch == ' ' || Ink(bf, g, a, b, c, d)) have[g.ch] = &g;
    }
    for (const auto& g : bf.glyphs) {
        if (g.ch > 0xFFFF || !have.count(g.ch)) continue;
        float adv = float(g.adv);
        // every letter's ink overhangs its advance but M's, which leaves a gap after it ("GAM E" on the console too)
        if (spacing_fix && g.ch == 'M') adv -= float(3 * bf.fine);
        int r = io.Fonts->AddCustomRectFontGlyph(font, ImWchar(g.ch), std::max(1, g.gw), std::max(1, g.gh), adv,
                                                 ImVec2(float(g.gx), float(g.gy)));
        g_pending.push_back({r, {{&bf, g.x, g.y, g.gw, g.gh, 0, 0, 1}}});
    }
    // Turkish: İ Ç Ş Ğ and ç ş ğ from a letter and the dot of '.', the tail of ',' or a small 'u' as the breve
    struct Compose {
        uint32_t ch, base, mark;
        bool above;
        float scale;
        int marks = 1;  // two dots side by side: the diaeresis
    };
    static const Compose kCompose[] = {
        {0x130, 'I', '.', true, 1.0f},     {0xC7, 'C', ',', false, 0.8f},     {0xE7, 'c', ',', false, 0.8f},
        {0x15E, 'S', ',', false, 0.8f},    {0x15F, 's', ',', false, 0.8f},    {0x11E, 'G', 'u', true, 0.5f},
        {0x11F, 'g', 'u', true, 0.5f},     {0x131, 'I', 0, false, 1.0f},      {0xDC, 'U', '.', true, 0.8f, 2},
        {0xFC, 'u', '.', true, 0.8f, 2},   {0xD6, 'O', '.', true, 0.8f, 2},   {0xF6, 'o', '.', true, 0.8f, 2},
    };
    for (const Compose& c : kCompose) {
        if (have.count(c.ch) || !have.count(c.base) || (c.mark && !have.count(c.mark))) continue;
        const auto& b = *have[c.base];
        int bx0, by0, bx1, by1;
        if (!Ink(bf, b, bx0, by0, bx1, by1)) continue;
        // glyph space: the base's rectangle at (gx, gy) from the pen and the line's top
        float left = float(b.gx), top = float(b.gy), right = float(b.gx + b.gw), bottom = float(b.gy + b.gh);
        std::vector<Stamp> st{{&bf, b.x, b.y, b.gw, b.gh, 0, 0, 1}};
        if (c.mark) {
            const auto& m = *have[c.mark];
            int mx0, my0, mx1, my1;
            if (!Ink(bf, m, mx0, my0, mx1, my1)) continue;
            float mw = (mx1 - mx0) * c.scale, mh = (my1 - my0) * c.scale;
            float cx = b.gx + (bx0 + bx1) * 0.5f;
            float gap = c.marks > 1 ? mw * 0.5f - float(bf.fine) : 0;  // two dots: their outlines just touch
            float my = c.above ? b.gy + by0 - mh + 2.0f * bf.fine : b.gy + by1 - 3.0f * bf.fine;
            for (int k = 0; k < c.marks; k++) {
                float mx = cx - mw * 0.5f + (c.marks > 1 ? (k ? gap : -gap) : 0);
                left = std::min(left, mx), top = std::min(top, my);
                right = std::max(right, mx + mw), bottom = std::max(bottom, my + mh);
                st.push_back({&bf, m.x + mx0, m.y + my0, mx1 - mx0, my1 - my0, mx, my, c.scale});
            }
        }
        st[0].dx = float(b.gx);
        st[0].dy = float(b.gy);
        for (Stamp& s : st) s.dx -= left, s.dy -= top;
        int r = io.Fonts->AddCustomRectFontGlyph(font, ImWchar(c.ch), int(std::ceil(right - left)),
                                                 int(std::ceil(bottom - top)), float(b.adv), ImVec2(left, top));
        g_pending.push_back({r, st});
    }
    return font;
}

uint32_t Sample(const BitmapFont& f, float x, float y) {  // bilinear, in the source atlas
    int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    float fx = x - x0, fy = y - y0;
    float acc[4] = {};
    for (int k = 0; k < 4; k++) {
        int px = std::clamp(x0 + (k & 1), 0, f.width - 1), py = std::clamp(y0 + (k >> 1), 0, f.height - 1);
        float w = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
        uint32_t c = f.rgba[size_t(py) * f.width + px];
        float a = float(c >> 24) / 255.0f;
        for (int ch = 0; ch < 3; ch++) acc[ch] += float(c >> (ch * 8) & 255) * a * w;  // premultiplied
        acc[3] += a * w;
    }
    if (acc[3] <= 0) return 0;
    uint32_t out = uint32_t(std::clamp(acc[3] * 255.0f, 0.0f, 255.0f)) << 24;
    for (int ch = 0; ch < 3; ch++) out |= uint32_t(std::clamp(acc[ch] / acc[3], 0.0f, 255.0f)) << (ch * 8);
    return out;
}

void FillGlyphs() {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    unsigned char* px;
    int w, h;
    atlas->GetTexDataAsRGBA32(&px, &w, &h);
    uint32_t* dst = reinterpret_cast<uint32_t*>(px);
    for (const PendingGlyph& p : g_pending) {
        const ImFontAtlasCustomRect* r = atlas->GetCustomRectByIndex(p.rect);
        if (!r) continue;
        for (int y = 0; y < r->Height; y++)
            for (int x = 0; x < r->Width; x++) dst[size_t(r->Y + y) * w + r->X + x] = 0;
        for (const Stamp& s : p.stamps) {
            int dw = int(std::ceil(s.sw * s.scale)), dh = int(std::ceil(s.sh * s.scale));
            for (int y = 0; y < dh; y++)
                for (int x = 0; x < dw; x++) {
                    int tx = int(std::lround(s.dx)) + x, ty = int(std::lround(s.dy)) + y;
                    if (tx < 0 || ty < 0 || tx >= r->Width || ty >= r->Height) continue;
                    uint32_t c = s.scale == 1.0f ? s.src->rgba[size_t(s.sy + y) * s.src->width + s.sx + x]
                                                 : Sample(*s.src, s.sx + (x + 0.5f) / s.scale - 0.5f,
                                                          s.sy + (y + 0.5f) / s.scale - 0.5f);
                    uint32_t& d = dst[size_t(r->Y + ty) * w + r->X + tx];
                    float sa = float(c >> 24) / 255.0f, da = float(d >> 24) / 255.0f;
                    float oa = sa + da * (1 - sa);
                    if (oa <= 0) continue;
                    uint32_t out = uint32_t(oa * 255.0f + 0.5f) << 24;
                    for (int ch = 0; ch < 3; ch++) {
                        float v = (float(c >> (ch * 8) & 255) * sa + float(d >> (ch * 8) & 255) * da * (1 - sa)) / oa;
                        out |= uint32_t(std::clamp(v, 0.0f, 255.0f)) << (ch * 8);
                    }
                    d = out;
                }
        }
    }
    g_pending.clear();
}

// ---- text ----

}  // namespace
namespace look {

// the menu's own text is written in English; T gives it in the menu language picked on the Language page
// (Settings::menu_language: 0 English, 1 Turkish). Text with no entry stays as it is.
bool Turkish() { return Get().menu_language == 1; }
const char* T(const char* en) {
    static const std::unordered_map<std::string, const char*> kTurkish = {
        {"Display", "Görüntü"},
        {"Graphics", "Grafik"},
        {"Audio", "Ses"},
        {"Controls", "Kontroller"},
        {"Language", "Dil"},
        {"Game", "Oyun"},
        {"Settings", "Ayarlar"},
        {"Coming soon", "Çok yakında"},
        {"ON", "AÇIK"},
        {"OFF", "KAPALI"},
        {"Screen", "Ekran"},
        {"Display mode", "Ekran modu"},
        {"Fullscreen", "Tam ekran"},
        {"Borderless window", "Kenarlıksız pencere"},
        {"Window", "Pencere"},
        {"Borderless window is the fastest to alt-tab; fullscreen changes the display's mode.", "Kenarlıksız pencere alt-tab'da en hızlısıdır; tam ekran ekranın modunu değiştirir."},
        {"Desktop", "Masaüstü"},
        {"Resolution", "Çözünürlük"},
        {"The window and fullscreen size. Desktop: the display's own resolution.", "Pencere ve tam ekran boyutu. Masaüstü: ekranın kendi çözünürlüğü."},
        {"Frame rate", "Kare hızı"},
        {"30 (console)", "30 (konsol)"},
        {"Unlimited", "Sınırsız"},
        {"Pictures a second in play. More is smoother and heavier; V-Sync holds it to the display's rate. Movies stay at 30.", "Oyundaki saniyelik kare sayısı. Yükseği daha akıcı ve ağırdır; V-Sync ekranın hızında tutar. Videolar 30'da kalır."},
        {"Vertical sync (V-Sync)", "Dikey senkronizasyon (V-Sync)"},
        {"Performance display (F2)", "Performans göstergesi (F2)"},
        {"Small", "Küçük"},
        {"Detailed", "Ayrıntılı"},
        {"Shows the frame rate, the use of processor, graphics card and memory, and what holds the frame rate back.", "Kare hızını, işlemci, ekran kartı ve bellek kullanımını ve hızı neyin sınırladığını gösterir."},
        {"Prevents tearing. Off, input lag is slightly lower.", "Kare yırtılmasını önler. Kapalıyken giriş gecikmesi biraz azalır."},
        {"Output", "Çıkış"},
        {"the game draws 16:9", "oyun 16:9 çiziliyor"},
        {"the game draws 4:3", "oyun 4:3 çiziliyor"},
        {"Image quality", "Görüntü kalitesi"},
        {"The resolution the game's 3D scene is drawn at (now %u x %u). Above 100 is sharper and heavier, below 100 faster.", "Oyunun 3B sahnesinin iç çözünürlüğü (şu an %u x %u). 100 üstü daha keskin ve ağır, 100 altı daha hızlı."},
        {"Render resolution", "Çizim çözünürlüğü"},
        {"Anisotropic filtering", "Anizotropik filtreleme"},
        {"Game's setting", "Oyunun ayarı"},
        {"Textures seen at a slant (roads, roofs) get sharper.", "Eğik açıdan görülen dokular (yollar, çatılar) daha net olur."},
        {"Interface", "Arayüz"},
        {"Widescreen layout", "Geniş ekran düzeni"},
        {"Wide", "Geniş"},
        {"Centered", "Ortalanmış"},
        {"Stretched (console)", "Gerilmiş (konsol)"},
        {"Wide: health bar and mini-map in the corners, menus in the middle at the right shape. Centered: all of it 4:3 in the middle. Stretched: wide across, as on the console.", "Geniş: can barı ve mini harita köşelerde, menüler ortada doğru oranda. Ortalanmış: hepsi ortada 4:3. Gerilmiş: konsoldaki gibi yatayda geniş."},
        {"The output is 4:3; this only matters on a wide screen.", "Çıkış 4:3; bu ayar yalnızca geniş ekranda etkilidir."},
        {"Master volume", "Ana ses seviyesi"},
        {"All of the game's sound.", "Oyunun bütün sesi."},
        {"Mute in background", "Arka plandayken sessiz"},
        {"The game goes quiet while another window is in front.", "Başka bir pencere öndeyken oyun sesi kesilir."},
        {"Sound and music levels are in the game's own options: Options in the pause menu.", "Oyun sesi ve müzik dengesi oyunun kendi seçeneklerinde: duraklatma menüsünde Seçenekler."},
        {"Options", "Ayarlar"},
        {"Move", "Gezin"},
        {"Go back", "Geri"},
        {"Choose a page", "Bir bölüm seç"},
        {"Volume of the sound, the music and everything.", "Oyun sesi, müzik ve genel ses seviyesi."},
        {"Fullscreen or window, resolution, V-Sync.", "Tam ekran ya da pencere, çözünürlük, V-Sync."},
        {"Sharpness, textures, the distant city, the layout on wide screens.", "Netlik, dokular, uzaktaki şehir, geniş ekran düzeni."},
        {"Vibration, camera, mouse and every key.", "Titreşim, kamera, fare ve bütün tuşlar."},
        {"The language of the game and of these pages.", "Oyunun ve bu sayfaların dili."},
        {"Intro movies, and everything back to its default.", "Açılış videoları ve her şeyi varsayılana döndürme."},
        {"Game sound", "Oyun sesi"},
        {"Music", "Müzik"},
        {"Controller vibration", "Kol titreşimi"},
        {"Invert stick horizontally", "Kolu yatayda ters çevir"},
        {"Invert stick vertically", "Kolu dikeyde ters çevir"},
        {"Controller setup", "Kol düzeni"},
        {"VIEW", "GÖSTER"},
        {"Effects and voices.", "Efektler ve konuşmalar."},
        {"The score behind the action.", "Oyunun müzikleri."},
        {"The controller shakes on hits and landings.", "Darbelerde ve inişlerde kol titrer."},
        {"The controller's stick turns the camera the other way. Kept when the game is saved.", "Kolun çubuğu kamerayı ters yöne çevirir. Oyun kaydedilince saklanır."},
        {"Up and down of the controller's stick swap. Kept when the game is saved.", "Kolun çubuğunda yukarı ve aşağı yer değiştirir. Oyun kaydedilince saklanır."},
        {"What each button of the controller does.", "Kolun her düğmesi ne işe yarar."},
        {"Mouse", "Fare"},
        {"Keyboard and mouse", "Klavye ve fare"},
        {"The keyboard and mouse work as controller 1.", "Klavye ve fare 1. kumanda olarak çalışır."},
        {"Mouse sensitivity", "Fare hassasiyeti"},
        {"How fast the mouse turns the camera.", "Kameranın fareyle dönüş hızı."},
        {"Invert mouse horizontally", "Fareyi yatayda ters çevir"},
        {"Invert mouse vertically", "Fareyi dikeyde ters çevir"},
        {"Key bindings", "Tuş atamaları"},
        {"This key is also bound to another action.", "Bu tuş başka bir eyleme de atanmış."},
        {"Confirm, then press the new key or mouse button. Esc: cancel, Delete: unbind.", "Onayla, sonra yeni tuşa ya da fare düğmesine bas. Esc: vazgeç, Delete: tuşu kaldır."},
        {"PRESS A KEY", "BİR TUŞA BAS"},
        {"Default keys", "Varsayılan tuşlar"},
        {"Every key goes back to its default.", "Bütün tuşlar ilk hallerine döner."},
        {"Subtitles", "Altyazılar"},
        {"The words of what is said, in the game's language, in play, cut scenes and movies.", "Söylenenlerin yazısı, oyunun dilinde: oyunda, ara sahnelerde ve videolarda."},
        {"Game language", "Oyun dili"},
        {"The game's text and voices. Takes effect at the next start. Turkish: text only.", "Oyunun yazıları ve sesleri. Bir sonraki başlatmada uygulanır. Türkçe: yalnızca yazılar."},
        {"A language that is not on the disc starts the game in English.", "Diskte olmayan bir dil seçilirse oyun İngilizce açılır."},
        {"Menu language", "Menü dili"},
        {"The language of this settings menu.", "Bu ayarlar menüsünün dili."},
        {"Reset all to defaults", "Tümünü varsayılana döndür"},
        {"Every setting in this menu goes back to its default.", "Bu menüdeki bütün ayarlar ilk hallerine döner."},
        {"Cancel", "Vazgeç"},
        {"Unbind", "Tuşu kaldır"},
        {"Select", "Seç"},
        {"Adjust", "Ayarla"},
        {"Change", "Değiştir"},
        {"Confirm", "Onayla"},
        {"Page", "Sayfa"},
        {"Close", "Kapat"},
        {"Button pictures", "Düğme simgeleri"},
        {"2K textures", "2K dokular"},
        {"Whole city in the distance", "Uzakta tüm şehir"},
        {"Real buildings, streets, trees, cars and people as far as you can see, instead of plain boxes. Uses about 200 MB of video memory.", "Düz kutular yerine, göz alabildiğine gerçek binalar, sokaklar, ağaçlar, arabalar ve insanlar. Yaklaşık 200 MB ekran kartı belleği kullanır."},
        {"The city, characters and cars from the upscaled pictures in assets/tex_2k. Uses more video memory.", "Şehir, karakterler ve araçlar assets/tex_2k içindeki büyütülmüş görsellerden gelir. Daha çok ekran kartı belleği kullanır."},
        {"Water", "Su"},
        {"New", "Yeni"},
        {"Original", "Orijinal"},
        {"New: the sea and the rivers move in real waves, with contour lines and foam at the shores. Original: the console's picture on a flat sheet.", "Yeni: deniz ve nehirler gerçek dalgalarla hareket eder; dalgalarda kontur çizgileri, kıyılarda köpük vardır. Orijinal: konsoldaki düz yüzey üstünde kayan resim."},
        {"Suit damage", "Kostüm hasarı"},
        {"Spider-Man's suit tears as he is hurt: holes, blood, cracked lenses. It mends as his health comes back.", "Örümcek Adam hasar aldıkça kostümü yırtılır: delikler, kan, çatlak lensler. Canı dolunca toparlanır."},
        {"HD films", "HD filmler"},
        {"The story's films from the upscaled ones in assets/films_hd. Counts from the next film on.", "Hikâye filmleri assets/films_hd içindeki büyütülmüş hallerinden gösterilir. Sonraki filmden itibaren geçerlidir."},
        {"Surface depth", "Yüzey derinliği"},
        {"Joints between bricks, paving stones, boards and roof tiles sink in as you look along them (parallax occlusion mapping).", "Tuğla, kaldırım taşı, tahta ve kiremit araları bakış açısına göre içeri çöker (POM)."},
        {"4K interface pictures", "4K arayüz görselleri"},
        {"Menus, fonts, icons and the mini-map from the upscaled pictures in assets/ui_4k.", "Menüler, yazı tipleri, simgeler ve mini harita assets/ui_4k içindeki büyütülmüş görsellerden gelir."},
        {"Automatic", "Otomatik"},
        {"Automatic: those of the device used last. Pick PlayStation if Steam or DS4Windows shows your controller as an Xbox one.", "Otomatik: en son kullanılan cihazınkiler. Steam ya da DS4Windows kolunuzu Xbox kolu gibi gösteriyorsa PlayStation'ı seçin."},
        {"Forward", "İleri"},
        {"Back", "Geri"},
        {"Left", "Sola"},
        {"Right", "Sağa"},
        {"Jump / Confirm (A)", "Zıpla / Onayla (A)"},
        {"Grab, catch / Back (B)", "Tutun, yakala / Geri (B)"},
        {"Punch, swing speed (X)", "Yumruk, sallanma hızı (X)"},
        {"Kick, climb web (Y)", "Tekme, ağda yüksel (Y)"},
        {"Black button", "Black düğmesi"},
        {"White button", "White düğmesi"},
        {"Web attack (LT; both: web zip)", "Ağ saldırısı (LT; ikisi birden: ağla atıl)"},
        {"Swing (RT)", "Sallan (RT)"},
        {"Pause (Start)", "Duraklat (Start)"},
        {"Map (Back)", "Harita (Back)"},
        {"City goals", "Şehir hedefleri"},
        {"Web rope (hold: aim)", "Ağ ipi (basılı: nişan al)"},
        {"Reel web rope in", "Ağ ipini sar"},
        {"Let web rope out", "Ağ ipini sal"},
        {"Mask off / on (hold: change clothes)", "Maskeyi çıkar / tak (basılı: üstünü değiştir)"},
        {"Menu up (d-pad)", "Menü yukarı (d-pad)"},
        {"Menu down (d-pad)", "Menü aşağı (d-pad)"},
        {"Menu left (d-pad)", "Menü sol (d-pad)"},
        {"Menu right (d-pad)", "Menü sağ (d-pad)"},
        {"Left stick click", "Sol çubuk tıklaması"},
        {"Camera lock (right stick click)", "Kamera kilidi (sağ çubuk tıklaması)"},
        {"Video recording on / off", "Video çekimi başlat / bitir"},
        {"Microphone on / off", "Mikrofon aç / kapat"},
        // video recording (recorder.cpp)
        {"Video", "Video"},
        {"Video recording", "Video çekimi"},
        {"Record your play: quality, microphone, folder. The key starts and ends it.", "Oyununu videoya çek: kalite, mikrofon, klasör. Tuşu başlatır ve bitirir."},
        {"Start recording", "Çekimi başlat"},
        {"End recording", "Çekimi bitir"},
        {"The same as the key %s. Notices, menus and the red dot are never in the video.", "%s tuşuyla aynı. Bildirimler, menüler ve kırmızı nokta videoya asla girmez."},
        {"Quality", "Kalite"},
        {"Low system", "Düşük sistem"},
        {"Middle system", "Orta sistem"},
        {"High system", "Yüksek sistem"},
        {"Best quality", "Son kalite"},
        {"Full HD, 30 pictures a second. Small files, light on the computer.", "Full HD, saniyede 30 kare. Küçük dosyalar, bilgisayarı yormaz."},
        {"Full HD, 60 pictures a second.", "Full HD, saniyede 60 kare."},
        {"As big as your screen, 60 pictures a second.", "Ekranın kadar büyük, saniyede 60 kare."},
        {"As big as your screen, 60 pictures a second, the best your graphics card can make while you play. Large files.", "Ekranın kadar büyük, saniyede 60 kare; ekran kartının sen oynarken yapabildiği en iyisi. Dosyalar büyük olur."},
        {"2x: bigger than the screen", "2x: ekrandan büyük"},
        {"The game is drawn and recorded with more points than your screen has; you see it at the usual size. Heavy: if it is too much, 1.5x is lighter.", "Oyun ekranında olandan daha çok noktayla çizilir ve çekilir; sen her zamanki boyda görürsün. Ağırdır: fazla gelirse 1.5x daha hafiftir."},
        {"Video: %u x %u, %u pictures a second", "Video: %u x %u, saniyede %u kare"},
        {"About %s a minute, room for about %s on this disk", "Dakikası yaklaşık %s, bu diskte yaklaşık %s yer var"},
        {"%d minutes", "%d dakikalık"},
        {"%d hours", "%d saatlik"},
        {"Microphone", "Mikrofon"},
        {"Your voice goes into the video as a sound track of its own, beside the game's. The key %s turns it on and off while you play.", "Sesin videoya oyunun sesinden ayrı bir ses kanalı olarak girer. Oynarken %s tuşu açıp kapatır."},
        {"Windows default", "Windows varsayılanı"},
        {"unplugged", "takılı değil"},
        {"Which microphone. If it is unplugged, Windows' own choice stands in until it is back.", "Hangi mikrofon. Çıkarılırsa geri takılana kadar Windows'un seçtiği kullanılır."},
        {"Microphone in use", "Kullanılan mikrofon"},
        {"Microphone loudness", "Mikrofon sesi"},
        {"How loud your voice is in the video. 100 is as the microphone gives it.", "Sesinin videodaki yüksekliği. 100, mikrofonun verdiği gibidir."},
        {"Folder", "Klasör"},
        {"Where the videos go. Confirm opens Windows' own window to choose another folder.", "Videoların konduğu yer. Onaylayınca başka klasör seçmek için Windows penceresi açılır."},
        {"Recording started", "Kayıt başladı"},
        {"Recording finished", "Kayıt bitti"},
        {"Recording stopped", "Kayıt durdu"},
        {"No recording", "Kayıt yapılamadı"},
        {"Microphone on", "Mikrofon açık"},
        {"Microphone off", "Mikrofon kapalı"},
        {"Picture", "Görüntü"},
        {"Not enough graphics memory for the bigger picture: as big as the screen", "Büyük görüntü için ekran kartı belleği yetmiyor: ekran boyunda çekiliyor"},
        {"This graphics card cannot make the bigger picture: as big as the screen", "Bu ekran kartı büyük görüntüyü yapamıyor: ekran boyunda çekiliyor"},
        {"no H.264 encoder in this graphics card", "ekran kartında H.264 kodlayıcı yok"},
        {"no HEVC encoder in this graphics card", "ekran kartında HEVC kodlayıcı yok"},
        {"this Windows has no Media Foundation", "bu Windows'ta Media Foundation yok"},
        {"no graphics memory", "ekran kartı belleği yetmedi"},
        {"the file cannot be written", "dosya yazılamıyor"},
        {"The folder is not there:", "Klasör yok:"},
        {"The disk is nearly full.", "Disk dolmak üzere."},
        {"This computer could not make the video:", "Bu bilgisayar videoyu yapamadı:"},
        {"Something went wrong. Kept so far:", "Bir şey ters gitti. Buraya kadarı duruyor:"},
        {"Too heavy for this computer", "Bu bilgisayara ağır geldi"},
        {"The game goes back to the screen's size; the recording goes on.", "Oyun ekran boyuna döndü; kayıt sürüyor."},
        {"Skip intro movies", "Açılış videolarını atla"},
        {"The Marvel, Activision and Treyarch logos are not played; PRESS START comes as soon as the title loads.", "Marvel, Activision ve Treyarch logoları oynatılmaz; başlık yüklenince PRESS START hemen gelir."},
        // the Developer page (src/retail/developer.cpp)
        {"Developer", "Geliştirici"},
        {"Places, missions, invulnerability, time of day, free camera.", "Yerler, görevler, ölümsüzlük, günün saati, serbest kamera."},
        {"Developer menu (F4)", "Geliştirici menüsü (F4)"},
        {"F4 opens and closes the Developer page while you play: places, missions, invulnerability and more.", "Oynarken F4 Geliştirici sayfasını açıp kapatır: yerler, görevler, ölümsüzlük ve dahası."},
        {"Another story runs: your save stays as it was before.", "Başka bir hikâye sürüyor: kaydın önceki gibi kalır."},
        {"Go to", "Şuraya git"},
        {"Left and right choose the place, select goes there.", "Sol ve sağ yeri seçer, seç tuşu oraya götürür."},
        {"Go to the free camera", "Serbest kameranın yerine git"},
        {"Puts you where the free camera was last.", "Seni serbest kameranın en son durduğu yere koyar."},
        {"Free camera", "Serbest kamera"},
        {"The photo mode with a camera that flies as far as 600 metres. The game stands still.", "600 metre uzağa kadar uçan bir kamerayla fotoğraf modu. Oyun durur."},
        {"Invulnerable", "Ölümsüzlük"},
        {"Nothing hurts you, or your blows are the strongest, or both.", "Hiçbir şey canını yakmaz, ya da vuruşların en güçlüsü olur, ya da ikisi birden."},
        {"Cannot be hurt", "Hasar almaz"},
        {"Strongest blows", "En güçlü vuruş"},
        {"Both", "İkisi birden"},
        {"Full health", "Canı doldur"},
        {"Your health is full again.", "Canın yeniden tam olur."},
        {"Rain", "Yağmur"},
        {"The city's light and weather. A mission may change it again.", "Şehrin ışığı ve havası. Bir görev bunu yine değiştirebilir."},
        {"Speed of the game", "Oyunun hızı"},
        {"Normal", "Normal"},
        {"Half", "Yarı"},
        {"A quarter", "Dörtte bir"},
        {"A tenth", "Onda bir"},
        {"Slow motion, until you set it back or leave the game.", "Ağır çekim; geri alana ya da oyundan çıkana kadar sürer."},
        {"Start mission", "Görev başlat"},
        {"While it runs, saving keeps your story as it was before. What you win here is not saved.", "Bu sürerken kayıt hikâyeni önceki hâliyle tutar. Burada kazandıkların kaydedilmez."},
        {"Back to your own story", "Kendi hikâyene dön"},
        {"Ends the mission and puts the story back to where it was before you started one here.", "Görevi bitirir ve hikâyeyi buradan görev başlatmadan önceki yerine koyar."},
        {"Change to Venom", "Venom'a geç"},
        {"Change to Spider-Man", "Örümcek Adam'a geç"},
        {"Left and right choose, select starts it. While it runs, saving keeps your story as it was before.", "Sol ve sağ seçer, seç tuşu başlatır. Bu sürerken kayıt hikâyeni önceki hâliyle tutar."},
        {"Our own scenes", "Bizim sahnelerimiz"},
        {"Left and right choose, select starts it. The added scenes of this version; they do not count as seen.", "Sol ve sağ seçer, seç tuşu başlatır. Bu sürüme eklenen sahneler; izlenmiş sayılmazlar."},
        {"The flood", "Su baskını"},
        {"The red sky", "Kızıl gökyüzü"},
        {"Down the cellar", "Bodruma iniş"},
        {"The grave", "Mezar"},
        {"All extras open", "Tüm ekstralar açık"},
        {"Every costume, cover and picture of the extras, until you turn it off. Not saved.", "Ekstralardaki her kostüm, kapak ve resim; sen kapatana kadar. Kaydedilmez."},
        {"DLC line on the title", "Ana menüde DLC satırı"},
        {"The title's list shows it before its time, until you leave the game. Not saved.", "Ana menü satırı zamanından önce gösterir, oyundan çıkana kadar. Kaydedilmez."},
        {"Hide the display", "Ekran göstergelerini gizle"},
        {"No map, no health and no messages while you play.", "Oynarken harita, can ve mesajlar görünmez."},
        {"Show your position", "Konumunu göster"},
        {"Your place in the city in metres: east, height, north.", "Şehirdeki yerin, metre olarak: doğu, yükseklik, kuzey."},
        {"The Parkers' roof, Queens", "Parker'ların çatısı, Queens"},
        {"The Parkers' street, Queens", "Parker'ların sokağı, Queens"},
        {"The Parkers' house, Queens", "Parker'ların evi, Queens"},
        {"University (ESU)", "Üniversite (ESU)"},
        {"1 Father's pride", "1 Babanın gururu"},
        {"2 The workout", "2 Antrenman"},
        {"3 Feeding time (Venom)", "3 Beslenme vakti (Venom)"},
        {"5 Rhino's rampage", "5 Rhino'nun öfkesi"},
        {"6 The fight with Rhino", "6 Rhino ile dövüş"},
        {"7 Throw down (Venom)", "7 Kapışma (Venom)"},
        {"8 The chase in the sky", "8 Gökyüzünde kovalamaca"},
        {"9 The fight on the skyscraper", "9 Gökdelende dövüş"},
        {"10 The Green Goblin", "10 Yeşil Goblin"},
        {"11 The class trip", "11 Sınıf gezisi"},
        {"15 The chase after Electro (Venom)", "15 Electro kovalamacası (Venom)"},
        {"16 The fight with Electro (Venom)", "16 Electro ile dövüş (Venom)"},
        {"17 The great escape (Venom)", "17 Büyük kaçış (Venom)"},
        {"18 The fight with the Beetle (Venom)", "18 Beetle ile dövüş (Venom)"},
        {"20 At Silver Sable's side", "20 Silver Sable'ın yanında"},
        {"22 The last battle", "22 Son savaş"},
        {"23 Venom's last fight", "23 Venom'un son dövüşü"},
        // the photo mode (photo.cpp)
        {"Photo mode", "Fotoğraf modu"},
        {"Camera", "Kamera"},
        {"Focus", "Odak"},
        {"Light", "Işık"},
        {"Colour", "Renk"},
        {"Filter", "Filtre"},
        {"Frame", "Çerçeve"},
        {"Scene", "Sahne"},
        {"Field of view", "Görüş açısı"},
        {"Tilt", "Yana yatır"},
        {"Camera speed", "Kamera hızı"},
        {"Camera back to its start", "Kamerayı başa al"},
        {"Depth of field", "Alan derinliği"},
        {"On Spider-Man", "Spider-Man'de"},
        {"On the middle", "Ortada"},
        {"By hand", "Elle"},
        {"Focus distance", "Odak uzaklığı"},
        {"Blur", "Bulanıklık"},
        {"Exposure", "Pozlama"},
        {"Contrast", "Kontrast"},
        {"Highlights", "Parlak yerler"},
        {"Shadows", "Gölgeler"},
        {"Bloom", "Işık taşması"},
        {"Vignette", "Köşe karartma"},
        {"Saturation", "Doygunluk"},
        {"Temperature", "Sıcaklık"},
        {"Tint", "Ton"},
        {"Sharpness", "Keskinlik"},
        {"Film grain", "Film greni"},
        {"Colour fringes", "Renk kayması"},
        {"Filter strength", "Filtre gücü"},
        {"None", "Yok"},
        {"Black and white", "Siyah beyaz"},
        {"Noir", "Kara film"},
        {"Sepia", "Sepya"},
        {"Old film", "Eski film"},
        {"Golden hour", "Altın saat"},
        {"Cold night", "Soğuk gece"},
        {"Cinema", "Sinema"},
        {"Comic book", "Çizgi roman"},
        {"Pencil", "Kara kalem"},
        {"Symbiote", "Simbiyot"},
        {"Picture shape", "Resim oranı"},
        {"Whole screen", "Tam ekran"},
        {"Border", "Kenarlık"},
        {"Thin white", "İnce beyaz"},
        {"Thin black", "İnce siyah"},
        {"Comic panel", "Çizgi roman karesi"},
        {"Instant photo", "Şipşak"},
        {"Film strip", "Film şeridi"},
        {"Guide lines", "Kılavuz çizgileri"},
        {"Thirds", "Üçte bir"},
        {"Cross", "Artı"},
        {"Golden ratio", "Altın oran"},
        {"Photo size", "Fotoğraf boyutu"},
        {"As the screen", "Ekran kadar"},
        {"Time of day", "Günün saati"},
        {"As it is", "Olduğu gibi"},
        {"Day", "Gündüz"},
        {"Night", "Gece"},
        {"Rainy night", "Yağmurlu gece"},
        {"Sunset", "Gün batımı"},
        {"People", "İnsanlar"},
        {"Hidden", "Gizli"},
        {"Shown", "Görünür"},
        {"Every tool back to its start", "Tüm ayarları sıfırla"},
        {"Take photo", "Fotoğraf çek"},
        {"Hide panel", "Paneli gizle"},
        {"Down", "Aşağı"},
        {"Up", "Yukarı"},
        {"Camera back", "Kamerayı başa al"},
        {"Fast", "Hızlı"},
        {"Hold and look", "Basılı tut, bak"},
        {"Saved: photos/", "Kaydedildi: photos/"},
        {"The photo could not be written", "Fotoğraf yazılamadı"},
        {"Taking the photo...", "Fotoğraf çekiliyor..."},
    };
    if (!Turkish()) return en;
    auto it = kTurkish.find(en);
    return it == kTurkish.end() ? en : it->second;
}
std::string T(const std::string& en) { return T(en.c_str()); }

// upper case, as the game writes all its menus: Turkish upper cases i as İ
std::string Upper(const char* s) {
    std::wstring w;
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    w.resize(size_t(std::max(n, 1)));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    if (Turkish())
        for (wchar_t& c : w) {
            if (c == L'i') c = 0x130;
            else if (c == 0x131) c = L'I';
        }
    if (n > 1) CharUpperBuffW(w.data(), DWORD(n - 1));  // Unicode's upper case, whatever the C locale (é -> É, ş -> Ş)
    std::string out(size_t(w.size() * 3 + 1), '\0');
    int m = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), int(out.size()), nullptr, nullptr);
    out.resize(size_t(std::max(m - 1, 0)));
    return out;
}

float g_u = 1;     // pixels per grid line (the game's 480 lines)
float g_cx = 320;  // the grid's middle, in grid units (the grid is wider than 640 on a wide window)
ImDrawList* g_dl = nullptr;

ImVec2 P(float x, float y) { return ImVec2(x * g_u, y * g_u); }

float TextWidth(const MenuFont& f, float scale, const std::string& s) {
    return f.font->CalcTextSizeA(f.cell * scale * g_u, FLT_MAX, 0, s.c_str()).x / g_u;
}

// text at grid (x, y) = its line's top left; top and bottom colours make the game's gradient letters
void Text(const MenuFont& f, float scale, float x, float y, const std::string& s, ImU32 top, ImU32 bottom,
          float wrap) {
    float size = f.cell * scale * g_u;
    if (!f.bitmap) {  // the system font has no outline of its own
        for (int k = 0; k < 4; k++)
            g_dl->AddText(f.font, size, ImVec2(x * g_u + ((k & 1) ? 1.5f : -1.5f), y * g_u + ((k & 2) ? 1.5f : -1.5f)),
                          kBlack, s.c_str(), nullptr, wrap * g_u);
    }
    int v0 = g_dl->VtxBuffer.Size;
    g_dl->AddText(f.font, size, P(x, y), IM_COL32_WHITE, s.c_str(), nullptr, wrap * g_u);
    int v1 = g_dl->VtxBuffer.Size;
    ImVec2 p0 = P(x, y + f.cell * scale * 0.2f), p1 = P(x, y + f.cell * scale * 0.8f);
    if (wrap > 0) top = bottom;
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(g_dl, v0, v1, p0, p1, top, bottom);
}

void TextRight(const MenuFont& f, float scale, float right, float y, const std::string& s, ImU32 top, ImU32 bottom) {
    Text(f, scale, right - TextWidth(f, scale, s), y, s, top, bottom);
}

// a slanted bar like the game's: (x0, y0)-(x1, y1) with its top edge pushed right by skew
void Bar(float x0, float y0, float x1, float y1, float skew, ImU32 fill, float outline) {
    ImVec2 pts[4] = {P(x0 + skew, y0), P(x1 + skew, y0), P(x1, y1), P(x0, y1)};
    g_dl->AddConvexPolyFilled(pts, 4, fill);
    if (outline > 0) g_dl->AddPolyline(pts, 4, kBlack, ImDrawFlags_Closed, outline * g_u * 0.75f);
}

void Triangle(float x, float y, float size, bool right, ImU32 col) {
    float d = right ? 1.0f : -1.0f;
    ImVec2 a = P(x - d * size * 0.5f, y - size * 0.6f), b = P(x + d * size * 0.5f, y), c = P(x - d * size * 0.5f, y + size * 0.6f);
    g_dl->AddTriangleFilled(a, b, c, kBlack);
    float k = 0.55f;
    ImVec2 m = P(x, y);
    auto in = [&](ImVec2 p) { return ImVec2(m.x + (p.x - m.x) * k, m.y + (p.y - m.y) * k); };
    g_dl->AddTriangleFilled(in(a), in(b), in(c), col);
}

// the panel: a white frame round blue speed lines, as behind the game's own option pages
void Panel(float x0, float y0, float x1, float y1) {
    g_dl->AddRectFilledMultiColor(P(x0, y0), P(x1, y1), IM_COL32(178, 188, 232, 255), IM_COL32(110, 122, 190, 255),
                                  IM_COL32(38, 42, 98, 255), IM_COL32(92, 102, 168, 255));
    g_dl->PushClipRect(P(x0, y0), P(x1, y1), true);
    uint32_t seed = 12345;
    auto rnd = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return float(seed >> 8) / float(1 << 24);
    };
    const float fx = x0 - 120, fy = y0 - 90;  // the lines rush from beyond the top left corner
    for (int i = 0; i < 110; i++) {
        float ang = 0.05f + rnd() * 1.45f, r0 = 80 + rnd() * 320, len = 900, w = 1.5f + rnd() * 7;
        float dx = std::cos(ang), dy = std::sin(ang);
        ImVec2 a = P(fx + dx * r0, fy + dy * r0);
        ImVec2 b = P(fx + dx * len - dy * w, fy + dy * len + dx * w), c = P(fx + dx * len + dy * w, fy + dy * len - dx * w);
        g_dl->AddTriangleFilled(a, b, c, IM_COL32(255, 255, 255, 10 + int(rnd() * 34)));
    }
    g_dl->PopClipRect();
    g_dl->AddRect(P(x0 - 4, y0 - 4), P(x1 + 4, y1 + 4), kBlack, 0, 0, 2.5f * g_u);
    g_dl->AddRect(P(x0 - 2, y0 - 2), P(x1 + 2, y1 + 2), IM_COL32(232, 232, 238, 255), 0, 0, 4.0f * g_u);
    g_dl->AddRect(P(x0, y0), P(x1, y1), IM_COL32(40, 40, 60, 255), 0, 0, 1.0f * g_u);
}

bool PadPictures() { return input::Pictures() != input::Device::Keyboard; }

// a button picture of the game's, or a key cap with its name
float Button(float x, float ymid, uint32_t picture, const char* key) {
    if (PadPictures() && picture && g_buttons.font) {
        if (input::Pictures() == input::Device::PlayStation && g_buttons.font->FindGlyphNoFallback(ImWchar(picture + 0x100)))
            picture += 0x100;  // src/common/menu_skin.cpp puts the PlayStation ones there
        float s = 0.8f;
        char buf[8] = {};
        ImTextCharToUtf8(buf, picture);
        float h = g_buttons.cell * s;
        Text(g_buttons, s, x, ymid - h * 0.5f, buf, IM_COL32_WHITE, IM_COL32_WHITE);
        return TextWidth(g_buttons, s, buf) + 2;
    }
    std::string k = key;
    float s = 0.62f;
    float w = std::max(14.0f, TextWidth(g_text, s, k) + 8);
    g_dl->AddRectFilled(P(x, ymid - 8), P(x + w, ymid + 8), IM_COL32(30, 22, 26, 235), 3 * g_u);
    g_dl->AddRect(P(x, ymid - 8), P(x + w, ymid + 8), kCream, 3 * g_u, 0, 1.2f * g_u);
    if (k == "^v" || k == "<>") {
        bool vertical = k == "^v";
        float cx = x + w * 0.5f;
        if (vertical) {
            g_dl->AddTriangleFilled(P(cx - 3.5f, ymid - 1), P(cx + 3.5f, ymid - 1), P(cx, ymid - 6), kCream);
            g_dl->AddTriangleFilled(P(cx - 3.5f, ymid + 1), P(cx + 3.5f, ymid + 1), P(cx, ymid + 6), kCream);
        } else {
            g_dl->AddTriangleFilled(P(cx - 1, ymid - 3.5f), P(cx - 1, ymid + 3.5f), P(cx - 6, ymid), kCream);
            g_dl->AddTriangleFilled(P(cx + 1, ymid - 3.5f), P(cx + 1, ymid + 3.5f), P(cx + 6, ymid), kCream);
        }
    } else {
        Text(g_text, s, x + 4, ymid - g_text.cell * s * 0.5f, k, kCream, kCream);
    }
    return w + 3;
}

}  // namespace look
namespace {

// ---- the pages ----

struct Item {
    enum Kind { kHeader, kToggle, kChoice, kSlider, kKey, kAction, kNote } kind;
    std::string label, value, help;
    float fill = 0;  // a slider's position, 0..1
    bool warn = false;
    std::function<void(int)> step;   // -1 / +1 change it, 0 the A button
    std::function<void(float)> set;  // a slider clicked at a position
    bool Selectable() const { return kind != kHeader && kind != kNote; }
};
std::vector<Item> g_items;

void Changed() { g_dirty = true, g_changed = ImGui::GetTime(); }

void Header(const char* label) { g_items.push_back({Item::kHeader, Upper(T(label))}); }
void Note(const std::string& text) { g_items.push_back({Item::kNote, Upper(text.c_str())}); }

void Toggle(const char* label, bool& v, const char* help, std::function<void()> after = nullptr) {
    Item it{Item::kToggle, Upper(T(label)), T(v ? "ON" : "OFF"), help ? Upper(T(help)) : ""};
    it.step = [&v, after](int) {
        v = !v;
        if (after) after();
        Changed();
    };
    g_items.push_back(std::move(it));
}

void Choice(const char* label, const std::vector<std::string>& names, int cur, const char* help,
            std::function<void(int)> pick) {
    Item it{Item::kChoice, Upper(T(label)), Upper(T(names[size_t(std::clamp(cur, 0, int(names.size()) - 1))].c_str())),
            help ? Upper(T(help)) : ""};
    int n = int(names.size());
    it.step = [cur, n, pick](int d) {
        pick(((cur + (d == 0 ? 1 : d)) % n + n) % n);
        Changed();
    };
    g_items.push_back(std::move(it));
}

void Slider(const char* label, uint32_t& v, int lo, int hi, int step, const char* help, const char* unit = " %") {
    Item it{Item::kSlider, Upper(T(label)), std::to_string(v) + unit, help ? Upper(T(help)) : ""};
    it.fill = float(int(v) - lo) / float(hi - lo);
    it.step = [&v, lo, hi, step](int d) {
        if (d == 0) return;
        v = uint32_t(std::clamp(int(v) + d * step, lo, hi));
        Changed();
    };
    it.set = [&v, lo, hi, step](float t) {
        int x = lo + int(std::lround(std::clamp(t, 0.0f, 1.0f) * float(hi - lo) / float(step))) * step;
        v = uint32_t(std::clamp(x, lo, hi));
        Changed();
    };
    g_items.push_back(std::move(it));
}

void Action(const char* label, const char* help, std::function<void()> run) {
    Item it{Item::kAction, Upper(T(label)), "", help ? Upper(T(help)) : ""};
    it.step = [run](int d) {
        if (d == 0) run(), Changed();
    };
    g_items.push_back(std::move(it));
}

// the display modes of the game window's monitor, widest first, 640x480 and up
std::vector<Mode> Modes() {
    static std::vector<Mode> modes;
    if (!modes.empty()) return modes;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY), &mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(mi.szDevice, i, &dm); i++) {
        if (dm.dmPelsWidth < 640 || dm.dmPelsHeight < 480) continue;
        Mode m{dm.dmPelsWidth, dm.dmPelsHeight};
        if (std::none_of(modes.begin(), modes.end(), [&](const Mode& o) { return o.width == m.width && o.height == m.height; }))
            modes.push_back(m);
    }
    std::sort(modes.begin(), modes.end(), [](const Mode& a, const Mode& b) {
        return a.width != b.width ? a.width > b.width : a.height > b.height;
    });
    return modes;
}

enum Tab { kTabDisplay, kTabGraphics, kTabAudio, kTabControls, kTabLanguage, kTabGame, kTabVideo, kTabCount };
const char* kTabNames[kTabCount] = {"Display", "Graphics", "Audio", "Controls", "Language", "Game", "Video"};

void DisplayPage(double fps) {
    Settings& s = Get();
    Header("Screen");
    Choice("Display mode", {"Fullscreen", "Borderless window", "Window"}, int(s.display_mode),
           "Borderless window is the fastest to alt-tab; fullscreen changes the display's mode.", [&s](int m) {
               s.display_mode = DisplayMode(m);
               ApplyDisplay();
           });
    Mode d = Desktop();
    std::vector<std::string> res{std::string(T("Desktop")) + " (" + std::to_string(d.width) + " x " + std::to_string(d.height) + ")"};
    std::vector<Mode> modes = Modes();
    int cur = 0;
    for (size_t i = 0; i < modes.size(); i++) {
        res.push_back(std::to_string(modes[i].width) + " x " + std::to_string(modes[i].height));
        if (s.width == modes[i].width && s.height == modes[i].height) cur = int(i) + 1;
    }
    Choice("Resolution", res, cur, "The window and fullscreen size. Desktop: the display's own resolution.",
           [&s, modes](int i) {
               if (i == 0) s.width = s.height = 0;
               else s.width = modes[size_t(i - 1)].width, s.height = modes[size_t(i - 1)].height;
               ApplyDisplay();
           });
    static const uint32_t kRates[] = {30, 60, 120, 0};
    int rate = 0;
    for (int i = 0; i < 4; i++)
        if (kRates[i] == s.frame_rate) rate = i;
    Choice("Frame rate", {"30 (console)", "60", "120", "Unlimited"}, rate,
           "Pictures a second in play. More is smoother and heavier; V-Sync holds it to the display's rate. Movies stay at 30.",
           [&s](int i) { s.frame_rate = kRates[i]; });
    Toggle("Vertical sync (V-Sync)", s.vsync, "Prevents tearing. Off, input lag is slightly lower.");
    Choice("Performance display (F2)", {"OFF", "Small", "Detailed"}, int(std::min(s.performance_display, 2u)),
           "Shows the frame rate, the use of processor, graphics card and memory, and what holds the frame rate back.",
           [&s](int i) { s.performance_display = uint32_t(i); });
    Mode o = Output();
    Note(std::string(T("Output")) + " " + std::to_string(o.width) + " x " + std::to_string(o.height) + ", " +
         T(Widescreen() ? "the game draws 16:9" : "the game draws 4:3") + ", " + std::to_string(int(fps + 0.5)) + " FPS");
}

void GraphicsPage() {
    Settings& s = Get();
    Header("Image quality");
    Mode o = Output();
    static char help[160];
    std::snprintf(help, sizeof help,
                  T("The resolution the game's 3D scene is drawn at (now %u x %u). Above 100 is sharper and heavier, below 100 faster."),
                  uint32_t(o.width * s.render_percent / 100), uint32_t(o.height * s.render_percent / 100));
    Slider("Render resolution", s.render_percent, 50, 200, 5, help);
    static const uint32_t kAniso[] = {0, 2, 4, 8, 16};
    int ai = 0;
    for (int i = 0; i < 5; i++)
        if (kAniso[i] == s.aniso) ai = i;
    Choice("Anisotropic filtering", {"Game's setting", "2x", "4x", "8x", "16x"}, ai,
           "Textures seen at a slant (roads, roofs) get sharper.", [&s](int i) { s.aniso = kAniso[i]; });
    Header("Interface");
    Choice("Widescreen layout", {"Wide", "Centered", "Stretched (console)"}, int(s.ui_layout),
           Widescreen() ? "Wide: health bar and mini-map in the corners, menus in the middle at the right shape. Centered: "
                          "all of it 4:3 in the middle. Stretched: wide across, as on the console."
                        : "The output is 4:3; this only matters on a wide screen.",
           [&s](int i) { s.ui_layout = UiLayout(i); });
    if (ui_pack::WorldAvailable()) Toggle("2K textures", s.tex_2k, "The city, characters and cars from the upscaled pictures in assets/tex_2k. Uses more video memory.");
    if (gpu::far_city::Available()) Toggle("Whole city in the distance", s.far_city, "Real buildings, streets, trees, cars and people as far as you can see, instead of plain boxes. Uses about 200 MB of video memory.");
    if (gpu::sea::Available())
        Choice("Water", {"New", "Original"}, s.new_water ? 0 : 1,
               "New: the sea and the rivers move in real waves, with contour lines and foam at the shores. Original: the console's picture on a flat sheet.",
               [&s](int i) { s.new_water = i == 0; });
    if (ui_pack::HeightAvailable()) Toggle("Surface depth", s.pom, "Joints between bricks, paving stones, boards and roof tiles sink in as you look along them (parallax occlusion mapping).");
    Toggle("Suit damage", s.suit_damage, "Spider-Man's suit tears as he is hurt: holes, blood, cracked lenses. It mends as his health comes back.");
    if (ui_pack::Available()) Toggle("4K interface pictures", s.ui_4k, "Menus, fonts, icons and the mini-map from the upscaled pictures in assets/ui_4k.");
    if (films_hd::Available()) Toggle("HD films", s.films_hd, "The story's films from the upscaled ones in assets/films_hd. Counts from the next film on.");
}

void AudioPage() {
    Settings& s = Get();
    Header("Audio");
    Slider("Master volume", s.volume, 0, 100, 5, "All of the game's sound.");
    Toggle("Mute in background", s.mute_in_background, "The game goes quiet while another window is in front.");
    // in the game's menu they are lines of this page (src/retail/options_page.cpp)
    if (!g_in_game) Note(T("Sound and music levels are in the game's own options: Options in the pause menu."));
}

void ControlsPage() {
    Settings& s = Get();
    Header("Button pictures");
    Choice("Button pictures", {"Automatic", "Xbox", "PlayStation", "Keyboard and mouse"}, int(std::min<uint32_t>(s.button_pictures, 3)),
           "Automatic: those of the device used last. Pick PlayStation if Steam or DS4Windows shows your controller as an Xbox one.",
           [&s](int i) { s.button_pictures = uint32_t(i); });
    Header("Mouse");
    Toggle("Keyboard and mouse", s.keyboard_mouse, "The keyboard and mouse work as controller 1.");
    Slider("Mouse sensitivity", s.mouse_sensitivity, 10, 400, 10, "How fast the mouse turns the camera.");
    Toggle("Invert mouse horizontally", s.invert_mouse_x, nullptr);
    Toggle("Invert mouse vertically", s.invert_mouse_y, nullptr);
    Header("Key bindings");
    for (uint32_t i = 0; i < kKeyCount; i++) {
        bool clash = false;
        for (uint32_t j = 0; j < kKeyCount; j++) clash = clash || (j != i && s.keys.vk[i] && s.keys.vk[j] == s.keys.vk[i]);
        Item it{Item::kKey, Upper(T(kKeys[i].label)), Upper(KeyName(s.keys.vk[i]).c_str()),
                Upper(T(clash ? "This key is also bound to another action." : "Confirm, then press the new key or mouse button. Esc: cancel, Delete: unbind."))};
        if (s.keys.vk[i] == 0) it.value = "-";
        it.warn = clash;
        if (int(i) == g_capture) it.value = std::fmod(ImGui::GetTime(), 0.8) < 0.5 ? T("PRESS A KEY") : "";
        it.step = [i](int d) {
            if (d == 0) g_capture = int(i), g_capture_armed = false;
        };
        g_items.push_back(std::move(it));
    }
    Action("Default keys", "Every key goes back to its default.", [&s]() { s.keys = KeyBindings{}; });
}

void LanguagePage() {
    Settings& s = Get();
    Header("Game language");
    static const uint32_t kIds[] = {1, 3, 4, 5, 6, kTurkish};
    static const bool turkish = std::filesystem::exists(ExeDir() / "assets" / "texts_tr.tsv");
    std::vector<std::string> names = {"ENGLISH", "DEUTSCH", "FRANÇAIS", "ESPAÑOL", "ITALIANO"};  // upper case here: no Turkish İ in them
    if (turkish) names.push_back("Türkçe");
    uint32_t cur = s.language ? s.language : 1;
    int li = 0;
    for (int i = 0; i < int(names.size()); i++)
        if (kIds[i] == cur) li = i;
    Choice("Language", names, li, "The game's text and voices. Takes effect at the next start. Turkish: text only.", [&s](int i) {
        s.language = kIds[i];
        if (s.language == kTurkish) s.menu_language = 1;
    });
    static const bool words = std::filesystem::exists(ExeDir() / "assets" / "subtitles.tsv");
    if (words) Toggle("Subtitles", s.subtitles, "The words of what is said, in the game's language, in play, cut scenes and movies.");
    Note(T("A language that is not on the disc starts the game in English."));
    Header("Menu language");
    Choice("Menu language", {"English", "Türkçe"}, int(std::min<uint32_t>(s.menu_language, 1)), "The language of this settings menu.",
           [&s](int i) { s.menu_language = uint32_t(i); });
}

void GamePage() {
    Header("Game");
    for (const Option& o : kGame.options)
        if (o.label && o.flag) Toggle(o.label, *o.flag, o.help);
    Header("Settings");
    Action("Reset all to defaults", "Every setting in this menu goes back to its default.", []() {
        Settings fresh;
        Settings& s = Get();
        bool mode_changed = fresh.display_mode != s.display_mode || fresh.width != s.width || fresh.height != s.height;
        std::string ip = s.join_ip;
        fresh.rec_folder = s.rec_folder;
        s = fresh;
        s.join_ip = ip;
        if (mode_changed) ApplyDisplay();
    });
}

void VideoPage() {
    Settings& s = Get();
    const std::string key = KeyName(s.keys.vk[kKeyRecord]), mic_key = KeyName(s.keys.vk[kKeyMicrophone]);
    static char help[2][400];
    std::snprintf(help[0], sizeof help[0], T("The same as the key %s. Notices, menus and the red dot are never in the video."), key.c_str());
    std::snprintf(help[1], sizeof help[1], T("Your voice goes into the video as a sound track of its own, beside the game's. The key %s turns it on and off while you play."), mic_key.c_str());
    Header("Video recording");
    Action(recorder::Recording() ? "End recording" : "Start recording", help[0], [] { recorder::Toggle(); });
    g_items.back().value = Upper(key.c_str());
    static const char* kSay[] = {"Full HD, 30 pictures a second. Small files, light on the computer.", "Full HD, 60 pictures a second.",
                                 "As big as your screen, 60 pictures a second.",
                                 "As big as your screen, 60 pictures a second, the best your graphics card can make while you play. Large files."};
    const uint32_t q = std::min(s.rec_quality, 3u);
    Choice("Quality", {"Low system", "Middle system", "High system", "Best quality"}, int(q), kSay[q], [&s](int i) { s.rec_quality = uint32_t(i); });
    if (q >= recorder::kHigh)
        Choice("2x: bigger than the screen", {"OFF", "1.5x", "2x"}, int(std::min(s.rec_bigger, 2u)),
               "The game is drawn and recorded with more points than your screen has; you see it at the usual size. Heavy: if it is too much, 1.5x is lighter.",
               [&s](int i) { s.rec_bigger = uint32_t(i); });
    char line[200];
    const recorder::Size size = recorder::Output(q, s.rec_bigger);
    std::snprintf(line, sizeof line, T("Video: %u x %u, %u pictures a second"), size.w, size.h, size.fps);
    Note(line);
    const double mb = recorder::MegabytesAMinute(q, s.rec_bigger), left = recorder::MinutesLeft(q, s.rec_bigger);
    char each[32], room[48];
    std::snprintf(each, sizeof each, mb >= 1000 ? "%.1f GB" : "%.0f MB", mb >= 1000 ? mb / 1000 : mb);
    std::snprintf(room, sizeof room, T(left >= 180 ? "%d hours" : "%d minutes"), int(left >= 180 ? left / 60 : left));
    std::snprintf(line, sizeof line, T("About %s a minute, room for about %s on this disk"), each, room);
    Note(line);
    Header("Microphone");
    Toggle("Microphone", s.rec_mic, help[1], [&s] { if (recorder::Recording()) recorder::Microphone(s.rec_mic); });
    const std::vector<audio::microphone::Device> found = audio::microphone::Devices();
    auto brief = [](const std::string& n) {  // what fits on the line
        size_t at = 0, letters = 0;
        for (; at < n.size() && letters < 27; letters++)
            do at++;
            while (at < n.size() && (n[at] & 0xC0) == 0x80);
        return at < n.size() ? n.substr(0, at) + "..." : n;
    };
    std::vector<std::string> names{"Windows default"};
    int cur = 0;
    for (size_t i = 0; i < found.size(); i++) {
        names.push_back(brief(found[i].name));
        if (found[i].id == s.rec_mic_device) cur = int(i) + 1;
    }
    if (!cur && !s.rec_mic_device.empty()) names.push_back(brief(s.rec_mic_name) + " (" + T("unplugged") + ")"), cur = int(names.size()) - 1;
    Choice("Microphone in use", names, cur, "Which microphone. If it is unplugged, Windows' own choice stands in until it is back.", [&s, found](int i) {
        if (i > int(found.size())) return;  // the unplugged one: stays
        s.rec_mic_device = i ? found[size_t(i - 1)].id : "", s.rec_mic_name = i ? found[size_t(i - 1)].name : "";
    });
    Slider("Microphone loudness", s.rec_mic_volume, 0, 200, 10, "How loud your voice is in the video. 100 is as the microphone gives it.");
    Header("Folder");
    Action("Folder", "Where the videos go. Confirm opens Windows' own window to choose another folder.", [] { recorder::ChooseFolder(); });
    std::string at = recorder::Folder();
    for (char& c : at) if (c == '\\') c = '/';  // the game's letters have no backslash
    if (at.size() > 40) {
        size_t cut = at.size() - 37;
        while (cut < at.size() && (at[cut] & 0xC0) == 0x80) cut++;
        at = "..." + at.substr(cut);
    }
    g_items.back().value = at;
}

void BuildItems(double fps) {
    g_items.clear();
    switch (g_tab) {
        case kTabDisplay: DisplayPage(fps); break;
        case kTabGraphics: GraphicsPage(); break;
        case kTabAudio: AudioPage(); break;
        case kTabControls: ControlsPage(); break;
        case kTabLanguage: LanguagePage(); break;
        case kTabGame: GamePage(); break;
        case kTabVideo: VideoPage(); break;
    }
}

// agent mode: no real keys, only "set menukey VK"
bool KeyDown(int vk) {
    if (agent::On()) return vk == int(agent::Knob("menukey"));
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

// the capture: once every key is up, the next key or mouse button pressed is the binding; Esc (or B) cancels,
// Delete or Backspace unbinds
void Capture() {
    if (g_capture < 0) return;
    bool any = false;
    for (int vk = 1; vk < 255; vk++)
        if (vk != VK_F1 && vk != VK_F2 && vk != VK_F4 && KeyDown(vk)) any = true;
    if (!g_capture_armed) {
        g_capture_armed = !any && !(input::MenuButtons() & input::kMenuA);
        return;
    }
    if (input::MenuButtons() & input::kMenuB) {
        g_capture = -1;
        return;
    }
    for (int vk = 1; vk < 255; vk++) {
        if (vk == VK_F1 || vk == VK_F2 || vk == VK_F4 || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || !KeyDown(vk)) continue;
        if (vk == VK_ESCAPE) {
            g_swallow_esc = true;
        } else if (vk == VK_DELETE || vk == VK_BACK) {
            Get().keys.vk[g_capture] = 0;
            Changed();
        } else {
            Get().keys.vk[g_capture] = uint32_t(vk);
            Changed();
        }
        g_captured = GetTickCount64();
        g_capture = -1;
        return;
    }
}

// ---- input ----

struct Nav {
    int move = 0, adjust = 0, page = 0;
    bool confirm = false, back = false;
};

// the controllers' presses, with the d-pad repeating while held
Nav PadNav(bool fresh) {
    static uint32_t prev = 0;
    static double held_since[4] = {}, next_repeat[4] = {};
    uint32_t cur = input::MenuButtons();
    if (fresh) prev = cur;  // what opened the menu does nothing in it
    uint32_t down = cur & ~prev;
    prev = cur;
    Nav n;
    double t = ImGui::GetTime();
    for (int i = 0; i < 4; i++) {
        uint32_t bit = 1u << i;
        bool fire = false;
        if (down & bit) fire = true, held_since[i] = t, next_repeat[i] = t + 0.35;
        else if ((cur & bit) && t >= next_repeat[i]) fire = true, next_repeat[i] = t + 0.07;
        if (!fire) continue;
        if (i == 0) n.move -= 1;
        if (i == 1) n.move += 1;
        if (i == 2) n.adjust -= 1;
        if (i == 3) n.adjust += 1;
    }
    if (down & input::kMenuA) n.confirm = true;
    if (down & (input::kMenuB | input::kMenuStart)) n.back = true;
    if (down & (input::kMenuLT | input::kMenuWhite)) n.page -= 1;
    if (down & (input::kMenuRT | input::kMenuBlack)) n.page += 1;
    return n;
}

void KeyNav(Nav& n) {
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) n.move -= 1;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) n.move += 1;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true)) n.adjust -= 1;
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) n.adjust += 1;
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true)) n.move -= 8;
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true)) n.move += 8;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Space, false))
        n.confirm = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) n.page += ImGui::GetIO().KeyShift ? -1 : 1;
    if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) n.page -= 1;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false)) n.page += 1;
    if (!g_swallow_esc && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) n.back = true;
}

void MoveSel(int d) {
    int n = int(g_items.size());
    if (n == 0) return;
    int step = d < 0 ? -1 : 1;
    for (int k = 0; k < std::abs(d); k++) {
        int s = g_sel;
        do s += step;
        while (s >= 0 && s < n && !g_items[size_t(s)].Selectable());
        if (s < 0 || s >= n) break;
        g_sel = s;
    }
}

void FirstSel() {
    g_sel = 0;
    g_scroll = 0;
    while (g_sel < int(g_items.size()) && !g_items[size_t(g_sel)].Selectable()) g_sel++;
}

void TurnPage(int d, double fps) {
    g_tab = (g_tab + d + kTabCount) % kTabCount;
    BuildItems(fps);
    FirstSel();
}

}  // namespace

namespace {
bool Shown() { return g_open.load() || (agent::On() && agent::Knob("menu") > 0); }
}
bool MenuOpen() { return Shown() || g_grab.load() || photo::On(); }
bool SettingsOpen() { return Shown(); }
bool KeyAwaited() { return g_capture >= 0 || GetTickCount64() - g_captured < 700; }

// ---- the pages inside the game's own menu ----

bool GamePages() { return !(agent::On() && agent::Knob("oldoptions") > 0); }

std::string MenuText(const char* english) { return Upper(T(english)); }

std::vector<PageLine> GamePageLines(int page, bool options) {
    std::lock_guard lock(g_lock);
    const int tab = std::exchange(g_tab, page);
    g_in_game = options;
    BuildItems(g_fps);
    g_in_game = false;
    g_tab = tab;
    std::vector<PageLine> out;
    for (const Item& it : g_items) out.push_back({PageLine::Kind(it.kind), it.label, it.value, it.help, it.fill, it.warn});
    return out;
}

void GamePageStep(int page, int line, int d) {
    std::lock_guard lock(g_lock);
    GamePageLines(page, false);
    if (line < 0 || line >= int(g_items.size()) || !g_items[size_t(line)].step) return;
    const Item it = g_items[size_t(line)];  // a step may build the items again
    it.step(it.kind == Item::kKey ? 0 : d);
    if (g_capture >= 0) g_grab = true;
}

void GamePageTick() {
    if (!g_grab) return;
    std::lock_guard lock(g_lock);
    if (g_capture >= 0) {
        Capture();
        g_swallow_esc = false;  // held keys stay off below
        return;
    }
    for (int vk = 1; vk < 255; vk++)
        if (KeyDown(vk)) return;
    if (!input::MenuButtons()) g_grab = false;
}

void GamePageLeave() {
    std::lock_guard lock(g_lock);
    if (g_grab.exchange(false)) g_capture = -1;
}

void ToggleMenu() {
    bool open = !g_open.load();
    g_open = open;
    LOGI("menu: settings %s", open ? "opened" : "closed");
}

void StepPerformanceDisplay() {
    std::lock_guard lock(g_lock);
    Get().performance_display = (Get().performance_display + 1) % 3;
    Changed();
}

void SetupMenuFonts() {
    ImGuiIO& io = ImGui::GetIO();
    // the first font is ImGui's default for every other overlay
    float px = std::clamp(float(Desktop().height) / 45.0f, 16.0f, 48.0f);
    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x0100, 0x017F, 0x2000, 0x206F, 0};  // Latin, Turkish, punctuation
    wchar_t dir[MAX_PATH];
    GetWindowsDirectoryW(dir, MAX_PATH);
    char fonts[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, dir, -1, fonts, sizeof fonts, nullptr, nullptr);
    std::string base = std::string(fonts) + "\\Fonts\\";
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    g_system = io.Fonts->AddFontFromFileTTF((base + "segoeui.ttf").c_str(), px, &cfg, ranges);
    if (!g_system) {
        cfg.SizePixels = px;
        g_system = io.Fonts->AddFontDefault(&cfg);
    }
    ImFont* heading = io.Fonts->AddFontFromFileTTF((base + "seguisb.ttf").c_str(), px * 1.25f, &cfg, ranges);
    // the story moments' words: large, letters and digits only
    static const ImWchar words[] = {0x0020, 0x005A, 0x00D6, 0x00D6, 0};
    moments::SetFont(io.Fonts->AddFontFromFileTTF((base + "segoeuisl.ttf").c_str(), px * 2.8f, &cfg, words));
    g_text = {g_system, px * 0.9f, false};
    g_title = {heading ? heading : g_system, px * 1.2f, false};
    g_have_skin = kGame.menu_skin && kGame.menu_skin(g_skin);
    if (g_have_skin) {
        g_text = {AddBitmapFont(g_skin.text, true), float(g_skin.text.cell / g_skin.text.fine), true};
        g_title = {AddBitmapFont(g_skin.title, true), float(g_skin.title.cell / g_skin.title.fine), true};
        if (!g_skin.buttons.glyphs.empty())
            g_buttons = {AddBitmapFont(g_skin.buttons, false), float(g_skin.buttons.cell / g_skin.buttons.fine), true};
        if (g_skin.text.fine > 1) io.Fonts->TexDesiredWidth = 4096;
        io.Fonts->Build();
        FillGlyphs();
        g_skin = MenuSkin{.a = g_skin.a, .b = g_skin.b, .x = g_skin.x, .y = g_skin.y, .updown = g_skin.updown,
                          .leftright = g_skin.leftright, .start = g_skin.start, .back = g_skin.back,
                          .lt = g_skin.lt, .rt = g_skin.rt};  // the pixels are in ImGui's atlas now
    } else {
        // the system font at the game's sizes: 24 grid lines a row
        g_text.cell = 22;
        g_title.cell = 30;
    }
}

void DrawMenu(double fps) {
    std::lock_guard lock(g_lock);
    g_fps = fps;
    if (!Shown()) {
        // written once the menu closes, or a moment after the last change in the game's own menu
        if (g_dirty && (g_was_open || ImGui::GetTime() - g_changed > 1)) Save(), g_dirty = false;
        if (!g_grab) g_capture = -1;
        g_was_open = false;
        return;
    }
    bool fresh = !g_was_open;
    g_was_open = true;
    g_grab = false;
    ImGuiIO& io = ImGui::GetIO();
    io.MouseDrawCursor = false;
    if (fresh) g_clicks_off = true, g_opened_at = ImGui::GetTime();
    if (g_clicks_off && ImGui::GetTime() - g_opened_at > 0.35 && !io.MouseDown[0] && !io.MouseDown[1] && !io.MouseDown[2])
        g_clicks_off = false;
    if (agent::On()) {  // agent mode: "set menutab N" shows that page, "set menurow N" picks its Nth line
        double t = agent::Knob("menutab");
        if (t > 0 && g_tab != std::clamp(int(t) - 1, 0, kTabCount - 1)) {
            g_tab = std::clamp(int(t) - 1, 0, kTabCount - 1);
            fresh = true;
        }
    }
    Capture();
    BuildItems(fps);
    if (fresh) FirstSel();
    if (agent::On() && agent::Knob("menurow") > 0) g_sel = std::clamp(int(agent::Knob("menurow")) - 1, 0, int(g_items.size()) - 1);
    g_sel = std::clamp(g_sel, 0, std::max(0, int(g_items.size()) - 1));

    // input
    Nav nav = PadNav(fresh);
    if (g_capture < 0) KeyNav(nav);
    if (g_swallow_esc && !KeyDown(VK_ESCAPE)) g_swallow_esc = false;
    if (g_capture >= 0) nav = Nav{};
    if (nav.back) {
        ToggleMenu();
        return;
    }
    if (nav.page) TurnPage(nav.page, fps);
    if (nav.move) MoveSel(nav.move);
    if (!g_items.empty()) {
        Item& it = g_items[size_t(g_sel)];
        if (nav.adjust && it.step && (it.kind == Item::kChoice || it.kind == Item::kSlider || it.kind == Item::kToggle))
            it.step(nav.adjust);
        if (nav.confirm && it.step) it.step(0);
        if (nav.adjust || nav.confirm) BuildItems(fps);
    }

    // layout, on the game's 480-line grid
    g_u = io.DisplaySize.y / 480.0f;
    float grid_w = io.DisplaySize.x / g_u;
    g_cx = grid_w * 0.5f;
    g_dl = ImGui::GetForegroundDrawList();
    const float half = std::min(300.0f, grid_w * 0.5f - 24);
    const float x0 = g_cx - half, x1 = g_cx + half, y0 = 62, y1 = 414;
    const float row_h = 23, rows_top = y0 + 48, rows_bottom = y1 - 56;
    const int visible = int((rows_bottom - rows_top) / row_h);
    ImVec2 mouse(io.MousePos.x / g_u, io.MousePos.y / g_u);
    bool mouse_moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    auto hit = [&](float ax, float ay, float bx, float by) {
        return mouse.x >= ax && mouse.x < bx && mouse.y >= ay && mouse.y < by;
    };

    // the game dims behind the menu
    g_dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 150));
    Panel(x0, y0, x1, y1);

    // the heading on a red banner over the panel's top left, as the game's pages have
    std::string title = Upper(T("Settings"));
    float tw = TextWidth(g_title, 1.0f, title);
    Bar(x0 - 26, y0 - 40, x0 + tw + 30, y0 - 6, 10, IM_COL32(126, 16, 30, 255), 2.5f);
    Text(g_title, 1.0f, x0 - 4, y0 - 23 - g_title.cell * 0.5f, title, kOrangeTop, kOrangeBottom);

    // page names
    float tx = x0 + 14;
    const float tab_s = 0.78f, ty0 = y0 + 12, ty1 = y0 + 34;
    if (PadPictures() && g_skin.lt) tx += Button(tx - 4, (ty0 + ty1) * 0.5f, g_skin.lt, "");
    for (int i = 0; i < kTabCount; i++) {
        std::string name = Upper(T(kTabNames[i]));
        float w = TextWidth(g_text, tab_s, name) + 22;
        bool sel = i == g_tab;
        Bar(tx, ty0, tx + w, ty1, 5, sel ? IM_COL32(200, 30, 36, 255) : IM_COL32(64, 14, 26, 225), 2);
        Text(g_text, tab_s, tx + 12, (ty0 + ty1) * 0.5f - g_text.cell * tab_s * 0.5f, name, sel ? kYellowTop : kOrangeTop,
             sel ? kYellowBottom : kOrangeBottom);
        if (hit(tx, ty0, tx + w, ty1) && Clicked(0) && g_capture < 0 && i != g_tab) TurnPage(i - g_tab, fps);
        tx += w + 4;
    }
    if (PadPictures() && g_skin.rt) Button(tx + 2, (ty0 + ty1) * 0.5f, g_skin.rt, "");

    // rows, scrolled to keep the chosen one in view
    if (g_sel < g_scroll + 1) g_scroll = std::max(0, g_sel - 1);
    if (g_sel >= g_scroll + visible - 1) g_scroll = g_sel - visible + 2;
    if (hit(x0, rows_top, x1, rows_bottom) && io.MouseWheel != 0) g_scroll -= int(io.MouseWheel * 2);
    g_scroll = std::clamp(g_scroll, 0, std::max(0, int(g_items.size()) - visible));
    const float lx = x0 + 22, rx = x1 - 18;
    g_dl->PushClipRect(P(x0 - 10, rows_top - 2), P(x1 + 30, rows_bottom + 2), true);
    for (int i = g_scroll; i < int(g_items.size()) && i < g_scroll + visible; i++) {
        Item& it = g_items[size_t(i)];
        float ry = rows_top + float(i - g_scroll) * row_h, mid = ry + row_h * 0.5f;
        bool sel = i == g_sel;
        if (it.kind == Item::kHeader) {
            Bar(x0 + 8, ry + 3, x1 - 8, ry + row_h - 2, 6, IM_COL32(112, 18, 26, 240), 2);
            Text(g_text, 0.72f, lx, mid - g_text.cell * 0.72f * 0.5f, it.label, kCream, kCream);
            continue;
        }
        if (it.kind == Item::kNote) {
            Text(g_text, 0.62f, lx, mid - g_text.cell * 0.62f * 0.5f, it.label, kCream, kCream);
            continue;
        }
        if (sel) Bar(x0 - 6, ry + 1, x1 + 22, ry + row_h - 1, 7, IM_COL32(196, 28, 34, 255), 2);
        ImU32 top = sel ? kYellowTop : kOrangeTop, bottom = sel ? kYellowBottom : kOrangeBottom;
        const float s = 0.86f, ty = mid - g_text.cell * s * 0.5f;
        Text(g_text, s, lx, ty, it.label, top, bottom);
        float bar_x0 = rx - 210, bar_x1 = rx - 52;
        if (it.kind == Item::kSlider) {
            const int n = 16;
            float seg = (bar_x1 - bar_x0) / n;
            int filled = int(std::lround(it.fill * n));
            for (int k = 0; k < n; k++) {
                float a = bar_x0 + k * seg;
                Bar(a, mid - 6, a + seg - 2.5f, mid + 6, 4,
                    k < filled ? (sel ? IM_COL32(255, 236, 96, 255) : IM_COL32(246, 206, 48, 255)) : IM_COL32(48, 22, 30, 210),
                    1.5f);
            }
            TextRight(g_text, 0.72f, rx, mid - g_text.cell * 0.72f * 0.5f, it.value, top, bottom);
        } else if (!it.value.empty() || it.kind == Item::kKey) {
            ImU32 vt = it.warn ? kWarn : top, vb = it.warn ? kWarn : bottom;
            float vw = TextWidth(g_text, s, it.value);
            float vx = rx - vw - (it.kind == Item::kChoice && sel ? 14 : 0);
            Text(g_text, s, vx, ty, it.value, vt, vb);
            if (it.kind == Item::kChoice && sel) {
                Triangle(vx - 10, mid, 9, false, kYellowBottom);
                Triangle(rx - 4, mid, 9, true, kYellowBottom);
            }
        }
        // the mouse
        if (g_capture < 0 && hit(x0, ry, x1, ry + row_h)) {
            if (mouse_moved) g_sel = i;
            if (Clicked(0) && it.step) {
                g_sel = i;
                if (it.kind == Item::kSlider && it.set && mouse.x >= bar_x0 - 6) it.set((mouse.x - bar_x0) / (bar_x1 - bar_x0));
                else if (it.kind == Item::kChoice && mouse.x < rx - 60) it.step(-1);
                else it.step(it.kind == Item::kChoice ? 1 : 0);
            }
            if (Clicked(1) && it.step && it.kind == Item::kChoice) it.step(-1);
            if (it.kind == Item::kSlider && it.set && Dragging(0) && mouse.x >= bar_x0 - 6)
                it.set((mouse.x - bar_x0) / (bar_x1 - bar_x0));
        }
    }
    g_dl->PopClipRect();
    if (g_scroll > 0) {
        float yt = rows_top - 3;
        g_dl->AddTriangleFilled(P(x1 - 16, yt + 3), P(x1 - 4, yt + 3), P(x1 - 10, yt - 4), kCream);
    }
    if (g_scroll + visible < int(g_items.size())) {
        float yb = rows_bottom + 3;
        g_dl->AddTriangleFilled(P(x1 - 16, yb - 3), P(x1 - 4, yb - 3), P(x1 - 10, yb + 4), kCream);
    }

    // what the chosen line does
    g_dl->AddLine(P(x0 + 12, y1 - 50), P(x1 - 12, y1 - 50), IM_COL32(255, 255, 255, 90), 1.0f * g_u);
    if (!g_items.empty() && !g_items[size_t(g_sel)].help.empty())
        Text(g_text, 0.6f, x0 + 18, y1 - 45, g_items[size_t(g_sel)].help, kCream, kCream, x1 - x0 - 36);

    // the prompt bar
    const float py0 = y1 + 10, py1 = y1 + 34, pm = (py0 + py1) * 0.5f;
    Bar(x0 - 14, py0, x1 + 14, py1, 6, IM_COL32(150, 20, 28, 245), 2);
    float px = x0 + 4;
    auto prompt = [&](uint32_t picture, const char* key, const char* label, std::function<void()> click) {
        float start = px;
        px += Button(px, pm, picture, key);
        std::string l = Upper(T(label));
        Text(g_text, 0.66f, px, pm - g_text.cell * 0.66f * 0.5f, l, kCream, kCream);
        px += TextWidth(g_text, 0.66f, l) + 16;
        if (click && hit(start, py0, px, py1) && Clicked(0)) click();
    };
    const Item* cur = g_items.empty() ? nullptr : &g_items[size_t(g_sel)];
    if (g_capture >= 0) {
        prompt(0, "ESC", "Cancel", [] { g_capture = -1; });
        prompt(0, "DEL", "Unbind", nullptr);
    } else {
        prompt(g_skin.updown, "^v", "Select", nullptr);
        if (cur && (cur->kind == Item::kChoice || cur->kind == Item::kSlider || cur->kind == Item::kToggle))
            prompt(g_skin.leftright, "<>", "Adjust", nullptr);
        if (cur && cur->kind != Item::kSlider) prompt(g_skin.a, "ENTER", cur->kind == Item::kKey ? "Change" : "Confirm", nullptr);
        prompt(g_skin.lt ? g_skin.lt : 0, "TAB", "Page", [fps] { TurnPage(1, fps); });
        prompt(g_skin.b, "ESC", "Close", [] { ToggleMenu(); });
    }
}

}  // namespace app
