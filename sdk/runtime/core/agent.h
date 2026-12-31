#pragma once
// usm-recomp addition: agent mode (USM_AGENT=1), for testing in the background without disturbing the desktop.
// - window off screen, never activated, not in the taskbar; no display mode changes, splash or message boxes
// - no sound output (the mixer still runs at real time), no real controllers: port 0 takes commands only
// - commands: lines appended to <exe dir>/agent/cmd.txt, answers in agent/out.txt, agent/status.txt every second
// See AGENT.md in the project root for the command list.
#include <cstdint>
#include <string>

#include "core/input.h"

namespace agent {

bool On();
// once per presented frame, from the device's Swap (any thread that presents)
void Frame(uint32_t frame);
// controller port state from commands (port 0 only)
void Pad(int port, input::Pad& p);
// mouse counts from "mouse DX DY SECS" since the last call (input::TakeMouseLook in agent mode)
bool MouseLook(float& dx, float& dy);
bool GoalsKey();  // "goals" since the last call
// the pointer from "cursor X Y" (game grid), "click [left|right] [SECS]", "wheel N": false before any cursor
// command. Downs and wheel are running totals.
bool Pointer(float& x, float& y, uint32_t& moves, uint32_t& left_downs, uint32_t& right_downs, bool& left_held,
             int& wheel);
// a screenshot asked for this frame: the file to write (empty: none)
std::string ShotPath();
std::string UiShotPath();  // "uishot NAME": the back buffer after the overlays, written by the renderer
void ShotDone(const std::string& path, uint32_t w, uint32_t h);
// a frame trace asked for this frame: the file to write the trace to (empty: none)
std::string TracePath();
// runtime replacement of USM_SKIP (debug draw filters); nullptr when off
const char* Skip();
// free numeric knobs commands can set ("set name value"), read by debug code; 0 when unset
double Knob(const char* name);
// knob "lag 1": how long a "press" takes to the screen. The menus' code calls LagChanged when the highlight is drawn
// elsewhere, the renderer LagShown after each present (its count from 1): a line in agent/out.txt
void LagChanged();
void LagShown(uint32_t present);
// a line into agent/out.txt
void Out(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

}  // namespace agent
