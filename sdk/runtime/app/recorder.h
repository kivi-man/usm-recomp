#pragma once
// Video recording (F9; F8 the microphone): the game's picture as the renderer has it before anything of ours is drawn over
// it, coded by the graphics card, with the game's own sound taken from its mixer and the microphone beside it.
#include <cstdint>
#include <string>

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12Resource;

namespace app::recorder {

enum Quality : uint32_t { kLow, kMiddle, kHigh, kBest, kQualities };

void Toggle();     // starts or ends a recording; any thread
void Microphone(bool on);
void Close();      // ends one and waits until its file is whole: the game is closing

// ---- the renderer's side, its thread ----

float Scale();     // what the game is to be drawn at, host pixels to one of its own; 0: as the settings say
struct Picture {
    ID3D12Resource* texture = nullptr;  // BGRA, may be drawn to from the common state
    uint32_t w = 0, h = 0;
    float flash = 0;  // agent knob "rectest": white for 50 ms at each whole second, as a tone in both sounds
};
// the frame about to be shown, whose picture fills shown_w x shown_h of the window: true, it is wanted in p
bool Wants(ID3D12Device* dev, uint32_t shown_w, uint32_t shown_h, Picture& p);
void Drawn(ID3D12CommandQueue* queue);  // after each list that may have drawn one was sent
void Draw();       // the notices and the red dot, inside the ImGui frame; and the two keys

// ---- the others' ----

double Rate(bool game, double fps);  // app::Pace: pictures a second from now on; game: of the game's own loop
void GameSound(const float* stereo, uint32_t frames);  // the audio thread

// ---- the settings page ----

struct Size {
    uint32_t w, h, fps;
};
Size Output(uint32_t quality, uint32_t bigger);  // bigger: Settings::rec_bigger
double MegabytesAMinute(uint32_t quality, uint32_t bigger);  // measured
double MinutesLeft(uint32_t quality, uint32_t bigger);       // on the folder's disk, less what is kept free
std::string Folder();    // UTF-8
void ChooseFolder();     // Windows' own window for it
bool Recording();

}  // namespace app::recorder
