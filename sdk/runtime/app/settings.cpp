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
#include "app/photo.h"
#include "app/recorder.h"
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
    {"back", "Map (Back)", 'M'},
    {"dpad_up", "Menu up (d-pad)", VK_UP},
    {"dpad_down", "Menu down (d-pad)", VK_DOWN},
    {"dpad_left", "Menu left (d-pad)", VK_LEFT},
    {"dpad_right", "Menu right (d-pad)", VK_RIGHT},
    {"left_thumb", "Left stick click", 0},
    {"right_thumb", "Camera lock (right stick click)", VK_MBUTTON},
    {"goals", "City goals", VK_TAB},
    {"rope", "Web rope (hold: aim)", 'G'},
    {"reel_in", "Reel web rope in", 'Z'},
    {"reel_out", "Let web rope out", 'X'},
    {"mask", "Mask off / on (basement)", 'R'},
    {"record", "Video recording on / off", VK_F9},
    {"microphone", "Microphone on / off", VK_F8},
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
        // opened here: parse_file takes a UTF-8 path, string() gives the ANSI one, and a folder with a letter like
        // "\u015f" in its name was not found
        std::ifstream f(File(), std::ios::binary);
        if (!f) return;
        t = toml::parse(f);
    } catch (...) {
        return;
    }
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    // "frame_rate", not the "fps_cap" of old files: that one never did anything, and most have it at 60
    s.frame_rate = t["frame_rate"].value_or(s.frame_rate);
    if (s.frame_rate) s.frame_rate = std::clamp(s.frame_rate, 30u, kMostFrames);
    s.vsync = t["vsync"].value_or(s.vsync);
    s.performance_display = std::min(t["performance_display"].value_or(s.performance_display), 2u);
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
    s.subtitles = t["subtitles"].value_or(s.subtitles);
    std::string layout = t["ui_layout"].value_or(std::string(kLayouts[uint32_t(s.ui_layout)]));
    for (uint32_t i = 0; i < 3; i++)
        if (layout == kLayouts[i]) s.ui_layout = UiLayout(i);
    s.ui_4k = t["ui_4k"].value_or(s.ui_4k);
    s.tex_2k = t["tex_2k"].value_or(s.tex_2k);
    s.films_hd = t["films_hd"].value_or(s.films_hd);
    s.far_city = t["far_city"].value_or(s.far_city);
    s.new_water = t["new_water"].value_or(s.new_water);
    s.pom = t["surface_depth"].value_or(s.pom);
    s.suit_damage = t["suit_damage"].value_or(s.suit_damage);
    s.painted_suit = t["painted_suit"].value_or(s.painted_suit);
    s.rec_quality = std::min(t["recording_quality"].value_or(s.rec_quality), 3u);
    s.rec_bigger = std::min(t["recording_bigger"].value_or(s.rec_bigger), 2u);
    s.rec_mic = t["recording_microphone"].value_or(s.rec_mic);
    s.rec_mic_device = t["recording_microphone_device"].value_or(s.rec_mic_device);
    s.rec_mic_name = t["recording_microphone_name"].value_or(s.rec_mic_name);
    s.rec_mic_volume = std::min(t["recording_microphone_volume"].value_or(s.rec_mic_volume), 200u);
    s.rec_folder = t["recording_folder"].value_or(s.rec_folder);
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
                  {"frame_rate", int64_t(s.frame_rate)},
                  {"vsync", s.vsync},
                  {"performance_display", int64_t(s.performance_display)},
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
                  {"subtitles", s.subtitles},
                  {"ui_layout", kLayouts[uint32_t(s.ui_layout)]},
                  {"ui_4k", s.ui_4k},
                  {"tex_2k", s.tex_2k},
                  {"films_hd", s.films_hd},
                  {"far_city", s.far_city},
                  {"new_water", s.new_water},
                  {"surface_depth", s.pom},
                  {"suit_damage", s.suit_damage},
                  {"painted_suit", s.painted_suit},
                  {"recording_quality", int64_t(s.rec_quality)},
                  {"recording_bigger", int64_t(s.rec_bigger)},
                  {"recording_microphone", s.rec_mic},
                  {"recording_microphone_device", s.rec_mic_device},
                  {"recording_microphone_name", s.rec_mic_name},
                  {"recording_microphone_volume", int64_t(s.rec_mic_volume)},
                  {"recording_folder", s.rec_folder}};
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
    if (const float k = photo::Scale(); k > 0) return k;  // a photo is being taken
    float h = Output().height * (Get().render_percent / 100.0f);
    return guest_height ? std::max({h / guest_height, 0.1f, recorder::Scale()}) : 1.0f;
}

}  // namespace app
