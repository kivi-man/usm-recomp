// The game's frame limiter waits by spinning: app::tick (0x0017D3C0) reads GetTickCount (0x00341008: the kernel's
// KeTickCount, which the host's clock thread moves every millisecond) again and again until the frame's time is up,
// at 0x0017D442..0x0017D4B2 (the least time a frame, [0x0050784C]) and 0x0017D5A8..0x0017D5D3. On the console the CPU
// was the game's alone; here a core runs flat out between frames, most of each 30 fps frame: a phone heats.
// A read from those two loops that comes within a few milliseconds of the last one from there (the loop going round,
// not the frame's first look) sleeps half a millisecond first. The count moves by whole milliseconds, so the frames
// keep their times.
#include <chrono>
#include <thread>

#include "cpu/x86_ops.h"

X86_EXTERN_FUNC(__imp__sub_00341008);
X86_FUNC(sub_00341008) {  // GetTickCount
    const uint32_t ret = X86_MEM32(ctx.esp);
    if (ret == 0x0017D447u || ret == 0x0017D5ADu) {
        using clock = std::chrono::steady_clock;
        static thread_local clock::time_point last[2];
        auto& l = last[ret == 0x0017D5ADu];
        const auto now = clock::now();
        if (now - l < std::chrono::milliseconds(4)) std::this_thread::sleep_for(std::chrono::microseconds(500));
        l = clock::now();
    }
    __imp__sub_00341008(ctx, base);
}
