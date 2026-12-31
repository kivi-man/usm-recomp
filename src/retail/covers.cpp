// The unlockable comic covers page, for tests: with the agent's "set allcovers 1" every cover shows as found, without a
// save that has them. Nothing is stored.
#include "core/agent.h"
#include "cpu/x86_ops.h"

X86_EXTERN_FUNC(__imp__sub_001F98B0);
X86_FUNC(sub_001F98B0) {  // covers: is the cover of this number found? (gv_unlockable_covers), ret 4
    if (agent::On() && agent::Knob("allcovers") > 0) {
        ctx.eax = 1;
        ctx.esp += 8;
        return;
    }
    __imp__sub_001F98B0(ctx, base);
}
