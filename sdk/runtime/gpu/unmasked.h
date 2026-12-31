#pragma once
// Spider-Man without his mask: Peter Parker's head on the suit the game draws.
//
// The game's costumes stay as they are. The renderer (d3d12.cpp) finds the normal suit's draws by their vertices, near and
// far, cuts the head off them above the collar, leaves the lenses out and draws Peter's head (assets/peter_head.bin, made by
// tools/peter_head.py) with the bones and the state of the red cloth's draw: so the outline, the shadow and the light are the
// game's. A painted suit is cut the same way. src/retail/unmasked.cpp says when.
#include <cstdint>
#include <string>
#include <vector>

#include "gpu/ui_pack.h"
#include "gpu/vertex.h"

namespace gpu::unmasked {

// any thread
bool Available();            // the head is there (reads it the first time)
void Set(bool off);          // the mask is off, from the next whole picture on
void Lids(float shut);  // his eyes, 0 open to 1 shut
bool SuitNear();             // and that as it is close by: the black suit shares some small model of it
bool SuitSeen();             // the normal suit was drawn within the last moments: other costumes have no head to take
void Bare();      // a painted suit without a mask is drawn: nothing to take off

// render thread
void Frame();                // a picture begins: what Set said counts from here on
bool Off();

enum class Part : uint8_t { None, Cloth, Collar, Lens };  // Collar: the cloth with the head on it
struct Match {
    Part part = Part::None;
    const uint8_t* bones = nullptr;  // the head's three bones in this draw's numbers: head, neck, chest
};
Match Find(const Assembled& a);
// the draw without what is above the collar; own: another shape than the game's (a painted suit's) known by this number
bool Cut(Assembled& a, uint64_t own);
// the torn cloth's loose pieces (a plain list of triangles) without those on the head
void CutLoose(Assembled& a);

struct Head {
    uint32_t picture = 0, sphere = 0, mode = 0;
    bool outline = false;
    float tint[3] = {1, 1, 1};
};
size_t Heads();
const Head& HeadAt(size_t i);
const ui_pack::Picture& PictureAt(size_t i, bool& bc7);
size_t Pictures();
void HeadDraw(const Assembled& a, size_t i, const uint8_t* bones, Assembled& out);  // with a's registers

// the pixel shader of a part of the head, from that of the red cloth
std::string Pixel(std::string hlsl, const Head& h);

}  // namespace gpu::unmasked
