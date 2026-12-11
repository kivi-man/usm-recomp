// The pause menu's OPTIONS line opens the settings menu (sdk/runtime/app/menu.cpp) in place of the game's options
// page, so every setting is in one place in the game's look. The game's page (sound and music levels, vibration,
// camera inversion, the controller picture) stays one line away: the menu's "game sound, music and vibration" line
// closes it and confirms OPTIONS again, and that press reaches the game's page.
//
// pause_menu_root::OnCross (0x001D52F0, debug 0x00D01F10), thiscall, one stack argument (ret 4): with no dialog up
// ([this+0x30] 0, byte [this+0x2C] 0, byte [this+0xF8] 0) it switches on the chosen line [this+0xB0]: 0 city goals,
// 1 save, 2 load, 3 options, 4 message log, 5 unlockables, 6 credits, 7 exit.
#include "app/app.h"
#include "core/log.h"
#include "cpu/x86_ops.h"

X86_EXTERN_FUNC(__imp__sub_001D52F0);
X86_FUNC(sub_001D52F0) {
    const uint32_t self = ctx.ecx;
    const bool options = self && X86_MEM32(self + 0x30) == 0 && X86_MEM8(self + 0x2C) == 0 &&
                         X86_MEM8(self + 0xF8) == 0 && X86_MEM32(self + 0xB0) == 3;
    if (!options || app::TakeGameOptionsPass()) return __imp__sub_001D52F0(ctx, base);
    app::OpenMenuFromGame();
    ctx.esp += 8;  // ret 4: the return address and the argument
}
