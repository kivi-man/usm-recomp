// The game's frame limiter waits by spinning: app::tick (0x0017D3C0) reads GetTickCount (0x00341008: the kernel's
// KeTickCount, which the host's clock thread moves every millisecond) again and again until the frame's time is up,
// at 0x0017D442..0x0017D4B2 (the least time a frame, [0x0050784C]) and 0x0017D5A8..0x0017D5D3. On the console the CPU
// was the game's alone; here a core runs flat out between frames, most of each 30 fps frame: a phone heats.
// A read from those two loops that comes within a few milliseconds of the last one from there (the loop going round,
// not the frame's first look) sleeps half a millisecond first. The count moves by whole milliseconds, so the frames
// keep their times.
// The second loop waits for more than 0.0333 s of whole milliseconds, 34, and with the frame's ends that made 28.5
// frames a second: at 30 it now ends two early and app::Pace (sdk/runtime/app/main.cpp) keeps a true 30.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/kernel.h"

X86_EXTERN_FUNC(__imp__sub_00341008);

namespace {
bool Free() {
    if (const uint32_t held = app::g_rate_held) return held != 30;
    return app::Get().frame_rate != 30 || (agent::On() && agent::Knob("fps") > 30);
}
float g_seconds = 1 / 30.0f;
}  // namespace

float DeveloperSpeed();  // developer.cpp: slow motion
float FrameSeconds() { return g_seconds; }  // the time step of the game's frame

X86_FUNC(sub_00341008) {  // GetTickCount
    const uint32_t ret = X86_MEM32(ctx.esp);
    if (ret == 0x0017D447u || ret == 0x0017D5ADu) {
        using clock = std::chrono::steady_clock;
        static thread_local clock::time_point last[2];
        auto& l = last[ret == 0x0017D5ADu];
        const auto now = clock::now();
        const bool again = now - l < std::chrono::milliseconds(4);
        if (again) std::this_thread::sleep_for(std::chrono::microseconds(500));
        l = clock::now();
        if (again) app::g_idle_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(l - now).count());
    }
    __imp__sub_00341008(ctx, base);
    if (ret == 0x0017D5ADu) {
        // At another rate Pace alone waits, but only a turn that showed a picture has been through it. While a mission
        // loads, its panel is drawn 4 times a second and the turns between show nothing: those keep the game's own wait.
        // Without it they ran by the hundred a second, and the first mission never got past its comic cut scene.
        const bool paced = app::g_paced.exchange(false) || (agent::On() && agent::Knob("freeturns") > 0);
        ctx.eax += Free() && paced ? 1000 : 2;
    }
}

// The game's logic takes the time of the last frame, not a fixed 1/30: app::tick measures it, holds it to 0.067 s at most
// and hands it on. It measures whole milliseconds, though: at 60 a second its steps go 16, 17, 17 and at 144 some are a
// sixth too long, which shows as shaking. The step is worked out again here from the host's finer clock and evened out;
// what it is off by is made up over the next frames, so the game's time stays the real time. Called between tick's
// measuring and its use of it: [esp+0x0C] the step, [esp+0x10] the time before it is held, and their two copies.
X86_EXTERN_FUNC(__imp__sub_0032D9C0);
X86_FUNC(sub_0032D9C0) {
    if (X86_MEM32(ctx.esp) == 0x0017D4F3u) {
        using clock = std::chrono::steady_clock;
        static clock::time_point last = clock::now();
        static double even = 0, behind = 0;
        const auto now = clock::now();
        const double took = std::chrono::duration<double>(now - last).count() * kernel::g_time_scale * DeveloperSpeed();
        last = now;
        app::g_game_frame = true;
        const uint32_t tick = ctx.esp + 4;
        if (took > 0.05) {
            even = behind = 0;  // a hitch: the game's own measure
        } else {
            even = even > 0 ? even + (took - even) * 0.1 : took;
            double step = even + behind * 0.1;
            if (std::fabs(took - even) > even * 0.5) step = took + behind, even = took;
            step = std::clamp(step, even * 0.5, 0.05);
            behind += took - step;
            for (uint32_t at : {tick + 0x0C, tick + 0x10, 0x005066C8u, 0x005064A0u}) X86_MEMF32(at) = float(step);
        }
        std::memcpy(&g_seconds, X86_HOST(tick + 0x0C), 4);
        if (agent::On() && agent::Knob("tplog") > 1) LOGI("step %.5f took %.5f", g_seconds, took);
    }
    __imp__sub_0032D9C0(ctx, base);
}

// spiderman_camera's frame_advance works out how fast its target goes from how far it went since the last frame, and
// takes 1/30 s for that frame (0x000B55C6): at 60 a second the camera thought the hero half as fast.
X86_EXTERN_FUNC(__imp__sub_000AEF00);
X86_FUNC(sub_000AEF00) {  // camera_target_info(out, seconds, where it was, ...)
    if (X86_MEM32(ctx.esp) == 0x000B55DEu) X86_MEMF32(ctx.esp + 8) = g_seconds;
    __imp__sub_000AEF00(ctx, base);
}

// game::frame_advance slows the world for five frames when the hero lands a heavy blow ([0x0050760C] counts them down,
// each with its own speed: 0.7, 0.4, 0.2, 0.1, 1.25). Five frames of 1/30 s: at a higher rate each of the five is held
// until its thirtieth of a second is over, or the blow would lose its weight.
X86_EXTERN_FUNC(__imp__sub_0013B2A0);
X86_FUNC(sub_0013B2A0) {
    constexpr uint32_t kLeft = 0x0050760Cu;
    static float held = 0;
    static double asked = 0;  // agent knob "hitstop": each new value is such a blow
    if (agent::On() && agent::Knob("hitstop") != asked) asked = agent::Knob("hitstop"), X86_MEM32(kLeft) = 5;
    const int32_t left = int32_t(X86_MEM32(kLeft));
    __imp__sub_0013B2A0(ctx, base);
    if (left <= 0) {
        held = 0;
    } else if (int32_t(X86_MEM32(kLeft)) == left - 1) {
        held += g_seconds;
        if (held < 1 / 30.0f - 0.002f) X86_MEM32(kLeft) = uint32_t(left);
        else held = 0;
    }
    if (left > 0 && agent::On() && agent::Knob("tplog") > 1) LOGI("hitstop %d of %.4f s", left, g_seconds);
}
