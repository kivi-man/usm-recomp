// The game's texts in Turkish and the letters its fonts lack: game_texts.cpp.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>

namespace game_texts {

// characters empty in both of the game's text fonts
constexpr uint8_t kCcedilla = 0xC7, kScedilla = 0xCA, kGbreve = 0xD0, kIdot = 0xCF;

// a character in the game's fonts
constexpr uint8_t Code(uint32_t unicode) {
    switch (unicode) {
        case 0x15E: return kScedilla;
        case 0x11E: return kGbreve;
        case 0x130: return kIdot;
        case 0x131: return 'I';
        case 0x2019: return '\'';
        default: return unicode > 0xFF ? '-' : uint8_t(unicode);
    }
}

std::filesystem::path File();  // the Turkish lines

// a string's marks, drawn by draw (its Render) with the font's tables changed; under the letters, then over them
void Marks(uint32_t node, bool over, const std::function<void()>& draw);

// a string of the heading font drawn from assets/fonts/title.ttf (title_font.cpp); false: not this one
bool Title(uint32_t node, const std::function<void()>& draw);

}  // namespace game_texts
