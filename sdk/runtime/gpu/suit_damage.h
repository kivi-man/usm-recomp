#pragma once
// Spider-Man's suit torn by the damage he takes: holes with skin (hair on the head) at their bottom, cloth standing off
// their edges, blood that runs and dries, a cracked right lens, a left one that breaks with Peter's eye behind it.
//
// Nothing is painted on the suit's texture: the places are picked on the game's own mesh in its bind pose, and the
// pixel shader works the holes out from the bind pose position. The renderer (d3d12.cpp) finds the suit's draws by
// their vertices, swaps their shaders while there is damage and draws the cloth and the eye with the same bones.
// Ported from the player's own browser game (its src/damage.js).
#include <cstdint>
#include <string>
#include <vector>

#include "gpu/vertex.h"

namespace gpu::suit_damage {

enum Part : uint32_t { kNone, kBody, kLens, kCloth, kFace };

// the suit's state, set by the game (src/retail/suit_damage.cpp), all 0 to 1: how torn, how fresh the blood, how much of
// it; seconds for the drops
void Set(float level, float flow, float blood, float time);

// a story moment's: earth that runs off the suit and lightning on it, 0 to 1; seen whether the player wants tears or not
void Stage(float mud, float flash);
bool Staged();

// which part of the suit a draw is, kNone for everything else and while the suit is whole. section: 0 to 2 the body's, 3
// the lenses
Part Identify(const Assembled& a, int& section);

// the draw's shaders with the damage in them
std::string Vertex(std::string hlsl);
std::string Pixel(std::string hlsl, Part part);

// register b2 of those pixel shaders
constexpr uint32_t kMaxSites = 128;
struct Constants {
    float damage[4];             // level, flow, time, blood
    float lens[4];               // right crack, left crack, left hole, how many sites
    float centre[4], x[4], y[4], n[4];  // the left lens: centre, frame
    float eye[4];                // the eye in that frame
    float mud[4];                // wet earth on the suit, lightning on it
    float site[kMaxSites][4][4]; // centre, when it opens; normal, seed; across, angle; along (up), bleeds
};
const Constants& Uniforms();

// the cloth that stands off the holes of a section, for the level now: fills out as a draw with a's registers
bool Cloth(const Assembled& a, int section, Assembled& out);

// Peter's face behind the lens (assets/suit_face.bin, tools/suit_face.py), in parts by texture
struct Picture {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;
};
size_t FaceParts();
const Picture& FacePicture(size_t part);
bool Face(const Assembled& a, size_t part, Assembled& out);

}  // namespace gpu::suit_damage
