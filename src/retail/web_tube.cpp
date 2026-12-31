// The lines of the hero's two swings (web_polytube). ai::swing_inode::init_swingers makes them and leaves their addresses at
// 0x0050EA30, a swing each 0x9C; cleanup_swingers destroys them (another hero, a load, the swing taken away) and leaves the
// addresses as they are. The game does not look at them then: it asks the inode (+0x1C) whether there are any. Who draws or
// watches webs from outside has no inode, so here is what every other entity of the game is known by: its handle, which the
// table at 0x00501730 stops knowing once it is destroyed, however that came about.
#include "cpu/x86_ops.h"
#include "core/agent.h"

X86_EXTERN_FUNC(__imp__sub_00063300);

namespace {
constexpr uint32_t kHandles = 0x00501730, kFirst = 0x0050EA30, kEach = 0x9C, kHand = 0x0050E9DC;
uint32_t g_tube[2] = {}, g_hand[2] = {};  // the handles, and the names of the hands they come from
}  // namespace

// the line of the hero's first or second swing while there is one, or 0; hand: the name of its hand's bone
uint32_t SwingTube(uint8_t* base, uint32_t which, uint32_t* hand) {
    const uint32_t handle = g_tube[which], i = handle & 0x3FFF, table = X86_MEM32(kHandles);
    if (!handle || i >= 0x2800 || !table || X86_MEM32(table + i * 8 + 4) != handle) return 0;
    if (hand) *hand = g_hand[which];
    return X86_MEM32(table + i * 8);
}

X86_FUNC(sub_00063300) {  // ai::swing_inode::frame_advance(seconds), this in ecx: the first time it goes on into init_swingers (0x00067660)
    const bool had = X86_MEM8(ctx.ecx + 0x1C);
    __imp__sub_00063300(ctx, base);
    if (had) return;
    for (uint32_t i = 0; i < 2; i++) {  // now both are there for certain
        const uint32_t tube = X86_MEM32(kFirst + i * kEach), hand = X86_MEM32(kHand + i * kEach);
        g_tube[i] = tube ? X86_MEM32(tube + 0x1C) : 0;
        g_hand[i] = hand ? X86_MEM32(hand + 0x10) : 0;
    }
    if (agent::On()) agent::Out("swing lines made: %X %X", g_tube[0], g_tube[1]);
}
