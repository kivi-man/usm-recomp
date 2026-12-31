#pragma once
// The photo mode's passes over the finished picture (d3d12.cpp Photo): dof and fill (depth of field), bright, blur
// (what glows), grade (sharpness, colours, filter, crop and border). b1: app::photo::Look.
namespace gpu {
inline const char* const kPhotoHlsl = R"(
cbuffer B : register(b1) {
    float2 texel; float aspect, lines;
    float znear, zfar, focus, blurmax;
    float centre, exposure, contrast, saturation;
    float warm, tint, highlights, shadows;
    float bloom, vignette, grain, sharpen;
    float fringe, filterid, amount, border;
    float4 crop;
    float whole; float2 dir; float taps;
};
Texture2D a0 : register(t0);
Texture2D a1 : register(t1);
Texture2D a2 : register(t2);
SamplerState ls : register(s0);
SamplerState ps : register(s1);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float metres(float d) { return znear * zfar / max(zfar - d * (zfar - znear), 1e-6); }
float lum(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

// ---- depth of field ----
// how far a point is spread, in picture heights
float spread(float z, float f) { return min(abs(z - f) / max(z, 0.05) * blurmax * 1.6, blurmax); }
float4 dof(O i) : SV_Target {
    float f = focus;
    if (centre > 0) {  // the nearest of a few points in the middle
        f = zfar;
        [unroll] for (int k = 0; k < 9; k++)
            f = min(f, metres(a1.SampleLevel(ps, (crop.xy + crop.zw) / 2 + float2(k % 3 - 1, k / 3 - 1) * 0.008, 0).r));
    }
    float z = metres(a1.SampleLevel(ps, i.uv, 0).r), own = spread(z, f);
    float soft = 0.75 / lines, w = soft * soft / max(own * own, soft * soft);
    float3 sum = a0.SampleLevel(ls, i.uv, 0).rgb * w;
    int n = (int)taps;
    [loop] for (int k = 1; k <= n; k++) {
        float r = sqrt((k - 0.5) / n) * blurmax, a = k * 2.39996323;
        float2 uv = i.uv + float2(cos(a) / aspect, sin(a)) * r;
        float sz = metres(a1.SampleLevel(ps, uv, 0).r), s = spread(sz, f);
        if (sz > z) s = min(s, own * 2);  // what is behind does not run over what is in focus
        float3 c = a0.SampleLevel(ls, uv, 0).rgb;
        float m = smoothstep(r - soft, r + soft, s) / max(s * s, soft * soft) * (soft * soft);
        m *= 1 + 5 * pow(lum(c), 6);  // bright points keep their light
        sum += c * m;
        w += m;
    }
    return float4(sum / w, own / max(blurmax, 1e-5));
}
// closes the gaps between the points of the pass before
float4 fill(O i) : SV_Target {
    float4 c = a0.SampleLevel(ls, i.uv, 0);
    float r = c.a * blurmax * 1.9 / sqrt(taps);
    if (r < 0.6 / lines) return c;
    float3 sum = c.rgb;
    float w = 1;
    [loop] for (int k = 0; k < 20; k++) {
        float a = k * 2.39996323;
        float4 s = a0.SampleLevel(ls, i.uv + float2(cos(a) / aspect, sin(a)) * r * sqrt((k + 0.5) / 20), 0);
        float m = saturate(s.a * 4 / max(c.a, 0.02) - 1);
        sum += s.rgb * m;
        w += m;
    }
    return float4(sum / w, c.a);
}

// ---- what glows ----
float4 bright(O i) : SV_Target {
    float3 c = 0;
    [loop] for (int k = 0; k < 16; k++) c += a0.SampleLevel(ls, i.uv + (float2(k % 4, k / 4) - 1.5) / 4 * dir, 0).rgb;
    c /= 16;
    return float4(c * smoothstep(0.55, 0.95, max(c.r, max(c.g, c.b))), 1);
}
float4 blur(O i) : SV_Target {
    float3 c = 0;
    float w = 0;
    [loop] for (int k = -16; k <= 16; k++) {
        float g = exp(-k * k / 90.0);
        c += a0.SampleLevel(ls, i.uv + dir * k, 0).rgb * g;
        w += g;
    }
    return float4(c / w, 1);
}

// ---- the look ----
float hash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
float3 sat(float3 c, float s) { return max(0, lerp(lum(c).xxx, c, s)); }
float3 curve(float3 c, float k) { return saturate((c - 0.5) * k + 0.5); }
float3 image(float2 uv) {
    if (fringe > 0) {
        float2 d = (uv - 0.5) * dot(uv - 0.5, uv - 0.5) * fringe * 0.05;
        return float3(a0.SampleLevel(ls, uv + d, 0).r, a0.SampleLevel(ls, uv, 0).g, a0.SampleLevel(ls, uv - d, 0).b);
    }
    return a0.SampleLevel(ls, uv, 0).rgb;
}
// lines where the depth or the light breaks, size in lines of 1080
float edge(float2 uv, float size) {
    float2 e = float2(size / 1080 / aspect, size / 1080);
    float4 l = float4(lum(a0.SampleLevel(ls, uv + float2(-e.x, 0), 0).rgb), lum(a0.SampleLevel(ls, uv + float2(e.x, 0), 0).rgb),
                      lum(a0.SampleLevel(ls, uv + float2(0, -e.y), 0).rgb), lum(a0.SampleLevel(ls, uv + float2(0, e.y), 0).rgb));
    float z = metres(a2.SampleLevel(ps, uv, 0).r);
    float4 d = float4(metres(a2.SampleLevel(ps, uv + float2(-e.x, 0), 0).r), metres(a2.SampleLevel(ps, uv + float2(e.x, 0), 0).r),
                      metres(a2.SampleLevel(ps, uv + float2(0, -e.y), 0).r), metres(a2.SampleLevel(ps, uv + float2(0, e.y), 0).r));
    float bend = max(abs(d.x + d.y - 2 * z), abs(d.z + d.w - 2 * z)) / max(z, 0.1);
    return saturate(max(smoothstep(0.10, 0.28, length(l.xz - l.yw)), smoothstep(0.03, 0.10, bend)));
}
float dots(float2 uv, float size, float a, float v) {  // a printer's dots, v dark
    float2 p = uv * float2(aspect, 1) * 1080 / size, q = float2(p.x * cos(a) - p.y * sin(a), p.x * sin(a) + p.y * cos(a));
    return smoothstep(0.12, -0.12, length(frac(q) - 0.5) - sqrt(saturate(v)) * 0.72);
}
float3 look(float3 c, float2 uv) {
    int id = (int)(filterid + 0.5);
    float l = lum(c);
    if (id == 1) return l;
    if (id == 2) return curve(pow(l, 0.55).xxx, 1.75);
    if (id == 3) return saturate(float3(1.07, 0.86, 0.62) * pow(l, 0.95) + float3(0.05, 0.03, 0));
    if (id == 4) return saturate(sat(c, 0.62) * float3(1.0, 0.92, 0.74) * 0.86 + float3(0.10, 0.075, 0.07));
    if (id == 5) return saturate(sat(c, 1.18) * lerp(float3(1.02, 0.82, 0.78), float3(1.22, 1.03, 0.76), smoothstep(0, 0.8, l)) + float3(0.02, 0, 0));
    if (id == 6) return saturate(sat(c, 0.7) * lerp(float3(0.5, 0.68, 1.12), float3(0.84, 0.97, 1.16), l) * 0.88);
    if (id == 7) return curve(saturate(sat(c, 1.12) * lerp(float3(0.72, 1.02, 1.12), float3(1.16, 1.0, 0.84), smoothstep(0.15, 0.7, l))), 1.12);
    if (id == 8) {
        float3 p = pow(saturate(sat(c, 1.4)), 0.72);
        float v = max(p.r, max(p.g, p.b)), k = v * 5, flat_ = (floor(k) + smoothstep(0.4, 0.6, frac(k))) / 5;  // the light in steps, the colour kept
        p *= lerp(1, flat_ / max(v, 0.001), 0.8);
        p *= 1 - 0.28 * dots(uv, 6, 0.4, saturate(0.62 - v));
        return p * (1 - edge(uv, 1.3) * 0.92);
    }
    if (id == 9) {
        float2 p = uv * float2(aspect, 1) * 1080;
        float hatch = 0;
        hatch = max(hatch, step(0.55, l < 0.62 ? sin((p.x + p.y) * 0.95) : -1) * 0.35);
        hatch = max(hatch, step(0.45, l < 0.40 ? sin((p.x - p.y) * 0.95) : -1) * 0.5);
        hatch = max(hatch, step(0.30, l < 0.22 ? sin(p.y * 1.3) : -1) * 0.7);
        float paper = 0.95 - 0.05 * hash(floor(p));
        return paper * (1 - hatch * 0.8) * (1 - edge(uv, 1.1) * 0.85) * float3(1, 0.985, 0.95);
    }
    float3 dark = saturate(pow(l, 0.85) * float3(0.80, 0.86, 1.04));
    float red = smoothstep(0.12, 0.45, c.r - max(c.g, c.b));  // only red is left
    return lerp(dark * smoothstep(-0.1, 0.35, l), saturate(c * float3(1.25, 0.6, 0.6)), red);
}
float box(float2 p, float4 b, float soft) {  // 1 inside b (left, top, right, bottom)
    float2 q = smoothstep(b.xy - soft, b.xy + soft, p) * smoothstep(b.zw + soft, b.zw - soft, p);
    return q.x * q.y;
}
float4 grade(O i) : SV_Target {
    float2 uv = whole > 0 ? i.uv : lerp(crop.xy, crop.zw, i.uv);
    float2 q = (uv - crop.xy) / (crop.zw - crop.xy);  // the photo's own 0 to 1
    float shape = aspect * (crop.z - crop.x) / (crop.w - crop.y);
    if (border > 90) return float4(frac(log2(metres(a2.SampleLevel(ps, uv, 0).r))).xxx, 1);  // the knob "photodepth"
    if (any(q < 0) || any(q > 1)) return float4(a0.SampleLevel(ls, uv, 0).rgb * 0.12, 1);
    // an instant photo's picture is smaller than its paper
    int frame = (int)(border + 0.5);
    float2 h = float2(q.x * shape, q.y);  // in photo heights
    float small = min(shape, 1);
    float3 c = image(uv);
    if (sharpen > 0) {
        float2 e = float2(1 / aspect, 1) / 1080 * 0.8;
        float3 s = (image(uv + float2(e.x, 0)) + image(uv - float2(e.x, 0)) + image(uv + float2(0, e.y)) + image(uv - float2(0, e.y))) / 4;
        c = saturate(c + clamp((c - s) * sharpen * 2.2, -0.25, 0.25));
    }
    c += a1.SampleLevel(ls, uv, 0).rgb * bloom * 0.9 * (1 - c * 0.5);
    c *= exposure;
    c *= float3(1 + warm * 0.28, 1 + warm * 0.04 - tint * 0.14, 1 - warm * 0.30);
    c *= float3(1 + tint * 0.08, 1, 1 + tint * 0.08);
    float l = saturate(lum(c));
    c *= 1 + highlights * 0.55 * smoothstep(0.35, 1, l);
    c = c + shadows * (shadows > 0 ? 0.55 : 0.75) * c * pow(1 - l, 3) * (shadows > 0 ? 1.6 : 1);
    c = saturate(c / max(1, max(c.r, max(c.g, c.b)) * 0.5 + 0.5));
    c = curve(sat(c, saturation), contrast);
    if (filterid > 0.5) c = lerp(c, look(c, uv), amount);
    if (vignette > 0) {
        float2 v = (q - 0.5) * float2(min(shape, 1.6), 1) / float2(min(shape, 1.6), 1);
        c *= 1 - vignette * smoothstep(0.18, 0.62, dot(v, v) * 1.35);
    }
    if (grain > 0) {
        float2 g = floor(uv * float2(aspect, 1) * 900);
        c = saturate(c + (hash(g) + hash(g + 71.7) - 1) * grain * 0.28 * (1 - 0.5 * lum(c)));
    }
    float soft = 0.6 / 1080, t = small * 0.022;
    float4 in1 = float4(t, t, shape - t, 1 - t);
    if (frame == 1) c = lerp(0.97, c, box(h, in1, soft));
    if (frame == 2) c = lerp(0.015, c, box(h, in1, soft));
    if (frame == 3) {
        float4 b = float4(t * 1.5, t * 1.5, shape - t * 1.5, 1 - t * 1.5), k = float4(b.xy - t * 0.42, b.zw + t * 0.42);
        c = lerp(lerp(0.96, 0.01, box(h, k, soft)), c, box(h, b, soft));
    }
    if (frame == 4) {
        float m = small * 0.045, foot = small * 0.17;
        float paper = 0.945 - 0.02 * hash(floor(h * 700));
        float inside = box(h, float4(m, m, shape - m, 1 - foot), soft);
        float lip = box(h, float4(m, m, shape - m, 1 - foot), small * 0.004);
        c = lerp(paper * (1 - 0.18 * lip) * float3(1, 0.99, 0.965), c, inside);
    }
    if (frame == 5) {
        float m = 0.085;
        float inside = box(h, float4(0, m, shape, 1 - m), soft);
        float n = round(shape / 0.075), step_ = shape / n;
        float2 cell = float2(abs(frac(h.x / step_) - 0.5) * step_, min(abs(h.y - m / 2), abs(h.y - 1 + m / 2)));
        float hole = smoothstep(soft, -soft, length(max(cell - float2(0.014, 0.012), 0)) - 0.007);
        c = lerp(lerp(0.02, 0.9, hole), c, inside);
    }
    return float4(c, 1);
}
)";
}  // namespace gpu
