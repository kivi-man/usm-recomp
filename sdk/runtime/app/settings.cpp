// the settings file beside the exe
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "core/log.h"

namespace app {

namespace {

const char* kModes[] = {"fullscreen", "borderless", "windowed"};
const char* kLayouts[] = {"wide", "centered", "stretched"};

std::filesystem::path File() { return ExeDir() / kGame.settings; }

}  // namespace

// the defaults are the keyboard layout written up in core/input.cpp
const KeyInfo kKeys[kKeyCount] = {
    {"move_forward", "Forward", 'W'},
    {"move_back", "Back", 'S'},
    {"move_left", "Left", 'A'},
    {"move_right", "Right", 'D'},
    {"a", "Jump / Confirm (A)", VK_SPACE},
    {"b", "Grab, catch / Back (B)", 'F'},
    {"x", "Punch, swing speed (X)", 'Q'},
    {"y", "Kick, climb web (Y)", 'E'},
    {"black", "Black button", 0},
    {"white", "White button", 0},
    {"left_trigger", "Web attack (LT; both: web zip)", VK_LBUTTON},
    {"right_trigger", "Swing (RT)", VK_RBUTTON},
    {"start", "Pause (Start)", VK_ESCAPE},
    {"back", "Map (Back)", 'B'},
    {"dpad_up", "Menu up (d-pad)", VK_UP},
    {"dpad_down", "Menu down (d-pad)", VK_DOWN},
    {"dpad_left", "Menu left (d-pad)", VK_LEFT},
    {"dpad_right", "Menu right (d-pad)", VK_RIGHT},
    {"left_thumb", "Left stick click", 0},
    {"right_thumb", "Camera lock (right stick click)", VK_MBUTTON},
};

std::string KeyName(uint32_t vk) {
    switch (vk) {
        case 0: return "-";
        case VK_LBUTTON: return "Mouse 1";
        case VK_RBUTTON: return "Mouse 2";
        case VK_MBUTTON: return "Mouse 3";
        case VK_XBUTTON1: return "Mouse 4";
        case VK_XBUTTON2: return "Mouse 5";
        case VK_SPACE: return "Space";
        case VK_RETURN: return "Enter";
        case VK_ESCAPE: return "Esc";
        case VK_TAB: return "Tab";
        case VK_BACK: return "Backspace";
        case VK_SHIFT: return "Shift";
        case VK_LSHIFT: return "Left Shift";
        case VK_RSHIFT: return "Right Shift";
        case VK_CONTROL: return "Ctrl";
        case VK_LCONTROL: return "Left Ctrl";
        case VK_RCONTROL: return "Right Ctrl";
        case VK_MENU: return "Alt";
        case VK_LMENU: return "Left Alt";
        case VK_RMENU: return "Right Alt";
        case VK_CAPITAL: return "Caps Lock";
        case VK_UP: return "Up";
        case VK_DOWN: return "Down";
        case VK_LEFT: return "Left";
        case VK_RIGHT: return "Right";
        case VK_INSERT: return "Insert";
        case VK_DELETE: return "Delete";
        case VK_HOME: return "Home";
        case VK_END: return "End";
        case VK_PRIOR: return "Page Up";
        case VK_NEXT: return "Page Down";
    }
    if (vk >= '0' && vk <= '9') return std::string(1, char(vk));
    if (vk >= 'A' && vk <= 'Z') return std::string(1, char(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num " + std::to_string(vk - VK_NUMPAD0);
    // punctuation and the rest as the keyboard layout names them
    if (UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) {
        wchar_t w[64];
        if (int n = GetKeyNameTextW(LONG(sc << 16), w, 64); n > 0) {
            char u[192];
            int m = WideCharToMultiByte(CP_UTF8, 0, w, n, u, sizeof u, nullptr, nullptr);
            if (m > 0) return std::string(u, m);
        }
    }
    char b[16];
    std::snprintf(b, sizeof b, "VK %u", vk);
    return b;
}

uint32_t ParseKey(const std::string& name) {
    if (name.empty() || name == "-") return 0;
    for (uint32_t vk = 1; vk < 256; vk++)
        if (_stricmp(KeyName(vk).c_str(), name.c_str()) == 0) return vk;
    if (name.rfind("VK ", 0) == 0) return uint32_t(std::atoi(name.c_str() + 3)) & 0xFF;
    return 0;
}

Settings& Get() {
    static Settings s;
    return s;
}

void Load() {
    Settings& s = Get();
    toml::table t;
    try {
        t = toml::parse_file(File().string());
    } catch (...) {
        return;
    }
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    s.fps_cap = t["fps_cap"].value_or(s.fps_cap);
    s.vsync = t["vsync"].value_or(s.vsync);
    s.aniso = t["anisotropic_filtering"].value_or(s.aniso);
    s.join_ip = t["join_ip"].value_or(s.join_ip);
    s.keyboard_mouse = t["keyboard_mouse"].value_or(s.keyboard_mouse);
    s.mouse_sensitivity = t["mouse_sensitivity"].value_or(s.mouse_sensitivity);
    s.invert_mouse_x = t["invert_mouse_x"].value_or(s.invert_mouse_x);
    s.invert_mouse_y = t["invert_mouse_y"].value_or(s.invert_mouse_y);
    s.button_pictures = std::min(t["button_pictures"].value_or(s.button_pictures), 3u);
    s.volume = std::min(t["volume"].value_or(s.volume), 100u);
    s.mute_in_background = t["mute_in_background"].value_or(s.mute_in_background);
    s.language = t["language"].value_or(s.language);
    s.menu_language = t["menu_language"].value_or(s.menu_language);
    std::string layout = t["ui_layout"].value_or(std::string(kLayouts[uint32_t(s.ui_layout)]));
    for (uint32_t i = 0; i < 3; i++)
        if (layout == kLayouts[i]) s.ui_layout = UiLayout(i);
    if (const toml::table* keys = t["keys"].as_table())
        for (uint32_t i = 0; i < kKeyCount; i++)
            if (auto v = (*keys)[kKeys[i].key].value<std::string>()) s.keys.vk[i] = ParseKey(*v);
    for (const Option& o : kGame.options) {
        if (o.flag) *o.flag = t[o.key].value_or(*o.flag);
        else *o.value = t[o.key].value_or(*o.value);
    }
    if (kGame.load) kGame.load(&t);
}

namespace {

toml::table Table() {
    const Settings& s = Get();
    toml::table t{{"display_mode", kModes[uint32_t(s.display_mode)]},
                  {"width", int64_t(s.width)},
                  {"height", int64_t(s.height)},
                  {"render_percent", int64_t(s.render_percent)},
                  {"fps_cap", int64_t(s.fps_cap)},
                  {"vsync", s.vsync},
                  {"anisotropic_filtering", int64_t(s.aniso)},
                  {"join_ip", s.join_ip},
                  {"keyboard_mouse", s.keyboard_mouse},
                  {"mouse_sensitivity", int64_t(s.mouse_sensitivity)},
                  {"invert_mouse_x", s.invert_mouse_x},
                  {"invert_mouse_y", s.invert_mouse_y},
                  {"button_pictures", int64_t(s.button_pictures)},
                  {"volume", int64_t(s.volume)},
                  {"mute_in_background", s.mute_in_background},
                  {"language", int64_t(s.language)},
                  {"menu_language", int64_t(s.menu_language)},
                  {"ui_layout", kLayouts[uint32_t(s.ui_layout)]}};
    toml::table keys;
    for (uint32_t i = 0; i < kKeyCount; i++) keys.insert(kKeys[i].key, KeyName(s.keys.vk[i]));
    t.insert("keys", std::move(keys));
    for (const Option& o : kGame.options) {
        if (o.flag) t.insert(o.key, *o.flag);
        else t.insert(o.key, int64_t(*o.value));
    }
    if (kGame.save) kGame.save(&t);
    return t;
}

}  // namespace

void Save() {
    std::ofstream f(File());
    f << Table() << "\n";
}

void LogSettings() {
    std::ostringstream text;
    text << Table();
    std::istringstream lines(text.str());
    LOGR("Settings:");
    for (std::string line; std::getline(lines, line);)
        if (!line.empty()) LOGR("  %s", line.c_str());
}

Mode Desktop() {
    HMONITOR mon = MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(mon, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm))
        return {dm.dmPelsWidth, dm.dmPelsHeight};
    return {uint32_t(GetSystemMetrics(SM_CXSCREEN)), uint32_t(GetSystemMetrics(SM_CYSCREEN))};
}

Mode Output() {
    const Settings& s = Get();
    if (s.width && s.height) return {s.width, s.height};
    return Desktop();
}

bool WideClose() { return false; }

bool Widescreen() {
    // asked per frame and per HUD quad: the desktop mode lookup only runs when the resolution setting changes
    static std::atomic<uint64_t> key{~0ull};
    static std::atomic<bool> wide{true};
    const Settings& s = Get();
    uint64_t k = uint64_t(s.width) << 32 | s.height;
    if (key.exchange(k) != k) {
        Mode m = Output();
        wide = m.width * 2 >= m.height * 3;  // 3:2 or wider
    }
    return wide;
}

float RenderScale(uint32_t guest_height) {
    float h = Output().height * (Get().render_percent / 100.0f);
    return guest_height ? std::max(h / guest_height, 0.1f) : 1.0f;
}

}  // namespace app
