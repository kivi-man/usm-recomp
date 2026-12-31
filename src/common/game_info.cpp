#include "app/app.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/input.h"
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
// USM_PRESS="5:start,9.5:a,12:a" (a test aid): port 0 holds that button for a quarter second at those seconds after
// the first poll. Buttons: start back up down left right a b x y white black lt rt
void ScriptedPad(int port, input::Pad& p) {
    struct Press {
        double at;
        int digital, analog;
    };
    static std::vector<Press> script;
    static bool parsed = false;
    static auto t0 = std::chrono::steady_clock::now();
    if (!parsed) {
        parsed = true;
        t0 = std::chrono::steady_clock::now();
        if (const char* e = std::getenv("USM_PRESS")) {
            std::string all = e;
            size_t at = 0;
            while (at < all.size()) {
                size_t end = all.find(',', at);
                std::string item = all.substr(at, end == std::string::npos ? std::string::npos : end - at);
                at = end == std::string::npos ? all.size() : end + 1;
                size_t colon = item.find(':');
                if (colon == std::string::npos) continue;
                std::string b = item.substr(colon + 1);
                static const char* kDigital[] = {"up", "down", "left", "right", "start", "back"};
                static const char* kAnalog[] = {"a", "b", "x", "y", "black", "white", "lt", "rt"};
                Press pr{std::atof(item.substr(0, colon).c_str()), -1, -1};
                for (int i = 0; i < 6; i++)
                    if (b == kDigital[i]) pr.digital = i;
                for (int i = 0; i < 8; i++)
                    if (b == kAnalog[i]) pr.analog = i;
                script.push_back(pr);
            }
        }
    }
    if (port != 0 || script.empty()) return;
    p.connected = true;
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    for (const Press& pr : script) {
        if (now < pr.at || now > pr.at + 0.25) continue;
        if (pr.digital >= 0) p.buttons |= uint16_t(1u << pr.digital);
        if (pr.analog >= 0) p.analog[pr.analog] = 0xFF;
    }
}
}  // namespace

// skip_intro_movies (settings.toml, default on): the Marvel, Activision and Treyarch logo movies at boot are not
// played (src/retail/intro.cpp). On the console they could be skipped with A or start after half a second.
bool g_skip_intro_movies = true;

// developer_menu (off): F4 opens the Developer page in play (src/retail/developer.cpp)
bool g_developer_menu = false;
#ifdef _WIN32
std::atomic<uint64_t> g_developer_key{0};  // when F4 went down, GetTickCount64; 0 once it is taken
// not with Alt: that is WM_SYSKEYDOWN, and closes the game
static bool GameMessage(void*, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t*) {
    if (msg == WM_KEYDOWN && wp == VK_F4 && !(lp & 0x40000000) && !app::MenuOpen()) g_developer_key = GetTickCount64();
    return false;
}
#else
constexpr bool (*GameMessage)(void*, uint32_t, uintptr_t, intptr_t, intptr_t*) = nullptr;
#endif

bool UsmMenuSkin(app::MenuSkin& skin);  // menu_skin.cpp
#ifdef _WIN32
void ImportPcSaves();  // pc_saves.cpp
void DrawPcSaves(double fps);
#else
constexpr void (*ImportPcSaves)() = nullptr;
constexpr void (*DrawPcSaves)(double) = nullptr;
#endif

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Ultimate Spider-Man",
    .short_title = L"Ultimate Spider-Man",
    .name = L"UltimateSpiderMan",
    .log = "usm",
    .settings = "settings.toml",
    .splash = L"splash",
    .missing = L"Put the game in the assets folder: default.xbe (the disc's default_final.xbe) with the disc's data folder beside it.",
    .images = {{"default.xbe", "UltimateSpiderMan"}},
    .options = {{"skip_intro_movies", &g_skip_intro_movies, nullptr, "Skip intro movies",
                 "The Marvel, Activision and Treyarch logos are not played; PRESS START comes as soon as the title loads."},
#ifdef _WIN32
                {"developer_menu", &g_developer_menu, nullptr, "Developer menu (F4)",
                 "F4 opens and closes the Developer page while you play: places, missions, invulnerability and more."},
#endif
    },
    .load = nullptr,
    .save = nullptr,
    .init = ImportPcSaves,
    .loaded = nullptr,
    .window = nullptr,
    .message = GameMessage,
    .ui = DrawPcSaves,
    .pad = ScriptedPad,
    .rumble = nullptr,
    .menu_skin = UsmMenuSkin,
};
