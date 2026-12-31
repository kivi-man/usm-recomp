// The movements of the people in the city between two of their poses (charanimtype, vtable 0x00477550).
//
// Passers-by do not move as the hero does: their animations are ready poses, 48 bytes each, 30 a second. 0x001A90D0 works
// out between which two the moment lies and how far, but 0x001A9220 unpacks only the second of them. On the console, with
// 30 pictures a second, nobody saw it; at 60 the body glides on with every picture while the limbs stand in every other.
#include <cmath>
#include <cstring>

#include "core/agent.h"
#include "cpu/x86_ops.h"

X86_EXTERN_FUNC(__imp__sub_001A9650);

X86_FUNC(sub_001A9650) {  // unpacks the pose at esi to edi, for 0x001A9220 alone: its animation in ebp, its own places above our return address
    constexpr uint32_t kPose = 48;
    constexpr int kFloats = 0xA0 / 4;  // what is unpacked; the way the body went comes after it and is right already
    const uint32_t esp = ctx.esp, mine = esp + 4, to = ctx.edi;
    const uint32_t anim = X86_MEM32(ctx.ebp + 0x10), count = X86_MEM32(anim + 0x60), poses = X86_MEM32(mine + 0xC);
    const uint32_t next = X86_MEM32(mine + 0x2C), last = X86_MEM32(mine + 0x14);
    const float part = X86_MEMF32(mine + 0x10), when = X86_MEMF32(mine + 0x30);
    const bool round = X86_MEM8(anim + 0x34) & 1;
    if (ctx.esi != poses + next * kPose || last >= count || next >= count || last == next || !(part >= 0 && part < 1) || (!round && when >= 1) ||
        (agent::On() && agent::Knob("nopedblend") == 1))
        return __imp__sub_001A9650(ctx, base);
    const uint32_t second = ctx.esi;
    ctx.esi = poses + last * kPose;
    __imp__sub_001A9650(ctx, base);
    ctx.esi = second;
    if (part == 0) return;
    float a[kFloats], b[kFloats];
    std::memcpy(a, X86_HOST(to), sizeof a);
    ctx.esp = esp;  // its return address is still there
    __imp__sub_001A9650(ctx, base);
    std::memcpy(b, X86_HOST(to), sizeof b);
    // all are places, angles or halves of small turns, but for three whole turns (hips, both hands)
    for (int i = 1; i < kFloats; i++) {
        if (i != 0x10 / 4 && i != 0x50 / 4 && i != 0x60 / 4) {
            b[i] = a[i] + (b[i] - a[i]) * part;
            continue;
        }
        float same = 0, whole = 0;
        for (int k = 0; k < 4; k++) same += a[i + k] * b[i + k];
        for (int k = 0; k < 4; k++) {
            b[i + k] = a[i + k] * (1 - part) + b[i + k] * (same < 0 ? -part : part);
            whole += b[i + k] * b[i + k];
        }
        if (whole > 1e-6f) for (int k = 0; k < 4; k++) b[i + k] /= std::sqrt(whole);
        i += 3;
    }
    std::memcpy(static_cast<uint8_t*>(X86_HOST(to)) + 4, b + 1, sizeof b - 4);
}
