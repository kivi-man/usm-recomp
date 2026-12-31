#pragma once
// Suits painted by the player (tools/suit_painter): assets/suits/*.suit, drawn on the game's own models.
//
// The game gives most of a suit a single texel of its texture, so a picture of its own is not enough: the painter lays the
// model out anew. A .suit file has the game's vertices with those coordinates and the picture. The renderer (d3d12.cpp) finds
// the model's draws by their vertices, draws the file's with the same bones and has the pixel shader read the file's picture.
// Which one is worn is Settings::painted_suit, the file's name without .suit; none by default. Format: suitfile.py.
#include <cstdint>
#include <string>
#include <vector>

#include "gpu/ui_pack.h"
#include "gpu/vertex.h"

namespace gpu::painted_suit {

struct Entry {
    std::string id, name;  // UTF-8
    std::string model;     // klasik, siyah, gures, arachno, kapusonlu, peter
};
std::vector<Entry> List();  // any thread; looks at the folder once a second at the most
bool Available();
// the suit's picture for the costume page, kIcon x kIcon BGRA, from the end of its file; false: it has none (an older export)
constexpr uint32_t kIcon = 128;
bool Icon(const std::string& id, std::vector<uint8_t>& bgra);
// worn instead of the setting's while the costume page shows it: a suit, "" for the game's own, null for the setting's
void Preview(const char* id);
// for a scene, any thread: worn instead of the setting's until it is given back with null; "" for the game's own. It shows on the
// costume it was made on: kMaskless, Peter in the suit without the mask, on the classic one. False: there is no such file
constexpr const char* kMaskless = "hazir.maskesiz";
bool Stage(const char* id);
// somebody else in the game's classic model in the same picture (src/retail/echo.cpp): what is drawn of it that far from the
// camera or farther wears the other suit, 0: nobody. Ready: the file has been read (the first call has that done) and the model
// it is made for was drawn within the last second
void OtherBeyond(float metres);
bool OtherReady(const char* id);

struct Section {
    uint32_t vertices = 0, indices = 0;  // the game's own draw
    float first[3] = {};
    uint32_t picture = 0, finish = 0;    // the suit's last picture: the round shadings
    std::vector<uint8_t> vertex;         // 32 bytes each
    std::vector<uint16_t> index;         // triangles
};
struct Suit {
    std::vector<Section> sections;
    std::vector<ui_pack::Picture> pictures;
};

// render thread. The suit worn now, null without; generation goes up whenever it is another one or was exported anew
const Suit* Worn(uint32_t& generation);
const Section* Find(const Suit& suit, const Assembled& a);
const Suit* Other(const Assembled& a, float away);  // null: this draw is not theirs
void Swap(const Section& section, Assembled& a);  // the draw with the file's vertices and triangles

// the draw's shaders with the picture's own coordinates and finish: to be the last change made to them
std::string Vertex(std::string hlsl);
std::string Pixel(std::string hlsl);

}  // namespace gpu::painted_suit
