#pragma once
// The game's films (XMV, 640x480) shown from upscaled ones the player has, assets/films_hd/<XMV name>.mp4, made by
// tools/films_hd.py. The game goes on playing its own: sound, length and skipping are its. Picture i of the MP4 belongs to
// the XMV's frame i, so the time the game's decoder gives a frame says which one is drawn in its place. Without a file, or
// when it cannot be read, the game's own picture shows. Windows only (Media Foundation).
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace films_hd {

struct Picture {
    uint32_t width = 0, height = 0;
    int number = -1;
    std::vector<uint8_t> bgra;  // width * 4 a row
};

bool Available();                       // there are such films
void Begin(const std::string& name);    // the game loads this film
void Shown(uint32_t texture, int ms);   // its decoder wrote the frame of that time to the texture (virtual address)
void End();
bool Playing();
// the renderer: the picture for the frame in that texture, null: the game's own
std::shared_ptr<const Picture> For(uint32_t texture);
// agent knob "filmlog": both pictures small, 64x48 luma each after the frame's number, to agent/film.raw
void Compare(const Picture& p, const uint8_t* yuy2, uint32_t width, uint32_t height, uint32_t pitch);

}  // namespace films_hd
