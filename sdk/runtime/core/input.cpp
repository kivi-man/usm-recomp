// controllers through SDL: Xbox, PlayStation and Switch pads read into the console controller's report; keyboard
// and mouse as controller 1 while the game window has the focus
#include "core/input.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <iterator>
#include <mutex>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "app/story_moments.h"
#include "core/agent.h"
#include "core/log.h"

namespace input {

namespace {

// a controller takes the lowest free port when it is plugged in and keeps it until it is unplugged
std::mutex g_lock;
std::atomic<uint32_t> g_menu_pad[4];
std::mutex g_free_lock;
Free g_free[4];  // FreePad
std::atomic<int> g_free_dx{0}, g_free_dy{0};  // TakeMouseCounts
std::atomic<bool> g_pad_seen{false};
std::atomic<bool> g_any_input{false};  // before the first press, a controller plugged in counts as the one in use
std::atomic<Device> g_pad_device{Device::Xbox};  // the kind of the controller used last
// InjectPress: presses waiting, the one under way first, and when it started (0: not yet)
std::deque<uint32_t> g_inject;
std::chrono::steady_clock::time_point g_inject_start{};
bool g_sdl = false;
SDL_Gamepad* g_pads[4] = {};

// Switch and other pads count as Xbox ones; a PlayStation pad behind Steam Input or DS4Windows says it is an Xbox
// one (the settings' button pictures can be set for it)
Device KindOf(SDL_Gamepad* pad) {
    switch (SDL_GetRealGamepadType(pad)) {
        case SDL_GAMEPAD_TYPE_PS3:
        case SDL_GAMEPAD_TYPE_PS4:
        case SDL_GAMEPAD_TYPE_PS5: return Device::PlayStation;
        default: return Device::Xbox;
    }
}

void AddPad(SDL_JoystickID id) {
    for (SDL_Gamepad* pad : g_pads)
        if (pad && SDL_GetGamepadID(pad) == id) return;
    SDL_Gamepad** slot = std::find(std::begin(g_pads), std::end(g_pads), nullptr);
    if (slot == std::end(g_pads)) return;
    *slot = SDL_OpenGamepad(id);
    const char* name = *slot ? SDL_GetGamepadName(*slot) : SDL_GetError();
    LOGI("input: controller %d %s: %s", int(slot - g_pads) + 1, *slot ? "plugged in" : "failed to open", name ? name : "");
    if (*slot && !g_any_input) g_pad_device = KindOf(*slot), g_pad_seen = true;
}

void RemovePad(SDL_JoystickID id) {
    for (int i = 0; i < 4; i++) {
        if (!g_pads[i] || SDL_GetGamepadID(g_pads[i]) != id) continue;
        SDL_CloseGamepad(g_pads[i]);
        g_pads[i] = nullptr;
        LOGI("input: controller %d unplugged", i + 1);
        if (std::all_of(std::begin(g_pads), std::end(g_pads), [](SDL_Gamepad* p) { return !p; })) g_pad_seen = false;
    }
}

// once a millisecond at most, however many ports and threads read
void UpdatePads() {
    static uint64_t last = 0;
    uint64_t now = SDL_GetTicks();
    if (!g_sdl || now == last) return;
    last = now;
    SDL_PumpEvents();
    SDL_Event e;
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1) {
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which);
        else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
    }
}


// usm-recomp: keyboard and mouse. Keys and buttons are read only while a window of this process is in front, so a
// game left in the background never takes the desktop's typing. The mouse is not a stick: its raw counts (no pointer
// acceleration) turn the game's camera directly (TakeMouseLook, read by src/retail/camera.cpp). The cursor is hidden
// over the game and kept inside its window by the window thread.
//   W A S D left stick       Space A (jump; twice: double jump)   F B (wall grab, grab)   Q X (punch, swing boost)
//   E Y (kick, rise on the web)  right button RT (swing)  left button LT (web attack; both: web zip)
//   M Back (map)  Tab the city goals  Esc Start (pause)  Enter A, arrows d-pad (menus), middle button right thumb (lock-on camera)
// These are the defaults: settings.toml's [keys] and the settings menu (F1) bind them anew (app::kKeys).
std::atomic<int> g_mouse_dx{0}, g_mouse_dy{0};
std::atomic<uint64_t> g_look_taken{0};  // GetTickCount64 of the last TakeMouseLook
HWND g_window = nullptr;
constexpr UINT_PTR kClipTimer = 0x55534D;
constexpr UINT kCursorMsg = WM_APP + 0x55;  // the arrow shown or hidden again after the pointer mode changes

// the menu pointer (SetPointerMode, TakePointer)
std::atomic<bool> g_pointer_mode{false};
std::atomic<bool> g_pointer_shown{false};  // moved since the last key or controller press
std::atomic<bool> g_mouse_buttons_off{false};  // after a menu, until every mouse button is up
std::atomic<int> g_client_x{0}, g_client_y{0};
std::atomic<uint32_t> g_pointer_moves{0}, g_left_downs{0}, g_right_downs{0};
std::atomic<int> g_wheel_notches{0}, g_wheel_rest{0};

bool MouseVk(uint32_t vk) {
    return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
}

bool AnyMouseButton() {
    for (int vk : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2})
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    return false;
}

bool KbmOn() { return !agent::On() && app::Get().keyboard_mouse; }

bool InFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

bool Key(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

// window thread: the cursor stays inside the game window while it is in front and lets go as soon as it is not
void ClipToWindow() {
    if (!g_window) return;
    if (GetForegroundWindow() != g_window || IsIconic(g_window) || app::MenuOpen()) {
        ClipCursor(nullptr);
        return;
    }
    RECT r;
    if (!GetClientRect(g_window, &r)) return;
    POINT a{r.left, r.top}, b{r.right, r.bottom};
    ClientToScreen(g_window, &a);
    ClientToScreen(g_window, &b);
    RECT s{a.x, a.y, b.x, b.y};
    ClipCursor(&s);
}

bool Bound(app::KeyAction a) {
    uint32_t vk = app::Get().keys.vk[a];
    if (MouseVk(vk) && (g_pointer_mode || g_mouse_buttons_off)) return false;  // the menu pointer's clicks
    return vk && Key(int(vk));
}

std::mutex g_rope_lock;
Rope g_rope;                 // what the last poll found
bool g_rope_key = false, g_rope_left = false, g_rope_right = false, g_rope_in = false, g_rope_out = false;  // the keyboard's part
std::atomic<uint64_t> g_rope_asked{0};
std::atomic<uint32_t> g_rope_blocks{0};
bool RopeLive() { return GetTickCount64() - g_rope_asked < 250; }

std::atomic<bool> g_goals_key{false};  // TakeGoalsKey
bool g_goals_down = false;

// after the settings menu closes, the keys stay off for the game until every bound key is up (the Esc or click that
// closed the menu must not pause the game or punch)
std::atomic<bool> g_hold_keys{false};

bool AnyBoundDown() {
    for (uint32_t i = 0; i < app::kKeyCount; i++)
        if (Bound(app::KeyAction(i))) return true;
    return Key(VK_RETURN) != 0;
}

void ReadKeyboardMouse(Pad& p) {
    if (!InFront() || app::MenuOpen()) {
        g_mouse_dx = 0, g_mouse_dy = 0;
        g_hold_keys = true;
        return;
    }
    if (g_mouse_buttons_off && !g_pointer_mode && !AnyMouseButton()) g_mouse_buttons_off = false;
    if (g_hold_keys) {
        if (AnyBoundDown()) return;
        g_hold_keys = false;
    }
    using namespace app;
    auto plain = [](KeyAction a) { const uint32_t vk = Get().keys.vk[a]; return vk && Key(int(vk)); };
    if (RopeLive() && !g_pointer_mode) {
        g_rope_key = plain(kKeyRope), g_rope_in = plain(kKeyReelIn), g_rope_out = plain(kKeyReelOut);
        if (g_rope_key) {
            const bool swap = GetSystemMetrics(SM_SWAPBUTTON);
            g_rope_left = Key(swap ? VK_RBUTTON : VK_LBUTTON), g_rope_right = Key(swap ? VK_LBUTTON : VK_RBUTTON);
            g_mouse_buttons_off = true;  // until they are let go
        }
    }
    auto stick = [](float v) { return int16_t(std::clamp(v, -1.0f, 1.0f) * 32767.0f); };
    // keys win over a pad's stick only when pressed
    int kx = Bound(kKeyRight) - Bound(kKeyLeft), ky = Bound(kKeyUp) - Bound(kKeyDown);
    if (kx || ky) {
        float n = (kx && ky) ? 0.7071f : 1.0f;  // a diagonal is as fast as a straight line
        p.lx = stick(kx * n);
        p.ly = stick(ky * n);
    }
    // A B X Y black white, left and right trigger
    const KeyAction analog[8] = {kKeyA, kKeyB, kKeyX, kKeyY, kKeyBlack, kKeyWhite, kKeyLT, kKeyRT};
    for (int i = 0; i < 8; i++)
        if (Bound(analog[i])) p.analog[i] = 0xFF;
    if (Key(VK_RETURN)) p.analog[0] = 0xFF;  // Enter is A as well, for the menus
    // dpad up/down/left/right, start, back, left thumb, right thumb
    const KeyAction digital[8] = {kKeyDUp, kKeyDDown, kKeyDLeft, kKeyDRight, kKeyStart, kKeyBack, kKeyLThumb, kKeyRThumb};
    for (int i = 0; i < 8; i++)
        if (Bound(digital[i])) p.buttons |= uint16_t(1 << i);
    const bool goals = Bound(kKeyGoals) && !Key(VK_MENU);  // not the Tab of Alt+Tab
    if (goals && !g_goals_down) g_goals_key = true;
    g_goals_down = goals;
}

std::atomic<uint64_t> g_mask_asked{0};
std::atomic<int> g_mask_key{0};  // TakeMaskKey
void ReadMask(Pad& p) {
    static bool was = true;  // held since before it was asked: no press
    static uint64_t since = 0;
    if (GetTickCount64() - g_mask_asked > 250 || app::MenuOpen()) {
        was = true, since = 0, g_mask_key = 0;
        return;
    }
    const uint32_t vk = app::Get().keys.vk[app::kKeyMask];
    const bool down = p.analog[4] > 0x40 || (KbmOn() && InFront() && !g_hold_keys && vk && Key(int(vk)));
    if (down && !was) since = GetTickCount64();
    if (since && down && GetTickCount64() - since > 450) g_mask_key = 2, since = 0;
    if (since && !down) g_mask_key = 1, since = 0;
    was = down;
    p.analog[4] = 0;
}

// controller 1 as it goes to the game: the rope's part is read, and taken out of it
void ReadRope(Pad& p) {
    if (!RopeLive()) return;
    Rope r;
    r.held = g_rope_key, r.left = g_rope_left, r.right = g_rope_right, r.in = g_rope_in, r.out = g_rope_out;
    if (p.buttons & 0x40) {  // left stick click, the triggers with it
        r.held = true;
        r.left |= p.analog[6] > 0x60, r.right |= p.analog[7] > 0x60;
        p.buttons &= ~0x40;
        p.analog[6] = p.analog[7] = 0;
    } else {
        const bool pad = !KbmOn() || g_pad_seen;  // the arrow keys are the d-pad too: not those
        r.in |= pad && (p.buttons & 1), r.out |= pad && (p.buttons & 2);
    }
    if (agent::On()) {
        r.held |= agent::Knob("ropekey") > 0, r.left |= agent::Knob("ropeleft") > 0, r.right |= agent::Knob("roperight") > 0;
        r.in |= agent::Knob("ropereel") < 0, r.out |= agent::Knob("ropereel") > 0;
    }
    r.jump = p.analog[0] > 0x40, r.swing = p.analog[7] > 0x40, r.fast = p.analog[2] > 0x40 || (KbmOn() && InFront() && Key(VK_SHIFT));
    for (int i = 0; i < 8; i++) r.act |= p.analog[i] > 0x40;
    auto dead = [](int16_t v) { const float f = float(v) / 32768; return std::fabs(f) < 0.2f ? 0 : f; };
    r.x = dead(p.lx), r.y = dead(p.ly);
    const uint32_t blocks = g_rope_blocks;
    if (blocks & 1) p.analog[6] = p.analog[7] = 0;
    if (blocks & 2) {
        for (int i = 0; i < 6; i++) p.analog[i] = 0;
        p.lx = p.ly = 0;
    }
    std::lock_guard lock(g_rope_lock);
    g_rope = r;
}

}  // namespace

Rope TakeRope() {
    if (!RopeLive()) g_rope_blocks = 0;
    g_rope_asked = GetTickCount64();
    std::lock_guard lock(g_rope_lock);
    return g_rope;
}

void RopeBlocks(bool triggers, bool rest) { g_rope_blocks = uint32_t(triggers) | uint32_t(rest) << 1; }

void AttachWindow(void* hwnd) {
    if (!KbmOn()) return;
    g_window = static_cast<HWND>(hwnd);
    RAWINPUTDEVICE rid{0x01, 0x02, 0, g_window};  // generic desktop, mouse; only while in front
    if (!RegisterRawInputDevices(&rid, 1, sizeof rid)) LOGE("input: raw mouse unavailable (%lu)", GetLastError());
    else LOGI("input: keyboard and mouse drive controller 1, the mouse the camera (sensitivity %u%%)", app::Get().mouse_sensitivity);
    SetTimer(g_window, kClipTimer, 200, nullptr);  // the clip again after moves, resizes and display changes
}

bool TakeMouseLook(float& dx, float& dy) {
    dx = dy = 0;
    uint64_t now = GetTickCount64(), last = g_look_taken.exchange(now);
    const app::Settings& st = app::Get();
    const float flip_x = st.invert_mouse_x ? -1.0f : 1.0f, flip_y = st.invert_mouse_y ? -1.0f : 1.0f;
    if (agent::On()) {  // the "mouse" command
        const bool moved = agent::MouseLook(dx, dy);
        dx *= flip_x, dy *= flip_y;
        return moved && now - last <= 250;
    }
    if (!KbmOn() || !g_window) return false;
    int x = g_mouse_dx.exchange(0), y = g_mouse_dy.exchange(0);
    if (now - last > 250 || !InFront() || app::MenuOpen()) return false;  // counts from before the camera read them: no jump
    float k = float(st.mouse_sensitivity) / 100.0f;
    dx = float(x) * k * flip_x;
    dy = float(y) * k * flip_y;
    return x || y;
}

bool WindowMessage(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
    if (!g_window || hwnd != g_window) return false;
    switch (msg) {
        case WM_KEYDOWN:
            g_pad_seen = false;  // the keyboard and mouse again: the pictures show keys
            g_any_input = true;
            if (g_pointer_shown.exchange(false) && g_pointer_mode) SetCursor(nullptr);  // the keys drive the menu
            return false;
        case WM_MOUSEMOVE: {
            int x = int(short(LOWORD(lp))), y = int(short(HIWORD(lp)));
            if (x != g_client_x.load() || y != g_client_y.load()) {
                g_client_x = x, g_client_y = y;
                g_pointer_moves++;
                if (g_pointer_mode && !app::MenuOpen() && !g_pointer_shown.exchange(true))
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            }
            return false;
        }
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MOUSEWHEEL:
            g_pad_seen = false;
            g_any_input = true;
            if (g_pointer_mode && !app::MenuOpen()) {
                if (msg == WM_LBUTTONDOWN) g_left_downs++;
                if (msg == WM_RBUTTONDOWN) g_right_downs++;
                if (msg == WM_MOUSEWHEEL) {
                    int d = g_wheel_rest + GET_WHEEL_DELTA_WPARAM(wp);  // smooth wheels send parts of a notch
                    g_wheel_notches += d / WHEEL_DELTA;
                    g_wheel_rest = d % WHEEL_DELTA;
                }
                if (!g_pointer_shown.exchange(true)) SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            }
            return false;
        case kCursorMsg:
            if (app::MenuOpen()) return false;
            SetCursor(g_pointer_mode && g_pointer_shown ? LoadCursorW(nullptr, IDC_ARROW) : nullptr);
            *result = 0;
            return true;
        case WM_INPUT: {
            RAWINPUT ri;
            UINT size = sizeof ri;
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != UINT(-1) &&
                ri.header.dwType == RIM_TYPEMOUSE && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) &&
                GetForegroundWindow() == g_window) {
                g_mouse_dx += ri.data.mouse.lLastX;
                g_mouse_dy += ri.data.mouse.lLastY;
                g_free_dx += ri.data.mouse.lLastX;
                g_free_dy += ri.data.mouse.lLastY;
            }
            return false;  // DefWindowProc cleans up after WM_INPUT
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && app::MenuOpen()) {  // the settings menu's pointer
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                *result = TRUE;
                return true;
            }
            if (LOWORD(lp) == HTCLIENT) {  // no pointer over the game, but in its menus once the mouse moves
                SetCursor(g_pointer_mode && g_pointer_shown ? LoadCursorW(nullptr, IDC_ARROW) : nullptr);
                *result = TRUE;
                return true;
            }
            return false;
        case WM_TIMER:
            if (wp != kClipTimer) return false;
            ClipToWindow();
            *result = 0;
            return true;
        case WM_ACTIVATE:
        case WM_SIZE:
        case WM_MOVE:
        case WM_DISPLAYCHANGE:
            ClipToWindow();  // the desktop gets its mouse back at once on alt-tab
            return false;
    }
    return false;
}

void Init() {
    // usm-recomp agent mode: the desktop's controllers belong to the user, port 0 takes agent commands only
    if (agent::On()) {
        LOGI("input: agent mode, no controllers");
        return;
    }
    // WGI reads the triggers apart and HIDAPI takes PlayStation and Switch pads. Reads come from the guest's threads,
    // so SDL's own thread takes the device notices.
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        LOGE("input: SDL failed to start, no controllers: %s", SDL_GetError());
        return;
    }
    int v = SDL_GetVersion();
    LOGI("input: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
    std::lock_guard lock(g_lock);
    g_sdl = true;
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; i++) AddPad(ids[i]);
        SDL_free(ids);
    }
}

Pad Poll(int port) {
    Pad p;
    Device kind = Device::Xbox;
    {
        std::lock_guard lock(g_lock);
        UpdatePads();
        if (SDL_Gamepad* pad = port >= 0 && port < 4 ? g_pads[port] : nullptr) {
            p.connected = true;
            kind = KindOf(pad);
            constexpr SDL_GamepadButton kButtons[] = {
                SDL_GAMEPAD_BUTTON_DPAD_UP,   SDL_GAMEPAD_BUTTON_DPAD_DOWN,  SDL_GAMEPAD_BUTTON_DPAD_LEFT,
                SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_START,     SDL_GAMEPAD_BUTTON_BACK,
                SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
            for (int i = 0; i < 8; i++) p.buttons |= uint16_t(SDL_GetGamepadButton(pad, kButtons[i]) << i);
            // A B X Y black white
            constexpr SDL_GamepadButton kAnalog[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                                                     SDL_GAMEPAD_BUTTON_WEST,  SDL_GAMEPAD_BUTTON_NORTH,
                                                     SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER};
            for (int i = 0; i < 6; i++) p.analog[i] = SDL_GetGamepadButton(pad, kAnalog[i]) ? 0xFF : 0;
            auto axis = [&](SDL_GamepadAxis a) { return int(SDL_GetGamepadAxis(pad, a)); };
            // 0 to 32767 into 0 to 255
            p.analog[6] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0) >> 7);
            p.analog[7] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0) >> 7);
            // SDL's sticks have y down
            // not plain negation: -32768 has no positive
            p.lx = int16_t(axis(SDL_GAMEPAD_AXIS_LEFTX));
            p.ly = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_LEFTY));
            p.rx = int16_t(axis(SDL_GAMEPAD_AXIS_RIGHTX));
            p.ry = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_RIGHTY));
        }
    }
    // Back and Start held together on any controller open and close the settings menu
    {
        static std::atomic<uint32_t> combo_down{0};
        const uint16_t both = 0x10 | 0x20;
        uint32_t bit = 1u << (port & 3);
        if ((p.buttons & both) == both) {
            if (!(combo_down.fetch_or(bit) & bit) && !agent::On()) app::ToggleMenu();
        } else {
            combo_down.fetch_and(~bit);
        }
    }
    agent::Pad(port, p);  // agent mode's presses: the menu's too
    {  // the menu's view of this controller, the sticks as the d-pad
        uint32_t m = p.buttons & 0x3F;
        {
            Free f;
            f.buttons = p.buttons & 0xFF;
            for (int i = 0; i < 8; i++)
                if (p.analog[i] > 0x40) f.buttons |= kMenuA << i;
            auto dead = [](float v, float d) { return std::fabs(v) < d ? 0 : (v - std::copysign(d, v)) / (1 - d); };
            f.lx = dead(float(p.lx) / 32768, 0.18f), f.ly = dead(float(p.ly) / 32768, 0.18f);
            f.rx = dead(float(p.rx) / 32768, 0.18f), f.ry = dead(float(p.ry) / 32768, 0.18f);
            f.lt = dead(float(p.analog[6]) / 255, 0.08f), f.rt = dead(float(p.analog[7]) / 255, 0.08f);
            std::lock_guard lock(g_free_lock);
            g_free[port & 3] = f;
        }
        if (p.ly > 16000) m |= kMenuUp;
        if (p.ly < -16000) m |= kMenuDown;
        if (p.lx < -16000) m |= kMenuLeft;
        if (p.lx > 16000) m |= kMenuRight;
        for (int i = 0; i < 8; i++)
            if (p.analog[i] > 0x40) m |= kMenuA << i;
        g_menu_pad[port & 3] = m;
        if (m) g_pad_device = kind, g_pad_seen = true, g_any_input = true;
        if (m && g_pointer_shown.exchange(false) && g_window) PostMessageW(g_window, kCursorMsg, 0, 0);
    }
    if (port == 0) g_rope_key = g_rope_left = g_rope_right = g_rope_in = g_rope_out = false;
    if (port == 0 && KbmOn()) {
        std::lock_guard lock(g_lock);
        p.connected = true;  // the keyboard is controller 1 even with no pad plugged in
        ReadKeyboardMouse(p);
    }
    if (port == 0) ReadMask(p), ReadRope(p);
    // the menu has the controls: the game sees its controllers idle, and after it closes until every button is up
    static std::atomic<uint32_t> pad_hold{0};
    uint32_t bit = 1u << (port & 3);
    bool pressed = p.buttons != 0;
    for (uint8_t a : p.analog) pressed = pressed || a > 0x20;
    if (app::MenuOpen()) pad_hold.fetch_or(bit);
    else if (!pressed) pad_hold.fetch_and(~bit);
    if (pad_hold.load() & bit) {
        bool connected = p.connected;
        p = Pad{};
        p.connected = connected;
    }
    if (port == 0 && !app::MenuOpen() && !(pad_hold.load() & 1)) {
        std::lock_guard lock(g_lock);
        if (!g_inject.empty()) {
            using namespace std::chrono;
            auto now = steady_clock::now();
            if (g_inject_start == steady_clock::time_point{}) g_inject_start = now;
            auto t = now - g_inject_start;
            if (t < milliseconds(50)) {
                uint32_t m = g_inject.front();
                p.buttons |= uint16_t(m & 0x3F);
                for (int i = 0; i < 8; i++)
                    if (m & (kMenuA << i)) p.analog[i] = 0xFF;
            } else if (t >= milliseconds(100)) {
                g_inject.pop_front();
                g_inject_start = {};
            }
        }
    }
    if (app::moments::TakesPad(port, p) && port == 0) g_rope_key = g_rope_left = g_rope_right = g_rope_in = g_rope_out = false;
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

uint32_t MenuButtons() {
    uint32_t m = 0;
    for (auto& b : g_menu_pad) m |= b.load();
    return m;
}

Free FreePad() {
    std::lock_guard lock(g_free_lock);
    Free out;
    auto more = [](float& a, float b) { if (std::fabs(b) > std::fabs(a)) a = b; };
    for (const Free& f : g_free) {
        out.buttons |= f.buttons;
        more(out.lx, f.lx), more(out.ly, f.ly), more(out.rx, f.rx), more(out.ry, f.ry), more(out.lt, f.lt), more(out.rt, f.rt);
    }
    return out;
}

void TakeMouseCounts(float& dx, float& dy) {
    if (agent::On()) {
        agent::MouseLook(dx, dy);
        return;
    }
    dx = float(g_free_dx.exchange(0)), dy = float(g_free_dy.exchange(0));
}

bool PadSeen() { return g_pad_seen.load(); }

Device ActiveDevice() { return KbmOn() && !g_pad_seen ? Device::Keyboard : g_pad_device.load(); }

void InjectPress(uint32_t menu_bits) {
    std::lock_guard lock(g_lock);
    if (g_inject.size() < 16) g_inject.push_back(menu_bits);
}

bool InjectBusy() {
    std::lock_guard lock(g_lock);
    return !g_inject.empty();
}

bool TakeGoalsKey() { return agent::On() ? agent::GoalsKey() : g_goals_key.exchange(false); }

int TakeMaskKey() {
    g_mask_asked = GetTickCount64();
    if (static double pressed = 0; agent::On() && agent::Knob("maskkey") != pressed) return pressed = agent::Knob("maskkey"), 1;
    if (static double pressed = 0; agent::On() && agent::Knob("clothkey") != pressed) return pressed = agent::Knob("clothkey"), 2;
    return g_mask_key.exchange(0);
}

Pointer TakePointer() {
    Pointer p;
    static uint32_t last_left = 0, last_right = 0;
    static int last_wheel = 0;
    uint32_t left = 0, right = 0;
    int wheel = 0;
    if (agent::On()) {
        if (!agent::Pointer(p.x, p.y, p.moves, left, right, p.left_held, wheel)) return p;
        p.inside = p.x >= 0 && p.y >= 0 && p.x < 640 && p.y < 480;
    } else {
        if (!KbmOn() || !g_window) return p;
        left = g_left_downs, right = g_right_downs, wheel = g_wheel_notches;
        p.moves = g_pointer_moves;
        p.left_held = AnyMouseButton() && (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000);
        RECT r;
        if (GetClientRect(g_window, &r) && r.right > 0 && r.bottom > 0 && InFront()) {
            // the picture as BlitFrame places it: 16:9 or 4:3, as large as fits, in the middle
            float w = float(r.right), h = float(r.bottom);
            float aspect = app::Widescreen() ? 16.0f / 9.0f : 4.0f / 3.0f;
            float vw = std::min(w, h * aspect), vh = vw / aspect;
            p.x = (float(g_client_x.load()) - (w - vw) / 2) / vw * 640.0f;
            p.y = (float(g_client_y.load()) - (h - vh) / 2) / vh * 480.0f;
            p.inside = p.x >= 0 && p.y >= 0 && p.x < 640 && p.y < 480;
        }
    }
    p.left_downs = left - last_left;
    p.right_downs = right - last_right;
    p.wheel = wheel - last_wheel;
    last_left = left, last_right = right, last_wheel = wheel;
    return p;
}

void SetPointerMode(bool menus) {
    if (g_pointer_mode.exchange(menus) == menus) return;
    if (!menus) {
        g_mouse_buttons_off = true;  // the click that left the menu is no web attack
        g_pointer_shown = false;
    }
    if (g_window) PostMessageW(g_window, kCursorMsg, 0, 0);
}

// the motors run until set again
void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    std::lock_guard lock(g_lock);
    if (port >= 0 && port < 4 && g_pads[port]) SDL_RumbleGamepad(g_pads[port], left, right, 0);
}

}  // namespace input
