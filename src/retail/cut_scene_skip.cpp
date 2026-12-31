// Skipping films and cut scenes.
//
// 1. A skipped cut scene goes quiet at once. cut_scene_player::frame_advance (0x002E4F30, the player in eax) ends a scene
// that is skipped: by a press ([+0xE2]), or because a film or a scene before it was skipped less than 3 s ago ([+0x154],
// which movie_manager::load_and_play_movie sets too). It stops the scene's own sound, but not what the mission's script
// started beside it: after the first film "Our fathers died making me, now it's your turn" (9.9 s) went on over the fight.
// The game marks such lines CINEMATIC (the name of a wave's group, [wave+0x10]+0x108) and has
// sound_manager::kill_all_cinematic_sounds (0x00124920) for them, which only a script function calls (0x0021DE9A), and not
// here. So it is called when a scene was skipped.
//
// 2. A film of the story cannot be skipped in its first seconds. movie_manager::force_exit (0x001C5E20) takes A and start
// from 0.5 s on, but the first film is black for about a second and fades in over the next: a press then (one too many
// from the menu before) took the film and the scene after it away before there was a picture. The game sees a press only
// once, as it goes down, so one that is not taken here does not count later. Films the menus play (the logos, the title's
// attract film, the unlockables) stay as they were: their calls are kMenus.
#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>

#include "core/agent.h"
#include "core/input.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

namespace {
constexpr uint32_t kFilmTime = 0x00507AA4;  // seconds the film has run
constexpr float kLeast = 3;
constexpr uint32_t kMenus[] = {0x001CAD67, 0x001CAD7F, 0x001CAD97, 0x001EAA7C, 0x001DB91F, 0x001F3FFB};
std::string g_name;
bool g_story = false;

const char* InUse() {
    const input::Device d = input::ActiveDevice();
    return d == input::Device::Keyboard ? "keyboard" : "controller";
}
}  // namespace

// src/retail/intro.cpp, around load_and_play_movie
void FilmBegins(const char* name, uint32_t ret) {
    g_name = name;
    g_story = std::find(std::begin(kMenus), std::end(kMenus), ret) == std::end(kMenus);
}

void FilmEnds(uint8_t* base, bool skipped) {
    LOGI("film %s: %s at %.1f s", g_name.c_str(), skipped ? "skipped" : "over", X86_MEMF32(kFilmTime));
}

X86_EXTERN_FUNC(__imp__sub_001C5E20);
X86_FUNC(sub_001C5E20) {
    __imp__sub_001C5E20(ctx, base);
    if (!ctx.eax) return;
    const float t = X86_MEMF32(kFilmTime);
    const bool early = g_story && t < kLeast && !(agent::On() && agent::Knob("skipearly") > 0);
    LOGI("film %s: a press at %.2f s (%s)%s", g_name.c_str(), t, InUse(), early ? ", too early to skip it" : "");
    if (early) ctx.eax = 0;
}

X86_EXTERN_FUNC(sub_00124920);
X86_EXTERN_FUNC(__imp__sub_002E4F30);
X86_FUNC(sub_002E4F30) {
    const uint32_t player = ctx.eax;
    const bool played = X86_MEM8(player + 0xE1) != 0;
    __imp__sub_002E4F30(ctx, base);
    if (!played || !X86_MEM8(player + 0xE2) || X86_MEM8(player + 0xE1)) return;  // +0xE2: skipped, +0xE1: a scene plays
    if (agent::On() && agent::Knob("sublog") > 0) agent::Out("cut scene skipped");
    if (agent::On() && agent::Knob("skipsound") > 0) return;  // as the game does, to compare
    const X86Context kept = ctx;
    X86_PUSH32(0);
    sub_00124920(ctx, base);
    ctx = kept;
}
