#include "gpu/night_fire.h"

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>
#include <thread>

#include "core/log.h"

#ifdef _WIN32
#include <d3dcompiler.h>
#endif

namespace gpu::night_fire {

namespace {
std::atomic<bool> g_soon{false}, g_ready{false};
}
void Expect(bool soon) { g_soon = soon; }
bool Expected() { return g_soon; }
bool Ready() { return g_ready; }

#ifdef _WIN32
namespace {

// All places are relative to the camera, or a thousand metres from the city's middle nothing would be exact.
const char kHlsl[] = R"(
struct Box { float4 at, x, y, z, rgb; };
struct Lamp { float4 at, rgb; };
cbuffer C : register(b0) {
    row_major float4x4 m, back;
    float4 fire;    // place, power
    float4 more;    // seconds, wind x, wind z, lamps
    float4 size;    // the picture's, in pixels
    Lamp lamp[6];
    Box box[48];
};
Texture2D<float4> picture : register(t0);
Texture2D<float> depth : register(t1);

float hash(float3 p) { p = frac(p * 0.1031); p += dot(p, p.zyx + 31.32); return frac((p.x + p.y) * p.z); }
float noise(float3 p) {
    float3 i = floor(p), f = p - i;
    f = f * f * (3 - 2 * f);
    float4 a = float4(hash(i), hash(i + float3(1, 0, 0)), hash(i + float3(0, 1, 0)), hash(i + float3(1, 1, 0)));
    float4 b = float4(hash(i + float3(0, 0, 1)), hash(i + float3(1, 0, 1)), hash(i + float3(0, 1, 1)), hash(i + float3(1, 1, 1)));
    a = lerp(a, b, f.z);
    a.xy = lerp(a.xz, a.yw, f.x);
    return lerp(a.x, a.y, f.y);
}
float cloud(float3 p) { return noise(p) * 0.53 + noise(p * 2.03 + 7) * 0.28 + noise(p * 4.1 + 3) * 0.13 + noise(p * 8.3) * 0.06; }
float flicker(float t) { return 0.80 + 0.34 * (noise(float3(t * 7.5, 1.7, 0)) - 0.5) + 0.30 * (noise(float3(t * 17, 9.1, 0)) - 0.5); }
static const float3 kWarm = float3(1.0, 0.43, 0.10);

// what falls on a point from the fire: it moves about in it, so the shadows of small things seem to shake
float3 Light(float3 p, float3 n) {
    float t = more.x;
    float3 from = fire.xyz + float3(0.35 * (noise(float3(t * 5, 3, 1)) - 0.5), 1.5 + 0.5 * noise(float3(t * 6, 5, 2)), 0.35 * (noise(float3(t * 5, 8, 4)) - 0.5));
    float3 to = from - p;
    float far_off = length(to);
    float side = saturate(dot(n, to / far_off) * 0.85 + 0.15);
    float3 sum = kWarm * (fire.w * flicker(t) * 5.2 * exp(-far_off / 13) * side);
    for (int i = 0; i < int(more.w); i++) {
        to = lamp[i].at.xyz - p;
        far_off = length(to);
        float k = saturate(1 - far_off / lamp[i].at.w);
        sum += lamp[i].rgb.rgb * (lamp[i].rgb.w * k * k * saturate(dot(n, to / max(far_off, 0.01)) * 0.8 + 0.2));
    }
    return sum;
}

// ---- boxes: twelve triangles each
struct B { float4 p : SV_Position; float3 w : TEXCOORD0; float3 n : TEXCOORD1; nointerpolation float4 c : TEXCOORD2; };
B vsbox(uint v : SV_VertexID, uint i : SV_InstanceID) {
    static const uint kCorner[6] = {0, 1, 2, 2, 1, 3};
    uint side = v / 6, axis = side / 2, k = kCorner[v % 6];
    float s = side & 1 ? 1 : -1, a = k & 1 ? 1 : -1, b = k & 2 ? 1 : -1;
    Box q = box[i];
    float3 x = q.x.xyz, y = q.y.xyz, z = q.z.xyz, n;
    B o;
    if (axis == 0) o.w = x * s + y * a + z * b, n = normalize(cross(y, z)), n *= sign(dot(n, x)) * s;
    else if (axis == 1) o.w = y * s + x * a + z * b, n = normalize(cross(x, z)), n *= sign(dot(n, y)) * s;
    else o.w = z * s + x * a + y * b, n = normalize(cross(x, y)), n *= sign(dot(n, z)) * s;
    o.w += q.at.xyz;
    o.n = n;
    o.c = float4(q.rgb.rgb, q.at.w);
    o.p = mul(float4(o.w, 1), m);
    return o;
}
float4 psbox(B i) : SV_Target { return float4(i.c.rgb * (i.c.w > 0 ? i.c.w : 0.25), 1); }

// ---- its light on the picture
float4 vsall(uint v : SV_VertexID) : SV_Position { return float4(v == 1 ? 3 : -1, v == 2 ? -3 : 1, 0, 1); }
float3 Place(int2 at) {
    float4 p = mul(float4((at.x + 0.5) / size.x * 2 - 1, 1 - (at.y + 0.5) / size.y * 2, depth.Load(int3(at, 0)), 1), back);
    return p.xyz / p.w;
}
float4 pslight(float4 sv : SV_Position) : SV_Target {
    int2 at = int2(sv.xy);
    float d = depth.Load(int3(at, 0));
    clip(0.9999999 - d);
    float3 c = picture.Load(int3(at, 0)).rgb, p = Place(at);
    clip(90 - length(p));
    // the surface's own way: of the two neighbours on each axis the one nearer in depth, so that edges stay clean
    float3 l = p - Place(at - int2(1, 0)), r = Place(at + int2(1, 0)) - p, u = p - Place(at - int2(0, 1)), b = Place(at + int2(0, 1)) - p;
    float3 n = cross(dot(l, l) < dot(r, r) ? l : r, dot(u, u) < dot(b, b) ? u : b);
    n = normalize(n + 1e-9);
    if (dot(n, p) > 0) n = -n;
    float3 light = Light(p, n);
    // the game's night has taken nearly all colour from things: a little of what a surface would have is given back
    float3 lit = c + (c * 1.9 + 0.030) * light;
    return float4(1 - exp(-lit * 1.12) * (1 + lit * 0.12), 1);
}

// ---- pictures that stand upright and face the camera
struct S { float4 p : SV_Position; float2 uv : TEXCOORD0; nointerpolation float2 k : TEXCOORD1; };
S Stand(float3 foot, float wide, float high, uint v, float seed, float solid) {
    float2 q = float2(v & 1, v >> 1);
    float3 to = foot;  // from the camera
    float3 right = normalize(float3(to.z, 0, -to.x) + 1e-5);
    S o;
    o.p = mul(float4(foot + right * ((q.x - 0.5) * wide) + float3(0, q.y * high, 0), 1), m);
    o.uv = q, o.k = float2(seed, solid);
    return o;
}
static const float4 kFlame[9] = {float4(0, 0, 1.9, 2.9), float4(0.8, 0.5, 1.3, 1.9), float4(-0.9, 0.3, 1.4, 2.2), float4(0.3, -0.8, 1.2, 1.7), float4(-0.4, -0.9, 1.0, 1.3),
                                 float4(1.7, -0.3, 0.8, 1.0), float4(-1.8, 0.9, 0.7, 0.8), float4(2.7, 1.2, 0.5, 0.5), float4(-2.6, -1.0, 0.45, 0.5)};
S vsflame(uint v : SV_VertexID, uint i : SV_InstanceID) {
    float4 f = kFlame[i];
    return Stand(fire.xyz + float3(f.x, -0.05, f.y), f.z * 1.5, f.w * 1.25, v, i * 3.7, 1);
}
// in the game's flat steps of colour, brightest at the foot
float4 psflame(S i) : SV_Target {
    float t = more.x, x = i.uv.x * 2 - 1, y = i.uv.y;
    float sway = (noise(float3(y * 2.2 - t * 1.9, i.k.x, 1)) - 0.5) * 0.9 * y;
    float tongue = cloud(float3(x * 2.3 + sway * 1.5, y * 2.0 - t * 2.3, i.k.x + t * 0.35));
    float body = 1 - abs(x + sway) * (1.25 + 0.9 * y) - y * 0.92;
    float h = body + (tongue - 0.45) * 1.55 * (0.35 + y);
    clip(h - 0.02);
    float3 c = h > 0.62 ? float3(1, 0.93, 0.62) : h > 0.40 ? float3(1, 0.74, 0.22) : h > 0.20 ? float3(1, 0.45, 0.07) : float3(0.78, 0.17, 0.03);
    float a = saturate((h - 0.02) * 14) * saturate(y * 12 + 0.3);
    return float4(c * a, a * 0.92) * fire.w;
}
S vssmoke(uint v : SV_VertexID, uint i : SV_InstanceID) {
    float life = frac(more.x * 0.16 + i * 0.1), up = life * 9;
    float3 at = fire.xyz + float3(more.y, 0, more.z) * (up * 0.28) + float3(sin(i * 2.4) * 0.8, 0.9 + up, cos(i * 3.1) * 0.8);
    return Stand(at, 2.4 + up * 0.75, 2.4 + up * 0.75, v, i * 5.3, sin(life * 3.14159));
}
float4 pssmoke(S i) : SV_Target {
    float2 q = i.uv * 2 - 1;
    float d = saturate(1 - dot(q, q)), n = cloud(float3(q * 1.7, i.k.x + more.x * 0.22));
    float a = saturate((d * 1.25 + n * 1.3 - 1.02) * 3) * 0.42 * i.k.y * fire.w;
    float3 c = lerp(float3(0.020, 0.020, 0.028), float3(0.26, 0.095, 0.03), saturate(0.75 - i.uv.y + (n - 0.5)) * 0.8);
    return float4(c * a, a);
}
// what shines about a lit thing
S vsglow(uint v : SV_VertexID, uint i : SV_InstanceID) {
    S o = Stand(lamp[i].at.xyz - float3(0, 0.12, 0), 0.24, 0.24, v, i, 1);
    if (i >= uint(more.w)) o.p = 0;
    return o;
}
float4 psglow(S i) : SV_Target {
    float2 q = i.uv * 2 - 1;
    float d = saturate(1 - dot(q, q));
    return float4(lamp[int(i.k.x)].rgb.rgb * (d * d * 0.42), 0);
}
S vsspark(uint v : SV_VertexID, uint i : SV_InstanceID) {
    float a = hash(float3(i, 1, 5)), b = hash(float3(i, 7, 2)), c = hash(float3(i, 3, 9));
    float life = frac(more.x * (0.22 + 0.25 * a) + b), along = life * (2 + 11 * c);
    float3 side = float3(more.z, 0, -more.y);
    float3 at = fire.xyz + float3(more.y, 0, more.z) * along + side * ((a - 0.5) * (1.6 + along * 0.55) + 0.35 * sin(more.x * 3 + i));
    at.y += 0.6 + life * (1.2 + 5 * b) + 0.25 * sin(more.x * 4.3 + i * 1.7);
    float s = (0.018 + 0.022 * c) * (1 - life * 0.6);
    return Stand(at, s, s, v, i, (1 - life) * (0.6 + 0.4 * sin(more.x * 23 + i * 2.1)) * saturate(length(at) - 2.2));
}
float4 psspark(S i) : SV_Target {
    float2 q = i.uv * 2 - 1;
    return float4(float3(1, 0.52, 0.12) * (saturate(i.k.y * 1.4) * fire.w * saturate(1.6 - 1.6 * dot(q, q))), 0);
}
)";

struct Constants {
    float m[16], back[16], fire[4], more[4], size[4];
    float lamp[kLamps][8];
    float box[kBoxes][20];
};
static_assert(sizeof(Constants) <= Drawer::kConstants && offsetof(Constants, size) == Drawer::kSizeAt);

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

void Drawer::Prepare(ID3D12Device* dev, DXGI_FORMAT rt) {
    if (!g_soon) return;
    if (made_ && made_->rt == rt) return void(g_ready = made_->state == 2);
    if (made_ && made_->state == 1) return;
    g_ready = false;
    made_ = std::make_shared<Made>();
    made_->rt = rt, made_->state = 1;
    std::thread([to = made_, dev = Ptr<ID3D12Device>(dev)] {
        auto compile = [](const char* entry, const char* profile) {
            Ptr<ID3DBlob> code, err;
            if (FAILED(D3DCompile(kHlsl, sizeof kHlsl - 1, nullptr, nullptr, nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)))
                LOGE("night fire: %s: %s", entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
            return code;
        };
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0};
        D3D12_ROOT_PARAMETER rp[2] = {};
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rp[1].DescriptorTable = {1, &range};
        rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rd{2, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        Ptr<ID3DBlob> rs, err;
        bool good = SUCCEEDED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &rs, &err)) &&
                    SUCCEEDED(dev->CreateRootSignature(0, rs->GetBufferPointer(), rs->GetBufferSize(), IID_PPV_ARGS(&to->root)));
        auto make = [&](const char* vsn, const char* psn, int blend, bool depth, bool write, Ptr<ID3D12PipelineState>& pso) {  // blend: 0 none, 1 over
            if (!good) return;
            const auto vs = compile(vsn, "vs_5_1"), ps = compile(psn, "ps_5_1");
            if (!vs || !ps) return void(good = false);
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = to->root.Get();
            d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            d.SampleMask = UINT_MAX;
            d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            d.RasterizerState.DepthClipEnable = TRUE;
            d.DepthStencilState.DepthEnable = depth;
            d.DepthStencilState.DepthWriteMask = write ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
            d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = to->rt;
            d.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
            d.SampleDesc.Count = 1;
            auto& b = d.BlendState.RenderTarget[0];
            b.RenderTargetWriteMask = 7;
            b.BlendEnable = blend != 0;
            b.SrcBlend = D3D12_BLEND_ONE, b.DestBlend = D3D12_BLEND_INV_SRC_ALPHA, b.BlendOp = D3D12_BLEND_OP_ADD;
            b.SrcBlendAlpha = D3D12_BLEND_ZERO, b.DestBlendAlpha = D3D12_BLEND_ONE, b.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            good = SUCCEEDED(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso)));
        };
        make("vsbox", "psbox", 0, true, true, to->box);
        make("vsall", "pslight", 0, false, false, to->light);
        make("vssmoke", "pssmoke", 1, true, false, to->smoke);
        make("vsflame", "psflame", 1, true, false, to->flame);
        make("vsspark", "psspark", 1, true, false, to->spark);
        make("vsglow", "psglow", 1, true, false, to->glow);
        LOGI("night fire: %s", good ? "ready" : "cannot be drawn");
        to->state = good ? 2 : 3;
    }).detach();
}

bool Drawer::Fill(const View& v, const float surf[3], uint8_t* constants, DXGI_FORMAT rt) {
    if (!made_ || made_->state != 2 || made_->rt != rt) return false;
    // from the console's screen to -1..1, and from the camera on instead of the city's middle
    double a[16], b[16];
    for (int i = 0; i < 4; i++) {
        const double x = v.m[i * 4], y = v.m[i * 4 + 1], z = v.m[i * 4 + 2], w = v.m[i * 4 + 3];
        a[i * 4] = x * 2 / surf[0] - w, a[i * 4 + 1] = w - y * 2 / surf[1], a[i * 4 + 2] = z * surf[2], a[i * 4 + 3] = w;
    }
    // where the camera is: x, y and w are 0 there. A row vector p with p * a = (0, 0, z, 0): the third row of the inverse, all but its length
    if (!Inverse(a, b) || std::fabs(b[11]) < 1e-14) return false;
    const double eye[3] = {b[8] / b[11], b[9] / b[11], b[10] / b[11]};
    for (int k = 0; k < 4; k++) a[12 + k] += eye[0] * a[k] + eye[1] * a[4 + k] + eye[2] * a[8 + k];
    if (!Inverse(a, b)) return false;
    static Constants c;
    c = {};
    for (int i = 0; i < 16; i++) c.m[i] = float(a[i]), c.back[i] = float(b[i]);
    for (int k = 0; k < 3; k++) c.fire[k] = float(v.at[k] - eye[k]);
    c.fire[3] = v.power;
    c.more[0] = v.time, c.more[1] = v.wind[0], c.more[2] = v.wind[1], c.more[3] = float(std::min(v.lamps, kLamps));
    for (uint32_t i = 0; i < std::min(v.lamps, kLamps); i++)
        for (int k = 0; k < 8; k++) c.lamp[i][k] = v.lamp[i][k] - (k < 3 ? float(eye[k]) : 0);
    for (uint32_t i = 0; i < std::min(v.boxes, kBoxes); i++) {
        const Box& q = v.box[i];
        float* to = c.box[i];
        for (int k = 0; k < 3; k++) to[k] = float(q.at[k] - eye[k]), to[4 + k] = q.x[k], to[8 + k] = q.y[k], to[12 + k] = q.z[k], to[16 + k] = q.rgb[k];
        to[3] = q.glow;
    }
    std::memcpy(constants, &c, sizeof c);
    return true;
}

void Drawer::Solid(ID3D12GraphicsCommandList* cl, D3D12_GPU_VIRTUAL_ADDRESS at, uint32_t boxes) {
    if (!boxes) return;
    cl->SetGraphicsRootSignature(made_->root.Get());
    cl->SetGraphicsRootConstantBufferView(0, at);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cl->SetPipelineState(made_->box.Get());
    cl->DrawInstanced(36, std::min(boxes, kBoxes), 0, 0);
}

void Drawer::Rest(ID3D12GraphicsCommandList* cl, D3D12_GPU_VIRTUAL_ADDRESS at, D3D12_GPU_DESCRIPTOR_HANDLE table) {
    cl->SetGraphicsRootSignature(made_->root.Get());
    cl->SetGraphicsRootConstantBufferView(0, at);
    cl->SetGraphicsRootDescriptorTable(1, table);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cl->SetPipelineState(made_->light.Get());
    cl->DrawInstanced(3, 1, 0, 0);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    cl->SetPipelineState(made_->smoke.Get());
    cl->DrawInstanced(4, 10, 0, 0);
    cl->SetPipelineState(made_->flame.Get());
    cl->DrawInstanced(4, 9, 0, 0);
    cl->SetPipelineState(made_->spark.Get());
    cl->DrawInstanced(4, 90, 0, 0);
    cl->SetPipelineState(made_->glow.Get());
    cl->DrawInstanced(4, kLamps, 0, 0);
}
#endif

}  // namespace gpu::night_fire
