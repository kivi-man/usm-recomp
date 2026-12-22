// The game's operator delete (__builtin_delete, 0x00349B89) frees the heap block whose address its operator new left
// in the word before the object: vec_delete([(p & ~3) - 4]). When the Venom chapter's Wolverine cut scene
// (V02_WOLVERINE) ends and its actors are destroyed (actor::common_destruct -> mesh_buffers::end_buffering ->
// nglDestroyMesh 0x002FB130 -> the mesh section destructor 0x003547A0 -> tlMemFree of the section's vertex data at
// +0x44), that word holds 0x000000FF: something wrote just before the vertex data. RtlFreeHeap (0x00347A2D) then read
// guest 0xF4 and the game crashed, at the same place on every try.
// A heap block is never below 64 KB (that memory is never handed out), so such a word is not freed: the object is
// leaked, and the words around it are logged, for finding what wrote there.
#include <cstdint>
#include <cstdio>

#include "core/log.h"
#include "cpu/x86_ops.h"

namespace {
constexpr uint32_t kLowest = 0x10000;  // the lowest guest address a heap block can have
}  // namespace

X86_EXTERN_FUNC(__imp__sub_00349B89);
X86_FUNC(sub_00349B89) {  // __builtin_delete(p)
    const uint32_t p = X86_MEM32(ctx.esp + 4);
    if (p >= kLowest) {
        const uint32_t q = p & ~3u, block = X86_MEM32(q - 4);
        if (block != 0 && block < kLowest) {  // 0 is a no-op in vec_delete, as on the console
            static int logged = 0;
            if (logged++ < 8) {
                char words[16 * 9 + 1];
                for (uint32_t i = 0; i < 16; i++) std::snprintf(words + i * 9, 10, "%08X ", X86_MEM32(q - 0x20 + i * 4));
                LOGW("delete %08X (from %08X): the heap block word before it is %08X, not freed; %08X..: %s", p,
                     X86_MEM32(ctx.esp), block, q - 0x20, words);
            }
            ctx.esp += 4;  // ret (cdecl)
            return;
        }
    }
    __imp__sub_00349B89(ctx, base);
}
