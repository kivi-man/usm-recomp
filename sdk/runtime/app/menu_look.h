#pragma once
// usm-recomp: what the settings menu (menu.cpp) is drawn with, for the photo mode's panel (photo.cpp) too: the game's
// letters, slanted bars and button pictures on its 480-line grid. Render thread, inside the ImGui frame.
#include <string>

#include <imgui.h>

#include "app/app.h"

namespace app::look {

struct MenuFont {
    ImFont* font = nullptr;
    float cell = 18;      // the font's line height in its own pixels, drawn at that many grid lines
    bool bitmap = false;  // the game's: grey letters with their own outline, coloured as drawn
};
extern MenuFont g_text, g_title, g_buttons;
extern MenuSkin g_skin;
extern float g_u;          // pixels per grid line (the game's 480 lines)
extern float g_cx;         // the grid's middle, in grid units (the grid is wider than 640 on a wide window)
extern ImDrawList* g_dl;

inline const ImU32 kOrangeTop = IM_COL32(255, 214, 96, 255), kOrangeBottom = IM_COL32(238, 112, 22, 255);
inline const ImU32 kYellowTop = IM_COL32(255, 252, 190, 255), kYellowBottom = IM_COL32(255, 206, 38, 255);
inline const ImU32 kCream = IM_COL32(246, 236, 214, 255), kGrey = IM_COL32(170, 165, 160, 255);
inline const ImU32 kWarn = IM_COL32(255, 120, 96, 255), kBlack = IM_COL32(0, 0, 0, 255);

const char* T(const char* en);     // in the menu language
std::string T(const std::string& en);
std::string Upper(const char* s);  // upper case in the menu language

ImVec2 P(float x, float y);
float TextWidth(const MenuFont& f, float scale, const std::string& s);
// text at grid (x, y) = its line's top left; top and bottom colours make the game's gradient letters
void Text(const MenuFont& f, float scale, float x, float y, const std::string& s, ImU32 top, ImU32 bottom, float wrap = 0);
void TextRight(const MenuFont& f, float scale, float right, float y, const std::string& s, ImU32 top, ImU32 bottom);
// a slanted bar like the game's: (x0, y0)-(x1, y1) with its top edge pushed right by skew
void Bar(float x0, float y0, float x1, float y1, float skew, ImU32 fill, float outline = 2);
void Triangle(float x, float y, float size, bool right, ImU32 col);
void Panel(float x0, float y0, float x1, float y1);
bool PadPictures();
float Button(float x, float ymid, uint32_t picture, const char* key);  // its width

}  // namespace app::look
