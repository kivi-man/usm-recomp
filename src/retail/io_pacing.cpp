// Why loading was bound to time (and so looked bound to frames), and the fix.
//
// The game reads its packs through NFL, its file layer. NFL runs a thread of its own (retail 0x0032D950,
// debug 0x01030C90), whose loop is:
//
//     for (;;) {
//         WaitForSingleObject(nfl_event, INFINITE);
//         busy = nflUpdateDrivers();   // 0x0032D830: polls each driver, starts the next request
//         if (busy) { Sleep(30); SwitchToThread(); }
//     }
//
// A driver reads asynchronously: ReadFileEx with a completion routine (0x0032ED70), and its poll (0x0032EE20) is
// SleepEx(0, TRUE), which is where that routine runs. Sleep(30) is not alertable, so a read that is done waits for
// the next poll, 30 ms later; then the next 128 KB read starts. That is one 128 KB read per 30 ms, about 4 MB/s,
// close to the Xbox DVD drive's own speed, so on the console the sleep cost nothing. Here a read is done as soon
// as it starts, and the sleep is all of the time: the front end's LOADING screen took ~8 s for ~30 MB.
//
// The fix: that one Sleep(30) (called from 0x0032D99B) sleeps 1 ms. The thread still gives way to others while a
// driver is busy; every other Sleep in the game is unchanged.
// Debug knob: agent knob "nflsleep" (ms, -1 = the original 30).
//
// The save (the "Loading game progress" screen) is read the same way, by frames. The memory unit code keeps its
// current step in [0x004FD168] (0x003405A0 writes, 0x00340640 reads; 0 when there is none), and its update
// (0x00340B50, called once a frame) runs that step once. A read step takes the last read's result
// (GetOverlappedResult), starts the next 512-byte overlapped read and says "again" (-0x11; the update then returns
// 1): one 512-byte read a frame, ~100 frames for the save, ~3.5 s at 30 fps. On the console a 512-byte memory unit
// read took about a frame. The fix: while the read step says "again", the update runs it again in the same frame, for at
// most 8 ms and 4096 steps, so a slow disk or a stuck step still cannot hold a frame.
// Debug knob: agent knob "mupace" -1 = one step a frame, as the original.
#include <chrono>

#include "core/agent.h"
#include "cpu/x86_ops.h"

namespace {

constexpr uint32_t kNflLoopSleepReturn = 0x0032D9A0;  // the return address of the loop's Sleep(30)
constexpr uint32_t kSleepMs = 1;

constexpr uint32_t kMuStep = 0x004FD168;                          // the memory unit's current step
constexpr uint32_t kMuReadStep = 0x00340640;  // (0x003405A0 is the write step)
constexpr int kMuMaxSteps = 4096;
constexpr auto kMuBudget = std::chrono::milliseconds(8);

}  // namespace

// 0x003420B3: Sleep(ms) (stdcall: SleepEx(ms, FALSE))
X86_EXTERN_FUNC(__imp__sub_003420B3);
X86_FUNC(sub_003420B3) {
    if (X86_MEM32(ctx.esp) == kNflLoopSleepReturn && X86_MEM32(ctx.esp + 4) == 30) {
        double knob = agent::Knob("nflsleep");
        if (knob >= 0) X86_MEM32(ctx.esp + 4) = knob > 0 ? uint32_t(knob) : kSleepMs;
    }
    __imp__sub_003420B3(ctx, base);
}

// 0x00340B50: the memory unit's update, once a frame; returns (al) 1 while its step is not done
X86_EXTERN_FUNC(__imp__sub_00340B50);
X86_FUNC(sub_00340B50) {
    const uint32_t ret = X86_MEM32(ctx.esp);
    __imp__sub_00340B50(ctx, base);
    if (agent::Knob("mupace") < 0) return;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kMuMaxSteps && (ctx.eax & 0xFF) == 1; i++) {
        const uint32_t step = X86_MEM32(kMuStep);
        if (step != kMuReadStep) break;  // writes keep the original pace: they are rare, short, and the save is precious
        if (std::chrono::steady_clock::now() - start >= kMuBudget) break;
        ctx.esp -= 4;  // the original's ret took the return address: call it again as from the same place
        X86_MEM32(ctx.esp) = ret;
        __imp__sub_00340B50(ctx, base);
    }
}
