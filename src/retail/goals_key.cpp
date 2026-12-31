// The city goals on a key of their own (settings kKeyGoals, Tab): from play or the pause menu to the pause menu's first
// page, CITY GOALS, and from there back to play. The game has no such way in, so the controller's own presses walk it:
// start, up to the first line, A; start again to leave. Each press waits for the page it is meant for.
#include <chrono>

#include "core/input.h"

namespace {
using clock_type = std::chrono::steady_clock;
enum class Step { None, Pause, Pick };
Step g_step = Step::None;
bool g_page = false;  // the goals are open
clock_type::time_point g_until, g_next, g_picked;

void Press(uint32_t button) {
    const auto now = clock_type::now();
    if (now < g_next || input::InjectBusy()) return;
    input::InjectPress(button);
    g_next = now + std::chrono::milliseconds(200);  // the menu may not have taken it: again
}
}  // namespace

// each frame of the game, before its own
void GoalsKeyFrame(bool playing, bool paused) {
    const auto now = clock_type::now();
    if (!paused) g_page = false;
    if (input::TakeGoalsKey() && (playing || paused)) {
        if (g_page) {
            input::InjectPress(input::kMenuStart);
            return;
        }
        // elsewhere in the pause (another of its pages, a dialog) nothing takes it, and it lapses
        g_step = playing ? Step::Pause : Step::Pick;
        g_until = now + std::chrono::milliseconds(playing ? 2500 : 300);
        g_next = {};
    }
    if (g_step == Step::None) return;
    if (now > g_until || !(playing || paused)) g_step = Step::None;
    else if (g_step == Step::Pause && paused) g_step = Step::Pick, g_next = {};
    else if (g_step == Step::Pause && g_next == clock_type::time_point{}) Press(input::kMenuStart);  // once
}

// the pause menu is drawn with this line chosen and no dialog up; open: CITY GOALS can be picked (in a mission it is
// grey: the key then only opens and closes the pause menu)
void GoalsKeyRoot(int line, bool open) {
    if (!open) {
        g_page = true;
        g_step = Step::None;
        return;
    }
    // it is still drawn for a moment while it gives way to the page
    if (clock_type::now() - g_picked > std::chrono::seconds(1)) g_page = false;
    if (g_step != Step::Pick) return;
    if (g_until < clock_type::now() + std::chrono::milliseconds(200)) g_until = clock_type::now() + std::chrono::milliseconds(200);
    Press(line == 0 ? input::kMenuA : input::kMenuUp);
}

// a line of the pause menu was picked
void GoalsKeyPicked(int line) {
    g_page = line == 0;
    g_picked = clock_type::now();
    g_step = Step::None;
}
