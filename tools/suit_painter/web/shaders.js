// GLSL of the painter. Every texel of the flat picture knows its place on the body (uPos: bind pose, w: part + 1, below 0 in
// the border around the pieces), so strokes and patterns are worked out in space and cross the picture's seams by themselves.
export const QUAD = `#version 300 es
void main() { vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); gl_Position = vec4(p * 2. - 1., 0, 1); }`;
const H = `#version 300 es
precision highp float; precision highp int; precision highp sampler2D;
`;
// joints of the left side: 0 neck, 1 shoulder, 2 elbow, 3 wrist, 4 hip, 5 knee, 6 ankle, 7 middle of the head
const BODY = `
uniform vec3 uJ[8];
int region(vec3 p) {                    // twice the part (0 body, 1 head, 2 upper arm, 3 forearm, 4 hand, 5 thigh, 6 shin, 7 foot) + side
    float x = abs(p.x); int s = p.x > 0. ? 1 : 0;
    if (p.y > uJ[0].y + .045 - max(0., -p.z) * .35 && x < uJ[1].x + .02) return 2;
    if (x > uJ[1].x + .012 && p.y > uJ[4].y + .16) return (x > uJ[3].x ? 8 : x > uJ[2].x ? 6 : 4) + s;
    if (p.y < uJ[4].y - .12 + x * .85) return (p.y < uJ[6].y + .035 ? 14 : p.y < uJ[5].y ? 12 : 10) + s;
    return 0;
}
vec3 on(vec3 a, vec3 b, float t) { return mix(a, b, clamp(t, 0., 1.)); }
`;
const PATTERN = `
uniform int uPat, uProj; uniform vec4 uC1, uC2; uniform float uScale, uRot, uStrength, uWidth, uTexel; uniform vec2 uFin, uShading; // 1 a round shading of its own, 0 what the game has there; 1 ink, 0 soft
uniform bool uLines;
const float TAU = 6.2831853;
float h1(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
vec2 h2(vec2 p) { return vec2(h1(p), h1(p + 17.7)); }
float noise(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3. - 2. * f);
    return mix(mix(h1(i), h1(i + vec2(1, 0)), f.x), mix(h1(i + vec2(0, 1)), h1(i + 1.), f.x), f.y); }
vec2 turn(vec2 p, float a) { float c = cos(a), s = sin(a); return vec2(c * p.x - s * p.y, s * p.x + c * p.y); }

// a place on the body as a place on the pattern, in cells of f to a unit; cell: how large a cell is there
vec2 place(vec3 p, vec3 n, float f, out vec2 cell) {
    cell = vec2(1. / f); vec2 q;
    if (uProj == 1) q = vec2(p.x * (n.z < 0. ? -1. : 1.), p.y);                                   // flat, from the front
    else if (uProj == 2) { vec3 a = abs(n); q = a.z > a.x && a.z > a.y ? p.xy : a.x > a.y ? p.zy : p.xz; }  // from every side
    else {                                                                                          // round the body
        int r = region(p) / 2; float x = abs(p.x); vec2 d; float v, mean;
        if (r == 1 && uPat == 2) {                                                                  // a web on the head: out from between the eyes
            vec3 e = normalize(p - uJ[7]); float t = acos(clamp(e.z * .97 - e.y * .24, -1., 1.)); float N = max(6., floor(.62 * f + .5)) * 2.;
            float a = atan(e.x, e.y * .97 + e.z * .24); float R = length(p - uJ[7]);
            cell = vec2(max(sin(t), .02) * R * TAU / N, 1. / f); return vec2(a / TAU * N, t * .125 * f);
        }
        if (r == 0 || r == 1) { vec3 c = r == 1 ? uJ[7] : vec3(0, 0, -.01); d = vec2(p.x, p.z - c.z); v = p.y; mean = r == 1 ? .115 : .14; }
        else if (r < 5) { vec3 c = r == 2 ? on(uJ[1], uJ[2], (x - uJ[1].x) / (uJ[2].x - uJ[1].x)) : on(uJ[2], uJ[3], (x - uJ[2].x) / (uJ[3].x - uJ[2].x));
            d = vec2(p.y - c.y, p.z - c.z); v = x; mean = r == 4 ? .04 : .05; if (r == 4) { q = vec2(p.z, x); v = -9.; } }
        else { vec3 c = r == 5 ? on(uJ[4], uJ[5], (p.y - uJ[4].y) / (uJ[5].y - uJ[4].y)) : on(uJ[5], uJ[6], (p.y - uJ[5].y) / (uJ[6].y - uJ[5].y));
            d = vec2(x - c.x, p.z - c.z); v = p.y; mean = .072; if (r == 7) { q = vec2(x, p.z); v = -9.; } }
        if (v > -8.) { float N = max(3., floor(TAU * mean * f + .5)); cell.x = max(length(d), .01) * TAU / N; return turn(vec2(atan(d.x, d.y) / TAU * N, v * f), uRot); }
    }
    return turn(q * f, uRot);
}
float edge(float d, float w) { return 1. - smoothstep(w - uTexel * .8, w + uTexel * .8, d); }     // a line w wide, both in units
float hex(vec2 p) { p = abs(p); return max(dot(p, vec2(.5, .8660254)), p.x); }

// colour (alpha: how much of it there is) and finish (shine, glow) of the chosen material
vec4 material(vec3 p, vec3 n, vec4 original, out vec2 fin) {
    fin = uFin; if (uPat == 0) return uC1;
    if (uPat == 13) return vec4(original.rgb, 1);
    if (uPat == 12) { float v = clamp(max(original.r, max(original.g, original.b)) / .8, 0., 1.); return vec4(mix(uC1.rgb, uC1.rgb * v, uStrength), 1); }
    vec2 cell; float f = uScale; vec2 s = place(p, n, f, cell); float c = min(cell.x, cell.y), k = 0., m = 1.; float w = uWidth * .5 / f;
    if (uPat == 1) { vec2 q = s * 3.; m = 1. - .22 * (step(.5, fract((floor(q.x) + floor(q.y)) * .5)) * (.6 + .4 * sin(q.y * TAU)) + .3 * noise(s * .7)); }
    else if (uPat == 2) { float x = fract(s.x), y = s.y + .9 * x * (1. - x); float sl = .9 * (1. - 2. * x);
        k = max(edge(min(x, 1. - x) * cell.x, w), edge(abs(fract(y + .5) - .5) * cell.y / sqrt(1. + sl * sl * cell.y * cell.y / (cell.x * cell.x)), w)); }
    else if (uPat == 3) { float x = fract(s.y * 2.); k = edge(min(x, 1. - x) * cell.y * .5, w * .7); m = .8 + .3 * sin(x * 3.14159); }
    else if (uPat == 4) { vec2 r = vec2(1, 1.7320508), a = mod(s, r) - r * .5, b = mod(s - r * .5, r) - r * .5, g = dot(a, a) < dot(b, b) ? a : b;
        k = edge((.5 - hex(g)) * c, w); m = .92 + .12 * smoothstep(.5, .1, hex(g)); }
    else if (uPat == 5) { vec2 i = floor(s * 1.6), q = fract(s * 1.6); float a = 9., b = 9.; vec2 id = i;
        for (int y = -1; y < 2; y++) for (int x = -1; x < 2; x++) { vec2 o = vec2(x, y); float d = length(o + h2(i + o) - q); if (d < a) { b = a; a = d; id = i + o; } else b = min(b, d); }
        k = edge((b - a) * c * .4, w * .6); m = .84 + .2 * h1(id) + .08 * noise(s * 9.); }
    else if (uPat == 6) { vec2 q = fract(s) - .5; float d = length(q); m = .95 + .1 * smoothstep(.36, .2, d) - .12 * smoothstep(.1, .0, abs(d - .36)); }
    else if (uPat == 7) { vec2 q = s * 2.; vec2 i = floor(q), g = fract(q); bool over = mod(i.x + i.y, 4.) < 2.; float t = over ? g.x : g.y, l = over ? g.y : g.x;
        m = (over ? .95 : .62) * (.72 + .28 * sin(t * 3.14159)) * (.94 + .1 * sin(l * 25.)); k = 0.; }
    else if (uPat == 8) { m = .86 + .2 * noise(vec2(s.x * 14., s.y * .8)) + .1 * noise(vec2(s.x * 45., s.y * 2.)); }
    else if (uPat == 9) { float x = abs(fract(s.x) - .5) * cell.x, y = abs(fract(s.y * .5) - .5) * cell.y * 2.; float d = min(x, max(y, 0.));
        k = edge(d, w); float halo = exp(-d / max(w * 3., 1e-5)) * .55; fin.y = max(fin.y, k * uStrength); fin.x *= 1. - k; k = max(k, halo); }
    else if (uPat == 10) { vec2 q = s * vec2(1, 1.3); float row = floor(q.y); vec2 g = vec2(fract(q.x + .5 * mod(row, 2.)) - .5, fract(q.y));
        vec2 g2 = vec2(fract(q.x + .5 * mod(row + 1., 2.)) - .5, g.y + 1.); float d = length(vec2(g.x, (g.y - 1.) * 1.) ), d2 = length(vec2(g2.x, g2.y - 1.));
        bool own = d < .72; float e = own ? .72 - d : .72 + .5 - d2; k = edge(abs(e) * c, w * .8); m = .82 + .25 * (own ? g.y : g.y * .5 + .3); }
    else if (uPat == 11) { vec2 q = s * 1.5; q.x += .5 * mod(floor(q.y), 2.); k = edge((length(fract(q) - .5) - .24) * c / 1.5, w * .5); }
    k *= uStrength; m = mix(1., m, uStrength);
    vec4 r = vec4(mix(clamp(uC1.rgb * m, 0., 1.), uC2.rgb, k), 1); if (uLines) r = vec4(uC2.rgb, k); return r;
}`;

// the maps: position and part, normal, the game's own colours
export const BAKE_V = `#version 300 es
in vec3 aBind, aNormal; in vec2 aUv, aOwn; uniform float uSection; out vec3 vP, vN; out vec2 vOwn;
void main() { vP = aBind; vN = aNormal; vOwn = aOwn; gl_Position = vec4(aUv * 2. - 1., 0, 1); }`;
export const BAKE_F = H + `in vec3 vP, vN; in vec2 vOwn; uniform sampler2D uTex; uniform vec3 uSolid; uniform float uSection, uPlain; // 1: its own shading is the soft one of the suit's file
layout(location = 0) out vec4 oP; layout(location = 1) out vec4 oN; layout(location = 2) out vec4 oC;
void main() { oP = vec4(vP, uSection + 1.); oN = vec4(normalize(vN), uPlain); oC = vec4((uSolid.z > .5 ? textureLod(uTex, uSolid.xy, 0.) : textureLod(uTex, vOwn, 0.)).rgb, 1); }`;
export const GROW = H + `uniform sampler2D uPos, uNor, uTex; layout(location = 0) out vec4 oP; layout(location = 1) out vec4 oN; layout(location = 2) out vec4 oC;
void main() { ivec2 at = ivec2(gl_FragCoord.xy), to = at, size = textureSize(uPos, 0); vec4 p = texelFetch(uPos, at, 0);
    if (p.w == 0.) { float best = 9.; for (int y = -1; y < 2; y++) for (int x = -1; x < 2; x++) { ivec2 q = clamp(at + ivec2(x, y), ivec2(0), size - 1); float d = float(x * x + y * y);
        if (d < best && texelFetch(uPos, q, 0).w != 0.) { best = d; to = q; } } p = texelFetch(uPos, to, 0); p.w = -abs(p.w); }
    oP = p; oN = texelFetch(uNor, to, 0); oC = texelFetch(uTex, to, 0); }`;

const MAPS = `uniform sampler2D uPos, uNor; uniform bool uMirror; uniform int uLimit; out vec4 o;
bool barred(vec3 p) { if (uLimit < 0) return false; int r = region(p); return !(r == uLimit || (uMirror && r / 2 == uLimit / 2)); }
`;
// a stroke's pieces: tubes from a to b
export const DAB = H + BODY + MAPS + `uniform vec4 uA[24], uB[24], uN[24]; uniform int uCount; uniform float uHard, uTexel;
float tube(vec3 p, vec3 n) { float c = 0.; for (int i = 0; i < uCount; i++) { vec3 a = uA[i].xyz, d = uB[i].xyz - a; float t = clamp(dot(p - a, d) / max(dot(d, d), 1e-12), 0., 1.);
        float r = mix(uA[i].w, uB[i].w, t), l = length(p - a - d * t); if (l > r + uTexel) continue;
        c = max(c, (1. - smoothstep(min(r * uHard, r - uTexel), r + uTexel * .3, l)) * smoothstep(-.35, -.05, dot(n, uN[i].xyz))); } return c; }
void main() { ivec2 at = ivec2(gl_FragCoord.xy); vec4 p = texelFetch(uPos, at, 0); if (p.w == 0. || barred(p.xyz)) { o = vec4(0); return; } vec3 n = texelFetch(uNor, at, 0).xyz;
    float c = tube(p.xyz, n); if (uMirror) c = max(c, tube(p.xyz * vec3(-1, 1, 1), n * vec3(-1, 1, 1))); o = vec4(c); }`;
// fills: 0 all, 1 the part of the body, 2 the game's own part
export const FILL = H + BODY + MAPS + `uniform int uWhat, uWhich;
void main() { vec4 p = texelFetch(uPos, ivec2(gl_FragCoord.xy), 0); bool k = p.w != 0.; int r = region(p.xyz);
    if (uWhat == 1) k = k && (r == uWhich || (uMirror && r / 2 == uWhich / 2)); if (uWhat == 2) k = k && int(abs(p.w)) == uWhich; o = vec4(k ? 1. : 0.); }`;

// lays the mask's material (or an emblem) over a layer
export const APPLY = H + BODY + PATTERN + `uniform sampler2D uPos, uNor, uOrig, uMask, uColour, uFinish, uStamp; uniform float uOpacity; uniform int uMode; uniform bool uMirror, uTint, uFlip;
uniform vec3 uSc, uSt, uSb, uSn; uniform vec2 uSs; layout(location = 0) out vec4 oC; layout(location = 1) out vec4 oF;
vec4 stamp(vec3 p, vec3 n, bool flip) { if (region(uSc) == 0 && region(p) == 2) return vec4(0); vec3 d = p - uSc; vec2 q = vec2(dot(d, uSt), -dot(d, uSb)) / uSs; if (flip) q.x = -q.x; if (abs(q.x) > .5 || abs(q.y) > .5 || abs(dot(d, uSn)) > max(uSs.x, uSs.y) * .45) return vec4(0);
    vec4 c = textureLod(uStamp, q + .5, log2(max(1., float(textureSize(uStamp, 0).x) * uTexel / uSs.x))); if (c.a > 0.) c.rgb /= c.a; c.a *= smoothstep(.05, .3, dot(n, uSn)); return c; }
void main() { ivec2 at = ivec2(gl_FragCoord.xy); vec4 p = texelFetch(uPos, at, 0), was = texelFetch(uColour, at, 0), wf = texelFetch(uFinish, at, 0); vec3 n = texelFetch(uNor, at, 0).xyz;
    vec4 c; vec2 f; float m;
    if (uMode == 2) { c = p.w == 0. ? vec4(0) : stamp(p.xyz, n, false); if (uMirror && p.w != 0.) { vec4 b = stamp(p.xyz * vec3(-1, 1, 1), n * vec3(-1, 1, 1), uFlip); if (b.a > c.a) c = b; } if (uTint) c.rgb = uC1.rgb; m = c.a * uOpacity; f = uFin; }
    else { m = texelFetch(uMask, at, 0).r * uOpacity; if (m == 0.) { oC = was; oF = wf; return; } c = material(p.xyz, n, texelFetch(uOrig, at, 0), f); m *= c.a; }
    if (uMode == 1) { oC = vec4(was.rgb, was.a * (1. - m / max(c.a, 1e-4))); oF = wf; return; }
    vec2 sh = uPat == 13 || uShading.x == 0. ? vec2(texelFetch(uNor, at, 0).w, 0) : uShading; float a = m + was.a * (1. - m); oC = a > 0. ? vec4((c.rgb * m + was.rgb * was.a * (1. - m)) / a, a) : vec4(0); oF = a > 0. ? (vec4(f, sh) * m + wf * was.a * (1. - m)) / a : vec4(0); }`;
export const BLEND = H + `uniform sampler2D uBelow, uBelowF, uColour, uFinish; uniform float uOpacity; uniform int uHow; layout(location = 0) out vec4 oC; layout(location = 1) out vec4 oF;
void main() { ivec2 at = ivec2(gl_FragCoord.xy); vec4 b = texelFetch(uBelow, at, 0), c = texelFetch(uColour, at, 0), bf = texelFetch(uBelowF, at, 0), f = texelFetch(uFinish, at, 0); float a = c.a * uOpacity; vec3 x = c.rgb;
    if (uHow == 1) x *= b.rgb; else if (uHow == 2) x = 1. - (1. - x) * (1. - b.rgb); else if (uHow == 3) x = mix(2. * x * b.rgb, 1. - 2. * (1. - x) * (1. - b.rgb), step(.5, b.rgb));
    oC = vec4(mix(b.rgb, x, a), 1); oF = mix(bf, f, a); }`;
export const COPY = H + `uniform sampler2D uTex; out vec4 o; void main() { o = texelFetch(uTex, ivec2(gl_FragCoord.xy), 0); }`;
export const FINISH = H + `uniform sampler2D uNor; out vec4 o; void main() { o = vec4(0, 0, texelFetch(uNor, ivec2(gl_FragCoord.xy), 0).w, 0); }`;
export const CONST = H + `uniform vec4 uC1; layout(location = 0) out vec4 oC; layout(location = 1) out vec4 oF; void main() { oC = uC1; oF = vec4(0); }`;

// the model as the game draws it ("usperson": texture x light x the round shading picture's alpha + its colour)
export const VIEW_V = `#version 300 es
in vec3 aPos, aTurned, aBind; in vec2 aUv; uniform mat4 uProjM, uView; uniform vec3 uTint, uLight; uniform float uHull; out vec2 vUv, vBall; out vec3 vLit, vBind, vN;
void main() { vec4 p = uView * vec4(aPos, 1); vec3 n = normalize(mat3(uView) * aTurned); if (uHull > 0.) p.xyz += n * uHull * -p.z;
    vUv = aUv; vBind = aBind; vN = n; vBall = vec2(.5 + .5 * n.x, .5 - .5 * n.y); vec3 c8 = .5 * uTint; vLit = clamp((1. - c8) * .502 * clamp(dot(normalize(aTurned), uLight), 0., 1.) + c8, 0., 1.); gl_Position = uProjM * p; }`;
export const VIEW_F = H + `in vec2 vUv, vBall; in vec3 vLit, vBind, vN; uniform sampler2D uTex, uFinish, uBall, uInk, uSoft; uniform int uShade, uLook; uniform float uHull; uniform vec4 uRing; uniform bool uMirror; out vec4 o;
float ring(vec3 c) { float d = abs(length(vBind - c) - uRing.w), w = fwidth(length(vBind - c)); return 1. - smoothstep(w * .7, w * 1.7, d); }
void main() { if (uHull > 0.) { o = vec4(0, 0, 0, 1); return; }
    vec4 t0 = texture(uTex, vUv), t1 = texture(uBall, vBall); vec3 c = t0.rgb;
    if (uLook == 0) { vec4 f = texture(uFinish, vUv); c = 2. * vLit * t0.rgb; vec3 plain = c; if ((uShade & 1) == 1) c *= t1.a; if (uShade >= 2) c += t1.rgb;
        vec4 b = mix(texture(uSoft, vBall), texture(uInk, vBall), f.b > 0. ? clamp(f.a / f.b, 0., 1.) : 0.); c = mix(c, plain * b.a + b.rgb, f.b);
        vec3 n = normalize(vN); float s = smoothstep(.80, .86, dot(n, normalize(vec3(-.35, .55, .75)))) + .45 * smoothstep(.62, .68, dot(n, normalize(vec3(.75, .1, .55))));
        c = mix(c, c * .82 + (.25 + .75 * t0.rgb) * s * .75, f.x); c = mix(clamp(c, 0., 1.), t0.rgb, f.y); }
    if (uLook == 2) c = t0.rgb * (.75 + .25 * normalize(vN).z);
    if (uRing.w > 0.) { float r = ring(uRing.xyz); if (uMirror) r = max(r, ring(uRing.xyz * vec3(-1, 1, 1))); c = mix(c, dot(c, vec3(.33)) > .5 ? vec3(0) : vec3(1), r * .85); }
    o = vec4(clamp(c, 0., 1.), 1); }`;
export const ID2_F = H + `in vec2 vUv, vBall; in vec3 vLit, vBind, vN; layout(location = 0) out vec4 o; layout(location = 1) out vec4 b; void main() { o = vec4(vUv, 1, 1); b = vec4(vBind, 1); }`;
// the flat picture
export const FLAT_F = H + `uniform sampler2D uTex, uPos; uniform vec2 uOff, uSize; uniform float uZoom; uniform vec4 uRing; uniform bool uMirror, uSeams; out vec4 o;
void main() { vec2 uv = (gl_FragCoord.xy - uOff) / (uSize * uZoom); uv.y = 1. - uv.y; vec3 bg = vec3(.115, .125, .15);
    if (uv.x < 0. || uv.y < 0. || uv.x > 1. || uv.y > 1.) { o = vec4(bg * .7, 1); return; }
    ivec2 at = ivec2(uv * vec2(textureSize(uPos, 0))); vec4 p = texelFetch(uPos, at, 0); vec3 c = texture(uTex, uv).rgb;
    if (p.w <= 0.) { vec2 k = floor(gl_FragCoord.xy / 8.); c = bg + .02 * mod(k.x + k.y, 2.); }
    else if (uRing.w > 0.) { float d = length(p.xyz - uRing.xyz); if (uMirror) d = min(d, length(p.xyz * vec3(-1, 1, 1) - uRing.xyz)); float w = .0025 / uZoom + .0005; c = mix(c, dot(c, vec3(.33)) > .5 ? vec3(0) : vec3(1), (1. - smoothstep(w * .5, w, abs(d - uRing.w))) * .85); }
    o = vec4(c, 1); }`;
// a material's button: the pattern on a flat piece
export const SWATCH = H + BODY + PATTERN + `uniform vec2 uSize; out vec4 o;
void main() { vec2 q = gl_FragCoord.xy / uSize - .5; vec2 f; float z = sqrt(max(0., 1. - dot(q, q) * 2.4)); vec4 m = material(vec3(q * .16, 0.), vec3(0, 0, 1), vec4(uC1.rgb, 1), f); vec3 c = mix(vec3(.2, .22, .26), m.rgb, m.a);
    if (uShading.x * uShading.y > .5) c *= smoothstep(.24, .5, length(q)) * 1.2; c = mix(c * (.62 + .42 * z) + f.x * .5 * smoothstep(.16, .1, length(q - vec2(-.16, .18))), c, f.y); o = vec4(c, 1); }`;
