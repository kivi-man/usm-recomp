#pragma once
// Rooms inside the game's world (src/retail/house.cpp): the city's shadows are laid over the finished picture by its depth and know
// of no roof. Before that their marks (the stencil) are taken from what the picture shows within these boxes.
#include <cstdint>

namespace gpu::rooms {

constexpr uint32_t kBoxes = 6;
struct View {
    float m[16];  // world to the console's screen, as far_city::View's
    uint32_t boxes = 0;
    float box[kBoxes][6];  // lowest and highest corner
};

}  // namespace gpu::rooms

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

namespace gpu::rooms {

class Drawer {
public:
    static constexpr uint32_t kConstants = 512;  // bytes in an upload buffer, 256 aligned
    bool Fill(ID3D12Device* dev, const View& v, const float surf[3], const float pixels[2], uint8_t* constants, DXGI_FORMAT rt);
    void Draw(ID3D12GraphicsCommandList* cl, D3D12_GPU_VIRTUAL_ADDRESS at, D3D12_GPU_DESCRIPTOR_HANDLE depth);

private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D12RootSignature> root_;
    Ptr<ID3D12PipelineState> mark_;
    DXGI_FORMAT rt_ = DXGI_FORMAT_UNKNOWN;
    bool failed_ = false;
};

}  // namespace gpu::rooms
#endif
