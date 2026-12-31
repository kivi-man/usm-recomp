#include "gpu/rooms.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/log.h"

#ifdef _WIN32
#include <d3dcompiler.h>

namespace gpu::rooms {

namespace {

// All places are relative to the camera, or a thousand metres from the city's middle nothing would be exact.
const char kHlsl[] = R"(
cbuffer C : register(b0) {
    row_major float4x4 back;
    float4 size;    // the picture's, in pixels; how many boxes
    float4 low[6], high[6];  // kBoxes
};
Texture2D<float> depth : register(t0);
float4 vsall(uint v : SV_VertexID) : SV_Position { return float4(v == 1 ? 3 : -1, v == 2 ? -3 : 1, 0, 1); }
void psmark(float4 sv : SV_Position) {
    int2 at = int2(sv.xy);
    float4 p = mul(float4((at.x + 0.5) / size.x * 2 - 1, 1 - (at.y + 0.5) / size.y * 2, depth.Load(int3(at, 0)), 1), back);
    p.xyz /= p.w;
    bool in_one = false;
    for (int i = 0; i < int(size.z); i++) in_one = in_one || (all(p.xyz > low[i].xyz) && all(p.xyz < high[i].xyz));
    if (!in_one) discard;
}
)";

struct Constants {
    float back[16], size[4], low[kBoxes][4], high[kBoxes][4];
};
static_assert(sizeof(Constants) <= Drawer::kConstants);

bool Inverse(const double a[16], double r[16]) {
    double w[4][8];
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 8; k++) w[i][k] = k < 4 ? a[i * 4 + k] : k - 4 == i;
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int i = c + 1; i < 4; i++)
            if (std::fabs(w[i][c]) > std::fabs(w[p][c])) p = i;
        if (std::fabs(w[p][c]) < 1e-14) return false;
        for (int k = 0; k < 8; k++) std::swap(w[c][k], w[p][k]);
        const double d = w[c][c];
        for (int k = 0; k < 8; k++) w[c][k] /= d;
        for (int i = 0; i < 4; i++)
            if (const double f = w[i][c]; i != c)
                for (int k = 0; k < 8; k++) w[i][k] -= f * w[c][k];
    }
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++) r[i * 4 + k] = w[i][k + 4];
    return true;
}

}  // namespace

bool Drawer::Fill(ID3D12Device* dev, const View& v, const float surf[3], const float pixels[2], uint8_t* constants, DXGI_FORMAT rt) {
    if (failed_) return false;
    if (rt_ != rt) {  // a small shader: some milliseconds, once
        rt_ = rt, failed_ = true;
        auto compile = [](const char* entry, const char* profile) {
            Ptr<ID3DBlob> code, err;
            if (FAILED(D3DCompile(kHlsl, sizeof kHlsl - 1, nullptr, nullptr, nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)))
                LOGE("rooms: %s: %s", entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
            return code;
        };
        const auto vs = compile("vsall", "vs_5_1"), mark = compile("psmark", "ps_5_1");
        if (!vs || !mark) return false;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER rp[2] = {};
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rp[1].DescriptorTable = {1, &range};
        rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rd{2, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        Ptr<ID3DBlob> rs, err;
        if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &rs, &err)) ||
            FAILED(dev->CreateRootSignature(0, rs->GetBufferPointer(), rs->GetBufferSize(), IID_PPV_ARGS(root_.ReleaseAndGetAddressOf()))))
            return false;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
        d.pRootSignature = root_.Get();
        d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        d.PS = {mark->GetBufferPointer(), mark->GetBufferSize()};
        d.SampleMask = UINT_MAX;
        d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        d.RasterizerState.DepthClipEnable = TRUE;
        d.DepthStencilState.StencilEnable = TRUE;
        d.DepthStencilState.StencilReadMask = d.DepthStencilState.StencilWriteMask = 0xFF;
        const D3D12_DEPTH_STENCILOP_DESC zero{D3D12_STENCIL_OP_ZERO, D3D12_STENCIL_OP_ZERO, D3D12_STENCIL_OP_ZERO, D3D12_COMPARISON_FUNC_ALWAYS};
        d.DepthStencilState.FrontFace = d.DepthStencilState.BackFace = zero;
        d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        d.NumRenderTargets = 1;
        d.RTVFormats[0] = rt;
        d.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
        d.SampleDesc.Count = 1;
        if (FAILED(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(mark_.ReleaseAndGetAddressOf())))) return false;
        failed_ = false;
    }
    // from the console's screen to -1..1, and from the camera on instead of the city's middle (as night_fire.cpp)
    double a[16], b[16];
    for (int i = 0; i < 4; i++) {
        const double x = v.m[i * 4], y = v.m[i * 4 + 1], z = v.m[i * 4 + 2], w = v.m[i * 4 + 3];
        a[i * 4] = x * 2 / surf[0] - w, a[i * 4 + 1] = w - y * 2 / surf[1], a[i * 4 + 2] = z * surf[2], a[i * 4 + 3] = w;
    }
    if (!Inverse(a, b) || std::fabs(b[11]) < 1e-14) return false;
    const double eye[3] = {b[8] / b[11], b[9] / b[11], b[10] / b[11]};
    for (int k = 0; k < 4; k++) a[12 + k] += eye[0] * a[k] + eye[1] * a[4 + k] + eye[2] * a[8 + k];
    if (!Inverse(a, b)) return false;
    Constants c{};
    for (int i = 0; i < 16; i++) c.back[i] = float(b[i]);
    c.size[0] = pixels[0], c.size[1] = pixels[1], c.size[2] = float(std::min(v.boxes, kBoxes));
    for (uint32_t i = 0; i < std::min(v.boxes, kBoxes); i++)
        for (int k = 0; k < 3; k++) c.low[i][k] = float(v.box[i][k] - eye[k]), c.high[i][k] = float(v.box[i][3 + k] - eye[k]);
    std::memcpy(constants, &c, sizeof c);
    return true;
}

void Drawer::Draw(ID3D12GraphicsCommandList* cl, D3D12_GPU_VIRTUAL_ADDRESS at, D3D12_GPU_DESCRIPTOR_HANDLE depth) {
    cl->SetGraphicsRootSignature(root_.Get());
    cl->SetGraphicsRootConstantBufferView(0, at);
    cl->SetGraphicsRootDescriptorTable(1, depth);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cl->SetPipelineState(mark_.Get());
    cl->OMSetStencilRef(0);
    cl->DrawInstanced(3, 1, 0, 0);
}

}  // namespace gpu::rooms
#endif
