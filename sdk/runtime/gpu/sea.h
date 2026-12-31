#pragma once
// Our own sea in place of the game's sheet with a picture on it (src/retail/ocean.cpp): waves worked out by place and time, flat steps
// of blue, contour lines in another blue on the crests and round quays, piers and pillars. tools/sea_shore.py makes assets/sea_shore.bin
// on the player's own PC: where the shores are.
#include <cstdint>

namespace gpu::sea {

constexpr int kWaves = 12;

// a frame's view of it
struct View {
    float m[16];              // world to the console's screen, as far_city::View's
    float level = -3;         // the still water's height, metres
    float strength = 1;       // how high the waves are, of the usual
    float over = 0;           // 1: over the land as well (a flood), 0: where the game has its sea
    uint32_t time = 0;        // time of day: 0 day, 1 night, 2 rain, 3 sunset
    uint32_t look = 0;        // which pair of blues, 0 the chosen one
    double seconds = 0;       // the waves' own clock
};

bool Available();  // there is an assets/sea_shore.bin (and this is Windows)
bool Chosen();     // the setting is on
bool Ready();      // the setting is on, or a flood is wanted, and the file has been read; the first call starts reading it
void WantFlood(bool on);  // one is coming: made ready meanwhile, whatever the setting says
bool FloodReady();        // its shaders are there too

}  // namespace gpu::sea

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
#include <vector>

namespace gpu::sea {

class Drawer {
public:
    static constexpr uint32_t kConstants = 1024;  // bytes Draw needs in an upload buffer, 256 aligned
    void Prepare(ID3D12Device* dev, DXGI_FORMAT rt);  // makes the pipeline, ahead of the first use
    // the targets, viewport and scissor are bound; leaves its own root signature, heap and pipeline. surf: the target's console size and
    // 1 / depth range; tall: its height in real pixels. Buffers to be released once the GPU is past this frame go to garbage
    bool Draw(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, const View& v, const float surf[3], float tall, DXGI_FORMAT rt, uint8_t* constants,
              D3D12_GPU_VIRTUAL_ADDRESS at, std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>& garbage);

private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    bool Create(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, std::vector<Ptr<ID3D12Resource>>& garbage);
    bool tried_ = false, ok_ = false;
    DXGI_FORMAT rt_ = DXGI_FORMAT_UNKNOWN;
    Ptr<ID3D12RootSignature> root_;
    Ptr<ID3D12PipelineState> pso_;
    // water over the land, in layers one on another: wet and foam on the walls, foam round them, the water, its depth. Made on a
    // thread of its own: it is wanted in the middle of the game
    static constexpr int kLayers = 5;
    struct Flood {
        std::atomic<int> state{0};  // 1 being made, 2 there, 3 failed
        DXGI_FORMAT rt = DXGI_FORMAT_UNKNOWN;
        Ptr<ID3D12PipelineState> layer[kLayers];
    };
    void PrepareFlood(ID3D12Device* dev);
    std::shared_ptr<Flood> flood_;
    std::vector<Ptr<ID3D12PipelineState>> old_;  // shaders tried before (agent mode), perhaps still in use
    Ptr<ID3D12DescriptorHeap> heap_;
    Ptr<ID3D12Resource> maps_[2];  // the way to the nearest shore, where there is sea
    float map_[4] = {};            // left x, first z, width and height in metres
    float reach_ = 1;
};

}  // namespace gpu::sea
#endif
