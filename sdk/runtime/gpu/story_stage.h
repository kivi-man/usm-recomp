#pragma once
// What the story moments (src/retail/story_moments.cpp) draw into the game's own picture, over its sky and before its
// city: another sky, or a place of ours with ground of its own that the hero is drawn into.
#include <cstdint>

namespace gpu::story_stage {

enum Kind : uint32_t { kNone, kRedSky, kGrave };

// goes with a frame's far city (gpu/far_city.h)
struct Params {
    uint32_t kind = kNone;
    float mix = 0;          // the red sky: how much of it, 0 to 1
    float time = 0;         // seconds
    float eye[3] = {};      // the camera
    float to[3] = {0, 0.4f, 0.9f};  // the red sky: the way to what hangs in it, length 1
    float at[3] = {};       // the grave: its middle, on the ground; the stone is at -z of it
    float hands[2] = {};    // the grave: seconds since each hand came through, under 0 not yet
    float rise = 0;         // how far they are out, 0 to 1
    float waist = 0;        // the earth the belly has pushed up before it, 0 to 1
    float flash = 0;        // the grave: lightning now, 0 to 1 and over
    float bolt[2] = {};     // where the last one stands in the sky, to the right of -z, and its shape
    float drip[3][3] = {};  // the head and the shoulders, about the middle: mud falls from there
    bool papers = false;    // the newspapers are to be seen
    bool turkish = false;   // what they are written in
    bool city = true;       // the far city is drawn as well
};

// earth thrown up or coming off him: when, from where, how far about, how hard, how many clods
struct Burst {
    float at, x, y, z, about, up;
    int many;
};
constexpr Burst kBursts[] = {{5.1f, 0.20f, 0.16f, 0.06f, 0.06f, 1.1f, 45},  {9.1f, 0.20f, 0.16f, 0.06f, 0.08f, 1.7f, 70}, {16.0f, 0, 0.18f, -0.08f, 0.16f, 0.7f, 60},
                             {22.3f, 0, 0.30f, -0.08f, 0.18f, 0.9f, 80}, {28.0f, -0.25f, 0.18f, 0.02f, 0.08f, 1.7f, 80}, {34.2f, 0, 0.42f, -0.10f, 0.24f, 0.5f, 80},
                             {41.0f, 0, 0.50f, -0.15f, 0.28f, 0.6f, 90},  {43.4f, -0.28f, 0.20f, 0.42f, 0.08f, 0.8f, 40}};
constexpr float kPapers[3][3] = {{-0.80f, 0.42f, 0.16f}, {-1.14f, 0.50f, -0.10f}, {-1.48f, 0.40f, 0.12f}};  // x, z, how they are turned

// the ground's height over its middle, at a place about it: what the hero's hands lie on
float Ground(const Params& p, float x, float z);

}  // namespace gpu::story_stage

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

#include <future>
#include <vector>

namespace gpu::story_stage {

class Drawer {
public:
    void Prepare(ID3D12Device* dev, DXGI_FORMAT rt);  // makes the pipelines, ahead of the first use
    // the targets, viewport and scissor are bound; leaves its own root signature and pipeline. m: world to the
    // console's screen; surf: the target's console size and 1 / depth range
    void Draw(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, const Params& p, const float m[16], const float surf[3], DXGI_FORMAT rt);

private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Vertex { float at[3], n[3]; uint8_t c[4]; float uv[2]; };  // c's last: 255 lit as cloth and stone are, 0 as grass, 128 a page
    void Scene(const Params& p);
    bool Pages(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, bool turkish);  // are they there
    static constexpr int kFrames = 4;  // more than may be on their way to the GPU
    static constexpr uint32_t kRoom = 6 << 20;
    DXGI_FORMAT rt_ = DXGI_FORMAT_UNKNOWN;
    Ptr<ID3D12RootSignature> root_;
    Ptr<ID3D12PipelineState> sky_, night_, solid_;
    Ptr<ID3D12Resource> buffer_[kFrames];
    uint8_t* to_[kFrames] = {};
    Ptr<ID3D12Resource> pages_[2], pages_up_;  // English, Turkish; the way there
    std::future<std::vector<uint8_t>> made_;
    bool made_turkish_ = false;
    int frame_ = 0;
    std::vector<Vertex> v_;
    std::vector<uint32_t> i_;
};

}  // namespace gpu::story_stage
#endif
