#pragma once
#include <cstdint>

namespace input {

// the console controller's report, analog buttons are 0-255
struct Pad {
    bool connected = false;
    uint16_t buttons = 0;  // dpad up/down/left/right, start, back, left thumb, right thumb
    uint8_t analog[8] = {};  // A B X Y black white left trigger right trigger
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

// the settings menu's controls: every controller's buttons as the last poll saw them, before the game's are
// cleared for the menu. Bits: kMenu* below
enum : uint32_t {
    kMenuUp = 1, kMenuDown = 2, kMenuLeft = 4, kMenuRight = 8, kMenuStart = 0x10, kMenuBack = 0x20,
    // the analog buttons in Pad::analog's order
    kMenuA = 0x100, kMenuB = 0x200, kMenuX = 0x400, kMenuY = 0x800, kMenuBlack = 0x1000, kMenuWhite = 0x2000,
    kMenuLT = 0x4000, kMenuRT = 0x8000,
};
uint32_t MenuButtons();
// the photo mode's view of the controllers: the buttons (kMenu* bits, the sticks not among them, and the two below)
// and the sticks and triggers, -1 to 1 with their dead zones off
enum : uint32_t { kMenuLThumb = 0x40, kMenuRThumb = 0x80 };
struct Free {
    uint32_t buttons = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;
};
Free FreePad();
// the mouse's counts since the last call (nothing else reads these)
void TakeMouseCounts(float& dx, float& dy);
// controller 1 presses these buttons (kMenu* bits) once: 50 ms down, 50 ms up, after earlier injected presses and
// once the settings menu's own buttons are up
void InjectPress(uint32_t menu_bits);
bool InjectBusy();  // an injected press is queued or under way

// usm-recomp: the mouse in the game's own menus (src/retail/menu_mouse.cpp). The pointer on the game's 640x480 2D
// grid, which covers the picture's 4:3 or 16:9 area in the window (as the renderer's BlitFrame places it)
struct Pointer {
    bool inside = false;      // over the game's picture, the keyboard and mouse on, the game in front
    float x = 0, y = 0;       // grid position
    uint32_t moves = 0;       // counts up as the pointer moves
    uint32_t left_downs = 0;  // left button presses since the last TakePointer
    uint32_t right_downs = 0;
    bool left_held = false;
    int wheel = 0;  // notches since the last TakePointer, away from the user positive
};
Pointer TakePointer();
// the city goals' key (settings, kKeyGoals) went down since the last call: src/retail/goals_key.cpp
bool TakeGoalsKey();
// the mask's key (kKeyMask) or the black button since the last call: 0 nothing, 1 a short press, 2 it is held. While this is asked, the game does not see the
// black button: src/retail/peter.cpp. Agent knobs, each new value: "maskkey" a press of the key, "clothkey" held
int TakeMaskKey();
// the web rope (src/retail/web_ropes.cpp), as the last poll had it. While it is asked for, once a frame of play, the
// rope's key takes the mouse buttons (a pad's left stick click its triggers) from the game: they shoot ropes
struct Rope {
    bool held = false, left = false, right = false;  // its key; with it, a web from that hand
    bool in = false, out = false;                    // reel, let out
    bool jump = false, swing = false, fast = false, act = false;  // A, RT, X or Shift; any button of the game's
    float x = 0, y = 0;                              // the left stick
};
Rope TakeRope();
void RopeBlocks(bool triggers, bool rest);  // kept from the game: the triggers; the stick and the other buttons
// the game shows a menu: the arrow shows once the mouse moves (until a key or controller is used), the mouse
// buttons are not controller buttons (and stay off for the game after the menu, until let go)
void SetPointerMode(bool menus);
bool PadSeen();  // a controller other than the keyboard was used last
// what the player used last, for the button pictures (core/button_art.h)
enum class Device : uint32_t { Xbox, PlayStation, Keyboard };
Device ActiveDevice();

void Init();  // window thread, before boot
// keyboard and mouse as controller 1 (settings keyboard_mouse, mouse_sensitivity): the game window's raw mouse
void AttachWindow(void* hwnd);  // window thread, once the game window exists
// window thread, each message: true returns result (the hidden cursor over the game)
bool WindowMessage(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
// the mouse's raw counts since the last call (x right, y down), times mouse_sensitivity / 100; zero unless the
// keyboard and mouse are on and the game is in front. Counts left untaken for a while are dropped, so a camera
// that starts reading them does not jump.
bool TakeMouseLook(float& dx, float& dy);
// the controller on that port, then GameInfo::pad
Pad Poll(int port);
void Rumble(int port, uint16_t left, uint16_t right);

}  // namespace input
