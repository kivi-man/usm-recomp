// The game gives vertex and texture memory back with XPhysicalFree (0x00340EF9), after D3DDevice_BlockUntilIdle
// (0x00405850; nglDestroyMesh 0x002FB130, the textures' and palettes' release): the console's GPU reads that memory after
// the draw call returned. Our render thread does too, but the library's own wait ends in D3D_BlockOnTime, a no-op here.
// That did not show while write combined blocks were never really freed (MmQueryAddressProtect, kernel/xboxkrnl.cpp); now
// they are, and a new owner may write there at once. The wait is here and not in BlockUntilIdle, which the game also calls
// twice a frame (0x00308733) with nothing to give back: that would hold it up for nothing.
#include "cpu/x86_ops.h"

void D3DWaitForDraws();  // sdk/runtime/xdk/d3d8.cpp

X86_EXTERN_FUNC(__imp__sub_00340EF9);
X86_FUNC(sub_00340EF9) {  // XPhysicalFree(p)
    D3DWaitForDraws();
    __imp__sub_00340EF9(ctx, base);
}
