#include "gpu/far_city.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#include <d3dcompiler.h>
#endif

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"

namespace gpu::far_city {

#ifndef _WIN32
bool Ready() { return false; }
bool Available() { return false; }
std::filesystem::path Beside(const char*) { return {}; }
#else
namespace {

// models: the first shape of the cars, three for each, simpler and simpler
// what city_far.py writes: Header, District[], Shape[], Object[], tint[4 times of day][4][], light by height[2][4 times][256][4], sets (a picture for
// each time of day)[][4], Picture[], vertices, 32 bit indices, BC7 levels
struct Header { char magic[4]; uint32_t districts, pictures, tints, sets, vertices, indices, stride, shapes, objects, models; };
struct Picture { uint32_t width, height, levels, at; };

std::vector<uint8_t> g_file;
std::atomic<int> g_state{0};  // 0 not asked for, 1 reading, 2 there, 3 none

std::filesystem::path File() {
    namespace fs = std::filesystem;
    if (const char* e = std::getenv("USM_CITY_FAR")) return e;  // another one, to try it
    fs::path p = app::ExeDir();
    for (int up = 0; up < 4 && !fs::exists(p / "assets" / "city_far.bin"); up++) p = p.parent_path();
    return p / "assets" / "city_far.bin";
}

void Read() {
    std::ifstream f(File(), std::ios::binary | std::ios::ate);
    const auto n = f ? std::streamoff(f.tellg()) : 0;
    if (n > std::streamoff(sizeof(Header))) {
        g_file.resize(size_t(n));
        f.seekg(0);
        f.read(reinterpret_cast<char*>(g_file.data()), n);
    }
    const bool good = f && g_file.size() > sizeof(Header) && !std::memcmp(g_file.data(), "FAR5", 4);
    if (!good) g_file.clear();
    LOGI("far city: %s", good ? "read" : "no assets/city_far.bin");
    g_state = good ? 2 : 3;
}

constexpr float kSmallest = 0.8f;  // radius of the smallest object drawn, in pixels of the console's 640

const char kHlsl[] = R"(
cbuffer C : register(b0) { row_major float4x4 m; float3 surf; uint time; float over; uint ramps, sets, within; };
StructuredBuffer<float4> tints : register(t0, space1);
Texture2D tex[] : register(t0);
SamplerState smp : register(s0);
struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; float4 c : COLOR; nointerpolation uint3 t : TEXCOORD1; float3 w : TEXCOORD2; };
// at, turn: where the thing is, its size times the cosine and sine of its angle
V vs(float3 p : POSITION, float2 uv : TEXCOORD, float4 c : COLOR, uint4 t : MATERIAL, float3 at : AT, float2 turn : TURN, float4 paint : PAINT) {
    V o;
    p = at + float3(p.x * turn.x + p.z * turn.y, p.y * length(turn), p.z * turn.x - p.x * turn.y);
    float4 s = mul(float4(p, 1), m);
    o.p = float4(s.x * 2 / surf.x - s.w, s.w - s.y * 2 / surf.y, s.z * surf.z, s.w);
    // a little behind where it is (0.05% and 5 cm; the near plane is at 0.1): the game's own copy, drawn later, wins.
    // Half of it for what is blended and less for what is cut out, which often lie right on something solid
    uint mode = uint(c.z * 255 + 0.5) & 3;
    float push = over < 0 || mode == 0 ? 0.1 : mode == 1 ? 0.075 : 0.05;
    if (s.w > 0.1 && paint.a > 0) o.p.z = clamp(o.p.z + over * push * (0.0005 * s.w + 0.05) / s.w, 0, s.w);
    o.uv = uv;
    uint kind = uint(c.z * 255 + 0.5);
    o.c = float4(c.xxx, c.y) * tints[t.y * 4 + time];
    if (kind & 64) o.c.rgb *= paint.rgb;
    o.t = uint3(tints[sets + t.x][time], kind & 63, tints[sets + t.z][time]);
    // near, the cellar way under the Parkers' house is open (basement.cpp): nothing of ours in it
    o.w = float3(s.w < 90 ? p.x : 0, p.y, p.z);
    // from its rooms the shell of that house is not seen: a corner that is no number takes its triangles away
    if ((within & 1) && all(p > float3(-1305.2, 0.21, -794.4)) && all(p < float3(-1270.4, 20, -782.4))) o.p = asfloat(0x7FC00000u);
    return o;
}
// the time of day's light at a height, kind 1 for windows
float3 light(float at, uint kind) {
    float u = clamp(saturate(at) * 256 - 0.5, 0, 255);
    uint i = uint(u), k = ramps + (kind * 4 + time) * 256;
    return lerp(tints[k + i].rgb, tints[k + min(i + 1, 255)].rgb, u - i);
}
float4 texel(V i) {
    if (all(i.w > float3(-1294.7, -1.7, -786.1)) && all(i.w < float3(-1291.3, 1.95, -781.45))) discard;
    if ((within & 2) && all(i.w > float3(-1290.0, -3, -793.6)) && all(i.w < float3(-1276.7, 0.75, -784.04))) discard;
    Texture2D t = tex[NonUniformResourceIndex(i.t.x)];
    float2 uv = i.uv, dx = ddx(i.uv), dy = ddy(i.uv), s;
    t.GetDimensions(s.x, s.y);
    if (i.t.y & 4) uv.x = clamp(uv.x, 0.5 / s.x, 1 - 0.5 / s.x);
    if (i.t.y & 8) uv.y = clamp(uv.y, 0.5 / s.y, 1 - 0.5 / s.y);
    return t.SampleGrad(smp, uv, dx, dy);
}
float4 solid(V i) : SV_Target {
    float4 c = texel(i);
    if ((i.t.y & 3) == 1 && c.a < 0.5) discard;
    c.rgb *= i.c.rgb;
    if (i.t.y >> 4) c.rgb *= light(i.w.y * 0.02, 0);
    if (i.t.y >> 4 == 2) c.rgb = lerp(tex[NonUniformResourceIndex(i.t.z)].Sample(smp, i.uv * 0.2).rgb * light(i.w.y * 0.01, 1), c.rgb, c.a);
    return float4(c.rgb, 1);
}
float4 blend(V i) : SV_Target {
    float4 c = texel(i) * i.c;
    if (i.t.y >> 4) c.rgb *= light(i.w.y * 0.02, 0);
    return float4(c.rgb * c.a, (i.t.y & 3) == 3 ? 0 : c.a);
}
)";

D3D12_RESOURCE_DESC Buffer(uint64_t n) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = n;
    d.Height = d.DepthOrArraySize = d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}

D3D12_RESOURCE_BARRIER Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, to};
    return b;
}

}  // namespace

std::filesystem::path Beside(const char* name) { return File().parent_path() / name; }

bool Available() {
    static const bool there = std::filesystem::exists(File());
    return there;
}

bool Ready() {
    if (!app::Get().far_city || (agent::On() && agent::Knob("nofar"))) return false;
    if (int none = 0; g_state.compare_exchange_strong(none, 1)) std::thread(Read).detach();
    return g_state == 2;
}

bool Drawer::Create(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, std::vector<Ptr<ID3D12Resource>>& garbage) {
    D3D12_FEATURE_DATA_D3D12_OPTIONS o{};
    if (FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof o)) ||
        o.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_2)
        return false;
    Header h;
    std::memcpy(&h, g_file.data(), sizeof h);
    const uint8_t* p = g_file.data() + sizeof h;
    districts_.resize(h.districts);
    std::memcpy(districts_.data(), p, h.districts * sizeof(District));
    p += h.districts * sizeof(District);
    shapes_.resize(h.shapes);
    std::memcpy(shapes_.data(), p, h.shapes * sizeof(Shape));
    p += h.shapes * sizeof(Shape);
    objects_.resize(h.objects);
    std::memcpy(objects_.data(), p, h.objects * sizeof(Object));
    p += h.objects * sizeof(Object);
    std::stable_sort(objects_.begin(), objects_.end(), [](const Object& a, const Object& b) { return a.shape < b.shape; });
    const uint8_t* const tints = p;
    const uint32_t tint_bytes = h.tints * 64 + 8 * 256 * 16 + h.sets * 16;  // and the lights by height, and sets
    models_ = h.models;
    ramps_ = h.tints * 4;
    sets_ = ramps_ + 8 * 256;
    p += tint_bytes;
    std::vector<Picture> pics(h.pictures);
    std::memcpy(pics.data(), p, h.pictures * sizeof(Picture));
    p += h.pictures * sizeof(Picture);
    stride_ = h.stride;
    vertex_bytes_ = h.vertices * h.stride;
    index_bytes_ = h.indices * 4;
    const uint8_t* const texels = p + vertex_bytes_ + index_bytes_;
    vertices_at_ = tint_bytes;
    indices_at_ = vertices_at_ + vertex_bytes_;

    // where everything goes in the upload buffer
    struct Level { D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp; UINT rows; UINT64 row; };
    std::vector<D3D12_RESOURCE_DESC> descs(h.pictures);
    std::vector<Level> levels;
    uint64_t total = indices_at_ + index_bytes_;
    for (uint32_t i = 0; i < h.pictures; i++) {
        auto& d = descs[i];
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = (pics[i].width + 3) & ~3u;
        d.Height = (pics[i].height + 3) & ~3u;
        d.DepthOrArraySize = 1;
        d.MipLevels = UINT16(pics[i].levels);
        d.Format = DXGI_FORMAT_BC7_UNORM;
        d.SampleDesc.Count = 1;
        for (uint32_t l = 0; l < pics[i].levels; l++) {
            Level v;
            UINT64 bytes;
            total = (total + 511) & ~511ull;
            dev->GetCopyableFootprints(&d, l, 1, total, &v.fp, &v.rows, &v.row, &bytes);
            total += bytes;
            levels.push_back(v);
        }
    }
    Ptr<ID3D12Resource> up;
    uint8_t* to = nullptr;
    D3D12_HEAP_PROPERTIES upload{D3D12_HEAP_TYPE_UPLOAD}, local{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC bd = Buffer(total);
    if (FAILED(dev->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                            nullptr, IID_PPV_ARGS(&up))) ||
        FAILED(up->Map(0, nullptr, reinterpret_cast<void**>(&to))))
        return false;
    D3D12_RESOURCE_DESC id = Buffer((h.objects + 1 + kMovers) * sizeof(Instance));
    for (int i = 0; i < kFrames; i++)
        if (FAILED(dev->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &id, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                nullptr, IID_PPV_ARGS(&instances_[i]))) ||
            FAILED(instances_[i]->Map(0, nullptr, reinterpret_cast<void**>(&instance_[i]))))
            return false;
    std::memcpy(to, tints, tint_bytes);
    std::memcpy(to + vertices_at_, p, size_t(vertex_bytes_) + index_bytes_);
    bd = Buffer(indices_at_ + index_bytes_);
    if (FAILED(dev->CreateCommittedResource(&local, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                            IID_PPV_ARGS(&buffer_))))
        return false;
    cl->CopyBufferRegion(buffer_.Get(), 0, up.Get(), 0, bd.Width);
    std::vector<D3D12_RESOURCE_BARRIER> barriers{Barrier(
        buffer_.Get(), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER |
                           D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)};

    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, h.pictures, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap_)))) return false;
    auto slot = heap_->GetCPUDescriptorHandleForHeapStart();
    const uint32_t step = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    textures_.resize(h.pictures);
    size_t n = 0;
    for (uint32_t i = 0; i < h.pictures; i++, slot.ptr += step) {
        if (FAILED(dev->CreateCommittedResource(&local, D3D12_HEAP_FLAG_NONE, &descs[i], D3D12_RESOURCE_STATE_COPY_DEST,
                                                nullptr, IID_PPV_ARGS(&textures_[i]))))
            return false;
        const uint8_t* src = texels + pics[i].at;
        for (uint32_t l = 0; l < pics[i].levels; l++, n++) {
            const Level& v = levels[n];
            for (UINT y = 0; y < v.rows; y++, src += v.row) std::memcpy(to + v.fp.Offset + size_t(y) * v.fp.Footprint.RowPitch, src, v.row);
            D3D12_TEXTURE_COPY_LOCATION a{textures_[i].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, b{up.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
            a.SubresourceIndex = l;
            b.PlacedFootprint = v.fp;
            cl->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr);
        }
        barriers.push_back(Barrier(textures_[i].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
        dev->CreateShaderResourceView(textures_[i].Get(), nullptr, slot);
    }
    cl->ResourceBarrier(UINT(barriers.size()), barriers.data());
    garbage.push_back(up);

    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, h.pictures, 0, 0, 0};
    D3D12_ROOT_PARAMETER rp[3] = {};
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rp[0].Constants = {0, 0, 24};
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    rp[1].Descriptor = {0, 1};
    rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp[2].DescriptorTable = {1, &range};
    rp[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sd{};
    sd.Filter = D3D12_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 8;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sd.MaxLOD = D3D12_FLOAT32_MAX;
    sd.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd{3, rp, 1, &sd, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    Ptr<ID3DBlob> rs, err;
    if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &rs, &err)) ||
        FAILED(dev->CreateRootSignature(0, rs->GetBufferPointer(), rs->GetBufferSize(), IID_PPV_ARGS(&root_))))
        return false;
    LOGI("far city: %u districts, %u triangles, %u textures, %llu MB", h.districts, h.indices / 3, h.pictures,
         static_cast<unsigned long long>(total >> 20));
    std::vector<uint8_t>().swap(g_file);
    return true;
}

bool Drawer::Pipelines(ID3D12Device* dev, DXGI_FORMAT rt) {
    if (rt == rt_) return solid_ && blend_;
    rt_ = rt;
    auto compile = [](const char* entry, const char* profile) {
        Ptr<ID3DBlob> code, err;
        if (FAILED(D3DCompile(kHlsl, sizeof kHlsl - 1, nullptr, nullptr, nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_UNBOUNDED_DESCRIPTOR_TABLES, 0, &code, &err)))
            LOGE("far city: %s: %s", entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
        return code;
    };
    auto vs = compile("vs", "vs_5_1"), ps = compile("solid", "ps_5_1"), pb = compile("blend", "ps_5_1");
    if (!vs || !ps || !pb) return false;
    const D3D12_INPUT_ELEMENT_DESC in[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0},
                                           {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12},
                                           {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 20},
                                           {"MATERIAL", 0, DXGI_FORMAT_R16G16B16A16_UINT, 0, 24},
                                           {"AT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                                           {"TURN", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                                           {"PAINT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 20, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root_.Get();
    d.InputLayout = {in, 7};
    d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.DepthStencilState.DepthEnable = TRUE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = rt;
    d.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
    d.SampleDesc.Count = 1;
    auto& b = d.BlendState.RenderTarget[0];
    b.RenderTargetWriteMask = 7;  // the title keeps its own alpha there
    if (FAILED(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&solid_)))) return false;
    b.BlendEnable = TRUE;
    b.SrcBlend = b.SrcBlendAlpha = D3D12_BLEND_ONE;
    b.DestBlend = b.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    b.BlendOp = b.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    d.PS = {pb->GetBufferPointer(), pb->GetBufferSize()};
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    return SUCCEEDED(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&blend_)));
}

bool Drawer::Draw(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, const View& v, const float surf[3], DXGI_FORMAT rt,
                  std::vector<Ptr<ID3D12Resource>>& garbage) {
    if (!tried_) {
        tried_ = true;
        ok_ = Create(dev, cl, garbage);
        if (!ok_) LOGW("far city: cannot be drawn on this card");
    }
    if (!ok_ || !Pipelines(dev, rt)) return false;
    ID3D12DescriptorHeap* heaps[] = {heap_.Get()};
    cl->SetDescriptorHeaps(1, heaps);
    cl->SetGraphicsRootSignature(root_.Get());
    cl->SetGraphicsRoot32BitConstants(0, 16, v.m, 0);
    cl->SetGraphicsRoot32BitConstants(0, 3, surf, 16);
    cl->SetGraphicsRoot32BitConstant(0, v.time & 3, 19);
    // agent knob "farover 1": over the game's own districts instead of behind them, to compare the two
    const bool compare = agent::On() && agent::Knob("farover");
    const float over = compare ? -1.0f : 1.0f;
    cl->SetGraphicsRoot32BitConstants(0, 1, &over, 20);
    cl->SetGraphicsRoot32BitConstant(0, ramps_, 21);
    cl->SetGraphicsRoot32BitConstant(0, sets_, 22);
    cl->SetGraphicsRoot32BitConstant(0, v.within, 23);
    const auto at = buffer_->GetGPUVirtualAddress();
    cl->SetGraphicsRootShaderResourceView(1, at);
    cl->SetGraphicsRootDescriptorTable(2, heap_->GetGPUDescriptorHandleForHeapStart());
    const int f = frame_++ % kFrames;
    D3D12_VERTEX_BUFFER_VIEW vb[] = {{at + vertices_at_, vertex_bytes_, stride_},
                                     {instances_[f]->GetGPUVirtualAddress(), UINT((objects_.size() + 1 + kMovers) * sizeof(Instance)), sizeof(Instance)}};
    D3D12_INDEX_BUFFER_VIEW ib{at + indices_at_, index_bytes_, DXGI_FORMAT_R32_UINT};
    cl->IASetVertexBuffers(0, 2, vb);
    cl->IASetIndexBuffer(&ib);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // the version of a district that the story has now; the plain one also where the wanted one is not in the file
    auto here = [&](const char* name) {
        int now = 0;
        for (uint32_t i = 0; i < v.variants; i++)
            if (!std::memcmp(v.variant[i], name, 3)) now = v.variant[i][3];
        if (now && std::none_of(districts_.begin(), districts_.end(), [&](const District& d) { return !std::memcmp(d.name, name, 3) && d.name[3] == now; })) now = 0;
        return name[3] == now;
    };
    // districts in sight, near ones first
    std::vector<std::pair<float, const District*>> seen;
    for (const auto& d : districts_) {
        if (!here(d.name)) continue;
        int out[5] = {};
        float w0 = 1e9f;
        for (int c = 0; c < 8; c++) {
            const float p[3] = {(c & 1 ? d.hi : d.lo)[0], (c & 2 ? d.hi : d.lo)[1], (c & 4 ? d.hi : d.lo)[2]};
            float s[4];
            for (int j = 0; j < 4; j++) s[j] = p[0] * v.m[j] + p[1] * v.m[4 + j] + p[2] * v.m[8 + j] + v.m[12 + j];
            out[0] += s[0] < 0, out[1] += s[0] > surf[0] * s[3], out[2] += s[1] < 0, out[3] += s[1] > surf[1] * s[3], out[4] += s[3] < 0.1f;
            w0 = std::min(w0, s[3]);
        }
        if (std::any_of(out, out + 5, [](int n) { return n == 8; })) continue;
        seen.emplace_back(w0, &d);
    }
    std::sort(seen.begin(), seen.end());
    drawn = 0;

    // the objects in sight and larger than a pixel or so, in the order of their shapes: one draw each. Measured in the
    // console's pixels; the smallest shrink away instead of vanishing
    Instance* const to = instance_[f];
    to[0] = {{0, 0, 0}, {1, 0}, {255, 255, 255, 255}};
    uint32_t n = 1;
    struct Run { const Shape* shape; uint32_t first, count; };
    std::vector<Run> runs;
    const float* m = v.m;
    const float fx = std::sqrt(std::max(0.0f, m[0] * m[0] + m[4] * m[4] + m[8] * m[8] - surf[0] * surf[0] / 4));
    std::unordered_map<uint32_t, bool> versions;
    for (const Object& o : objects_) {
        const Shape& sh = shapes_[o.shape];
        const float w = o.at[0] * m[3] + o.at[1] * m[7] + o.at[2] * m[11] + m[15], pixels = sh.radius * fx;
        if (w < -sh.radius || pixels < w * kSmallest) continue;
        const float x = o.at[0] * m[0] + o.at[1] * m[4] + o.at[2] * m[8] + m[12];
        const float y = o.at[0] * m[1] + o.at[1] * m[5] + o.at[2] * m[9] + m[13];
        const float room = 2 * pixels + surf[0] * sh.radius;  // around its middle, whatever way it is turned
        if (x < -room || y < -room || x > surf[0] * w + room || y > surf[1] * w + room) continue;
        char name[4] = {o.name[0], o.name[1], 0, char(o.variant)};
        uint32_t key;
        std::memcpy(&key, name, 4);
        auto [it, fresh] = versions.try_emplace(key);
        if (fresh) it->second = here(name);
        if (!it->second) continue;
        const float size = std::min(1.0f, w > 1 ? (pixels / w - kSmallest) * 2 : 1.0f);
        if (runs.empty() || runs.back().shape != &sh) runs.push_back({&sh, n, 0});
        to[n++] = {{o.at[0], o.at[1], o.at[2]}, {size * std::cos(o.turn), -size * std::sin(o.turn)}, {255, 255, 255, 255}};
        runs.back().count++;
    }
    objects = n - 1;
    // the cars, by their shapes
    std::vector<std::vector<Instance>> by(shapes_.size() - models_);
    for (uint32_t i = 0; i < std::min(v.moving, kMovers); i++) {
        const Mover& o = v.movers[i];
        if (models_ + o.model * 3 + 2 >= shapes_.size()) continue;
        const float r = shapes_[models_ + o.model * 3].radius, w = o.at[0] * m[3] + o.at[1] * m[7] + o.at[2] * m[11] + m[15], pixels = r * fx;
        if (w < -r || pixels < w * kSmallest) continue;
        const float x = o.at[0] * m[0] + o.at[1] * m[4] + o.at[2] * m[8] + m[12];
        const float y = o.at[0] * m[1] + o.at[1] * m[5] + o.at[2] * m[9] + m[13];
        const float room = 2 * pixels + surf[0] * r;
        if (x < -room || y < -room || x > surf[0] * w + room || y > surf[1] * w + room) continue;
        const float size = std::min(1.0f, w > 1 ? (pixels / w - kSmallest) * 2 : 1.0f);
        const int simpler = pixels > 12 * w ? 0 : pixels > 4 * w ? 1 : 2;
        by[o.model * 3 + simpler].push_back({{o.at[0], o.at[1], o.at[2]}, {size * o.ahead[1], size * o.ahead[0]}, {o.paint[0], o.paint[1], o.paint[2], 0}});
    }
    for (size_t i = 0; i < by.size(); i++) {
        if (by[i].empty()) continue;
        runs.push_back({&shapes_[models_ + i], n, uint32_t(by[i].size())});
        std::memcpy(to + n, by[i].data(), by[i].size() * sizeof(Instance));
        n += uint32_t(by[i].size());
    }
    moving = n - 1 - objects;
    cl->SetPipelineState(solid_.Get());
    for (const auto& [w, d] : seen)
        if (d->solids) cl->DrawIndexedInstanced(d->solids, 1, d->solid, 0, 0), drawn += d->solids / 3;
    for (const Run& r : runs)
        if (r.shape->solids) cl->DrawIndexedInstanced(r.shape->solids, r.count, r.shape->solid, 0, r.first), drawn += r.shape->solids / 3 * r.count;
    cl->SetPipelineState(blend_.Get());
    for (auto it = seen.rbegin(); it != seen.rend(); ++it)
        if (it->second->blends) cl->DrawIndexedInstanced(it->second->blends, 1, it->second->blend, 0, 0), drawn += it->second->blends / 3;
    for (const Run& r : runs)
        if (r.shape->blends) cl->DrawIndexedInstanced(r.shape->blends, r.count, r.shape->blend, 0, r.first), drawn += r.shape->blends / 3 * r.count;
    return true;
}
#endif

}  // namespace gpu::far_city
