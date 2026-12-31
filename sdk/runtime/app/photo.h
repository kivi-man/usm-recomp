#pragma once
// usm-recomp: the photo mode (photo.cpp): the tool panel over the frozen game, the free camera's controls, the
// picture's look, and saving it. The game's side is src/retail/photo_mode.cpp, the picture's d3d12.cpp Photo().
#include <cstdint>
#include <string>
#include <vector>

namespace app::photo {

#ifdef _WIN32
bool On();
#else
inline bool On() { return false; }  // no photo mode on this host
#endif

void Enter(float fov);  // game thread: the camera's field of view, degrees; every tool at its start
void Leave();

// what the player did since the last call, for the game's side to move its camera
struct Motion {
    float right = 0, up = 0, ahead = 0;  // metres
    float yaw = 0, pitch = 0;            // radians, right and up
    bool reset = false;
};
Motion TakeMotion(float seconds);

// how the game's side draws the world
struct Scene {
    float fov = 90, roll = 0;       // degrees
    int time = 0;                   // 0 as it was, 1 day, 2 night, 3 rain, 4 sunset
    bool hero = true, people = true;
};
Scene GetScene();
void SetHero(float ahead);                             // how far the hero is ahead of the camera, metres
void SetPlanes(float near_plane, float far_plane);     // the depth buffer's

// the renderer's part: the constants of the shader in d3d12.cpp, as it names them
struct Look {
    float texel[2] = {}, aspect = 1, lines = 1080;
    float near_plane = 0.1f, far_plane = 1000, focus = 5, blur = 0;     // blur 0: no depth of field
    float centre = 0, exposure = 1, contrast = 1, saturation = 1;       // centre 1: focus on what is in the middle
    float warm = 0, tint = 0, highlights = 0, shadows = 0;
    float bloom = 0, vignette = 0, grain = 0, sharpen = 0;
    float fringe = 0, filter = 0, amount = 1, border = 0;
    float crop[4] = {0, 0, 1, 1};
    float whole = 1, dirx = 0, diry = 0, taps = 200;                    // whole 1: the preview, 0 the cropped photo
};
Look GetLook(float aspect);
bool Plain(const Look& k);  // the picture as the game drew it

float Scale();  // the render scale a photo being taken wants, 0 none
// each present in the photo mode. true: this frame is the photo, w x h before cropping
bool Capture(uint32_t& w, uint32_t& h);
void Save(std::vector<uint8_t> bgra, uint32_t w, uint32_t h);

void Draw();  // render thread, inside the ImGui frame: the panel and its input

}  // namespace app::photo
