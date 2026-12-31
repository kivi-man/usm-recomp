#pragma once
// The frame scaled to a recording's size (d3d12.cpp Record): Catmull-Rom, stretched over all the points one of the video's
// covers when it gets smaller; at the same size each point is itself. Then the game's gamma, as on the screen.
constexpr char kRecordHlsl[] = R"(
Texture2D<float4> t : register(t0);
Texture2D<float4> ramp : register(t1);
cbuffer B : register(b1) { float2 from; float2 to; float gamma; float flash; float2 none; };
float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }
float W(float x) {
    x = abs(x);
    return x < 1 ? (1.5 * x - 2.5) * x * x + 1 : x < 2 ? ((-0.5 * x + 2.5) * x - 4) * x + 2 : 0;
}
float4 scale(float4 p : SV_Position) : SV_Target {
    float2 r = from / to, s = max(r, 1), c = p.xy * r - 0.5;
    int2 a = int2(ceil(c - 2 * s)), b = int2(floor(c + 2 * s)), last = int2(from) - 1;
    float3 sum = 0;
    float all = 0;
    [loop] for (int y = a.y; y <= b.y; y++) {
        float wy = W((y - c.y) / s.y);
        if (abs(wy) < 1e-5) continue;
        [loop] for (int x = a.x; x <= b.x; x++) {
            float w = wy * W((x - c.x) / s.x);
            if (abs(w) < 1e-5) continue;
            sum += t.Load(int3(clamp(int2(x, y), 0, last), 0)).rgb * w;
            all += w;
        }
    }
    if (flash > 0) return 1;
    float3 o = saturate(sum / all);
    if (gamma > 0) {
        int3 i = int3(o * 255 + 0.5);
        o = float3(ramp.Load(int3(i.r, 0, 0)).r, ramp.Load(int3(i.g, 0, 0)).g, ramp.Load(int3(i.b, 0, 0)).b);
    }
    return float4(o, 1);
}
)";
