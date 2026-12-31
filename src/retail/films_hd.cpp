// Upscaled films in the place of the game's (sdk/runtime/app/films_hd.h): which frame of the XMV a texture holds.
//
// The film player (its struct at 0x5071E0 + 0x70 * player) calls XMVDecoder_GetNextFrame (0x003BD2ED: decoder, surface,
// result, time) until a frame is due; result 1 says one was written to the surface. The decoder keeps its time in
// milliseconds at +0xE4. Times and not a count: the XMVs leave out frames that repeat the one before (28 in a row at one
// place in the first film).
#include "cpu/x86_ops.h"

#ifdef _WIN32
#include "app/films_hd.h"
#include "core/log.h"
#include "kernel/memory.h"

X86_EXTERN_FUNC(__imp__sub_003BD2ED);
X86_FUNC(sub_003BD2ED) {
    const uint32_t decoder = X86_MEM32(ctx.esp + 4), surface = X86_MEM32(ctx.esp + 8), result = X86_MEM32(ctx.esp + 12);
    __imp__sub_003BD2ED(ctx, base);
    if (surface && result && X86_MEM32(result) == 1)
        films_hd::Shown(mem::VirtualFromPhysical(X86_MEM32(surface + 4)), int(X86_MEM32(decoder + 0xE4)));
}
#endif
