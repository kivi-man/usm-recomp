#pragma once
// The story moments (src/retail/story_moments.cpp has the game's side): their words and the black on the screen, their
// sounds, recorded (tools/grave_sounds.py, tools/night_sounds.py) or made here from nothing, the game's own sound turned down meanwhile, and the controls held. Any thread.
#include <cstdint>

struct ImFont;
namespace input { struct Pad; }

namespace app::moments {

// the first words of a start, on black over the title's loading; a button ends them
void StartOpening();
bool OpeningOn();

// the words that will not settle, on black, for YearsTime() seconds
void ShowYears();
float YearsTime();

void SetBlack(float how);        // 0 none, 1 black
void SetTint(float how, uint32_t rgb = 0x960C08);  // a colour over the picture, red if none is said
void SetQuiet(float level, float seconds);  // the game's sound from now on, 1 all of it, reached in this time

enum class Sound : uint8_t { Glitch, Heart, Creak, Crack, Soil, Burst, Door, Hum, Thunder, Far, Swell, Fire, Sense, Line };
// which: a recording of its own (assets/grave_sounds.bin), or any but the last one. boxed: heard inside the coffin
void Play(Sound s, float gain = 1, float later = 0, int which = -1, bool boxed = false, float pan = 0);  // pan: -1 left, 1 right
void StopSounds();
void Mix(float* stereo, uint32_t frames, uint32_t rate);  // the audio thread, over the game's

// the scene can be left: while the controls are held, A or start shows a line that says so, once more is a yes
void OfferSkip(bool may);
bool Skipped();                  // once for each yes
void HideYears();

void HoldControls(bool hold);    // the game sees no button
void SlowWalk(bool on, float most = 0.5f);  // only a slow walk, looking about and the pause
void Press(bool a);              // while they are held: A is down
void SetStick(float x, float y); // while they are held: the left stick
bool TakesPad(int port, input::Pad& p);  // each poll: true, the game gets this instead

void SetFont(ImFont* f);
void Draw();  // the render thread, inside the ImGui frame

}  // namespace app::moments
