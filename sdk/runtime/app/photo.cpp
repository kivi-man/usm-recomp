// usm-recomp: the photo mode, reached from the pause menu's PHOTO MODE line (src/retail/options_page.cpp). The game
// stays paused; src/retail/photo_mode.cpp moves its camera by what is read here, gpu/d3d12.cpp (Photo) puts the depth
// of field, colours, filter and frame on the finished picture, and this draws the panel, reads the controls and
// writes the photos: photos/*.png beside the exe.
//
// Controller: left stick moves, right stick looks, LT/RT down and up, d-pad picks and changes a line, LB/RB turn the
// page, A steps the line, X takes the photo, Y hides the panel, left stick click puts the camera back, B leaves.
// Keyboard: WASD, Space and C up and down, Shift fast, Q/E tilt, arrows, Tab, F photo, H panel, R camera, Esc leaves.
// Mouse: a button held outside the panel looks around, the wheel there zooms; on the panel it points, clicks, drags.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <mutex>
#include <thread>

#include "app/app.h"
#include "app/menu_look.h"
#include "app/photo.h"
#include "core/agent.h"
#include "core/input.h"
#include "core/log.h"

namespace app::photo {

namespace {

using namespace look;

std::atomic<bool> g_on{false};
std::mutex g_lock;  // everything below, but the panel's own state

struct Tools {
    float fov = 90, roll = 0, speed = 4;
    int focus = 0;  // 0 off, 1 the hero, 2 the middle, 3 by hand
    float distance = 5, blur = 35;
    float exposure = 0, contrast = 0, highlights = 0, shadows = 0, saturation = 0, warm = 0, tint = 0;
    float bloom = 0, sharpen = 0, vignette = 0, grain = 0, fringe = 0;
    int filter = 0;
    float amount = 100;
    int ratio = 0, border = 0, grid = 0;
    int time = 0, hero = 1, people = 1;
};
Tools g_t;
int g_size = 1;  // the photo's size: the window's, 4K, 8K
float g_fov = 90;
Motion g_motion;                // the mouse's part, gathered
float g_axes[5] = {};           // held: right, up, ahead, yaw, pitch
bool g_fast = false;
float g_near = 0.1f, g_far = 1000, g_hero = 5;

// a photo under way
int g_taking = 0;               // frames so far, 0 none
uint32_t g_want_w = 0, g_want_h = 0;
double g_flash = -10, g_said_at = -10;
std::string g_said;
std::atomic<int> g_saving{0};

constexpr float kRatios[] = {0, 21.0f / 9, 4.0f / 3, 1, 4.0f / 5, 9.0f / 16};

// the panel
bool g_hidden = false, g_fresh = false;
int g_page = 0, g_row = 0;
bool g_look_drag = false, g_bar_drag = false;

struct Item {
    std::string label, value;
    float fill = -1;                 // a slider's place
    std::function<void(int, float)> step;  // -1 / +1 by how much (held keys go faster), 0 the A button
    std::function<void(float)> set;  // a slider clicked at a place
};
std::vector<Item> g_items;

std::string Say(const char* f, float v) {
    char b[48];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

void Slider(const char* label, float& v, float lo, float hi, float step, const char* f, float curve = 1) {
    Item it{Upper(T(label)), Say(f, v), std::pow((v - lo) / (hi - lo), 1 / curve)};
    it.step = [&v, lo, hi, step, curve](int d, float times) {
        // with a curve the steps grow with the value
        const float by = curve > 1 ? std::max(step, (v - lo) * 0.06f) : step;
        if (d) v = std::clamp(v + float(d) * by * times, lo, hi);
    };
    it.set = [&v, lo, hi, step, curve](float t) {
        const float x = lo + (hi - lo) * std::pow(std::clamp(t, 0.0f, 1.0f), curve);
        v = std::clamp(lo + std::round((x - lo) / step) * step, lo, hi);
    };
    g_items.push_back(std::move(it));
}

void Choice(const char* label, int& v, std::initializer_list<const char*> names) {
    Item it{Upper(T(label)), Upper(T(names.begin()[size_t(v)]))};
    const int n = int(names.size());
    it.step = [&v, n](int d, float) { v = (v + (d ? d : 1) + n) % n; };
    g_items.push_back(std::move(it));
}

void Action(const char* label, std::function<void()> run) {
    Item it{Upper(T(label))};
    it.step = [run](int d, float) { if (!d) run(); };
    g_items.push_back(std::move(it));
}

void Take() {
    if (g_taking) return;
    const Mode o = Output();
    g_want_h = g_size == 2 ? 4320 : g_size == 1 ? 2160 : o.height;
    g_want_w = uint32_t(std::lround(float(g_want_h) * (Widescreen() ? 16.0f / 9 : 4.0f / 3))) & ~1u;
    g_taking = 1;
}

void ResetCamera() {
    g_t.fov = g_fov, g_t.roll = 0;
    g_motion = {};
    g_motion.reset = true;
}

void ResetAll() {
    const float fov = g_t.fov, roll = g_t.roll, speed = g_t.speed;
    g_t = {};
    g_t.fov = fov, g_t.roll = roll, g_t.speed = speed;
}

const char* const kPageNames[] = {"Camera", "Focus", "Light", "Colour", "Filter", "Frame", "Scene"};
constexpr int kPages = int(std::size(kPageNames));

void Build() {
    g_items.clear();
    Tools& t = g_t;
    switch (g_page) {
        case 0:
            Slider("Field of view", t.fov, 15, 130, 1, "%.0f°");
            Slider("Tilt", t.roll, -180, 180, 1, "%.0f°");
            Slider("Camera speed", t.speed, 0.5f, 25, 0.5f, "%.1f", 2);
            Action("Camera back to its start", ResetCamera);
            break;
        case 1:
            Choice("Depth of field", t.focus, {"OFF", "On Spider-Man", "On the middle", "By hand"});
            Slider("Focus distance", t.distance, 0.3f, 300, 0.1f, "%.1f m", 3);
            // moved, it is the one that counts
            g_items.back().step = [&t, f = g_items.back().step](int d, float n) { f(d, n); if (d) t.focus = 3; };
            g_items.back().set = [&t, f = g_items.back().set](float at) { f(at), t.focus = 3; };
            Slider("Blur", t.blur, 0, 100, 1, "%.0f");
            break;
        case 2:
            Slider("Exposure", t.exposure, -100, 100, 1, "%.0f");
            Slider("Contrast", t.contrast, -100, 100, 1, "%.0f");
            Slider("Highlights", t.highlights, -100, 100, 1, "%.0f");
            Slider("Shadows", t.shadows, -100, 100, 1, "%.0f");
            Slider("Bloom", t.bloom, 0, 100, 1, "%.0f");
            Slider("Vignette", t.vignette, 0, 100, 1, "%.0f");
            break;
        case 3:
            Slider("Saturation", t.saturation, -100, 100, 1, "%.0f");
            Slider("Temperature", t.warm, -100, 100, 1, "%.0f");
            Slider("Tint", t.tint, -100, 100, 1, "%.0f");
            Slider("Sharpness", t.sharpen, 0, 100, 1, "%.0f");
            Slider("Film grain", t.grain, 0, 100, 1, "%.0f");
            Slider("Colour fringes", t.fringe, 0, 100, 1, "%.0f");
            break;
        case 4:
            Choice("Filter", t.filter, {"None", "Black and white", "Noir", "Sepia", "Old film", "Golden hour", "Cold night", "Cinema",
                                        "Comic book", "Pencil", "Symbiote"});
            Slider("Filter strength", t.amount, 0, 100, 1, "%.0f");
            break;
        case 5:
            Choice("Picture shape", t.ratio, {"Whole screen", "21:9", "4:3", "1:1", "4:5", "9:16"});
            Choice("Border", t.border, {"None", "Thin white", "Thin black", "Comic panel", "Instant photo", "Film strip"});
            Choice("Guide lines", t.grid, {"OFF", "Thirds", "Cross", "Golden ratio"});
            Choice("Photo size", g_size, {"As the screen", "4K", "8K"});
            break;
        default:
            Choice("Time of day", t.time, {"As it is", "Day", "Night", "Rainy night", "Sunset"});
            Choice("Spider-Man", t.hero, {"Hidden", "Shown"});
            Choice("People", t.people, {"Hidden", "Shown"});
            Action("Every tool back to its start", ResetAll);
    }
}

// the picture's place in the window, as the renderer's BlitFrame puts it, and the photo's inside it
struct Box {
    float x0, y0, x1, y1;
};
Box Picture() {
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float aspect = Widescreen() ? 16.0f / 9 : 4.0f / 3, w = std::min(d.x, d.y * aspect), h = w / aspect;
    return {(d.x - w) / 2, (d.y - h) / 2, (d.x + w) / 2, (d.y + h) / 2};
}
void Crop(float aspect, float c[4]) {
    c[0] = c[1] = 0, c[2] = c[3] = 1;
    const float r = kRatios[g_t.ratio];
    if (r <= 0) return;
    if (r >= aspect) c[1] = 0.5f - aspect / r / 2, c[3] = 1 - c[1];
    else c[0] = 0.5f - r / aspect / 2, c[2] = 1 - c[0];
}

// ---- the controls ----

struct Nav {
    int move = 0, step = 0, page = 0;
    float times = 1;
    bool confirm = false, back = false, take = false, hide = false, reset = false;
};

// presses of the pad and the arrow keys; held they repeat, a slider faster and faster
Nav Read(const input::Free& pad) {
    static uint32_t was = 0;
    static double since[4] = {}, next[4] = {};
    uint32_t now = pad.buttons;
    const ImGuiKey keys[] = {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow};
    for (int i = 0; i < 4; i++)
        if (ImGui::IsKeyDown(keys[i])) now |= 1u << i;
    if (g_fresh) was = now;
    const uint32_t down = now & ~was;
    was = now;
    Nav n;
    const double t = ImGui::GetTime();
    for (int i = 0; i < 4; i++) {
        bool fire = false;
        if (down >> i & 1) fire = true, since[i] = t, next[i] = t + 0.35;
        else if ((now >> i & 1) && t >= next[i]) fire = true, next[i] = t + (i < 2 ? 0.1 : 0.04);
        if (!fire) continue;
        (i < 2 ? n.move : n.step) += i & 1 ? 1 : -1;
        if (i > 1) n.times = t - since[i] > 1.2 ? 4.0f : t - since[i] > 0.6 ? 2.0f : 1.0f;
    }
    auto key = [](ImGuiKey k) { return !g_fresh && ImGui::IsKeyPressed(k, false); };
    n.confirm = down & input::kMenuA || key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter);
    n.back = down & (input::kMenuB | input::kMenuStart) || key(ImGuiKey_Escape);
    n.take = down & input::kMenuX || key(ImGuiKey_F);
    n.hide = down & input::kMenuY || key(ImGuiKey_H);
    n.reset = down & input::kMenuLThumb || key(ImGuiKey_R);
    if (down & input::kMenuWhite) n.page--;
    if (down & input::kMenuBlack) n.page++;
    if (key(ImGuiKey_Tab)) n.page += ImGui::GetIO().KeyShift ? -1 : 1;
    return n;
}

void Axes(const input::Free& pad, float dt) {
    auto held = [](ImGuiKey a, ImGuiKey b) { return float(ImGui::IsKeyDown(a)) - float(ImGui::IsKeyDown(b)); };
    auto one = [](float v) { return std::clamp(v, -1.0f, 1.0f); };
    auto soft = [](float v) { return v * std::fabs(v); };
    g_axes[0] = one(soft(pad.lx) + held(ImGuiKey_D, ImGuiKey_A));
    g_axes[1] = one(soft(pad.rt) - soft(pad.lt) + held(ImGuiKey_Space, ImGuiKey_C));
    g_axes[2] = one(soft(pad.ly) + held(ImGuiKey_W, ImGuiKey_S));
    g_axes[3] = soft(pad.rx), g_axes[4] = soft(pad.ry);
    g_fast = ImGui::GetIO().KeyShift;
    if (const float tilt = held(ImGuiKey_E, ImGuiKey_Q)) g_t.roll = std::remainder(g_t.roll + tilt * 45 * dt, 360.0f);
}

void Lines(const Box& b) {  // the guide lines, on the screen only
    if (!g_t.grid) return;
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    auto line = [&](ImVec2 a, ImVec2 e) {
        d->AddLine(ImVec2(a.x + 1, a.y + 1), ImVec2(e.x + 1, e.y + 1), IM_COL32(0, 0, 0, 90), 1.5f);
        d->AddLine(a, e, IM_COL32(255, 255, 255, 130), 1.5f);
    };
    std::vector<float> at;
    if (g_t.grid == 1) at = {1 / 3.0f, 2 / 3.0f};
    else if (g_t.grid == 2) at = {0.5f};
    else at = {0.382f, 0.618f};
    for (float t : at) {
        const float x = b.x0 + (b.x1 - b.x0) * t, y = b.y0 + (b.y1 - b.y0) * t;
        line({x, b.y0}, {x, b.y1});
        line({b.x0, y}, {b.x1, y});
    }
}

void Write(std::vector<uint8_t> px, uint32_t w, uint32_t h) {
    namespace fs = std::filesystem;
    using Microsoft::WRL::ComPtr;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const fs::path dir = ExeDir() / "photos";
    std::error_code ec;
    fs::create_directories(dir, ec);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf(name, 64, L"%04d-%02d-%02d %02d-%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    fs::path path = dir / (std::wstring(name) + L".png");
    for (int i = 2; fs::exists(path, ec); i++) path = dir / (std::wstring(name) + L" " + std::to_wstring(i) + L".png");
    // the picture's alpha means nothing: 24 bits
    for (size_t i = 0, n = size_t(w) * h; i < n; i++) std::memmove(&px[i * 3], &px[i * 4], 3);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        ComPtr<IPropertyBag2> props;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
        ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
             SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
             SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
             SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&frame, &props)) &&
             SUCCEEDED(frame->Initialize(props.Get())) && SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
             fmt == GUID_WICPixelFormat24bppBGR && SUCCEEDED(frame->WritePixels(h, w * 3, w * 3 * h, px.data())) &&
             SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    }
    CoUninitialize();
    const std::string file = path.filename().string();
    if (ok) LOGI("photo: %s saved, %ux%u", file.c_str(), w, h);
    else LOGE("photo: %s could not be written", file.c_str());
    agent::Out("photo %s %ux%u %s", file.c_str(), w, h, ok ? "saved" : "FAILED");
    std::lock_guard lock(g_lock);
    g_said = ok ? T("Saved: photos/") + file : T("The photo could not be written");
    g_said_at = -1;  // from the next frame on
    g_saving--;
}

}  // namespace

bool On() { return g_on.load(); }

void Enter(float fov) {
    std::lock_guard lock(g_lock);
    g_t = {};
    g_fov = g_t.fov = fov;
    g_motion = {};
    std::fill(std::begin(g_axes), std::end(g_axes), 0.0f);
    g_hidden = false, g_fresh = true;
    g_page = g_row = 0;
    g_taking = 0;
    g_on = true;
    LOGI("photo: mode opened");
}

void Leave() {
    std::lock_guard lock(g_lock);
    g_on = false;
    g_taking = 0;
}

Motion TakeMotion(float s) {
    std::lock_guard lock(g_lock);
    Motion m = g_motion;
    g_motion = {};
    if (SettingsOpen()) return {};
    const float k = g_t.speed * (g_fast ? 4.0f : 1.0f) * s, turn = 2.2f * s * std::clamp(g_t.fov / 90, 0.25f, 1.0f);
    m.right = g_axes[0] * k, m.up = g_axes[1] * k, m.ahead = g_axes[2] * k;
    m.yaw += g_axes[3] * turn, m.pitch += g_axes[4] * turn;
    return m;
}

Scene GetScene() {
    std::lock_guard lock(g_lock);
    return {g_t.fov, g_t.roll, g_t.time, g_t.hero != 0, g_t.people != 0};
}

void SetHero(float ahead) {
    std::lock_guard lock(g_lock);
    g_hero = ahead;
}

void SetPlanes(float near_plane, float far_plane) {
    std::lock_guard lock(g_lock);
    g_near = near_plane, g_far = far_plane;
}

Look GetLook(float aspect) {
    std::lock_guard lock(g_lock);
    const Tools& t = g_t;
    Look k;
    k.aspect = aspect;
    k.near_plane = g_near, k.far_plane = g_far;
    k.focus = std::max(0.2f, t.focus == 1 ? g_hero : t.distance);
    k.centre = t.focus == 2;
    k.blur = t.focus ? t.blur / 100 * 0.035f : 0;
    k.exposure = std::exp2(t.exposure / 50), k.contrast = 1 + t.contrast / 100 * (t.contrast > 0 ? 0.8f : 0.6f), k.saturation = 1 + t.saturation / 100;
    k.warm = t.warm / 100, k.tint = t.tint / 100, k.highlights = t.highlights / 100, k.shadows = t.shadows / 100;
    k.bloom = t.bloom / 100, k.vignette = t.vignette / 100, k.grain = t.grain / 100, k.sharpen = t.sharpen / 100;
    k.fringe = t.fringe / 100, k.filter = float(t.filter), k.amount = t.amount / 100, k.border = float(t.border);
    if (agent::On() && agent::Knob("photodepth") > 0) k.border = 99;
    Crop(aspect, k.crop);
    return k;
}

bool Plain(const Look& k) {
    return k.blur <= 0 && k.exposure == 1 && k.contrast == 1 && k.saturation == 1 && !k.warm && !k.tint && !k.highlights && !k.shadows &&
           !k.bloom && !k.vignette && !k.grain && !k.sharpen && !k.fringe && !k.filter && !k.border && k.crop[0] == 0 && k.crop[1] == 0;
}

// the game draws 640x480 stretched to the picture's width: enough of it for the photo's width, half as much again
// where that fits, which smooths the edges
float Scale() {
    std::lock_guard lock(g_lock);
    if (!g_on || !g_taking) return 0;
    const float fit = float(g_want_w) / 640;
    return fit * (g_want_w <= 1920 ? 2.0f : g_want_w <= 3840 ? 1.5f : 1.0f);
}

bool Capture(uint32_t& w, uint32_t& h) {
    std::lock_guard lock(g_lock);
    if (!g_on || !g_taking) return false;
    // the first frames at the new size: targets the game draws only now and then have to be drawn again
    if (++g_taking < 8) return false;
    w = g_want_w, h = g_want_h;
    return true;
}

void Save(std::vector<uint8_t> px, uint32_t w, uint32_t h) {
    std::lock_guard lock(g_lock);
    g_taking = 0;
    if (px.empty()) {
        g_said = T("The photo could not be written"), g_said_at = -1;
        return;
    }
    g_flash = -1;
    g_saving++;
    std::thread(Write, std::move(px), w, h).detach();
}

void Draw() {
    if (!g_on) return;
    std::unique_lock lock(g_lock);
    ImGuiIO& io = ImGui::GetIO();
    const double t = ImGui::GetTime();
    g_u = io.DisplaySize.y / 480;
    g_dl = ImGui::GetBackgroundDrawList();
    const float grid_w = io.DisplaySize.x / g_u;
    const Box pic = Picture();
    float c[4];
    Crop((pic.x1 - pic.x0) / (pic.y1 - pic.y0), c);
    auto mix = [](float a, float b, float k) { return a + (b - a) * k; };
    Lines({mix(pic.x0, pic.x1, c[0]), mix(pic.y0, pic.y1, c[1]), mix(pic.x0, pic.x1, c[2]), mix(pic.y0, pic.y1, c[3])});

    // the panel's place, at the right
    const float w = 236, x1 = grid_w - 14, x0 = x1 - w, y0 = 40, y1 = 316, row_h = 25;
    struct {
        float x, y, wheel;
        bool left, held, moved;  // left: pressed now; held: either button
    } mouse{io.MousePos.x / g_u, io.MousePos.y / g_u, io.MouseWheel, ImGui::IsMouseClicked(0), io.MouseDown[0] || io.MouseDown[1],
            io.MouseDelta.x != 0 || io.MouseDelta.y != 0};
    bool pressed = mouse.left || ImGui::IsMouseClicked(1);
    if (agent::On()) {  // the "cursor", "click" and "wheel" commands, on the 640x480 grid
        static uint32_t moves = 0, lefts = 0, rights = 0;
        static int wheels = 0;
        uint32_t m = 0, l = 0, rr = 0;
        int wh = 0;
        bool held = false;
        float ax = 0, ay = 0;
        if (agent::Pointer(ax, ay, m, l, rr, held, wh)) {
            mouse = {(pic.x0 + (pic.x1 - pic.x0) * ax / 640) / g_u, (pic.y0 + (pic.y1 - pic.y0) * ay / 480) / g_u, float(wh - wheels),
                     l != lefts, held || l != lefts, m != moves};
            pressed = l != lefts || rr != rights;
            moves = m, lefts = l, rights = rr, wheels = wh;
        }
    }
    auto hit = [&](float ax, float ay, float bx, float by) { return mouse.x >= ax && mouse.x < bx && mouse.y >= ay && mouse.y < by; };

    if (SettingsOpen()) {
        std::fill(std::begin(g_axes), std::end(g_axes), 0.0f);
        g_fresh = true;
        return;
    }
    if (agent::On()) {  // the knobs "photopage" and "photorow": that page and line, from 1
        static double was = 0;
        if (const double p = agent::Knob("photopage"); p != was) {
            was = p;
            if (p > 0) g_page = std::clamp(int(p) - 1, 0, kPages - 1), g_row = 0;
        }
    }
    const input::Free pad = input::FreePad();
    Nav n = Read(pad);
    static bool clicks = false;  // the click that opened the mode is over
    if (g_fresh) clicks = false;
    if (!mouse.held) clicks = true;
    g_fresh = false;
    const bool click = clicks && mouse.left;
    bool leave = n.back;
    if (g_taking) n = {}, leave = false;  // the photo is of what was there
    Axes(pad, std::min(io.DeltaTime, 0.1f));
    if (g_taking) std::fill(std::begin(g_axes), std::end(g_axes), 0.0f);

    // the mouse: over the panel it is a pointer, elsewhere a held button turns the camera
    const bool over = !g_hidden && hit(x0 - 24, y0 - 34, grid_w, 480);
    if (clicks && !over && pressed) g_look_drag = true;
    if (!mouse.held) g_look_drag = g_bar_drag = false;
    float dx = 0, dy = 0;
    input::TakeMouseCounts(dx, dy);
    if ((g_look_drag || agent::On()) && !g_taking) {
        const float k = 0.0022f * float(Get().mouse_sensitivity) / 100 * std::clamp(g_t.fov / 90, 0.15f, 1.0f);
        g_motion.yaw += dx * k * (Get().invert_mouse_x ? -1.0f : 1.0f);
        g_motion.pitch -= dy * k * (Get().invert_mouse_y ? -1.0f : 1.0f);
    }
    if (!over && mouse.wheel != 0 && !g_taking) g_t.fov = std::clamp(g_t.fov - mouse.wheel * 3, 15.0f, 130.0f);

    if (n.hide) g_hidden = !g_hidden;
    if (n.reset) ResetCamera();
    if (n.take) Take();
    if (g_said_at == -1) g_said_at = t;
    if (g_flash == -1) g_flash = t;

    if (!g_hidden) {
        if (n.page) g_page = (g_page + n.page + kPages) % kPages, g_row = 0;
        Build();
        if (agent::On() && agent::Knob("photorow") > 0) g_row = std::min(int(agent::Knob("photorow")), int(g_items.size())) - 1;
        const int count = int(g_items.size());
        g_row = std::clamp(g_row + n.move, 0, count - 1);
        if (n.step || n.confirm) {
            const Item it = g_items[size_t(g_row)];
            it.step(n.confirm ? 0 : n.step, n.times);
            Build();
        }

        g_dl->AddRectFilled(P(x0, y0), P(x1, y1), IM_COL32(20, 22, 48, 176));
        g_dl->AddRect(P(x0 - 1, y0 - 1), P(x1 + 1, y1 + 1), IM_COL32(232, 232, 238, 220), 0, 0, 1.6f * g_u);
        const std::string title = Upper(T("Photo mode"));
        Bar(x0 - 14, y0 - 30, x0 + TextWidth(g_text, 1.15f, title) + 16, y0 - 5, 8, IM_COL32(126, 16, 30, 255), 2);
        Text(g_text, 1.15f, x0 - 1, y0 - 17.5f - g_text.cell * 0.575f, title, kOrangeTop, kOrangeBottom);

        // the page's name between two arrows, and a dot for each page
        const float mid = y0 + 17, cx = (x0 + x1) / 2;
        const std::string name = Upper(T(kPageNames[g_page]));
        Bar(x0 + 24, mid - 11, x1 - 24, mid + 11, 5, IM_COL32(200, 30, 36, 255), 2);
        Text(g_text, 0.9f, cx - TextWidth(g_text, 0.9f, name) / 2, mid - g_text.cell * 0.45f, name, kYellowTop, kYellowBottom);
        Triangle(x0 + 14, mid, 11, false, kYellowBottom);
        Triangle(x1 - 14, mid, 11, true, kYellowBottom);
        for (int i = 0; i < kPages; i++)
            g_dl->AddCircleFilled(P(cx + (float(i) - float(kPages - 1) / 2) * 11, mid + 18), 2.4f * g_u, i == g_page ? kYellowBottom : IM_COL32(150, 150, 170, 200));
        if (click && hit(x0, mid - 12, x1, mid + 23)) {
            const float at = cx - float(kPages) * 5.5f;
            if (mouse.y > mid + 12) g_page = std::clamp(int((mouse.x - at) / 11), 0, kPages - 1);
            else g_page = (g_page + (mouse.x < cx ? -1 : 1) + kPages) % kPages;
            g_row = 0;
            Build();
        }

        const float top = y0 + 46, left = x0 + 12, right = x1 - 12;
        for (int i = 0; i < int(g_items.size()); i++) {
            const Item& it = g_items[size_t(i)];
            const bool slider = it.fill >= 0;
            const float ry = top + float(i) * (row_h + 9), rb = ry + (slider ? row_h + 6 : row_h), my = ry + (slider ? 9 : row_h / 2);
            const bool sel = i == g_row;
            if (sel) Bar(x0 - 5, ry - 2, x1 + 5, rb, 4, IM_COL32(196, 28, 34, 235), 2);
            const ImU32 a = sel ? kYellowTop : kOrangeTop, b = sel ? kYellowBottom : kOrangeBottom;
            const float vw = TextWidth(g_text, 0.7f, it.value), arrows = !slider && !it.value.empty() && sel ? 11.0f : 0;
            // a label too long for its value goes smaller
            const float ls = std::min(0.7f, 0.7f * (right - left - vw - arrows * 2 - 8) / std::max(1.0f, TextWidth(g_text, 0.7f, it.label)));
            Text(g_text, ls, left, my - g_text.cell * ls / 2, it.label, a, b);
            Text(g_text, 0.7f, right - vw - arrows, my - g_text.cell * 0.35f, it.value, a, b);
            if (arrows > 0) Triangle(right - vw - arrows - 8, my, 7, false, kYellowBottom), Triangle(right - 3, my, 7, true, kYellowBottom);
            if (slider) {
                const float by = ry + 23;
                g_dl->AddRectFilled(P(left, by - 3), P(right, by + 3), IM_COL32(12, 10, 20, 230), 3 * g_u);
                g_dl->AddRectFilled(P(left, by - 2), P(mix(left, right, it.fill), by + 2), sel ? IM_COL32(255, 236, 96, 255) : IM_COL32(240, 170, 48, 255), 2 * g_u);
                g_dl->AddCircleFilled(P(mix(left, right, it.fill), by), 4.4f * g_u, kBlack);
                g_dl->AddCircleFilled(P(mix(left, right, it.fill), by), 3.2f * g_u, sel ? kYellowTop : kCream);
            }
            if (g_taking || !hit(x0 - 5, ry - 2, x1 + 5, rb + 4) || (g_bar_drag && !sel)) continue;
            if (!g_bar_drag && mouse.moved) g_row = i;
            if (mouse.wheel != 0) { it.step(mouse.wheel > 0 ? 1 : -1, 1); break; }
            if (click) {
                g_row = i;
                if (slider) g_bar_drag = true;
                else { it.step(it.value.empty() ? 0 : mouse.x < right - vw - arrows + vw / 2 && arrows > 0 ? -1 : 1, 1); break; }
            }
            if (slider && g_bar_drag && clicks) it.set((mouse.x - left) / (right - left));
        }

        // what the buttons do, under it
        float px = x0 + 2, py = y1 + 17;
        auto prompt = [&](uint32_t picture, const char* key, const char* label, std::function<void()> run) {
            const std::string s = Upper(T(label));
            const float wide = TextWidth(g_text, 0.6f, s) + 34;
            if (px > x0 + 2 && px + wide > x1) px = x0 + 2, py += 20;
            const float from = px;
            px += Button(px, py, picture, key) + 2;
            Text(g_text, 0.6f, px, py - g_text.cell * 0.3f + 1.5f, s, kCream, kCream);
            px += TextWidth(g_text, 0.6f, s) + 9;
            if (run && click && !g_taking && hit(from, py - 9, px - 4, py + 9)) run();
        };
        g_dl->AddRectFilled(P(x0, y1 + 5), P(x1, y1 + (PadPictures() ? 69.0f : 109.0f)), IM_COL32(20, 22, 48, 176));
        prompt(g_skin.x, "F", "Take photo", [] { Take(); });
        prompt(g_skin.y, "H", "Hide panel", [] { g_hidden = true; });
        if (PadPictures()) {
            prompt(g_skin.b, "ESC", "Go back", [&] { leave = true; });
            prompt(g_skin.lt, "C", "Down", nullptr);
            prompt(g_skin.rt, "SPACE", "Up", nullptr);
        } else {
            prompt(0, "R", "Camera back", [] { ResetCamera(); });
            prompt(0, "ESC", "Go back", [&] { leave = true; });
            prompt(0, "WASD", "Move", nullptr);
            prompt(0, "SPACE", "Up", nullptr);
            prompt(0, "C", "Down", nullptr);
            prompt(0, "Q E", "Tilt", nullptr);
            prompt(0, "SHIFT", "Fast", nullptr);
            prompt(0, "TAB", "Page", nullptr);
            prompt(0, "MOUSE", "Hold and look", nullptr);
        }
    } else if (leave) {  // the first press brings the panel back
        g_hidden = leave = false;
    }

    // the photo's flash, and where it went
    ImDrawList* top = ImGui::GetForegroundDrawList();
    if (const double age = t - g_flash; age < 0.45) top->AddRectFilled({0, 0}, io.DisplaySize, IM_COL32(255, 255, 255, int(230 * (1 - age / 0.45))));
    const std::string said = g_taking || g_saving ? T("Taking the photo...") : t - g_said_at < 4 ? g_said : "";
    if (!said.empty()) {
        const std::string s = g_saving || g_taking ? Upper(said.c_str()) : said;
        const float sw = TextWidth(g_text, 0.8f, s), cx = grid_w / 2;
        ImDrawList* kept = std::exchange(g_dl, top);
        Bar(cx - sw / 2 - 16, 436, cx + sw / 2 + 10, 460, 6, IM_COL32(126, 16, 30, 245), 2);
        Text(g_text, 0.8f, cx - sw / 2, 448 - g_text.cell * 0.4f, s, kCream, kCream);
        g_dl = kept;
    }
    if (leave && !g_taking) g_on = false;
}

}  // namespace app::photo
