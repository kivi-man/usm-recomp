#pragma once
// A fire in the street at night, for a story moment (src/retail/night.cpp): flames, smoke and sparks made here from nothing, dark
// wreckage and small lit things as plain boxes, and their light on all that the game has drawn, worked out from the picture's own depth.
#include <cstdint>

namespace gpu::night_fire {

constexpr uint32_t kBoxes = 48, kLamps = 6;

struct Box {
    float at[3], glow;     // its middle; how much of its colour shines by itself
    float x[3], y[3], z[3];  // half of each side
    float rgb[3];
};
struct View {
    float m[16];           // world to the console's screen, as far_city::View's
    float at[3] = {};      // the fire, on the ground
    float power = 1;       // its light, 0 to 1
    float time = 0;        // seconds
    float wind[2] = {};    // x and z of the way the sparks go, length 1
    uint32_t boxes = 0, lamps = 0;
    Box box[kBoxes];
    float lamp[kLamps][8];  // place, how far; colour, how strong
};

void Expect(bool soon);  // one will come: its shaders are made meanwhile, on a thread of their own
bool Expected();
bool Ready();            // it can come now

}  // namespace gpu::night_fire

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <atomic>
#include <memory>

namespace gpu::night_fire {

class Drawer {
public:
    static constexpr uint32_t kConstants = 8192;  // bytes in an upload buffer, 256 aligned
    static constexpr uint32_t kSizeAt = 40 * 4;   // in them: the target's width and height, two floats
    void Prepare(ID3D12Device* dev, DXGI_FORMAT rt);
    // Fill first; then Solid with the targets bound, and Rest with them bound again and copies of the picture and its depth in table
    bool Fill(const View& v, const float surf[3], uint8_t* constants, DXGI_FORMAT rt);
    void Solid(ID3D12GraphicsCommandList* cl, D3D12_GPU_VIRTUAL_ADDRESS at, uint32_t boxes);
    void Rest(ID3D12GraphicsCommandList* cl, D3D12_GPU_VIRTUAL_ADDRESS at, D3D12_GPU_DESCRIPTOR_HANDLE table);

private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Made {
        std::atomic<int> state{0};  // 1 being made, 2 there, 3 failed
        DXGI_FORMAT rt = DXGI_FORMAT_UNKNOWN;
        Ptr<ID3D12RootSignature> root;
        Ptr<ID3D12PipelineState> box, light, smoke, flame, spark, glow;
    };
    std::shared_ptr<Made> made_;
};

}  // namespace gpu::night_fire
#endif
