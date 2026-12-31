// Direct3D 8 (XDK 5849) entry points the title calls, implemented on the host renderer.
// Resource creation, locking and the XG helpers stay recompiled: they only manage memory.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "app/app.h"
#include "core/agent.h"
#include "core/diag.h"
#include "gpu/backend.h"
#include "gpu/shaders.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"
#include "xdk/layout.h"

using namespace kernel;

// configs written before the SDK knew the name
#ifndef SYM_D3DDevice_BeginPush
#define SYM_D3DDevice_BeginPush FFFFFE00
#define HAS_D3DDevice_BeginPush 0
#endif
#ifndef SYM_D3DDevice_EndPush
#define SYM_D3DDevice_EndPush FFFFFE01
#define HAS_D3DDevice_EndPush 0
#endif
#ifndef HAS_D3D_FvfShader
#define HAS_D3D_FvfShader 0
#endif
#ifndef SYM_D3DDevice_SetPalette
#define SYM_D3DDevice_SetPalette FFFFFE02
#define HAS_D3DDevice_SetPalette 0
#endif
#ifndef SYM_D3DDevice_GetVertexShaderFunction
#define SYM_D3DDevice_GetVertexShaderFunction FFFFFE03
#define HAS_D3DDevice_GetVertexShaderFunction 0
#endif
#ifndef SYM_D3DDevice_LoadVertexShaderProgram
#define SYM_D3DDevice_LoadVertexShaderProgram FFFFFE04
#define HAS_D3DDevice_LoadVertexShaderProgram 0
#endif
#ifndef SYM_D3DDevice_SetVertexShaderInput
#define SYM_D3DDevice_SetVertexShaderInput FFFFFE05
#define HAS_D3DDevice_SetVertexShaderInput 0
#endif
#ifndef SYM_D3DDevice_RunPushBuffer
#define SYM_D3DDevice_RunPushBuffer FFFFFE06
#define HAS_D3DDevice_RunPushBuffer 0
#endif

namespace gpu {
// A/B switch: 0 draws on the title's thread, as before
#ifndef XBE_RENDER_THREAD
#define XBE_RENDER_THREAD 1
#endif
bool g_render_thread = XBE_RENDER_THREAD;
}  // namespace gpu

namespace d3d {

namespace {

// D3D globals of this build
constexpr uint32_t kDevice = SYM(D3D_Device);        // the static CDevice, g_pDevice points at it
constexpr uint32_t kDevicePtr = SYM(D3D_pDevice);
constexpr uint32_t kIndexData = SYM(D3D_IndexData);  // index data base the inline draws read
constexpr uint32_t kDirtyFlags = SYM(D3D_DirtyFlags);
constexpr uint32_t kTextureState = SYM(D3D_DeferredTextureState);  // [4][32]
constexpr uint32_t kRenderState = SYM(D3D_RenderState);            // [166]
constexpr uint32_t kStreams = SYM(D3D_Streams);                    // [16] stride, offset, buffer
constexpr uint32_t kSimpleEncode = SYM(D3D_SimpleRenderStateEncode);

// CDevice fields mirrored so the recompiled getters and resource code see what the XDK would
constexpr uint32_t kDevPush = XDK_CDevice_Push, kDevThreshold = XDK_CDevice_PushThreshold,
                   kDevBaseVertex = XDK_CDevice_BaseVertex, kDevIndexBuffer = XDK_CDevice_IndexBuffer,
                   kDevTextures = XDK_CDevice_Textures, kDevRenderTarget = XDK_CDevice_RenderTarget,
                   kDevDepth = XDK_CDevice_Depth, kDevSwapCount = XDK_CDevice_SwapCount,
                   kDevBackBuffer = XDK_CDevice_BackBuffer, kDevFrontBuffer = XDK_CDevice_FrontBuffer,
                   kDevZScale = XDK_CDevice_ZScale, kDevSuperX = XDK_CDevice_SuperSampleX,
                   kDevSuperY = XDK_CDevice_SuperSampleY, kDevTransforms = XDK_CDevice_Transforms,
                   kDevPalettes = XDK_CDevice_Palettes;
constexpr uint32_t kStageStates = XDK_TextureState_Stage, kStreamSize = XDK_Stream_Size;

gpu::State g_state;
std::unique_ptr<gpu::Backend> g_backend;
std::recursive_mutex g_lock;

std::unordered_map<uint32_t, std::shared_ptr<gpu::VertexShader>> g_vs;
std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> g_ps;
std::array<uint32_t, 3> g_buffers{};  // front, back surfaces
uint32_t g_buffer_count = 2;
uint32_t g_depth = 0;
uint32_t g_scratch_push = 0, g_scratch_size = 0;
uint32_t g_walk = 0;  // first scratch command not read yet

uint32_t Dev(uint32_t off) { return R32(kDevice + off); }
void SetDev(uint32_t off, uint32_t v) { W32(kDevice + off, v); }

// The device's own references: a count in bits 19 to 22 of the resource's first dword. A surface's first one
// also holds its parent. The library's functions do it when the image has them, inlined ones are done here.
void AddRef(X86Context& ctx, uint32_t res) {
    if (!res) return;
#if HAS_D3D_InternalAddRef
    GUEST_CALL(D3D_InternalAddRef, ctx, {res});
#else
    (void)ctx;
    uint32_t common = R32(res);
    if (!(common & 0x780000) && (common & 0x70000) == 0x50000)
        if (uint32_t parent = R32(res + 0x14)) W32(parent, R32(parent) + 0x80000);
    W32(res, R32(res) + 0x80000);
#endif
}
void Release(X86Context& ctx, uint32_t res) {
    if (!res) return;
#if HAS_D3D_InternalRelease
    GUEST_CALL(D3D_InternalRelease, ctx, {res});
#else
    (void)ctx;
    // the library frees a resource nothing holds any more; without its function the memory stays
    auto drop = [](uint32_t r) {
        W32(r, R32(r) - 0x80000);
        if (!(R32(r) & 0x78FFFF)) LOG_FIRST(8, "d3d: resource %08X is not freed, the image has no D3D_InternalRelease", r);
    };
    uint32_t common = R32(res);
    if ((common & 0x780000) == 0x80000 && (common & 0x70000) == 0x50000)
        if (uint32_t parent = R32(res + 0x14)) drop(parent);
    drop(res);
#endif
}

void Walk(uint32_t end);
#if XBE_PUSH_INTERPRET
// usm-recomp: what the title pushed so far is drawn with the state it was pushed under, so a state call reads the
// pending commands before it changes anything (the movies are pushed before the frame's SetPixelShader(0))
inline void PendingWalk() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
}
#else
inline void PendingWalk() {}
#endif

// Hardware commands a caller still pushes go to a scratch buffer, rewound at every request once Walk has read it
uint32_t ScratchPush(uint32_t bytes = 0) {
    Walk(Dev(kDevPush));
    uint32_t need = std::max<uint32_t>(0x10000, (bytes + 0x1FFF) & ~0xFFFu);
    if (need > g_scratch_size) {
        if (g_scratch_push) mem::FreeContiguous(g_scratch_push);
        g_scratch_push = mem::AllocContiguousHost(need, 0x1000);
        g_scratch_size = need;
    }
    SetDev(kDevPush, g_scratch_push);
    SetDev(kDevThreshold, g_scratch_push + g_scratch_size - 0x1000);
    g_walk = g_scratch_push;
    return g_scratch_push;
}

gpu::Surface SurfaceOf(uint32_t header) {
    gpu::Surface s;
    s.header = header;
    if (header) {
        s.data = R32(header + 4);
        s.format = R32(header + 12);
        s.size = R32(header + 16);
    }
    return s;
}

uint32_t NewSurface(uint32_t w, uint32_t h, uint32_t fmt, uint32_t bpp) {
    uint32_t pitch = (w * bpp + 63) & ~63u;
    uint32_t data = mem::AllocContiguousHost(pitch * h, 0x1000);
    uint32_t hdr = mem::AllocSystem(24);
    W32(hdr + 0, 0x000D0001);  // surface, one reference, one internal reference held by the device
    W32(hdr + 4, mem::PhysicalFromVirtual(data));
    W32(hdr + 8, 0);
    W32(hdr + 12, 0x00010021 | (fmt << 8));  // dma A, 2D, one level
    W32(hdr + 16, (w - 1) | (h - 1) << 12 | (pitch / 64 - 1) << 24);
    W32(hdr + 20, 0);
    return hdr;
}

void SyncDeferred() {
    // deferred states live in the title's memory, the inline SetRenderState and SetTextureStageState write them
    for (uint32_t i = gpu::kRsDeferredFirst; i < gpu::kRsComplexFirst; i++) g_state.rs[i] = R32(kRenderState + i * 4);
    for (int s = 0; s < 4; s++)
        for (uint32_t i = 0; i < gpu::kTssBumpEnvMat00; i++) g_state.tss[s][i] = R32(kTextureState + (s * kStageStates + i) * 4);
}

float ZScale(const gpu::Surface& zs) {
    uint32_t f = zs.header ? (zs.format >> 8) & 0xFF : 0x2E;
    return f == 0x2C || f == 0x30 ? 65535.0f : 16777215.0f;
}

bool g_own_constants = false;  // D3DSCM_NORESERVEDCONSTANTS: c-38 and c-37 are the title's

// c-38 and c-37 hold the viewport scale and offset, as D3D_GetViewportOffsetAndScale computes them
void UpdateViewportConstants() {
    auto& v = g_state.viewport;
    g_state.zscale = ZScale(g_state.zs);
    float hw = v.w * 0.5f, hh = v.h * 0.5f;
    if (!g_own_constants) {
        g_state.vsc[58] = {hw, -hh, (v.max_z - v.min_z) * g_state.zscale, 0};
        g_state.vsc[59] = {v.x + g_state.ss_offset_x + hw, v.y + g_state.ss_offset_y + hh, v.min_z * g_state.zscale, 0};
    }
    // the viewport as the library's SetViewport stores it, for inlined readers
    if (XDK_CDevice_Viewport != xdk::kUnknown) {
        uint32_t p = kDevice + XDK_CDevice_Viewport;
        W32(p, v.x);
        W32(p + 4, v.y);
        W32(p + 8, v.w);
        W32(p + 12, v.h);
        std::memcpy(HostPtr(p + 16), &v.min_z, 4);
        std::memcpy(HostPtr(p + 20), &v.max_z, 4);
    }
}

// the render target's samples per pixel, from the multisample mode for the back buffer or for other targets
// (D3DMULTISAMPLEMODE_1X 0, 2X 1, 4X 2)
void UpdateAntiAlias() {
    bool back = g_state.rt.header && g_state.rt.header == Dev(kDevBackBuffer);
    uint32_t mode = g_state.rs[back ? gpu::kRsMultiSampleMode : gpu::kRsMultiSampleRenderTargetMode];
    uint32_t x = mode == 1 || mode == 2 ? 2 : 1, y = mode == 2 ? 2 : 1;
    if (x != g_state.aa_x || y != g_state.aa_y)
        LOG_FIRST(8, "d3d: %s drawn with %ux%u samples a pixel (multisample mode %u)", back ? "the back buffer" : "a render target",
                  x, y, mode);
    g_state.aa_x = x;
    g_state.aa_y = y;
}

void SetComplex(uint32_t rs, uint32_t v) {
    g_state.rs[rs] = v;
    W32(kRenderState + rs * 4, v);
    if (rs == gpu::kRsMultiSampleMode || rs == gpu::kRsMultiSampleRenderTargetMode) UpdateAntiAlias();
}

// The library's default render and texture stage states; its pushes land in the scratch buffer
void ApplyDefaultStates(X86Context& ctx) {
#if HAS_D3D_InitDefaultState
    GUEST_CALL(D3D_InitDefaultState, ctx, {});
#else
    (void)ctx;
    // usm-recomp: link time code generation folded D3D_InitDefaultState away; its defaults (XDK 5849, the table at
    // 0x435BC8 in the test disc's xbe, the same bytes in the retail one) are set here the way it sets them. Titles
    // count on them: Ultimate Spider-Man's movies draw with stage 0 left at MODULATE.
    static const uint32_t kRsDefaults[0xA6 - 0x39] = {
        0x203, 0x207, 0x0, 0x0, 0x0, 0x1, 0x0, 0x1, 0x0, 0x1D01, 0x1010101, 0x1E00, 0x1E00, 0x207, 0x0, 0xFFFFFFFF,
        0xFFFFFFFF, 0x8006, 0x0, 0x4, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
        0x0, 0x0, 0x3F800000, 0x3F800000, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1, 0x0, 0x1, 0x1, 0x2, 0x1, 0x0, 0x0, 0x2, 0x1,
        0x0, 0x0, 0x0, 0x0, 0x3F800000, 0x0, 0x0, 0x0, 0x3F800000, 0x0, 0x0, 0x42800000, 0x0, 0x3F800000, 0xDEADBEEF,
        0xDEADBEEF, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x1B02, 0x1B02, 0x0, 0x0, 0x2, 0x0, 0x1E00,
        0x900, 0x901, 0xFFFFFFFF, 0x0, 0x0, 0x0, 0x1, 0xFFFFFFFF, 0xDEADBEEF, 0x0, 0x200, 0x3F800000, 0x0, 0x1, 0x0,
        0x1, 0x1, 0x0, 0x0, 0x0};
    static const uint8_t kTssDefaults[32] = {1, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 2, 1,
                                             1, 1, 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    for (uint32_t rs = 0x39; rs < 0xA6; rs++) {
        // left as they are, like the library does: 0x7E, 0x7F, 0x9A; 0x8F follows the device's own setting
        if (rs == 0x7E || rs == 0x7F || rs == 0x9A || rs == 0x8F || rs >= gpu::kRsMax) continue;
        uint32_t v = kRsDefaults[rs - 0x39];
        if (rs < gpu::kRsDeferredFirst) {
            g_state.simple[(R32(kSimpleEncode + rs * 4) & 0x1FFC) >> 2] = v;
            W32(kRenderState + rs * 4, v);
        } else if (rs < gpu::kRsComplexFirst) {
            g_state.rs[rs] = v;
            W32(kRenderState + rs * 4, v);
        } else {
            SetComplex(rs, v);
        }
    }
    for (uint32_t s = 0; s < 4; s++) {
        for (uint32_t i = 0; i < gpu::kTssBumpEnvMat00; i++) {
            g_state.tss[s][i] = kTssDefaults[i];
            W32(kTextureState + (s * kStageStates + i) * 4, kTssDefaults[i]);
        }
        g_state.tss[s][gpu::kTssTexCoordIndex] = s;
        W32(kTextureState + (s * kStageStates + gpu::kTssTexCoordIndex) * 4, s);
    }
    // stage 0: MODULATE the texture with the diffuse colour, the texture's alpha
    g_state.tss[0][gpu::kTssColorOp] = 4;
    g_state.tss[0][gpu::kTssAlphaOp] = 2;
    W32(kTextureState + gpu::kTssColorOp * 4, 4);
    W32(kTextureState + gpu::kTssAlphaOp * 4, 2);
    LOG_FIRST(1, "d3d: the image has no D3D_InitDefaultState, the XDK's default states were set instead");
#endif
}

constexpr bool kVBlank = XDK_CDevice_VBlankCount != xdk::kUnknown && XDK_CDevice_VBlankEvent != xdk::kUnknown &&
                         XDK_CDevice_VBlankCallback != xdk::kUnknown;

// what the library's vertical blank interrupt leaves for the title: count, event, callback
void VerticalBlank(X86Context& ctx) {
    using clock = std::chrono::steady_clock;
    uint32_t info = mem::AllocSystem(12), shown = 0;
    auto next = clock::now();
    for (;;) {
        next = std::max(next + std::chrono::nanoseconds(kernel::HostNsFor(16666667)), clock::now());
        std::this_thread::sleep_until(next);
        uint32_t count = Dev(XDK_CDevice_VBlankCount) + 1, swaps = Dev(kDevSwapCount);
        SetDev(XDK_CDevice_VBlankCount, count);
        ObjectRef event = FromPointer(kDevice + XDK_CDevice_VBlankEvent);
        SetEvent(*event);
        if (uint32_t callback = Dev(XDK_CDevice_VBlankCallback)) {
            // blank count, swaps shown, 1 when this blank showed one
            W32(info, count);
            W32(info + 4, swaps);
            W32(info + 8, swaps != shown);
            CallGuest(ctx, callback, {info});
        }
        shown = swaps;
        // the title clears the event in its own memory before a wait, which the host object does not see
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ResetEvent(*event);
    }
}

}  // namespace

gpu::State& State() { return g_state; }
std::recursive_mutex& Lock() { return g_lock; }

void FarCity(const gpu::far_city::View& v) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (!g_backend) return;
    Walk(Dev(kDevPush));
    SyncDeferred();
    g_backend->FarCity(g_state, v);
}

void Sea(const gpu::sea::View& v) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (!g_backend) return;
    Walk(Dev(kDevPush));
    SyncDeferred();
    g_backend->Sea(g_state, v);
}

void Fire(const gpu::night_fire::View& v) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (!g_backend) return;
    Walk(Dev(kDevPush));
    SyncDeferred();
    g_backend->Fire(g_state, v);
}

void Rooms(const gpu::rooms::View& v) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (!g_backend) return;
    Walk(Dev(kDevPush));
    SyncDeferred();
    g_backend->Rooms(g_state, v);
}

}  // namespace d3d

using namespace d3d;

// device

HLE_STDCALL(Direct3D_CreateDevice, 6) {
    XDK_REQUIRE("d3d", XDK_DATA(D3D_Device), XDK_DATA(D3D_pDevice), XDK_DATA(D3D_DirtyFlags),
                XDK_DATA(D3D_DeferredTextureState), XDK_DATA(D3D_RenderState), XDK_DATA(D3D_Streams),
                XDK_DATA(D3D_SimpleRenderStateEncode));
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Push), XDK_KEY(CDevice_PushThreshold), XDK_KEY(CDevice_BaseVertex),
                XDK_KEY(CDevice_IndexBuffer), XDK_KEY(CDevice_ZScale), XDK_KEY(CDevice_SuperSampleX),
                XDK_KEY(CDevice_SuperSampleY), XDK_KEY(CDevice_Transforms), XDK_KEY(CDevice_Textures),
                XDK_KEY(CDevice_RenderTarget), XDK_KEY(CDevice_Depth), XDK_KEY(CDevice_BackBuffer),
                XDK_KEY(CDevice_FrontBuffer), XDK_KEY(CDevice_SwapCount), XDK_KEY(CDevice_Size),
                XDK_KEY(DirtyFlags_Texture), XDK_KEY(TextureState_Stage), XDK_KEY(Stream_Size),
                XDK_KEY(Stream_Stride), XDK_KEY(Stream_Buffer));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t pp = a[4];  // D3DPRESENT_PARAMETERS
    uint32_t w = R32(pp), h = R32(pp + 4), fmt = R32(pp + 8), count = std::max<uint32_t>(R32(pp + 12), 1);
    uint32_t auto_depth = R32(pp + 0x20), depth_fmt = R32(pp + 0x24), interval = R32(pp + 0x30);
    if (!w) w = 640;
    if (!h) h = 480;
    LOGI("d3d: CreateDevice %ux%u format %X buffers %u depth %u format %X interval %X flags %X multisample %X", w, h, fmt,
         count, auto_depth, depth_fmt, interval, R32(pp + 0x28), R32(pp + 0x10));
    std::memset(HostPtr(kDevice), 0, XDK_CDevice_Size);
    W32(kDevicePtr, kDevice);
    ScratchPush();

    uint32_t color_fmt = gpu::LinearColorFormat(fmt);
    g_buffer_count = std::min<uint32_t>(count + 1, 3);
    for (uint32_t i = 0; i < g_buffer_count; i++) g_buffers[i] = NewSurface(w, h, color_fmt, 4);
    g_depth = 0;
    if (auto_depth) {
        uint32_t zf = gpu::LinearDepthFormat(depth_fmt);
        g_depth = NewSurface(w, h, zf, zf == 0x30 || zf == 0x31 ? 2 : 4);  // 0x30 LIN_D16, 0x31 LIN_F16
    }
    if (!g_backend) {
        g_backend = gpu::CreateBackend();
        if (!g_backend->Init(w, h)) LOGE("d3d: renderer init failed");
        if (gpu::g_render_thread) {
            LOGI("d3d: the renderer runs on a thread of its own");
            g_backend = gpu::CreateThreadedBackend(std::move(g_backend));
        }
    }
    g_state = gpu::State{};
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    SetDev(kDevRenderTarget, g_buffers[1]);
    SetDev(kDevDepth, g_depth);
    SetDev(kDevBackBuffer, g_buffers[1]);
    SetDev(kDevFrontBuffer, g_buffers[1]);
    float one = 1.0f, zs = g_depth && (R32(g_depth + 12) >> 8 & 0xFF) == 0x30 ? 65535.0f : 16777215.0f;
    std::memcpy(HostPtr(kDevice + kDevSuperX), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevSuperY), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevZScale), &zs, 4);
    // fields the library's init sets that inlined library code and the default states read
    if (XDK_CDevice_AutoDepth != xdk::kUnknown) SetDev(XDK_CDevice_AutoDepth, g_depth);
    if (XDK_CDevice_BackBufferScale != xdk::kUnknown) {
        std::memcpy(HostPtr(kDevice + XDK_CDevice_BackBufferScale), &one, 4);
        std::memcpy(HostPtr(kDevice + XDK_CDevice_BackBufferScale + 4), &one, 4);
    }
    // 60 Hz, widescreen
    if (XDK_CDevice_DisplayFlags != xdk::kUnknown) SetDev(XDK_CDevice_DisplayFlags, 0x400000 | (app::Widescreen() ? 0x10000 : 0));
#if HAS_D3D_FvfShader
    if (XDK_CDevice_VertexShader != xdk::kUnknown) SetDev(XDK_CDevice_VertexShader, SYM(D3D_FvfShader));
#endif
    if (kVBlank) {
        // notification event, signalled
        SetDev(XDK_CDevice_VBlankEvent, 0x00040000);
        SetDev(XDK_CDevice_VBlankEvent + 4, 1);
        static bool started = false;
        if (!started) StartHostThread("vertical blank", VerticalBlank);
        started = true;
    }
    g_state.rt = SurfaceOf(g_buffers[1]);
    g_state.zs = SurfaceOf(g_depth);
    UpdateAntiAlias();
    UpdateViewportConstants();
    ApplyDefaultStates(ctx);
    if (a[5]) W32(a[5], kDevice);
    return 0;
}

HLE_STDCALL(D3DDevice_Release, 0) { return 1; }

// synchronisation, the renderer never runs behind

HLE_STDCALL(D3D_BlockOnResource, 1) {
    uint32_t res = a[0];
    if (res && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        uint32_t type = R32(res) & 0x70000;  // 0x40000 texture, 0x50000 surface
        if (type == 0x40000 || type == 0x50000) {
            uint32_t data = mem::VirtualFromPhysical(R32(res + 4));
            // perf diagnostic: who blocks on which surface, once each
            static std::unordered_set<uint32_t> seen;
            if (diag::Perf() && seen.insert(data).second) {
                uint32_t code[4] = {}, n = 0;
                for (uint32_t i = 0; i < 32 && n < 4; i++) {
                    uint32_t v = R32(ctx.esp + i * 4);
                    if (v >= X86CodeBase && v < X86CodeEnd) code[n++] = v;
                }
                LOGI("d3d: BlockOnResource on surface %08X, stack %08X %08X %08X %08X", data, code[0], code[1], code[2], code[3]);
            }
            g_backend->Sync(data, 0);
        } else {
            g_backend->WaitResource(res);
        }
    }
    gpu::MarkDirty(res);
    return 0;
}
// lock(resource, face, level, locked, rect, flags): D3DLOCK_NOOVERWRITE skips the block above, yet a
// title may read what the GPU drew
HLE_WRAP(Lock2DSurface, 6) {
    uint32_t res = a[0];
    if ((a[5] & 0x20) && res && g_backend) {  // D3DLOCK_NOOVERWRITE
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->SyncLate(mem::VirtualFromPhysical(R32(res + 4)));
    }
}
HLE_STDCALL(D3DResource_BlockUntilNotBusy, 1) {
    if (a[0] && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->WaitResource(a[0]);
    }
    gpu::MarkDirty(a[0]);
    return 0;
}
HLE_STDCALL(D3DResource_IsBusy, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t res = a[0];
    if (!res) return 0;
    // set on the device, a surface also through its texture
    uint32_t common = R32(res), parent = (common & 0x70000) == 0x50000 ? R32(res + 0x14) : 0;
    if ((common & 0x780000) || (parent && (R32(parent) & 0x780000))) return 1;  // internal reference count
    return g_backend && g_backend->Busy(res) ? 1 : 0;
}
HLE_STDCALL(D3D_BlockOnTime, 2) { return 0; }
namespace {
std::atomic<uint32_t> g_presents{0};  // frames presented, for the traces
#if XBE_PUSH_INTERPRET
uint32_t g_fs_draws = 0, g_fs_clears = 0, g_fs_hle = 0;  // usm-recomp: per frame counts for the push trace
std::string g_fs_tex;  // the distinct stage 0 textures drawn this frame
std::string g_fs_trace;  // usm-recomp debug: one game frame's target changes and draws
uint32_t g_pad_no = 0;       // usm-recomp: the frame's pushed array draws so far ("skip rLO-HI", trace "#N")
long g_agent_trace_at = -1;   // usm-recomp agent mode: the frame an agent "trace" command asked for
std::string g_agent_trace_file;
// USM_TRACE=N traces frame N, USM_TRACE=t70 the first frame presented 70 seconds after the first one
bool TraceFrame() {
    if (g_agent_trace_at >= 0 && long(g_presents.load()) == g_agent_trace_at) return true;
    static const char* e = std::getenv("USM_TRACE");
    static long at = e && e[0] != 't' ? std::atol(e) : -1;
    if (e && e[0] == 't' && at < 0) {
        static const auto t0 = std::chrono::steady_clock::now();
        if (std::chrono::steady_clock::now() - t0 >= std::chrono::duration<double>(std::atof(e + 1))) at = long(g_presents.load()) + 1;
    }
    return long(g_presents.load()) == at;
}
#endif
}  // namespace
HLE_STDCALL(D3DDevice_BlockOnFence, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    static const long trace = std::getenv("FENCETRACE") ? std::atol(std::getenv("FENCETRACE")) : -1;
    if (trace >= 0 && long(g_presents.load()) >= trace && g_backend)
        LOG_FIRST(200, "fencetrace: frame %u block on %u (now %u) from %08X %08X", unsigned(g_presents.load()), a[0],
                  g_backend->Fence(), R32(ctx.esp), R32(ctx.esp + 4 + 4 * 1));
    if (g_backend) g_backend->WaitFence(a[0]);
    return 0;
}
HLE_STDCALL(D3DDevice_InsertFence, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    static const long trace = std::getenv("FENCETRACE") ? std::atol(std::getenv("FENCETRACE")) : -1;
    if (trace >= 0 && long(g_presents.load()) >= trace && g_backend) LOG_FIRST(200, "fencetrace: frame %u insert %u from %08X", unsigned(g_presents.load()), g_backend->Fence(), R32(ctx.esp));
    return g_backend ? g_backend->Fence() : 0;
}
HLE_STDCALL(D3DDevice_IsFencePending, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend && g_backend->FencePending(a[0]) ? 1 : 0;
}
HLE_STDCALL(D3D_SetFence, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
HLE_STDCALL(D3D_KickOffAndWaitForIdle, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Flush();
    return 0;
}
HLE_FASTCALL(CDevice_KickOff, 0) { return 0; }
// Until all draws given so far have read their memory. For titles whose D3DDevice_BlockUntilIdle is their own code
// (it polls the fence through D3D_BlockOnTime, which has nothing to wait for here).
void D3DWaitForDraws() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->WaitFence(g_backend->Fence());
}

HLE_STDCALL(D3DDevice_MakeSpace, 0) {
    LOG_FIRST(16, "d3d: MakeSpace from %08X, some caller still pushes hardware commands", R32(ctx.esp));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}
HLE_STDCALL(D3D_MakeRequestedSpace, 2) {
    LOG_FIRST(16, "d3d: MakeRequestedSpace from %08X", R32(ctx.esp));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}

HLE_STDCALL(D3DDevice_BlockUntilVerticalBlank, 0) {
    std::this_thread::sleep_for(std::chrono::nanoseconds(kernel::HostNsFor(16666667)));
    return 0;
}
HLE_STDCALL(D3DDevice_SetFlickerFilter, 1) { return 0; }
HLE_STDCALL(D3DDevice_SetSoftDisplayFilter, 1) { return 0; }
HLE_STDCALL(D3DDevice_EnableOverlay, 1) { return 0; }
// the front buffer, read back at the guest size, is kept for the next instance after a quick reboot, which may
// fade from it at its first frames
HLE_STDCALL(D3DDevice_PersistDisplay, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t front = g_buffers[0], size = R32(front + 0x10);
    uint32_t pitch = ((size >> 24 & 0xFF) + 1) * 64, height = (size >> 12 & 0xFFF) + 1, bytes = pitch * height;
    uint32_t data = mem::VirtualFromPhysical(R32(front + 4));
    if (g_backend) g_backend->Sync(data, bytes);
    kernel::SavePersistedDisplay(R32(front), R32(front + 0xC), size, HostPtr(data), bytes);
    LOGI("d3d: PersistDisplay, %u bytes", bytes);
    return 0;
}
HLE_STDCALL(D3DDevice_FlushVertexCache, 0) { return 0; }

HLE_STDCALL(D3DDevice_SetGammaRamp, 2) {
    uint8_t ramp[768];
    std::memcpy(ramp, HostPtr(a[1]), 768);
    if (g_backend) g_backend->SetGamma(ramp);
    return 0;
}

// targets and presentation

HLE_STDCALL(D3DDevice_SetRenderTarget, 2) {
    PendingWalk();
#if XBE_PUSH_INTERPRET
    if (TraceFrame()) { char b[64]; snprintf(b, sizeof b, " SRT(%08X data %08X, %08X)", a[0], a[0] ? R32(a[0] + 4) : 0, a[1]); g_fs_trace += b; }
    LOG_FIRST(10, "d3d: SetRenderTarget %08X %08X from %08X", a[0], a[1], R32(ctx.esp));
#endif
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t rt = a[0] ? a[0] : Dev(kDevRenderTarget), zs = a[1];
    AddRef(ctx, rt);
    uint32_t old_rt = Dev(kDevRenderTarget), old_zs = Dev(kDevDepth);
    SetDev(kDevRenderTarget, rt);
    SetDev(kDevDepth, zs);
    AddRef(ctx, zs);
    Release(ctx, old_rt);
    Release(ctx, old_zs);
    g_state.rt = SurfaceOf(rt);
    g_state.zs = SurfaceOf(zs);
    UpdateAntiAlias();
    // SetRenderTarget resets the viewport to the whole target
    uint32_t w, h;
    gpu::SurfaceSize(g_state.rt, w, h);
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_GetBackBuffer2, 1) {
    int32_t i = int32_t(a[0]);
    uint32_t s = i < 0 ? g_buffers[0] : g_buffers[std::min<uint32_t>(uint32_t(i) + 1, g_buffer_count - 1)];
    W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_GetRenderTarget2, 0) {
    uint32_t s = Dev(kDevRenderTarget);
    if (s) W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_GetDepthStencilSurface2, 0) {
    uint32_t s = Dev(kDevDepth);
    if (s) W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_Swap, 1) {
    app::SplashFirstFrame();
    // handed over from the previous instance: the window opens on the second frame, the first picture with
    // anything drawn over it right after
    if (app::HandingOver() && g_presents >= 2) {
        {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            if (g_backend) g_backend->Flush();
        }
        app::FinishHandover();
    }
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_presents++;
    agent::Frame(uint32_t(g_presents));  // usm-recomp agent mode: commands, status
#if XBE_PUSH_INTERPRET
    g_pad_no = 0;
    if (std::string t = agent::TracePath(); !t.empty() && g_agent_trace_at < 0) {
        g_agent_trace_at = long(g_presents);  // the frame starting now; written at the next Swap
        g_agent_trace_file = t;
    }
    if (g_presents <= 3 || g_presents % 300 == 0) LOGW("d3d: Swap %u, flags %X, rt %08X, viewport %ux%u", uint32_t(g_presents), a[0], g_state.rt.header, g_state.viewport.w, g_state.viewport.h);
    if (g_presents % 300 == 0) {
        mem::Stats ms = mem::Query();
        LOGW("d3d: frame %u memory: contiguous %u KB, virtual %u KB, system %u KB", uint32_t(g_presents), ms.contiguous_used * 4,
             ms.virtual_committed * 4, ms.system_used * 4);
    }
    if (g_presents % 300 == 0 || g_presents < 8 || g_presents == 200)
        LOGW("d3d: frame %u: %u hle draws, %u pushed draws, %u clears, rt data %08X, back %08X front %08X, tex0%s", uint32_t(g_presents), g_fs_hle, g_fs_draws, g_fs_clears,
             g_state.rt.data, R32(g_buffers[1] + 4), R32(g_buffers[0] + 4), g_fs_tex.c_str());
    if (!g_fs_trace.empty()) {
        if (g_agent_trace_at >= 0 && long(g_presents) == g_agent_trace_at + 1) {
            // usm-recomp agent mode: the traced frame into its own file, one event a line
            if (FILE* f = std::fopen(g_agent_trace_file.c_str(), "wb")) {
                std::string t = g_fs_trace;
                for (size_t i = 1; i < t.size(); i++)
                    if (t[i] == ' ' && (t[i + 1] == 'D' || t[i + 1] == 'S' || t[i + 1] == 'C')) t[i] = char(10);
                std::fwrite(t.data(), 1, t.size(), f);
                std::fclose(f);
            }
            agent::Out("ok %u trace %s", uint32_t(g_presents), g_agent_trace_file.c_str());
            g_agent_trace_at = -1;
        } else {
            for (size_t at = 0; at < g_fs_trace.size(); at += 900) LOGW("d3d: trace%s", g_fs_trace.substr(at, 900).c_str());
        }
        g_fs_trace.clear();
    }
    g_fs_draws = g_fs_clears = g_fs_hle = 0;
    g_fs_tex.clear();
    // USM_SHOTS=first,step,count: the back buffer read back and saved as logs/shot_N.bmp (a debug aid)
    static int shot_first = -1, shot_step = 1, shot_count = 0;
    static bool shot_init = false;
    if (!shot_init) {
        shot_init = true;
        if (const char* e = std::getenv("USM_SHOTS")) std::sscanf(e, "%d,%d,%d", &shot_first, &shot_step, &shot_count);
    }
    std::string shot_path = agent::ShotPath();  // usm-recomp agent mode: "shot name"
    if (g_backend && shot_first >= 0 && shot_count > 0 && int(g_presents) >= shot_first &&
        (int(g_presents) - shot_first) % std::max(shot_step, 1) == 0) {
        shot_count--;
        if (shot_path.empty()) shot_path = "logs/shot_" + std::to_string(uint32_t(g_presents)) + ".bmp";
    }
    if (g_backend && !shot_path.empty()) {
        uint32_t back = g_buffers[1], size = R32(back + 0x10);
        uint32_t pitch = ((size >> 24 & 0xFF) + 1) * 64, h = (size >> 12 & 0xFFF) + 1, w = (size & 0xFFF) + 1;
        uint32_t va = mem::VirtualFromPhysical(R32(back + 4));
        g_backend->Sync(va, pitch * h);
        std::string path = shot_path;
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            uint32_t img = w * h * 4;
            uint8_t hdr[54] = {'B', 'M'};
            auto put = [&](int at, uint32_t v) { std::memcpy(hdr + at, &v, 4); };
            put(2, 54 + img);
            put(10, 54);
            put(14, 40);
            put(18, w);
            put(22, uint32_t(-int32_t(h)));  // top down
            put(26, 1 | 32 << 16);           // planes, bits
            put(34, img);
            std::fwrite(hdr, 1, 54, f);
            const uint8_t* b = static_cast<const uint8_t*>(HostPtr(va));
            for (uint32_t y = 0; y < h; y++) std::fwrite(b + size_t(y) * pitch, 1, w * 4, f);
            std::fclose(f);
            if (agent::On()) agent::ShotDone(path, w, h);
        }
    }
#endif
    // the kept display is shown until the title presents its own
    kernel::SetSavedDataAddress(0);
    // the ramp an inlined SetGammaRamp left for the vertical blank that shows this swap
    if (g_backend && XDK_CDevice_GammaPending != xdk::kUnknown && XDK_CDevice_GammaRamps != xdk::kUnknown) {
        uint32_t i = Dev(kDevSwapCount) & 1;
        if (Dev(XDK_CDevice_GammaPending + i * 4) == 1) {
            SetDev(XDK_CDevice_GammaPending + i * 4, 0);
            g_backend->SetGamma(static_cast<const uint8_t*>(HostPtr(kDevice + XDK_CDevice_GammaRamps + i * 0x300)));
        }
    }
    Walk(Dev(kDevPush));  // reports asked for at the end of the frame
    // D3DPRESENT_INTERVAL in the render state table: ONE 1, TWO 2, THREE 4, FOUR 8, the _OR_IMMEDIATE ones 0x10 to
    // 0x80, IMMEDIATE 0x80000000; DEFAULT (0) is ONE. This game sets TWO: 30 frames a second, which its movies count on
    {
        static uint32_t last_interval = ~0u;
        uint32_t interval = R32(kRenderState + gpu::kRsPresentationInterval * 4);
        if (interval != last_interval) {
            uint32_t v = interval & 0x80000000 ? 0 : (interval & 0xFF) >= 0x10 ? (interval & 0xFF) >> 4 : interval & 0xF;
            uint32_t blanks = interval & 0x80000000 ? 0 : v & 8 ? 4 : v & 4 ? 3 : v & 2 ? 2 : 1;
            LOGI("d3d: presentation interval %X: a frame every %u vertical blanks", interval, blanks);
            if (g_backend) g_backend->SetSwapInterval(blanks);
            last_interval = interval;
        }
    }
    if (g_backend) g_backend->Present(SurfaceOf(g_buffers[1]));
    app::Pace();
    // like the XDK, the surfaces stay put and their memory rotates: titles keep back buffer pointers and copy its data
    uint32_t last = g_buffers[g_buffer_count - 1], data = R32(last + 4), lk = R32(last + 8);
    for (uint32_t i = g_buffer_count - 1; i > 0; i--) {
        W32(g_buffers[i] + 4, R32(g_buffers[i - 1] + 4));
        W32(g_buffers[i] + 8, R32(g_buffers[i - 1] + 8));
    }
    W32(g_buffers[0] + 4, data);
    W32(g_buffers[0] + 8, lk);
    g_state.rt = SurfaceOf(Dev(kDevRenderTarget));
    UpdateAntiAlias();
    uint32_t n = Dev(kDevSwapCount) + 1;
    SetDev(kDevSwapCount, n);
    return n;
}

HLE_STDCALL(D3DDevice_Clear, 6) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    const uint8_t* rects = a[0] && a[1] ? static_cast<const uint8_t*>(HostPtr(a[1])) : nullptr;
#if XBE_PUSH_INTERPRET
    LOG_FIRST(6, "d3d: Clear %u rects, flags %X, color %08X, rt %08X", a[0], a[2], a[3], g_state.rt.header);
    g_fs_clears++;
    if (TraceFrame()) { char b[64]; snprintf(b, sizeof b, " CLEAR(%X rt %08X)", a[2], g_state.rt.data); g_fs_trace += b; }
#endif
    if (g_backend) g_backend->Clear(g_state, a[0], rects, a[2], a[3], ArgF(a, 4), a[5]);
    return 0;
}

HLE_STDCALL(D3DDevice_CopyRects, 5) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Copy(SurfaceOf(a[0]), SurfaceOf(a[3]), a[2], a[1], a[4]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetViewport, 1) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t v = a[0];
    if (v) {
        g_state.viewport = {R32(v), R32(v + 4), R32(v + 8), R32(v + 12), GF(v + 16), GF(v + 20)};
    } else {  // usm-recomp: SetViewport(NULL), the whole render target as the XDK's library takes it
        uint32_t w, h;
        gpu::SurfaceSize(g_state.rt, w, h);
        g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    }
    g_state.scissor_count = 0;
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_SetScissors, 3) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.scissor_count = std::min<uint32_t>(a[0], 8);
    for (uint32_t i = 0; i < g_state.scissor_count * 4; i++) g_state.scissors[i] = R32(a[2] + i * 4);
    return 0;
}

HLE_STDCALL(D3DDevice_SetScreenSpaceOffset, 2) {
    PendingWalk();
    g_state.ss_offset_x = ArgF(a, 0);
    g_state.ss_offset_y = ArgF(a, 1);
    UpdateViewportConstants();
    return 0;
}

// render states

HLE_FASTCALL(D3DDevice_SetRenderState_Simple, 0) {
    PendingWalk();
    uint32_t method = a[0] & 0x1FFC, value = a[1];
    g_state.simple[method >> 2] = value;
    return 0;
}

HLE_STDCALL(D3DDevice_SetRenderStateNotInline, 2) {
    PendingWalk();
    uint32_t rs = a[0], v = a[1];
    if (rs < gpu::kRsDeferredFirst) {
        uint32_t method = R32(kSimpleEncode + rs * 4) & 0x1FFC;
        g_state.simple[method >> 2] = v;
        W32(kRenderState + rs * 4, v);  // titles read their states back from the library's table
    } else if (rs < gpu::kRsMax) {
        SetComplex(rs, v);
    }
    return 0;
}

// usm-recomp: like every other state call, read what the title pushed first. Without it a StencilEnable(TRUE)
// meant for later draws reached the HUD text quads already pushed after Clear(z|stencil): the cleared stencil
// failed them, and the centre-screen box text (tutorial "OK" and body) showed only in some frames.
#define COMPLEX_STATE(name, rs)                       \
    HLE_STDCALL(D3DDevice_SetRenderState_##name, 1) { \
        PendingWalk();                                \
        SetComplex(rs, a[0]);                         \
        return 0;                                     \
    }
COMPLEX_STATE(PSTextureModes, gpu::kRsPsTextureModes)
COMPLEX_STATE(VertexBlend, gpu::kRsVertexBlend)
COMPLEX_STATE(FogColor, gpu::kRsFogColor)
COMPLEX_STATE(FillMode, gpu::kRsFillMode)
COMPLEX_STATE(BackFillMode, gpu::kRsBackFillMode)
COMPLEX_STATE(TwoSidedLighting, gpu::kRsTwoSidedLighting)
COMPLEX_STATE(NormalizeNormals, gpu::kRsNormalizeNormals)
COMPLEX_STATE(ZEnable, gpu::kRsZEnable)
COMPLEX_STATE(StencilEnable, gpu::kRsStencilEnable)
COMPLEX_STATE(StencilFail, gpu::kRsStencilFail)
COMPLEX_STATE(FrontFace, gpu::kRsFrontFace)
COMPLEX_STATE(CullMode, gpu::kRsCullMode)
COMPLEX_STATE(TextureFactor, gpu::kRsTextureFactor)
COMPLEX_STATE(LogicOp, gpu::kRsLogicOp)
COMPLEX_STATE(EdgeAntiAlias, gpu::kRsEdgeAntiAlias)
COMPLEX_STATE(MultiSampleAntiAlias, gpu::kRsMultiSampleAntiAlias)
COMPLEX_STATE(MultiSampleMask, gpu::kRsMultiSampleMask)
COMPLEX_STATE(MultiSampleMode, gpu::kRsMultiSampleMode)
COMPLEX_STATE(MultiSampleRenderTargetMode, gpu::kRsMultiSampleRenderTargetMode)
COMPLEX_STATE(ShadowFunc, gpu::kRsShadowFunc)
COMPLEX_STATE(LineWidth, gpu::kRsLineWidth)
COMPLEX_STATE(SampleAlpha, gpu::kRsSampleAlpha)
COMPLEX_STATE(Dxt1NoiseEnable, gpu::kRsDxt1NoiseEnable)
COMPLEX_STATE(YuvEnable, gpu::kRsYuvEnable)
COMPLEX_STATE(OcclusionCullEnable, gpu::kRsOcclusionCullEnable)
COMPLEX_STATE(StencilCullEnable, gpu::kRsStencilCullEnable)
COMPLEX_STATE(RopZCmpAlwaysRead, gpu::kRsRopZCmpAlwaysRead)
COMPLEX_STATE(RopZRead, gpu::kRsRopZRead)
COMPLEX_STATE(DoNotCullUncompressed, gpu::kRsDoNotCullUncompressed)

HLE_STDCALL(D3DDevice_SetTextureState_TexCoordIndex, 2) {
    PendingWalk();
    g_state.tss[a[0] & 3][gpu::kTssTexCoordIndex] = a[1];
    W32(kTextureState + ((a[0] & 3) * kStageStates + gpu::kTssTexCoordIndex) * 4, a[1]);
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_BumpEnv, 3) {
    PendingWalk();
    if (a[1] >= gpu::kTssBumpEnvMat00 && a[1] <= gpu::kTssBumpEnvLOffset) g_state.tss[a[0] & 3][a[1]] = a[2];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_BorderColor, 2) {
    PendingWalk();
    g_state.tss[a[0] & 3][gpu::kTssBorderColor] = a[1];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_ColorKeyColor, 2) {
    PendingWalk();
    g_state.tss[a[0] & 3][gpu::kTssColorKeyColor] = a[1];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureStageStateNotInline, 3) {
    PendingWalk();
    uint32_t stage = a[0] & 3, type = a[1], v = a[2];
    if (type < gpu::kTssCount) {
        g_state.tss[stage][type] = v;
        W32(kTextureState + (stage * kStageStates + type) * 4, v);
    }
    return 0;
}

// the XDK's transform types: view 0, projection 1, texture 2-5, world 6-9; the renderer keeps Direct3D 8's numbers
// (view 2, projection 3, texture 16, world 256). The device copy is what GetTransform reads.
HLE_STDCALL(D3DDevice_SetTransform, 2) {
    PendingWalk();
    uint32_t t = a[0];
    if (t >= 10) return 0;
    std::memcpy(HostPtr(kDevice + kDevTransforms + t * 64), HostPtr(a[1]), 64);
    uint32_t pc = t < 2 ? t + 2 : t < 6 ? t + 14 : t + 250;
    std::memcpy(g_state.transforms[pc].data(), HostPtr(a[1]), 64);
    return 0;
}

HLE_STDCALL(D3DDevice_SetMaterial, 1) {
    PendingWalk();
    std::memcpy(g_state.material.data(), HostPtr(a[0]), 17 * 4);
    return 0;
}

// the XDK keeps its own light lists, the renderer gets a copy
HLE_WRAP(D3DDevice_SetLight, 2) {
    PendingWalk();
    uint32_t i = a[0], l = a[1];
    if (i < 8 && l) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        std::memcpy(g_state.lights[i].data(), HostPtr(l), 26 * 4);
    }
}
HLE_WRAP(D3DDevice_LightEnable, 2) {
    PendingWalk();
    uint32_t i = a[0], on = a[1];
    if (i < 8) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_state.light_enable = on ? g_state.light_enable | 1u << i : g_state.light_enable & ~(1u << i);
    }
}

// resources in use

HLE_STDCALL(D3DDevice_SetTexture, 2) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = a[0] & 3, tex = a[1];
    uint32_t old = Dev(kDevTextures + stage * 4);
    AddRef(ctx, tex);
    SetDev(kDevTextures + stage * 4, tex);
    Release(ctx, old);
    g_state.textures[stage] = tex;
    W32(kDirtyFlags, R32(kDirtyFlags) | XDK_DirtyFlags_Texture);
    return 0;
}

// SetPalette(stage, palette): the colours a P8 texture of the stage looks up
HLE_STDCALL(D3DDevice_SetPalette, 2) {
    PendingWalk();
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Palettes));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = a[0] & 3, pal = a[1];
    uint32_t old = Dev(kDevPalettes + stage * 4);
    AddRef(ctx, pal);
    SetDev(kDevPalettes + stage * 4, pal);
    Release(ctx, old);
    g_state.palettes[stage] = pal;
    return 0;
}

// SwitchTexture(method, data, format), fastcall: a swizzled texture of the bound one's shape replaces it. It is
// bound through a header of the stage's own holding the bound texture's fields with the new data and format.
HLE_FASTCALL(D3DDevice_SwitchTexture, 1) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    static uint32_t headers[4];
    // texture methods from 0x1B00, 0x40 per stage
    uint32_t stage = (((a[0] & 0x1FFC) - 0x1B00) >> 6) & 3, cur = g_state.textures[stage];
    uint32_t& h = headers[stage];
    if (!h) h = mem::AllocSystem(20);
    if (cur && cur != h) std::memcpy(HostPtr(h), HostPtr(cur), 20);
    W32(h + 4, a[1]);
    W32(h + 12, a[2]);
    g_state.textures[stage] = h;
    return 0;
}

HLE_STDCALL(D3DDevice_SetStreamSource, 3) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t n = a[0] & 15, vb = a[1], stride = a[2];
    uint32_t old = R32(kStreams + n * kStreamSize + XDK_Stream_Buffer);
    AddRef(ctx, vb);
    W32(kStreams + n * kStreamSize + XDK_Stream_Stride, stride);
    W32(kStreams + n * kStreamSize + XDK_Stream_Buffer, vb);
    Release(ctx, old);
    g_state.streams[n] = {vb, stride};
    return 0;
}

HLE_STDCALL(D3DDevice_SetIndices, 2) {
    PendingWalk();
    XDK_REQUIRE("d3d", XDK_DATA(D3D_IndexData));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t ib = a[0];
    uint32_t old = Dev(kDevIndexBuffer);
    AddRef(ctx, ib);
    W32(kIndexData, ib ? R32(ib + 4) : 0);
    SetDev(kDevIndexBuffer, ib);
    SetDev(kDevBaseVertex, a[1]);
    Release(ctx, old);
    g_state.index_buffer = ib;
    g_state.index_data = ib ? R32(ib + 4) : 0;
    g_state.base_vertex = a[1];
    return 0;
}

// shaders

HLE_STDCALL(D3DDevice_CreateVertexShader, 4) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t decl = a[0], func = a[1], out = a[2];
    auto vs = std::make_shared<gpu::VertexShader>();
    if (decl) {
        for (uint32_t i = 0; i < 1024; i++) {
            uint32_t t = R32(decl + i * 4);
            vs->decl.push_back(t);
            if (t == 0xFFFFFFFF) break;
        }
    }
    if (func) {
        uint32_t hdr = R32(func);
        vs->program_type = hdr & 0xFFFF;
        uint32_t n = hdr >> 16;
        for (uint32_t i = 0; i < n * 4; i++) vs->program.push_back(R32(func + 4 + i * 4));
    }
    gpu::ParseDeclaration(*vs);
    uint32_t rec = mem::AllocSystem(16, 16);
    vs->handle = rec | 1;
    g_vs[vs->handle] = vs;
    W32(out, vs->handle);
    LOG_FIRST(64, "d3d: vertex shader %08X, %zu decl tokens, %zu instructions, type %X", vs->handle, vs->decl.size(),
              vs->program.size() / 4, vs->program_type);
    return 0;
}

HLE_STDCALL(D3DDevice_DeleteVertexShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto it = g_vs.find(a[0]);
    if (it != g_vs.end()) {
        mem::FreeSystem(a[0] & ~1u);
        g_vs.erase(it);
    }
    return 0;
}

// (handle, data, size in and out): the program as it was given, the size alone without data or room
HLE_STDCALL(D3DDevice_GetVertexShaderFunction, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto it = g_vs.find(a[0]);
    uint32_t words = it == g_vs.end() ? 0 : uint32_t(it->second->program.size());
    uint32_t need = words ? 4 + words * 4 : 0, room = R32(a[2]);
    W32(a[2], need);
    if (need > room) return a[1] ? 0x88760867 : 0;  // D3DERR_MOREDATA
    if (!a[1] || !need) return 0;
    W32(a[1], it->second->program_type | words / 4 << 16);
    for (uint32_t i = 0; i < words; i++) W32(a[1] + 4 + i * 4, it->second->program[i]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetVertexShader, 1) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0];
    g_state.vs_handle = h;
    g_state.vs = nullptr;
    if (h & 1) {
        auto it = g_vs.find(h);
        if (it != g_vs.end()) {
            g_state.vs = it->second;
            // constants declared with the shader load when it is selected
            for (auto& [reg, v] : it->second->constants)
                if (reg < 192) g_state.vsc[reg] = v;
        } else {
            LOG_FIRST(8, "d3d: SetVertexShader with unknown handle %08X", h);
        }
    }
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant1Fast, 0) {
    PendingWalk();
    uint32_t reg = a[0];
    if (reg < 192) std::memcpy(g_state.vsc[reg].data(), HostPtr(a[1]), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant1, 0) {
    PendingWalk();
    uint32_t reg = a[0];
    if (reg < 192) std::memcpy(g_state.vsc[reg].data(), HostPtr(a[1]), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant4, 0) {
    PendingWalk();
    uint32_t reg = a[0], src = a[1];
    for (uint32_t i = 0; i < 4 && reg + i < 192; i++) std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstantNotInlineFast, 1) {
    PendingWalk();
    uint32_t reg = a[0], src = a[1], dwords = a[2];
    for (uint32_t i = 0; i < dwords / 4 && reg + i < 192; i++) std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    return 0;
}

// Vertex programs by address. A title may load microcode into the GPU's 136 program slots itself
// (LoadVertexShaderProgram, LoadVertexShader) and pick where a draw's program starts (SelectVertexShader); the
// attribute layout then comes from a guest shader object, or from SetVertexShaderInput's override with its own
// vertex buffers. The host keeps the slots and builds a VertexShader from them for the draws.
namespace {
constexpr uint32_t kProgramSlots = 136;
// guest vertex shader object (XDK 5849): flags +4, program dwords +0xC, VERTEXATTRIBUTEFORMAT +0x14
// (16 slots of stream, offset, D3DVSDT format, tessellation), its program as push buffer commands +0x114
constexpr uint32_t kVsoFlags = 0x4, kVsoProgramDwords = 0xC, kVsoAttributes = 0x14, kVsoProgram = 0x114;
std::array<uint32_t, kProgramSlots * 4> g_slots{};
uint32_t g_slot_start = 0;
uint32_t g_slot_object = 0;  // SelectVertexShader's object, 0 none
uint32_t g_input_object = 0;  // SetVertexShaderInput's override object, 0 none
struct StreamInput {
    uint32_t vb = 0, stride = 0, offset = 0;
};
std::array<StreamInput, 16> g_stream_inputs{};
uint32_t g_stream_input_count = 0;
std::unordered_map<uint64_t, std::shared_ptr<gpu::VertexShader>> g_slot_vs;

// push buffer commands of a program and its constants: 0x0B00 instructions at the load slot (set by 0x1E9C),
// 0x0B80 constants at the constant slot (set by 0x1EA4)
void RunProgramCommands(uint32_t p, uint32_t end, uint32_t slot) {
    uint32_t constant = 0;
    while (p + 4 <= end) {
        uint32_t head = R32(p), method = head & 0x1FFC, n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) {
            LOG_FIRST(8, "d3d: vertex program commands stop at %08X", head);
            return;
        }
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4, v = R32(p);
            if (m >= 0x0B00 && m < 0x0B80) {
                if (slot < kProgramSlots * 4) g_slots[slot] = v;
                slot++;
            } else if (m == 0x1E9C) {
                slot = v * 4;
            } else if (m >= 0x0B80 && m < 0x0C00) {
                uint32_t r = constant / 4;
                if (r < 192) std::memcpy(&g_state.vsc[r][constant % 4], &v, 4);
                constant++;
            } else if (m == 0x1EA4) {
                constant = v * 4;  // hardware register, D3D register + 96
            }
        }
    }
}

// the VertexShader the next draws use: the slots from the start to the instruction with the final bit, the
// override's layout or the selected object's. The title selects and loads programs many times a frame: the key is
// made from the slots and the layout in place, and a VertexShader only for one not seen before.
void SelectFromSlots() {
    uint32_t object = g_input_object ? g_input_object : g_slot_object;
    if (!object) return;
    uint32_t last = g_slot_start;
    while (last + 1 < kProgramSlots && !(g_slots[last * 4 + 3] & 1)) last++;  // FINAL
    const uint32_t* program = &g_slots[g_slot_start * 4];
    const size_t words = size_t(last + 1 - g_slot_start) * 4;
    std::array<gpu::VertexShader::Input, 16> inputs{};
    uint32_t vaf = object + kVsoAttributes;
    for (uint32_t r = 0; r < 16; r++) {
        uint32_t stream = R32(vaf + r * 16), offset = R32(vaf + r * 16 + 4), format = R32(vaf + r * 16 + 8);
        if ((format & 0xF0) == 0 || stream >= 16) continue;  // D3DVSDT_NONE: no element
        if (g_input_object && stream < g_stream_input_count) offset += g_stream_inputs[stream].offset;
        inputs[r] = {int(stream), offset, format & 0xFF};
    }
    // bytes per vertex: the override's strides, else the end of each stream's last element (inline vertices)
    std::array<uint32_t, 16> stride{};
    for (uint32_t r = 0; r < 16; r++) {
        const auto& in = inputs[r];
        if (in.stream < 0) continue;
        uint32_t t = in.type, n = (t >> 4) & 15, bytes;
        switch (t == 0x72 ? 7 : t & 15) {  // D3DVSDT kind; 0x72 FLOAT2H is three floats
            case 7: bytes = 12; break;
            case 0: case 6: bytes = 4; break;  // D3DCOLOR, NORMPACKED3
            case 1: case 5: bytes = 2 * n; break;  // NORMSHORT, SHORT
            case 4: bytes = n; break;  // PBYTE
            default: bytes = 4 * n; break;  // FLOAT
        }
        auto& st = stride[size_t(in.stream)];
        st = std::max(st, in.offset + bytes);
    }
    for (uint32_t i = 0; g_input_object && i < g_stream_input_count; i++) stride[i] = g_stream_inputs[i].stride;
    uint64_t h = gpu::Hash(program, words * 4);
    h = gpu::Hash(inputs.data(), sizeof(inputs), h);
    h = gpu::Hash(stride.data(), sizeof(stride), h);
    auto& cached = g_slot_vs[h];
    if (!cached) {
        auto vs = std::make_shared<gpu::VertexShader>();
        vs->program_type = 0x2078;
        vs->program.assign(program, program + words);
        vs->inputs = inputs;
        vs->stream_stride = stride;
        vs->hash = h;
        vs->handle = object | 1;
        cached = vs;
        LOG_FIRST(32, "d3d: vertex program at slot %u, %zu instructions, object %08X%s", g_slot_start,
                  vs->program.size() / 4, object, g_input_object ? " (input override)" : "");
    }
    if (g_state.vs != cached) g_state.vs = cached;
    g_state.vs_handle = object | 1;
}
}  // namespace

// (function, slot): the header's high word counts the instructions that follow it
HLE_STDCALL(D3DDevice_LoadVertexShaderProgram, 2) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t func = a[0], slot = a[1], n = R32(func) >> 16;
    for (uint32_t i = 0; i < n * 4 && slot * 4 + i < kProgramSlots * 4; i++) g_slots[slot * 4 + i] = R32(func + 4 + i * 4);
    if (g_slot_object || g_input_object) SelectFromSlots();
    return 0;
}

// (handle, slot): the object's program, as the push buffer commands it keeps
HLE_STDCALL(D3DDevice_LoadVertexShader, 2) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t object = a[0] & ~1u, p = object + kVsoProgram;
    if (!object) return 0;
    RunProgramCommands(p, p + R32(object + kVsoProgramDwords) * 4, a[1] * 4);
    if (g_slot_object || g_input_object) SelectFromSlots();
    return 0;
}

// (handle, slot): 0 keeps the layout and moves the start
HLE_STDCALL(D3DDevice_SelectVertexShader, 2) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0];
    if (h) {
        g_slot_object = h & ~1u;
        if (XDK_CDevice_VertexShader != xdk::kUnknown) SetDev(XDK_CDevice_VertexShader, g_slot_object);
        if (XDK_CDevice_VertexShaderHandle != xdk::kUnknown) SetDev(XDK_CDevice_VertexShaderHandle, h);
    }
    g_slot_start = std::min(a[1], kProgramSlots - 1);
    if (XDK_CDevice_VertexShaderStart != xdk::kUnknown) SetDev(XDK_CDevice_VertexShaderStart, a[1]);
    SelectFromSlots();
    return 0;
}

// (handle, count, STREAM_INPUT[count] of vertex buffer, stride, offset): the handle's layout over these buffers
// until a call with handle 0. The buffers are held while bound, as the library does.
HLE_STDCALL(D3DDevice_SetVertexShaderInput, 3) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0], n = std::min<uint32_t>(a[1], 16), in = a[2];
    std::array<StreamInput, 16> next{};
    for (uint32_t i = 0; h && in && i < n; i++) next[i] = {R32(in + i * 12), R32(in + i * 12 + 4), R32(in + i * 12 + 8)};
    for (uint32_t i = 0; h && i < n; i++) AddRef(ctx, next[i].vb);
    for (uint32_t i = 0; i < g_stream_input_count; i++) Release(ctx, g_stream_inputs[i].vb);
    g_stream_inputs = next;
    g_stream_input_count = h ? n : 0;
    g_input_object = h & ~1u;
    for (uint32_t i = 0; i < g_stream_input_count; i++) g_state.streams[i] = {g_stream_inputs[i].vb, g_stream_inputs[i].stride};
    if (g_input_object || g_slot_object) SelectFromSlots();
    return 0;
}
HLE_STDCALL(D3DDevice_SetShaderConstantMode, 1) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_own_constants = a[0] & 0x10;  // D3DSCM_NORESERVEDCONSTANTS
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_CreatePixelShader, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto ps = std::make_shared<gpu::PixelShader>();
    std::memcpy(ps->def, HostPtr(a[0]), sizeof(ps->def));
    uint32_t rec = mem::AllocSystem(16, 16);
    ps->handle = rec;
    g_ps[rec] = ps;
    W32(a[1], rec);
    return 0;
}

HLE_STDCALL(D3DDevice_DeletePixelShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_ps.erase(a[0])) mem::FreeSystem(a[0]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetPixelShader, 1) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.ps = nullptr;
    if (!a[0]) return 0;
    auto it = g_ps.find(a[0]);
    if (it != g_ps.end()) {
        g_state.ps = it->second;
    } else if (XDK_PixelShader_Definition != xdk::kUnknown) {
        // made by library code the title inlined: the object points at its definition, handles are reused
        static std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> made;
        const void* def = HostPtr(R32(a[0] + XDK_PixelShader_Definition));
        auto& ps = made[a[0]];
        if (!ps || std::memcmp(ps->def, def, sizeof(ps->def))) {
            ps = std::make_shared<gpu::PixelShader>();
            ps->handle = a[0];
            std::memcpy(ps->def, def, sizeof(ps->def));
        }
        g_state.ps = ps;
    } else {
        LOG_FIRST(8, "d3d: SetPixelShader with unknown handle %08X", a[0]);
        return 0;
    }
    // the definition loads the combiner state like the XDK pushes it
    const uint32_t* d = g_state.ps->def;
    auto put = [&](uint32_t method, uint32_t v) { g_state.simple[method >> 2] = v; };
    for (int i = 0; i < 8; i++) {
        put(gpu::kMPsAlphaInputs + i * 4, d[0 + i]);
        put(gpu::kMPsConstant0 + i * 4, d[10 + i]);
        put(gpu::kMPsConstant1 + i * 4, d[18 + i]);
        put(gpu::kMPsAlphaOutputs + i * 4, d[26 + i]);
        put(gpu::kMPsRgbInputs + i * 4, d[34 + i]);
        put(gpu::kMPsRgbOutputs + i * 4, d[45 + i]);
    }
    put(gpu::kMPsFinalAbcd, d[8]);
    put(gpu::kMPsFinalEfgh, d[9]);
    put(gpu::kMPsCompareMode, d[42]);
    put(gpu::kMPsFinalConstant0, d[43]);
    put(gpu::kMPsFinalConstant1, d[44]);
    put(gpu::kMPsCombinerCount, d[53]);
    put(gpu::kMPsDotMapping, d[55]);
    put(gpu::kMPsInputTexture, d[56]);
    SetComplex(gpu::kRsPsTextureModes, d[54]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetPixelShaderConstant, 3) {
    PendingWalk();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = a[0], src = a[1], n = a[2];
    for (uint32_t i = 0; i < n && reg + i < 16; i++) std::memcpy(g_state.psc[reg + i].data(), HostPtr(src + i * 16), 16);
    gpu::ApplyPixelConstants(g_state, reg, n);
    return 0;
}

// drawing

namespace {
void TraceDraw(const char* kind, const void* vertex, uint32_t stride, uint32_t count);
// DRAWTRACE set: the draws are traced (test builds), else nothing is worked out for it
const bool g_drawtrace = std::getenv("DRAWTRACE") != nullptr;
}

#if XBE_PUSH_INTERPRET
namespace d3d {
namespace {
uint32_t g_w_tex_dbg(int t, int r);
// usm-recomp: a library draw with no stream set (the title pushed the vertex arrays itself), drawn from those arrays
bool PushedArrayDraw(uint32_t prim, const uint8_t* idx16, uint32_t start, uint32_t count);
}  // namespace
}  // namespace d3d
#endif

HLE_STDCALL(D3DDevice_DrawVertices, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));  // a visibility test begun since the last draw counts this one
    SyncDeferred();
#if XBE_PUSH_INTERPRET
    g_fs_hle++;
    if (TraceFrame()) g_fs_trace += " D";
#endif
    if (g_drawtrace && g_state.streams[0].vb && g_state.streams[0].stride)
        TraceDraw("vb", HostPtr(mem::VirtualFromPhysical(R32(g_state.streams[0].vb + 4)) + a[1] * g_state.streams[0].stride), g_state.streams[0].stride, a[2]);
#if XBE_PUSH_INTERPRET
    if (!g_state.streams[0].vb && PushedArrayDraw(a[0], nullptr, a[1], a[2])) return 0;
#endif
    if (g_backend) g_backend->Draw(g_state, a[0], a[1], a[2], nullptr);
    return 0;
}

HLE_STDCALL(D3DDevice_DrawIndexedVertices, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    SyncDeferred();
#if XBE_PUSH_INTERPRET
    g_fs_hle++;
    if (TraceFrame()) {
        auto sm = [](uint32_t m) { return g_state.simple[m >> 2]; };
        char b[160];
        snprintf(b, sizeof b, " D[se%u sf%X zf%X sp%X sfn%X ref%X cm%X ff%X ze%u zfn%X zw%X cw%X ce%X cf%X fr%X]", g_state.rs[gpu::kRsStencilEnable],
                 g_state.rs[gpu::kRsStencilFail], sm(0x374), sm(0x378), sm(0x364), sm(0x368), g_state.rs[gpu::kRsCullMode], g_state.rs[gpu::kRsFrontFace],
                 g_state.rs[gpu::kRsZEnable], sm(0x354), sm(0x35C), sm(0x358), sm(0x308), sm(0x39C), sm(0x3A0));
        g_fs_trace += b;
        if (!sm(0x35C)) {  // the draws that write no depth: blend, alpha, shader, texture
            snprintf(b, sizeof b, "{be%X bs%X bd%X eq%X at%X af%X ar%X ps%08X vs%08X t0%08X/%X p%u n%u}", sm(0x304), sm(0x344), sm(0x348), sm(0x350), sm(0x300),
                     sm(0x33C), sm(0x340), g_state.ps ? g_state.ps->handle : 0, g_state.vs_handle, g_state.textures[0],
                     g_state.textures[0] ? R32(g_state.textures[0] + 12) >> 8 & 0xFF : 0, a[0], a[1]);
            g_fs_trace += b;
            if (sm(0x348) == 0x303 && g_state.textures[0]) {
                uint32_t t = g_state.textures[0];
                const auto& ts = g_state.tss[0];
                snprintf(b, sizeof b, "<tex %08X fmt %08X size %08X au%u av%u bc%08X op%u push %X/%X addr %X>", R32(t + 4), R32(t + 12), R32(t + 16),
                         ts[gpu::kTssAddressU], ts[gpu::kTssAddressV], ts[gpu::kTssBorderColor], ts[gpu::kTssColorOp], g_w_tex_dbg(0, 0), g_w_tex_dbg(0, 1), g_w_tex_dbg(0, 2));
                g_fs_trace += b;
            }
        }
        static int n = 0;
        if (n++ < 6) {
            const auto& v = g_state.vsc;
            LOGW("d3d: idraw prim %u count %u: vs %08X (%zu words) dev vs %08X, ps %s dev ps %08X, rt %08X, vp %u,%u %ux%u z %g-%g, vb0 %08X stride %u, zen %u cull %u, c58 %g %g %g c59 %g %g %g, c0 %g %g %g %g",
                 a[0], a[1], g_state.vs_handle, g_state.vs ? g_state.vs->program.size() : 0, Dev(0x798), g_state.ps ? "set" : "none", Dev(0x784), g_state.rt.data,
                 g_state.viewport.x, g_state.viewport.y, g_state.viewport.w, g_state.viewport.h, g_state.viewport.min_z, g_state.viewport.max_z,
                 g_state.streams[0].vb, g_state.streams[0].stride, g_state.rs[gpu::kRsZEnable], 0u,
                 v[58][0], v[58][1], v[58][2], v[59][0], v[59][1], v[59][2], v[0][0], v[0][1], v[0][2], v[0][3]);
        }
    }
#endif
    const uint8_t* indices = a[2] ? static_cast<const uint8_t*>(HostPtr(a[2])) : nullptr;
#if XBE_PUSH_INTERPRET
    if (!g_state.streams[0].vb && indices && PushedArrayDraw(a[0], indices, 0, a[1])) return 0;
#endif
    if (g_backend) g_backend->Draw(g_state, a[0], 0, a[1], indices);
    return 0;
}

// DrawVerticesUP(prim, count, vertices, stride): the vertices are copied to a ring the render thread reads, stream 0
// points there through a vertex buffer header for the draw. A half of the ring is written again once the draws
// that read it are done.
namespace {
constexpr uint32_t kUpRing = 4u << 20, kUpHalf = kUpRing / 2;
uint32_t g_up_ring = 0, g_up_pos = 0, g_up_header = 0, g_up_fence[2] = {};

uint32_t UpVertices(const void* src, uint32_t bytes) {
    if (!g_up_ring) {
        g_up_ring = mem::AllocContiguousHost(kUpRing, 0x1000);
        g_up_header = mem::AllocSystem(20);
        std::memset(HostPtr(g_up_header), 0, 20);
        W32(g_up_header, 1);  // a vertex buffer, one reference
    }
    bytes = std::min(bytes, kUpHalf);
    uint32_t room = (bytes + 63) & ~63u;
    uint32_t pos = g_up_pos + room > kUpRing ? 0 : g_up_pos;
    uint32_t from = g_up_pos ? (g_up_pos - 1) / kUpHalf : 1, to = (pos + room - 1) / kUpHalf;
    if (to != from) {
        g_up_fence[from] = g_backend->Fence();
        g_backend->WaitFence(g_up_fence[to]);
    }
    std::memcpy(HostPtr(g_up_ring + pos), src, bytes);
    g_up_pos = pos + room;
    W32(g_up_header + 4, mem::PhysicalFromVirtual(g_up_ring + pos));
    return g_up_header;
}

// DRAWTRACE=n: every draw of the n-th frame (counted by Swap) into drawtrace.txt, with its first vertex's first two
// numbers and the return addresses into the game's code on the guest stack: which of the game's functions drew what
void TraceDraw(const char* kind, const void* vertex, uint32_t stride, uint32_t count) {
    static const long at = std::getenv("DRAWTRACE") ? std::atol(std::getenv("DRAWTRACE")) : -1;
    if (at < 0 || long(g_presents.load()) != at) return;
    static uint32_t n = 0;
    float xy[2] = {};
    if (vertex && stride >= 8) std::memcpy(xy, vertex, 8);
    X86Context& ctx = kernel::CurrentContext();
    std::string callers;
    char buf[12];
    for (uint32_t i = 0, found = 0; i < 128 && found < 10; i++) {
        uint32_t v = R32(ctx.esp + i * 4);
        if (v >= X86CodeBase && v < X86CodeEnd) {
            std::snprintf(buf, sizeof buf, " %08X", v);
            callers += buf;
            found++;
        }
    }
    // into a file of its own: a frame has hundreds of draws, more than the log lets through
    static FILE* out = std::fopen("drawtrace.txt", "w");
    if (out) {
        std::fprintf(out, "%u %s %u vertices stride %u first %.1f %.1f callers%s\n", n++, kind, count, stride, xy[0], xy[1], callers.c_str());
        // DRAWTRACE_VERTS=1: every vertex's first two floats and last two (position, texture coordinates)
        static const bool verts = std::getenv("DRAWTRACE_VERTS") != nullptr;
        if (verts && vertex && stride >= 16 && count <= 512) {
            const uint8_t* v = static_cast<const uint8_t*>(vertex);
            for (uint32_t i = 0; i < count; i++) {
                float f[4];
                std::memcpy(f, v + size_t(i) * stride, 8);
                std::memcpy(f + 2, v + size_t(i) * stride + stride - 8, 8);
                std::fprintf(out, "    %.1f %.1f  %.4f %.4f\n", f[0], f[1], f[2], f[3]);
            }
        }
        std::fflush(out);
    }
}

void DrawUp(uint32_t prim, uint32_t count, const void* vertices, uint32_t stride) {
    if (!g_backend || !count || !stride) return;
    if (g_drawtrace) TraceDraw("up", vertices, stride, count);
    SyncDeferred();
    auto stream = g_state.streams[0];
    g_state.streams[0] = {UpVertices(vertices, count * stride), stride};
    g_backend->Draw(g_state, prim, 0, count, nullptr);
    g_state.streams[0] = stream;
}

// bytes per vertex of the bound format: stream 0 of the FVF or of the shader's declaration
uint32_t VertexBytes() {
    if (g_state.vs_handle & 1) return g_state.vs ? g_state.vs->stream_stride[0] : 0;
    gpu::VertexShader fvf;
    gpu::FvfInputs(g_state.vs_handle, fvf);
    return fvf.stream_stride[0];
}

uint32_t g_push_begin = 0;
}  // namespace

// Begin/End immediate mode. Titles inline Begin and the vertex data calls, so their commands are read from the scratch buffer.
namespace d3d {
namespace {
uint32_t g_im_prim = 0, g_im_mask = 0;  // open primitive, slots it wrote
float g_im_attr[64];                    // 16 slots of x y z w
std::vector<float> g_im_vertices;       // every slot per vertex

// visibility tests: depth passing pixels are counted while enabled, a report gets the count since the clear,
// at a physical address in the first 16 MB
void ApplyVisibilityMethod(uint32_t m, uint32_t v) {
    constexpr uint32_t kReportAddressMask = 0xFFFFFF;
    if (m == gpu::kMCountEnable) g_state.simple[gpu::kMCountEnable >> 2] = v;
    if (!g_backend) return;
    if (m == gpu::kMClearReport) g_backend->ClearReport();
    if (m == gpu::kMGetReport) g_backend->GetReport(mem::VirtualFromPhysical(v & kReportAddressMask));
}

// draws the open primitive: the slots it wrote are FLOAT4 inputs of the bound program, or of the fixed pipeline
void EndPrimitive() {
    struct Made {
        std::shared_ptr<gpu::VertexShader> from, vs;
    };
    // the render thread tells shaders apart by pointer: one object per program and slot set, the program kept alive
    static std::map<std::pair<gpu::VertexShader*, uint32_t>, Made> made;
    static std::vector<float> packed;
    uint32_t prim = g_im_prim, count = uint32_t(g_im_vertices.size() / 64), handle = g_state.vs_handle;
    g_im_prim = 0;
    if (!prim || !count) return;
    if (!(handle & 1) && (handle & 0xE) == 4) LOG_FIRST(1, "d3d: pretransformed immediate mode vertices are not supported");
    auto bound = g_state.vs, from = handle & 1 ? bound : nullptr;
    Made& m = made[{from.get(), g_im_mask}];
    if (!m.vs) {
        m.from = from;
        m.vs = std::make_shared<gpu::VertexShader>();
        if (from) {
            m.vs->program = from->program;
            m.vs->program_type = from->program_type;
        }
        for (uint32_t s = 0; s < 16; s++)
            if (g_im_mask >> s & 1) {
                m.vs->inputs[s] = {0, m.vs->stream_stride[0], 0x42};
                m.vs->stream_stride[0] += 16;
            }
    }
    packed.clear();
    for (uint32_t v = 0; v < count; v++)
        for (uint32_t s = 0; s < 16; s++)
            if (g_im_mask >> s & 1) packed.insert(packed.end(), &g_im_vertices[v * 64 + s * 4], &g_im_vertices[v * 64 + s * 4] + 4);
    g_state.vs = m.vs;
    g_state.vs_handle = handle | 1;
    DrawUp(prim, count, packed.data(), m.vs->stream_stride[0]);
    g_state.vs = bound;
    g_state.vs_handle = handle;
}

#if XBE_PUSH_INTERPRET
// usm-recomp: commands a title with link time code generated Direct3D pushes itself (inlined state, layout, draws)
// are read like a recorded push buffer, by WalkMethod after RunPushBuffer below; true when it took the method
bool WalkMethod(uint32_t m, uint32_t v);
void TracePushedDraw(uint32_t draw_no, char kind);
bool SkipDrawNo(uint32_t draw_no);
#endif
// reads the commands pushed since the last call: vertex data between a begin and an end is drawn, visibility tests
// are run, the rest is skipped
void Walk(uint32_t end) {
    if (!g_walk || end < g_walk || end > g_scratch_push + g_scratch_size) return;
    for (uint32_t p = g_walk; p + 4 <= end;) {
        // count in bits 18 to 28, bit 30 keeps the method for every value
        uint32_t head = R32(p), method = head & 0x1FFC, n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) break;  // anything but a method header
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4, v = R32(p);
            float f, *a = g_im_attr;
            bool last = true;  // the slot's last component
            std::memcpy(&f, &v, 4);
            ApplyVisibilityMethod(m, v);
#if XBE_PUSH_INTERPRET
            if (WalkMethod(m, v)) continue;
#endif
#ifdef XBE_WALK_STATS
            {  // the methods titles push themselves, logged now and then
                static std::map<uint32_t, uint64_t> seen;
                static uint64_t total = 0;
                seen[m]++;
                if (++total % 20000 == 0 || total == 2000) {
                    std::string list;
                    for (auto& [k, c] : seen) list += " " + std::to_string(k) + "x" + std::to_string(c);
                    LOGI("d3d: walked methods (decimal method x count):%s", list.c_str());
                }
            }
#endif
            if (m == 0x17FC) {  // begin/end, 0 ends
                if (v) {
                    g_im_prim = v;
                    g_im_mask = 0;
                    g_im_vertices.clear();
                } else {
#if XBE_PUSH_INTERPRET
                    const uint32_t draw_no = g_pad_no++;  // i: an immediate mode primitive
                    TracePushedDraw(draw_no, 'i');
                    if (SkipDrawNo(draw_no)) g_im_prim = 0;
#endif
                    EndPrimitive();
                }
                continue;
            } else if (m >= 0x1880 && m < 0x1900) {  // 2 floats, z = 0 and w = 1
                a += (m - 0x1880) / 8 * 4;
                last = (m - 0x1880) / 4 & 1;
                a[last] = f;
                a[2] = 0;
                a[3] = 1;
            } else if (m >= 0x1940 && m < 0x1980) {  // 4 bytes
                a += (m - 0x1940) / 4 * 4;
                for (int c = 0; c < 4; c++) a[c] = (v >> c * 8 & 0xFF) / 255.0f;
            } else if (m >= 0x1A00 && m < 0x1B00) {  // 4 floats
                a += (m - 0x1A00) / 16 * 4;
                last = ((m - 0x1A00) / 4 & 3) == 3;
                a[(m - 0x1A00) / 4 & 3] = f;
            } else if (m >= 0x1500 && m < 0x150C) {  // position, 3 floats and w = 1
                last = m == 0x1508;
                a[(m - 0x1500) / 4] = f;
                a[3] = 1;
            } else if (m >= 0x1518 && m < 0x1528) {  // position, 4 floats
                last = m == 0x1524;
                a[(m - 0x1518) / 4] = f;
            } else {
                continue;
            }
            if (!g_im_prim) continue;
            g_im_mask |= 1u << (a - g_im_attr) / 4;
            if (a == g_im_attr && last) g_im_vertices.insert(g_im_vertices.end(), g_im_attr, g_im_attr + 64);
        }
    }
    g_walk = end;
}
}  // namespace
}  // namespace d3d

HLE_STDCALL(D3DDevice_DrawVerticesUP, 4) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    DrawUp(a[0], a[1], HostPtr(a[2]), a[3]);
    return 0;
}

// BeginPush(dwords) hands out room for raw hardware commands, EndPush(end) runs what the title wrote there:
// a primitive between two begin/end writes with its vertices inline, any other method as a simple state.
HLE_STDCALL(D3DDevice_BeginPush, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_push_begin = ScratchPush(a[0] * 4);
    return g_push_begin;
}

// the constant and program load slots raw pushes carry on from, as the hardware's registers do
static uint32_t g_push_constant = 0, g_push_slot = 0;

HLE_STDCALL(D3DDevice_EndPush, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    constexpr uint32_t kBeginEnd = 0x17FC, kInlineArray = 0x1818;
    static std::vector<uint32_t> vertices;
    uint32_t prim = 0;
    for (uint32_t p = g_push_begin, end = a[0]; g_push_begin && p + 4 <= end;) {
        // count in bits 18 to 28, bit 30 keeps the method for every value
        uint32_t head = R32(p), method = head & 0x1FFC, n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) {  // anything but a method header
            LOG_FIRST(8, "d3d: EndPush stops at command %08X, %u bytes before the end", head, end - p);
            break;
        }
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4, v = R32(p);
            ApplyVisibilityMethod(m, v);
            if (m == kInlineArray) {
                if (prim) vertices.push_back(v);
            } else if (m >= 0x0B80 && m < 0x0C00) {  // TRANSFORM_CONSTANT at the constant slot (0x1EA4)
                uint32_t r = g_push_constant / 4;
                if (r < 192) std::memcpy(&g_state.vsc[r][g_push_constant % 4], &v, 4);
                g_push_constant++;
            } else if (m == 0x1EA4) {
                g_push_constant = v * 4;
            } else if (m >= 0x0B00 && m < 0x0B80) {  // TRANSFORM_PROGRAM at the load slot (0x1E9C)
                if (g_push_slot < kProgramSlots * 4) g_slots[g_push_slot] = v;
                g_push_slot++;
            } else if (m == 0x1E9C) {
                g_push_slot = v * 4;
            } else if (m == 0x1EA0) {  // TRANSFORM_PROGRAM_START
                g_slot_start = std::min(v, kProgramSlots - 1);
                if (g_slot_object || g_input_object) SelectFromSlots();
            } else if (m != kBeginEnd) {
                if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
            } else if (v) {
                prim = v;
                vertices.clear();
            } else if (prim) {
                uint32_t stride = VertexBytes(), bytes = uint32_t(vertices.size()) * 4;
                if (stride && bytes % stride == 0) DrawUp(prim, bytes / stride, vertices.data(), stride);
                else LOG_FIRST(8, "d3d: EndPush primitive %u dropped, %u bytes of vertices of %u", prim, bytes, stride);
                prim = 0;
            }
        }
    }
    g_push_begin = 0;
    ScratchPush();
    return a[0];
}

// RunPushBuffer(push buffer, fixup): a recorded command stream, its fixups patched into a copy first. The arrays
// it sets (VERTEX_DATA_ARRAY offset and format per register, the format's low byte is the D3DVSDT type) are drawn
// through stand in vertex buffers, by index (ARRAY_ELEMENT16/32) or range (DRAW_ARRAYS); program loads, program
// start and transform constants go to the slots; texture offset and format to a header per stage; the rest as simple
// states. The title's own layout, streams and textures come back afterwards, as the library marks them dirty.
namespace {
struct PushArrays {
    uint32_t offset[16] = {}, format[16] = {};
};
uint32_t g_pb_vb[16] = {};       // stand in D3DVertexBuffer headers, Data = the array's address
uint32_t g_pb_tex[4] = {};       // stand in texture headers per stage
uint32_t g_pb_pal[4] = {};       // stand in palette headers per stage
// usm-recomp: the retail exe's inlined SetRenderState pushes these straight to the hardware, never through the
// library's functions, so the render states the backend keys on follow the pushed methods (agent knob "rspush" -1
// turns this off to compare): DEPTH_TEST_ENABLE, STENCIL_TEST_ENABLE, STENCIL_OP_FAIL
//
// SET_SURFACE_FORMAT (0x208) too, for its anti-aliasing field (bits 12 to 15: 0 one sample, 1 two across, 2 two by
// two). The city's stencil shadow pass (wds_render_manager::render_stencil_shadows) pushes 0x2000 around its volume
// draws: the volume program halves its screen x y (c1.y 0.5) and the hardware's 2x2 sample grid doubles them back.
// Without this the volumes landed half size toward the top left corner and the shadows fell in the wrong places
// (agent knob "aapush" -1 turns this off to compare)
void PushedRenderState(uint32_t m, uint32_t v) {
    if (m == 0x208) {
        if (agent::On() && agent::Knob("aapush") < 0) return;
        const uint32_t aa = v >> 12 & 15;
        const uint32_t x = aa == 1 || aa == 2 ? 2 : 1, y = aa == 2 ? 2 : 1;
        if (x != g_state.aa_x || y != g_state.aa_y)
            LOG_FIRST(8, "d3d: pushed surface format %X: %ux%u samples a pixel", v, x, y);
        g_state.aa_x = x;
        g_state.aa_y = y;
        return;
    }
    if ((m != 0x30C && m != 0x32C && m != 0x370) || (agent::On() && agent::Knob("rspush") < 0)) return;
    switch (m) {
        case 0x30C: g_state.rs[gpu::kRsZEnable] = v; break;
        case 0x32C: g_state.rs[gpu::kRsStencilEnable] = v; break;
        case 0x370: g_state.rs[gpu::kRsStencilFail] = v; break;
        default: break;
    }
}
std::map<uint32_t, uint32_t> g_pb_methods;  // method -> count, for the log of what is not handled

// the vertex arrays the library programmed for the current layout and streams: per register the element's physical
// address and its format (D3DVSDT type in the low byte, the stride from bit 8), as VERTEX_DATA_ARRAY sets them
PushArrays CurrentArrays() {
    PushArrays arr;
    gpu::VertexShader fvf;
    const gpu::VertexShader* layout = g_state.vs.get();
    if (!(g_state.vs_handle & 1)) {
        gpu::FvfInputs(g_state.vs_handle, fvf);
        layout = &fvf;
    }
    if (!layout) return arr;
    for (uint32_t r = 0; r < 16; r++) {
        const auto& in = layout->inputs[r];
        if (in.stream < 0 || in.stream >= 16 || !(in.type & 0xF0)) continue;
        const auto& st = g_state.streams[size_t(in.stream)];
        if (!st.vb) continue;
        uint32_t stride = st.stride ? st.stride : layout->stream_stride[size_t(in.stream)];
        arr.offset[r] = (R32(st.vb + 4) & 0x7FFFFFFF) + in.offset;
        arr.format[r] = (in.type & 0xFF) | stride << 8;
    }
    return arr;
}

void PushDraw(uint32_t prim, const PushArrays& arr, bool program, const std::vector<uint32_t>& idx,
              const std::vector<uint32_t>& inl) {
    if (!g_backend || !prim) return;
    auto vs = std::make_shared<gpu::VertexShader>();
    if (program && g_state.vs) vs->program = g_state.vs->program;
    vs->program_type = 0x2078;
    uint32_t inline_stride = 0;
    for (uint32_t r = 0; r < 16; r++) {
        uint32_t f = arr.format[r], size = (f >> 4) & 15, stride = f >> 8;
        if (!size) continue;
        vs->inputs[r] = {int(r), 0, f & 0xFF};
        vs->stream_stride[r] = stride;
        inline_stride += (f & 15) == 0 || (f & 15) == 6 ? 4 : (f & 15) == 1 || (f & 15) == 5 ? 2 * size
                       : (f & 15) == 4 ? size : 4 * size;
    }
    vs->hash = gpu::Hash(vs->program.data(), vs->program.size() * 4, gpu::Hash(vs->inputs.data(), sizeof(vs->inputs)));
    auto saved_vs = g_state.vs;
    uint32_t saved_handle = g_state.vs_handle;
    auto saved_streams = g_state.streams;
    g_state.vs = vs;
    g_state.vs_handle = 1;
    if (!inl.empty()) {  // INLINE_ARRAY: attributes packed in register order
        if (inline_stride && inl.size() * 4 % inline_stride == 0) {
            uint32_t off = 0;
            for (uint32_t r = 0; r < 16; r++) {
                if (vs->inputs[r].stream < 0) continue;
                vs->inputs[r] = {0, off, vs->inputs[r].type};
                uint32_t t = vs->inputs[r].type & 15, n = (vs->inputs[r].type >> 4) & 15;
                off += t == 0 || t == 6 ? 4 : t == 1 || t == 5 ? 2 * n : t == 4 ? n : 4 * n;
            }
            vs->stream_stride.fill(0);
            vs->stream_stride[0] = inline_stride;
            DrawUp(prim, uint32_t(inl.size() * 4 / inline_stride), inl.data(), inline_stride);
        } else {
            LOG_FIRST(8, "d3d: push buffer inline vertices dropped, %zu bytes of vertices of %u", inl.size() * 4, inline_stride);
        }
    } else if (!idx.empty()) {
        for (uint32_t r = 0; r < 16; r++) {
            if (vs->inputs[r].stream < 0) continue;
            if (!g_pb_vb[r]) g_pb_vb[r] = mem::AllocSystem(32, 16);
            W32(g_pb_vb[r], 0x00000001);  // one reference, D3DCOMMON_TYPE_VERTEXBUFFER (0)
            W32(g_pb_vb[r] + 4, arr.offset[r] & 0x7FFFFFFF);  // context DMA bit off: a physical address
            g_state.streams[r] = {g_pb_vb[r], vs->stream_stride[r]};
        }
        uint32_t top = *std::max_element(idx.begin(), idx.end());
        if (top < 0x10000) {
            static std::vector<uint16_t> i16;
            i16.assign(idx.begin(), idx.end());
            g_backend->Draw(g_state, prim, 0, uint32_t(i16.size()), reinterpret_cast<const uint8_t*>(i16.data()));
        } else {
            LOG_FIRST(8, "d3d: push buffer draw with index %u over 16 bits dropped", top);
        }
    }
    g_state.vs = saved_vs;
    g_state.vs_handle = saved_handle;
    g_state.streams = saved_streams;
}
}  // namespace

HLE_STDCALL(D3DDevice_RunPushBuffer, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    SyncDeferred();
    uint32_t pb = a[0], fx = a[1];
    uint32_t data = mem::VirtualFromPhysical(R32(pb + 4) & 0x0FFFFFFF), size = R32(pb + 0xC);
    static std::vector<uint32_t> buf;
    buf.assign(size / 4, 0);
    if (size) std::memcpy(buf.data(), HostPtr(data), buf.size() * 4);
    if (fx) {  // {bytes, offset, data[bytes]} ... 0xFFFFFFFF from the fixup's Data + Run
        uint32_t p = mem::VirtualFromPhysical(R32(fx + 4) & 0x0FFFFFFF) + R32(fx + 0xC);
        for (int guard = 0; guard < 65536; guard++) {
            uint32_t n = R32(p), off = R32(p + 4);
            if (n == 0xFFFFFFFF) break;
            if (n > size || off > size - n || (n | off) & 3) {
                LOG_FIRST(8, "d3d: push buffer fixup %u bytes at %u does not fit %u", n, off, size);
                break;
            }
            std::memcpy(reinterpret_cast<uint8_t*>(buf.data()) + off, HostPtr(p + 8), n);
            p += 8 + n;
        }
    }
    // the arrays start as the hardware has them: a push buffer may only draw, over the layout and buffers the
    // title set through the library before running it
    PushArrays arr = CurrentArrays();
    std::vector<uint32_t> idx, inl;
    uint32_t prim = 0, program_mode = g_state.vs && !g_state.vs->program.empty() ? 2 : 0, slot = 0, constant = 0;
    bool tex_dirty[4] = {};
    uint32_t tex_regs[4][8] = {};
    auto saved_textures = g_state.textures;
    auto saved_palettes = g_state.palettes;
    auto flush_textures = [&] {
        for (int t = 0; t < 4; t++) {
            if (!tex_dirty[t]) continue;
            if (!g_pb_tex[t]) g_pb_tex[t] = mem::AllocSystem(32, 16);
            uint32_t h = g_pb_tex[t], cur = g_state.textures[t];
            if (cur && cur != h) std::memcpy(HostPtr(h), HostPtr(cur), 20);
            else if (!cur) W32(h, 0x00040001);  // one reference, D3DCOMMON_TYPE_TEXTURE
            W32(h + 4, tex_regs[t][0]);   // offset
            W32(h + 12, tex_regs[t][1]);  // format
            uint32_t rect = tex_regs[t][7], pitch = tex_regs[t][4] >> 16;
            if (!(tex_regs[t][1] & 0xFFF00000) && rect)  // linear: D3D size from the image rect and pitch
                W32(h + 16, ((rect >> 16) - 1) | ((rect & 0xFFFF) - 1) << 12 | (std::max(pitch, 64u) / 64 - 1) << 24);
            g_state.textures[t] = h;
            tex_dirty[t] = false;
        }
    };
    size_t n = buf.size();
    for (size_t p = 0; p < n;) {
        uint32_t head = buf[p++];
        if (!head) continue;  // NOP
        if ((head & 0xE0000003) == 0x20000000 || (head & 3) == 1 || (head & 3) == 2 || head == 0x00020000) {
            LOG_FIRST(8, "d3d: push buffer %08X: jump, call or return %08X at dword %zu of %zu, stopped", pb, head, p - 1, n);
            break;
        }
        uint32_t method = head & 0x1FFC, count = (head >> 18) & 0x7FF;
        if ((head & 0xA0030003) || count > n - p) {
            LOG_FIRST(8, "d3d: push buffer %08X stops at command %08X", pb, head);
            break;
        }
        for (uint32_t i = 0; i < count; i++) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4, v = buf[p++];
            ApplyVisibilityMethod(m, v);
            if (m >= 0x1720 && m < 0x1760) {
                arr.offset[(m - 0x1720) / 4] = v;
            } else if (m >= 0x1760 && m < 0x17A0) {
                arr.format[(m - 0x1760) / 4] = v;
            } else if (m == 0x17FC) {  // BEGIN_END
                if (v) {
                    prim = v;
                    idx.clear();
                    inl.clear();
                } else {
                    flush_textures();
                    PushDraw(prim, arr, program_mode == 2, idx, inl);
                    prim = 0;
                }
            } else if (m == 0x1800) {  // ARRAY_ELEMENT16, two per dword
                idx.push_back(v & 0xFFFF);
                idx.push_back(v >> 16);
            } else if (m == 0x1808) {  // ARRAY_ELEMENT32
                idx.push_back(v);
            } else if (m == 0x1810) {  // DRAW_ARRAYS: start, count - 1 in the top byte
                for (uint32_t k = 0, s0 = v & 0xFFFFFF; k <= v >> 24; k++) idx.push_back(s0 + k);
            } else if (m == 0x1818) {  // INLINE_ARRAY
                inl.push_back(v);
            } else if (m >= 0x0B00 && m < 0x0B80) {  // TRANSFORM_PROGRAM
                if (slot < kProgramSlots * 4) g_slots[slot] = v;
                slot++;
            } else if (m == 0x1E9C) {
                slot = v * 4;
            } else if (m == 0x1EA0) {  // TRANSFORM_PROGRAM_START
                g_slot_start = std::min(v, kProgramSlots - 1);
                if (g_slot_object || g_input_object) SelectFromSlots();
            } else if (m >= 0x0B80 && m < 0x0C00) {  // TRANSFORM_CONSTANT
                uint32_t r = constant / 4;
                if (r < 192) std::memcpy(&g_state.vsc[r][constant % 4], &v, 4);
                constant++;
            } else if (m == 0x1EA4) {
                constant = v * 4;
            } else if (m == 0x1E94) {  // TRANSFORM_EXECUTION_MODE: 0 fixed function, 2 program
                program_mode = v & 3;
                if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
            } else if (m >= 0x1B00 && m < 0x1C00) {  // texture stage registers, 0x40 apart
                uint32_t t = (m - 0x1B00) >> 6, r = ((m - 0x1B00) & 0x3F) >> 2;
                if (r < 8) {
                    tex_regs[t][r] = v;
                    if (r <= 1) tex_dirty[t] = true;
                } else if (r == 8) {  // PALETTE: context DMA bit 0, length code bits 2 and 3, offset from bit 6
                    if (!g_pb_pal[t]) g_pb_pal[t] = mem::AllocSystem(16, 16);
                    W32(g_pb_pal[t], 0x00030001 | (v >> 2 & 3) << 30);  // one reference, D3DCOMMON_TYPE_PALETTE, size code
                    W32(g_pb_pal[t] + 4, v & 0x0FFFFFC0);               // Data: the colours' physical address
                    g_state.palettes[t] = g_pb_pal[t];
                }
                if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
            } else {
                if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
                PushedRenderState(m, v);
                g_pb_methods[m]++;
            }
        }
    }
    g_state.textures = saved_textures;
    if (!agent::On() || agent::Knob("keeppal") == 0) g_state.palettes = saved_palettes;
    static uint32_t runs = 0;
    if (++runs == 200) {
        std::string list;
        for (auto& [m, c] : g_pb_methods) list += " " + std::to_string(m) + "x" + std::to_string(c);
        LOGI("d3d: push buffers, other methods (decimal method x count):%s", list.c_str());
    }
    return 0;
}

#if XBE_PUSH_INTERPRET
namespace d3d {
namespace {
// usm-recomp: the scratch stream as one long push buffer. Arrays, indices and inline vertices between BEGIN_END
// pairs are drawn as RunPushBuffer draws them; program loads, constants and the execution mode go to the slots and
// constants; texture offset and format to a stand in header per stage; other methods to the simple states. Begin
// and SetVertexData (vertex attribute methods 0x1500 to 0x1B00 other than textures) stay with Walk's own path.
PushArrays g_w_arr;
std::vector<uint32_t> g_w_idx, g_w_inl;
uint32_t g_w_prim = 0, g_w_mode = 0xFF, g_w_slot = 0, g_w_const = 0;  // mode 0xFF: not pushed, the bound shader decides
uint32_t g_w_tex[4][16] = {};

bool g_w_tex_dirty[4] = {};
std::map<uint32_t, uint32_t> g_w_methods;

void WalkFlushTextures() {
    // the device's own palettes, which the title's inlined SetPalette keeps: a pushed palette (0x1B20) is sent only when
    // the hardware's changes, so the last one pushed can belong to another texture
    // agent knob "pushpal" 1: the last pushed palette only, as the hardware would use it
    if (!agent::On() || agent::Knob("pushpal") == 0)
        for (int t = 0; t < 4; t++)
            if (uint32_t pal = Dev(kDevPalettes + t * 4)) g_state.palettes[t] = pal;
    for (int t = 0; t < 4; t++) {
        if (!g_w_tex_dirty[t]) continue;
        if (!g_pb_tex[t]) g_pb_tex[t] = mem::AllocSystem(32, 16);
        uint32_t h = g_pb_tex[t], cur = g_state.textures[t];
        if (cur && cur != h) std::memcpy(HostPtr(h), HostPtr(cur), 20);
        else if (!cur) W32(h, 0x00040001);
        W32(h + 4, g_w_tex[t][0]);
        W32(h + 12, g_w_tex[t][1]);
        uint32_t rect = g_w_tex[t][7], pitch = g_w_tex[t][4] >> 16;
        if (!(g_w_tex[t][1] & 0xFFF00000) && rect)
            W32(h + 16, ((rect >> 16) - 1) | ((rect & 0xFFFF) - 1) << 12 | (std::max(pitch, 64u) / 64 - 1) << 24);
        else
            W32(h + 16, 0);  // swizzled: the size is in the format, not a size left from the copied header
        g_state.textures[t] = h;
        g_w_tex_dirty[t] = false;
    }
}

// usm-recomp trace: a pushed draw's number (a: library draw from pushed arrays, p: begin/end the title pushed), its
// depth, stencil, cull and blend state, each stage's texture (data, format byte) and the combiners
void TracePushedDraw(uint32_t draw_no, char kind) {
    if (!TraceFrame()) return;
        char b[256];
        snprintf(b, sizeof b, " #%u%c", draw_no, kind);
        g_fs_trace += b;
        {
            auto sm = [](uint32_t m) { return g_state.simple[m >> 2]; };
            snprintf(b, sizeof b, " {zc%X ze%u zw%u zfn%X se%u sfn%X ref%X msk%X/%X ops%X/%X/%X cull%X/%X/%X ff%X cw%X be%u %X/%X eq%X at%u po%X/%08X/%08X}",
                     sm(0x1D78), g_state.rs[gpu::kRsZEnable], sm(0x35C), sm(0x354), g_state.rs[gpu::kRsStencilEnable], sm(0x364), sm(0x368),
                     sm(0x36C), sm(0x360), g_state.rs[gpu::kRsStencilFail], sm(0x374), sm(0x378), sm(0x308), sm(0x39C),
                     g_state.rs[gpu::kRsCullMode], sm(0x3A0), sm(0x358), sm(0x304), sm(0x344), sm(0x348), sm(0x350), sm(0x300), sm(0x338), sm(0x384), sm(0x388));
            g_fs_trace += b;
        }
        for (int t = 0; t < 4; t++)
            if (uint32_t h = g_state.textures[t]) {
                snprintf(b, sizeof b, " s%d=%08X/%02X", t, R32(h + 4), R32(h + 12) >> 8 & 0xFF);
                g_fs_trace += b;
            }
        auto sm = [](uint32_t m) { return g_state.simple[m >> 2]; };
        uint32_t cc = sm(0x1E60) & 0xFF;
        snprintf(b, sizeof b, " cc%X fin%08X/%08X", sm(0x1E60), sm(0x288), sm(0x28C));
        g_fs_trace += b;
        for (uint32_t i = 0; i < cc && i < 8; i++) {
            snprintf(b, sizeof b, " [%08X>%08X|%08X>%08X]", sm(0xAC0 + i * 4), sm(0x1E40 + i * 4), sm(0x260 + i * 4), sm(0xAA0 + i * 4));
            g_fs_trace += b;
        }
}

// usm-recomp agent/USM_SKIP "rLO-HI": the frame's pushed draws LO to HI are left out
bool SkipDrawNo(uint32_t draw_no) {
    // agent knobs zclamplo/zclamphi: the frame's pushed draws lo to hi get their depth clamped (to find which need it)
    if (agent::On()) {
        double lo = agent::Knob("zclamplo"), hi = agent::Knob("zclamphi");
        double vlo = agent::Knob("dumpvslo"), vhi = agent::Knob("dumpvshi");
        g_state.debug_flags = ((hi > 0 && draw_no >= lo && draw_no <= hi) ? 1 : 0) |
                              ((vhi > 0 && draw_no >= vlo && draw_no <= vhi) ? 2 : 0);
    }
    static const char* env_skip = std::getenv("USM_SKIP");
    const char* skip = agent::Skip() ? agent::Skip() : env_skip;
    if (!skip || skip[0] != 'r') return false;
    char* end = nullptr;
    uint32_t lo = std::strtoul(skip + 1, &end, 10), hi = end && *end == '-' ? std::strtoul(end + 1, nullptr, 10) : lo;
    return draw_no >= lo && draw_no <= hi;
}

bool WalkMethod(uint32_t m, uint32_t v) {
    if (TraceFrame() && ((m >= 0x200 && m <= 0x214) || m == 0x17FC || m == 0x30C || m == 0x32C || m == 0x370 || m == 0x308 || m == 0x39C || m == 0x3A0)) {
        char b[32];
        snprintf(b, sizeof b, " %X=%X", m, v);
        g_fs_trace += b;
    }
    if (m >= 0x1720 && m < 0x1760) {
        g_w_arr.offset[(m - 0x1720) / 4] = v;
    } else if (m >= 0x1760 && m < 0x17A0) {
        g_w_arr.format[(m - 0x1760) / 4] = v;
    } else if (m == 0x17FC) {
        if (v) {
            g_w_prim = v;
            g_w_idx.clear();
            g_w_inl.clear();
            return false;  // Walk opens its immediate mode primitive too
        }
        if (g_w_idx.empty() && g_w_inl.empty()) return false;  // immediate mode vertices: Walk draws them
        SyncDeferred();
        WalkFlushTextures();
        static uint32_t detailed = 0;
        if (detailed < 12) {
            detailed++;
            std::string fmts;
            for (int r = 0; r < 16; r++)
                if ((g_w_arr.format[r] >> 4) & 15) fmts += " r" + std::to_string(r) + ":" + std::to_string(g_w_arr.format[r] & 0xFF) + "/" + std::to_string(g_w_arr.format[r] >> 8);
            LOGI("d3d: pushed draw prim %u, %zu inline dwords, %zu indices, mode %u, bound program %zu words, vs handle %08X, ps %s, rt %08X, tex0 %08X, arrays%s",
                 g_w_prim, g_w_inl.size(), g_w_idx.size(), g_w_mode, g_state.vs ? g_state.vs->program.size() : 0, g_state.vs_handle,
                 g_state.ps ? "set" : "none", g_state.rt.header, g_state.textures[0], fmts.c_str());
        }
        // the device's own current shader (handle at +0x798, object at +0x794 in this 5849 LTCG library): inlined
        // SetVertexShader calls change it without the HLE, e.g. the movies' screen space pass-through program
        if (g_w_mode == 0xFF) {
            uint32_t dh = Dev(0x798);
            if (dh != g_state.vs_handle || ((dh & 1) && !g_state.vs)) {
                if (dh & 1) {
                    auto it = g_vs.find(dh);
                    if (it != g_vs.end()) {
                        g_state.vs = it->second;
                        g_state.vs_handle = dh;
                    } else if ((dh & ~1u) == g_slot_object || (dh & ~1u) == g_input_object) {
                        SelectFromSlots();
                    }
                } else {
                    g_state.vs = nullptr;
                    g_state.vs_handle = dh;
                }
                LOG_FIRST(8, "d3d: pushed draw takes the device's vertex shader %08X (now %08X)", dh, g_state.vs_handle);
            }
        }
        bool program = g_w_mode == 0xFF ? (g_state.vs_handle & 1) && g_state.vs && !g_state.vs->program.empty() : g_w_mode == 2;
        const uint32_t draw_no = g_pad_no++;
        TracePushedDraw(draw_no, 'p');
        if (!SkipDrawNo(draw_no)) PushDraw(g_w_prim, g_w_arr, program, g_w_idx, g_w_inl);
        g_fs_draws++;
        if (g_state.textures[0] && g_fs_tex.size() < 200) {
            char b[48];
            snprintf(b, sizeof b, " %08X/%X", R32(g_state.textures[0] + 4), R32(g_state.textures[0] + 12) >> 8 & 0xFF);
            if (g_fs_tex.find(b) == std::string::npos) g_fs_tex += b;
        }
        g_w_prim = 0;
        g_w_idx.clear();
        g_w_inl.clear();
        g_im_prim = 0;  // Walk's own primitive had no attributes
        static uint32_t draws = 0;
        if (++draws == 1 || draws % 20000 == 0) LOGW("d3d: pushed draws %u", draws);
    } else if (m == 0x1800) {
        g_w_idx.push_back(v & 0xFFFF);
        g_w_idx.push_back(v >> 16);
    } else if (m == 0x1808) {
        g_w_idx.push_back(v);
    } else if (m == 0x1810) {
        for (uint32_t k = 0, s0 = v & 0xFFFFFF; k <= v >> 24; k++) g_w_idx.push_back(s0 + k);
    } else if (m == 0x1818) {
        g_w_inl.push_back(v);
    } else if (m >= 0x0B00 && m < 0x0B80) {
        if (g_w_slot < kProgramSlots * 4) g_slots[g_w_slot] = v;
        g_w_slot++;
    } else if (m == 0x1E9C) {
        g_w_slot = v * 4;
    } else if (m == 0x1EA0) {
        g_slot_start = std::min(v, kProgramSlots - 1);
        if (g_slot_object || g_input_object) SelectFromSlots();
    } else if (m >= 0x0B80 && m < 0x0C00) {
        uint32_t r = g_w_const / 4;
        if (r < 192) std::memcpy(&g_state.vsc[r][g_w_const % 4], &v, 4);
        g_w_const++;
    } else if (m == 0x1EA4) {
        g_w_const = v * 4;
    } else if (m == 0x1E94) {
        g_w_mode = v & 3;
        if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
    } else if (m >= 0x1B00 && m < 0x1C00) {
        uint32_t t = (m - 0x1B00) >> 6, r = ((m - 0x1B00) & 0x3F) >> 2;
        if (r < 16) {
            g_w_tex[t][r] = v;
            if (r <= 1) g_w_tex_dirty[t] = true;
            if (r == 8) {  // the palette alone: the bound texture stays what it is
                if (!g_pb_pal[t]) g_pb_pal[t] = mem::AllocSystem(16, 16);
                W32(g_pb_pal[t], 0x00030001 | (v >> 2 & 3) << 30);  // D3DCOMMON_TYPE_PALETTE, size code on top
                W32(g_pb_pal[t] + 4, v & 0x0FFFFFC0);
                g_state.palettes[t] = g_pb_pal[t];
            }
        }
        if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
    } else if ((m >= 0x1500 && m < 0x1528) || (m >= 0x1880 && m < 0x1B00)) {
        return false;  // immediate mode attributes: Walk's path
    } else {
        if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
        PushedRenderState(m, v);
        if (++g_w_methods[m] == 1 && g_w_methods.size() % 16 == 0) {
            std::string list;
            for (auto& [k, c] : g_w_methods) list += " " + std::to_string(k);
            LOGI("d3d: pushed methods kept as simple states (decimal):%s", list.c_str());
        }
    }
    return true;
}

uint32_t g_w_tex_dbg(int t, int r) { return g_w_tex[t][r]; }

bool PushedArrayDraw(uint32_t prim, const uint8_t* idx16, uint32_t start, uint32_t count) {
    const uint32_t draw_no = g_pad_no++;
    // usm-recomp debug: USM_SKIP=zw0 leaves out the draws that write no depth (to see what they are)
    static const char* env_skip = std::getenv("USM_SKIP");
    const char* skip = agent::Skip() ? agent::Skip() : env_skip;  // usm-recomp agent mode: "skip mode"
    if (skip && !std::strcmp(skip, "zw0") && !g_state.simple[0x35C >> 2] && g_state.rs[gpu::kRsZEnable]) return true;
    if (skip && !std::strcmp(skip, "add") && !g_state.simple[0x35C >> 2] && g_state.simple[0x348 >> 2] == 1) return true;
    if (skip && !std::strcmp(skip, "alpha") && !g_state.simple[0x35C >> 2] && g_state.simple[0x348 >> 2] == 0x303) return true;
    if (skip && skip[0] == 'f' && !g_state.simple[0x35C >> 2]) {  // f0B: the depth-less draws of that texture format
        WalkFlushTextures();
        uint32_t t = g_state.textures[0];
        if (t && (R32(t + 12) >> 8 & 0xFF) == std::strtoul(skip + 1, nullptr, 16)) return true;
    }
    if (SkipDrawNo(draw_no)) return true;
    if (skip && (skip[0] == 't' || skip[0] == 'o')) {  // t01E7E800: leave out the draws of that texture (stage 0 data,
        WalkFlushTextures();                            // physical, as the trace prints it); o01E7E800: only those
        uint32_t t = g_state.textures[0];
        bool hit = t && R32(t + 4) == std::strtoul(skip + 1, nullptr, 16);
        if (hit == (skip[0] == 't') && (skip[0] == 't' || !g_state.simple[0x35C >> 2])) return true;
    }
    bool any = false;
    for (uint32_t r = 0; r < 16; r++) any |= ((g_w_arr.format[r] >> 4) & 15) != 0;
    if (!any || !count) return false;
    uint32_t dh = Dev(0x798);
    if (dh != g_state.vs_handle && (dh & 1)) {
        auto it = g_vs.find(dh);
        if (it != g_vs.end()) {
            g_state.vs = it->second;
            g_state.vs_handle = dh;
        } else if ((dh & ~1u) == g_slot_object || (dh & ~1u) == g_input_object) {
            SelectFromSlots();
        }
    }
    WalkFlushTextures();
    TracePushedDraw(draw_no, 'a');
    // usm-recomp agent knob dumpvtx N: pushed array draw N's stream formats and its first vertices, register by
    // register, as floats -> out.txt (to check what a draw's vertices hold, such as screen space positions)
    static double vtx_done = 0;  // once per knob value
    if (agent::On() && agent::Knob("dumpvtx") > 0 && uint32_t(agent::Knob("dumpvtx")) == draw_no &&
        agent::Knob("dumpvtx") != vtx_done) {
        vtx_done = agent::Knob("dumpvtx");
        for (uint32_t r = 0; r < 16; r++) {
            uint32_t f = g_w_arr.format[r], size = (f >> 4) & 15, stride = f >> 8;
            if (!size) continue;
            agent::Out("vtx %u v%u format %02X stride %u at %08X count %u", draw_no, r, f & 0xFF, stride,
                       g_w_arr.offset[r], count);
            if ((f & 15) != 2) continue;  // floats only
            uint32_t base = mem::VirtualFromPhysical(g_w_arr.offset[r] & 0x7FFFFFFF);
            for (uint32_t i = 0; i < count && i < 24; i++) {
                uint16_t v = 0;
                if (idx16) std::memcpy(&v, idx16 + i * 2, 2);
                uint32_t at = base + (idx16 ? v : start + i) * stride;
                float c[4] = {0, 0, 0, 0};
                for (uint32_t k = 0; k < size && k < 4; k++) {
                    uint32_t u = R32(at + k * 4);
                    std::memcpy(&c[k], &u, 4);
                }
                agent::Out("vtx   %u: %g %g %g %g", idx16 ? v : start + i, c[0], c[1], c[2], c[3]);
            }
        }
    }
    static std::vector<uint32_t> idx;
    idx.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        uint16_t v = 0;
        if (idx16) std::memcpy(&v, idx16 + i * 2, 2);
        idx[i] = idx16 ? v : start + i;
    }
    bool program = (g_state.vs_handle & 1) && g_state.vs && !g_state.vs->program.empty();
    // usm-recomp agent knob volc1y V: the stencil shadow volume draws (z fail INCR/DECR_WRAP) get c1.y = V (the
    // volume program scales its screen x y by it)
    const uint32_t zfail = g_state.simple[0x374 >> 2];
    const double c1y = agent::On() ? agent::Knob("volc1y") : 0;
    if (c1y != 0 && (zfail == 0x8507 || zfail == 0x8508)) {
        const auto saved = g_state.vsc[1];
        g_state.vsc[1][1] = float(c1y);
        PushDraw(prim, g_w_arr, program, idx, {});
        g_state.vsc[1] = saved;
    } else {
        PushDraw(prim, g_w_arr, program, idx, {});
    }
    LOG_FIRST(4, "d3d: library draw from pushed arrays: prim %u, %u vertices, program %d", prim, count, int(program));
    return true;
}
}  // namespace
}  // namespace d3d
#endif

// frame buffer compression tiles are the console's memory controller's business
HLE_STDCALL(D3DDevice_SetTile, 2) { return 0; }

// the library's Begin pushes the start of the primitive, here it is opened
HLE_STDCALL(D3DDevice_Begin, 1) {
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Flags));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    g_im_prim = a[0];
    g_im_mask = 0;
    g_im_vertices.clear();
    SetDev(XDK_CDevice_Flags, Dev(XDK_CDevice_Flags) | 0x800);
    return 0;
}
// the library's End pushes the end of the primitive, here it is drawn
HLE_STDCALL(D3DDevice_End, 0) {
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Flags));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    EndPrimitive();
    SetDev(XDK_CDevice_Flags, Dev(XDK_CDevice_Flags) & ~0x1800u);
    return 0;
}
