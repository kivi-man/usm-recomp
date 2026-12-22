#pragma once
// Button pictures for the device in use: drawn here from shapes (nothing of the game), for the game's own text
// (src/retail/button_pictures.cpp) and the settings menu (src/common/menu_skin.cpp).
#include <cstdint>
#include <string>
#include <vector>

#include "core/input.h"

namespace input {

// which pictures to show now: the settings' choice (Settings::button_pictures), else the device used last.
// Agent knob "padart N": 1 Xbox, 2 PlayStation, 3 keyboard and mouse
Device Pictures();

}  // namespace input

namespace button_art {

constexpr int kFirst = 32, kCount = 31;  // the game's button font: characters 32 to 62
constexpr int kCell = 28;                // a picture's rectangle there; its ink is 2 to 26

// One picture into a w x h RGBA image (R first, straight alpha) with its top left corner at x, y, scale pixels to a
// font pixel. False: the device has no picture of its own for this character, the game's stays.
bool Draw(input::Device device, int ch, std::vector<uint32_t>& px, int w, int h, int x, int y, float scale);

// changes when a key binding the keyboard pictures show does
uint32_t KeysHash();

}  // namespace button_art
