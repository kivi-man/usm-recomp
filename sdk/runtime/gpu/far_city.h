#pragma once
// The whole city's real buildings and streets (tools/city_far.py makes assets/city_far.bin on the player's own PC),
// drawn before the districts the game has in memory, which cover them: the city looks loaded as far as one sees.
#include <filesystem>
#include <cstddef>
#include <cstdint>

#include "gpu/story_stage.h"

namespace gpu::far_city {

constexpr uint32_t kMovers = 6000;

// a thing that moves in it
struct Mover {
    float at[3], ahead[2];  // its middle; x and z of the way it faces, length 1
    uint8_t paint[4];       // red, green, blue, 0
    uint32_t model;         // 0 a cab, 1 + nose * 3 + back another car
};

// a frame's view of it
struct View {
    float m[16];         // world to the console's screen, row vectors: x and y in pixels times w, z times the depth range
    uint32_t time = 0;   // time of day, 0 to 3: which tint
    char variant[32][4];  // districts the story has replaced: two letters, 0, which version (1, 2)
    uint32_t variants = 0;
    const Mover* movers = nullptr;  // to be left alone for some frames
    uint32_t moving = 0;
    uint32_t within = 0;  // the Parkers' house is open (house.cpp): 1 without its shell, 2 nothing in its cellar
    story_stage::Params stage;  // drawn before it, or instead of it
};

// there is an assets/city_far.bin (and this is Windows): the setting is worth showing
bool Available();
// a file kept beside it
std::filesystem::path Beside(const char* name);
// the setting is on and the file has been read; the first call starts reading it
bool Ready();

}  // namespace gpu::far_city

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

#include <vector>

namespace gpu::far_city {

class Drawer {
public:
    // the targets, viewport and scissor are bound; leaves its own root signature, heap and pipeline. surf: the target's
    // console size and 1 / depth range. Buffers to be released once the GPU is past this frame go to garbage
    bool Draw(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, const View& v, const float surf[3], DXGI_FORMAT rt,
              std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>& garbage);
    uint32_t drawn = 0, objects = 0;  // triangles and objects of the last Draw
    uint32_t moving = 0;

private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Shape { uint32_t solid, solids, blend, blends; float radius; };
    struct Object { float at[3], turn; uint16_t shape, variant; char name[4]; };
    struct Instance { float at[3], turn[2]; uint8_t paint[4]; };  // paint's last: 0 for what the game does not draw as well
    struct District { char name[4]; float lo[3], hi[3]; uint32_t solid, solids, blend, blends; };
    bool Create(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, std::vector<Ptr<ID3D12Resource>>& garbage);
    bool Pipelines(ID3D12Device* dev, DXGI_FORMAT rt);
    bool tried_ = false, ok_ = false;
    DXGI_FORMAT rt_ = DXGI_FORMAT_UNKNOWN;
    std::vector<District> districts_;
    std::vector<Shape> shapes_;
    std::vector<Object> objects_;           // by the numbers of their shapes
    static constexpr int kFrames = 4;       // more than may be on their way to the GPU
    Ptr<ID3D12Resource> instances_[kFrames];
    Instance* instance_[kFrames] = {};
    int frame_ = 0;
    std::vector<Ptr<ID3D12Resource>> textures_;
    Ptr<ID3D12Resource> buffer_;  // tints, vertices, indices
    uint64_t vertices_at_ = 0, indices_at_ = 0;
    uint32_t vertex_bytes_ = 0, index_bytes_ = 0, stride_ = 0, ramps_ = 0, sets_ = 0, models_ = 0;
    Ptr<ID3D12DescriptorHeap> heap_;
    Ptr<ID3D12RootSignature> root_;
    Ptr<ID3D12PipelineState> solid_, blend_;
};

}  // namespace gpu::far_city
#endif
