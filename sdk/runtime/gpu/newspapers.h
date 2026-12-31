#pragma once
// The three front pages that lie by the grave at the end (gpu/story_stage.cpp): a newspaper's page with its real text, set here
// with the system's fonts, and its photographs out of assets/papers.bin (tools/papers.py), or simple ones drawn here without it.
#include <cstdint>
#include <vector>

namespace gpu::newspapers {

constexpr int kWide = 1536, kTall = 2048;

// the pages one after another, a byte a point: 0 ink, 255 paper. Takes a part of a second: not for a frame's thread
std::vector<uint8_t> Make(bool turkish);

}  // namespace gpu::newspapers
