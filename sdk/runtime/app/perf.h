#pragma once
// usm-recomp: the performance display (perf.cpp): where a frame's time goes and what the game takes of the processor,
// the graphics card and the memory. F2 steps it: off, small, detailed.
#include <cstdint>

namespace app::perf {

int Mode();  // 0 off, 1 small, 2 detailed: the setting, or the agent knob "perf" (-1 off)
void Frame(double limit, uint64_t slept_ns);  // the game's thread, after each frame's wait: the frame limit and the wait
void Draw();                                  // render thread, inside the ImGui frame, UiLock held

}  // namespace app::perf
