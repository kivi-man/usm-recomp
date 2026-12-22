#pragma once
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace input {
struct Pad;
}

// the host side: window, settings
namespace app {

enum class DisplayMode : uint32_t { Fullscreen, Borderless, Windowed };

// keyboard bindings (settings.toml [keys], the settings menu's Controls page): the controller part each key drives
enum KeyAction : uint32_t {
    kKeyUp, kKeyDown, kKeyLeft, kKeyRight,                 // left stick
    kKeyA, kKeyB, kKeyX, kKeyY, kKeyBlack, kKeyWhite,      // analog buttons
    kKeyLT, kKeyRT,                                        // triggers
    kKeyStart, kKeyBack,
    kKeyDUp, kKeyDDown, kKeyDLeft, kKeyDRight,             // d-pad
    kKeyLThumb, kKeyRThumb,                                // stick clicks
    kKeyCount
};
struct KeyInfo {
    const char* key;    // settings file name
    const char* label;  // settings menu
    uint32_t def;       // virtual-key code, 0 unbound
};
extern const KeyInfo kKeys[kKeyCount];
struct KeyBindings {
    uint32_t vk[kKeyCount];
    KeyBindings() {
        for (uint32_t i = 0; i < kKeyCount; i++) vk[i] = kKeys[i].def;
    }
};
std::string KeyName(uint32_t vk);      // "W", "Space", "Mouse 1"...; "-" for 0
uint32_t ParseKey(const std::string& name);  // KeyName's inverse, 0 if unknown

// how the game's 2D (HUD, menus, text) is laid out on a 16:9 output
enum class UiLayout : uint32_t { Wide, Centered, Stretched };

struct Settings {
    DisplayMode display_mode = DisplayMode::Borderless;
    uint32_t width = 0, height = 0;  // 0 is the desktop mode
    uint32_t render_percent = 100;   // of the output height
    uint32_t fps_cap = 30;           // only kept in settings.toml: frames are paced to the game's 30 (app::Pace)
    bool vsync = true;
    uint32_t aniso = 0;              // 0 as the game asks
    std::string join_ip;                   // co-op: a host past the LAN the system link search also asks
    bool keyboard_mouse = true;      // keyboard and mouse drive controller 1 while the game window has the focus
    uint32_t mouse_sensitivity = 100;  // percent: 100 turns the camera fully at about 1500 mouse counts a second
    bool invert_mouse_x = false, invert_mouse_y = false;
    uint32_t button_pictures = 0;    // 0 the device used last, 1 Xbox, 2 PlayStation, 3 keyboard and mouse
    KeyBindings keys;
    uint32_t volume = 100;           // percent, the whole output
    bool mute_in_background = false;  // no sound while another window is in front
    uint32_t menu_language = 0;      // the settings menu's own text: 0 English, 1 Turkish
    uint32_t language = 0;           // XC_LANGUAGE (1 English, 3 German, 4 French, 5 Spanish, 6 Italian), 0 English; at launch
    UiLayout ui_layout = UiLayout::Wide;
};

Settings& Get();
void Load();
void Save();
void LogSettings();  // every setting, as the settings file has them
void LogSystem();    // the machine and the settings, at a run's start
void ApplyDisplay();  // any thread
struct Mode {
    uint32_t width, height;
};
Mode Desktop();
Mode Output();
float RenderScale(uint32_t guest_height);
// the output is 3:2 or wider: the console reports a widescreen TV and the frame is shown 16:9, else 4:3 as on a 4:3 TV
bool Widescreen();
// the 16:9 picture's close view: the camera's own field of view across the width (what it shows a third bigger, less
// above and below) and the HUD a tenth bigger; else (Widescreen() alone) the wide view, 4:3's height and more at the
// sides
bool WideClose();
constexpr float kCloseHud = 1.1f;  // how much bigger the close view draws the HUD and menus

std::filesystem::path ExeDir();
// the game in assets (game_files.cpp): its folder and this executable's xbe, from the extracted files or a disc
// image (.iso), which it mounts as D:; false after telling the player what is missing
struct GameFiles {
    std::filesystem::path dir;
    std::vector<uint8_t> xbe;
};
bool FindGame(GameFiles& game);
int Instance();  // --instance N on the command line, 0 without: a second copy on this PC for system link tests
void* Window();  // HWND
// boot splash: GameInfo::splash .bmp or .png beside the exe, up before the game window
bool OpenSplash();        // window thread, at launch; false without one, and the game window opens at once
void SplashFirstFrame();  // the game's first Swap: waits out the splash's minimum, then opens the game window
void CloseSplash();       // window thread
void OpenGameWindow(bool apply = true);  // any thread but the window thread's; returns once the window is up
// relaunched: the previous instance keeps its window up until this one has shown its first frames (handover.cpp)
bool StartHandover();   // window thread, at launch; true: the game window starts hidden
bool HandingOver();
void FinishHandover();  // any thread but the window thread's: opens the game window, lets the old instance go

// held around ImGui: the window thread's messages and the renderer's frame
std::recursive_mutex& UiLock();

// what the game repo defines once
struct Option {  // a setting in the settings file, flag or value
    const char* key;
    bool* flag;
    uint32_t* value;
    const char* label = nullptr;  // shown on the settings menu's Game page when set
    const char* help = nullptr;
};
// a game's own bitmap font for the settings menu: an RGBA atlas and each character's place in it (the game's
// metrics: a glyph of gw x gh at x y in the atlas is drawn at the pen + gx, the line's top + gy; the pen then moves adv)
struct BitmapFont {
    int cell = 0, ascent = 0;  // line height and baseline, atlas pixels
    int width = 0, height = 0;
    std::vector<uint32_t> rgba;  // width x height, ABGR in memory (R first)
    struct Glyph {
        uint32_t ch;  // Unicode; a game's button pictures are at 0xE000 + the code the game writes them with
        int x, y, gw, gh, adv, gx, gy;
    };
    std::vector<Glyph> glyphs;
};
// the settings menu drawn in the game's look: its fonts for text, headings and button pictures
struct MenuSkin {
    BitmapFont text, title, buttons;
    // button pictures in buttons: A B X Y, d-pad up-down, d-pad left-right, start, back, the triggers (0: none)
    uint32_t a = 0, b = 0, x = 0, y = 0, updown = 0, leftright = 0, start = 0, back = 0, lt = 0, rt = 0;
};

struct GameInfo {
    const wchar_t* title;        // window and splash
    const wchar_t* short_title;  // message boxes
    const wchar_t* name;         // window classes, crash dumps, handover event
    const char* log;             // log prefix
    const char* settings;        // settings file beside the exe
    const wchar_t* splash;       // .bmp or .png beside the exe
    const wchar_t* missing;      // message when neither the game files nor a disc image are found
    std::vector<std::pair<const char*, const char*>> images;  // xbe file name, executable name
    std::vector<Option> options;
    // the settings file's toml::table, for what options cannot hold
    void (*load)(const void* table);
    void (*save)(void* table);
    void (*init)();                // after the settings load, before the window and boot
    void (*loaded)();              // image in memory, before its entry runs
    void (*window)(void* hwnd);    // the game window is up, before boot
    // window thread, each message after ImGui's; true returns result instead of the host's handling
    bool (*message)(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
    void (*ui)(double fps);        // each frame inside the ImGui frame, UiLock held
    void (*pad)(int port, input::Pad& pad);  // a polled pad before the game gets it
    void (*rumble)(int port, uint16_t& left, uint16_t& right);
    bool (*menu_skin)(MenuSkin& skin);  // once, window thread: false draws the menu with the system font
};
extern const GameInfo kGame;

// sleeps out the rest of the frame for the fps cap
void Pace();

// the settings menu (menu.cpp): F1, or Back and Start together on a controller; the game gets no input while it is up
bool MenuOpen();
void ToggleMenu();
void DrawMenu(double fps);  // render thread, inside the ImGui frame, UiLock held
void SetupMenuFonts();  // window thread, once, after ImGui::CreateContext
// a game's own menu opens this one in place of its options page (game thread): the menu then offers a line back to
// the game's page, which closes the menu and confirms the game's line again; the game lets that one through when
// TakeGameOptionsPass() is true
void OpenMenuFromGame();
bool TakeGameOptionsPass();

}  // namespace app
