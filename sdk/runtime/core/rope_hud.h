#pragma once
// usm-recomp: what the web rope shows over the picture (src/retail/web_ropes.cpp sets it, app/rope_hud.cpp draws it)
#include <atomic>
#include <cstdint>

namespace rope_hud {
enum class Hint : uint32_t { None, LeftFull, RightFull, BothFull, Snap };
inline std::atomic<uint32_t> aim{0};   // 0 no crosshair, 1 nothing there to hold a web, 2 there is
inline std::atomic<uint32_t> hint{0};  // a Hint in the low byte, above it a count that goes up with each
inline std::atomic<uint32_t> beat{0};  // goes up with each picture of the game: without it everything goes away
inline void Say(Hint h) { hint = ((hint >> 8) + 1) << 8 | uint32_t(h); }
}  // namespace rope_hud
