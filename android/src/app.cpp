// The host side on Android: settings at their defaults, the app's folder as the exe folder (main chdirs there), the
// game's own 16:9 picture on a phone's wide screen.
#include <chrono>
#include <filesystem>
#include <thread>
#include <mutex>

#include "android/src/droid.h"
#include "app/app.h"

namespace app {

// no keyboard on the phone: every key unbound (the PC's table is in sdk/runtime/app/settings.cpp)
const KeyInfo kKeys[kKeyCount] = {};

Settings& Get() {
    static Settings s;  // ui_layout Wide: src/retail/wide_ui.cpp places the 2D for the 16:9 picture (backend.cpp)
    return s;
}
void Load() {}
void Save() {}
void ApplyDisplay() {}
Mode Desktop() {
    uint32_t w = 1280, h = 720;
    if (droid::g_window) droid::ScreenSize(w, h);
    return {w, h};
}
Mode Output() { return Desktop(); }
float RenderScale(uint32_t) { return 1.0f; }
bool Widescreen() { return true; }
bool WideClose() { return false; }

std::filesystem::path ExeDir() {
    static const std::filesystem::path dir = droid::Folder();
    return dir;
}
int Instance() { return 0; }
void* Window() { return droid::g_window; }

bool OpenSplash() { return false; }
void SplashFirstFrame() {}
void CloseSplash() {}
void OpenGameWindow(bool) {}
bool StartHandover() { return false; }
bool HandingOver() { return false; }
void FinishHandover() {}

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

// the game's logic runs 30 frames a second: a frame is shown at most every 1/30 s, slept to
void Pace() {
    using clock = std::chrono::steady_clock;
    constexpr auto kPeriod = std::chrono::nanoseconds(1000000000ull / 30);
    static clock::time_point next = clock::now();
    auto now = clock::now();
    next += kPeriod;
    if (next < now - kPeriod) next = now;
    std::this_thread::sleep_until(next);
}

// no settings menu on the phone: the pause menu's OPTIONS opens the game's own page (src/retail/options_page.cpp)
bool MenuOpen() { return false; }
void ToggleMenu() {}
bool GamePages() { return false; }
std::vector<PageLine> GamePageLines(int, bool) { return {}; }
void GamePageStep(int, int, int) {}
void GamePageTick() {}
void GamePageLeave() {}
std::string MenuText(const char* english) { return english; }

}  // namespace app
