#pragma once
// The game's 2D pictures at eight times their size (tools/ui_upscale.py makes them on the player's own PC), found by
// the hash of the texture they stand in for. Folder: assets/ui_4k beside the executable or above it, as the game's;
// in Turkish those of assets/ui_4k_tr come first. Each folder is also one Zstandard pack beside it, assets/ui_4k.pack
// (tools/tex_pack.py, which has the format): a loose file that is not the one packed wins over the pack.
#include <cstdint>
#include <memory>
#include <new>
#include <utility>
#include <vector>

#include "gpu/texture.h"

namespace ui_pack {

// bytes that are not cleared first: a picture has up to 22 MB, all of them written right after
template <class T>
struct Raw : std::allocator<T> {
    template <class U>
    struct rebind { using other = Raw<U>; };
    Raw() = default;
    template <class U>
    Raw(const Raw<U>&) {}
    template <class U>
    void construct(U* p) { ::new (static_cast<void*>(p)) U; }
    template <class U, class... A>
    void construct(U* p, A&&... a) { ::new (static_cast<void*>(p)) U(std::forward<A>(a)...); }
};

struct Picture {
    uint32_t width = 0, height = 0, levels = 0;  // BC7, levels one after another
    std::vector<uint8_t, Raw<uint8_t>> data;
};

bool Available();  // there is a pack
// level 0 as DecodeLevel gives it (tightly packed): fills out when the pack has a picture for it. Threads read and unpack
// it, several at once; the caller waits for them, so that the game's small picture never shows first
bool Find(const gpu::TextureDesc& d, const std::vector<uint8_t>& level0, Picture& out);
// agent knob "uilog 2": <exe>/agent/tex/<hash>_<width>x<height>_<format>_<linear>_<pitch>_<levels>.bin
void Dump(const gpu::TextureDesc& d, const std::vector<uint8_t>& level0, uint32_t pitch);

// The rest of the game's textures at 2048 at the most (tools/tex_upscale.py), in assets/tex_2k: read by threads of their
// own, as the city streams in while the player moves.
bool WorldAvailable();
// the pack's name (hash) for a texture, 0 when it has none
uint64_t FindWorld(const gpu::TextureDesc& d, const std::vector<uint8_t>& level0);
// true once the picture is read, and hands it out; else asks for it, to be called again later. An unreadable one comes
// out empty (levels 0)
bool TakeWorld(uint64_t hash, Picture& out);

// Height maps for some of them (tools/tex_height.py), in assets/tex_pom, the same way: BC4, and how deep they go in
// tile widths
bool HeightAvailable();
uint64_t FindHeight(const gpu::TextureDesc& d, const std::vector<uint8_t>& level0, float& depth);
bool TakeHeight(uint64_t hash, Picture& out);

}  // namespace ui_pack
