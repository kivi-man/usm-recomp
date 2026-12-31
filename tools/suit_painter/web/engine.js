// The painter's engine: the model, the layers and the strokes, all on the graphics card (WebGL2).
import * as S from './shaders.js';

const norm = (a) => { const l = Math.hypot(...a) || 1; return a.map((x) => x / l); };
export const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]], dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
export const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
export const dist = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
export { norm };
export const rgb = (hex) => [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255);
// the city's daylight as the game gives it to the suit's shader (its constants c12 to c14, read from a frame): three times too long
// on purpose, so that all but what looks down is fully lit; .502 of what the tint leaves (VIEW_V)
const SUN = [-.65, 2.78, .91];
const TILE = 128, UNDO_BYTES = 900 << 20;

export class Engine {
  constructor(canvas) {
    const gl = this.gl = canvas.getContext('webgl2', { antialias: false, alpha: true, preserveDrawingBuffer: false, powerPreference: 'high-performance' });
    if (!gl || !gl.getExtension('EXT_color_buffer_float')) throw new Error('webgl');
    this.aniso = gl.getExtension('EXT_texture_filter_anisotropic');
    this.canvas = canvas; this.size = 2048; this.layers = []; this.active = null; this.undos = []; this.redos = []; this.spheres = {}; this.next = 1;
    this.cam = { yaw: 0.35, pitch: 0.05, dist: 3.2, at: [0, -0.15, 0], fov: 0.6 }; this.flat = { zoom: 1, x: 0, y: 0 };
    this.look = 0; this.split = 0.62; this.mode = '3d'; this.mirror = true; this.dirty = true; this.pose = 1;
    this.p = {}; const pair = (n, f, v = S.QUAD) => { this.p[n] = this.program(v, f, n); };
    pair('bake', S.BAKE_F, S.BAKE_V); pair('grow', S.GROW); pair('dab', S.DAB); pair('fill', S.FILL); pair('apply', S.APPLY); pair('blend', S.BLEND); pair('copy', S.COPY); pair('const', S.CONST); pair('finish', S.FINISH);
    pair('view', S.VIEW_F, S.VIEW_V); pair('id', S.ID2_F, S.VIEW_V); pair('flat', S.FLAT_F); pair('swatch', S.SWATCH);
    this.empty = gl.createVertexArray(); this.blank = this.tex(1, 1); this.stampTex = null;
  }

  // ---------------------------------------------------------------- small helpers
  program(vs, fs, name) {
    const gl = this.gl, p = gl.createProgram();
    for (const [t, src] of [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]]) {
      const s = gl.createShader(t); gl.shaderSource(s, src); gl.compileShader(s);
      if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(name + ': ' + gl.getShaderInfoLog(s)); gl.attachShader(p, s);
    }
    ['aPos', 'aTurned', 'aBind', 'aUv', 'aNormal', 'aOwn'].forEach((a, i) => gl.bindAttribLocation(p, i, a));
    gl.linkProgram(p); if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(name + ': ' + gl.getProgramInfoLog(p));
    const u = {}; for (let i = 0; i < gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS); i++) { const a = gl.getActiveUniform(p, i), n = a.name.replace('[0]', ''); u[n] = { at: gl.getUniformLocation(p, a.name), type: a.type }; }
    return { p, u };
  }
  use(name, values, textures = {}) {
    const gl = this.gl, { p, u } = this.p[name]; gl.useProgram(p); let unit = 0;
    for (const k in textures) if (u[k]) { gl.activeTexture(gl.TEXTURE0 + unit); gl.bindTexture(gl.TEXTURE_2D, textures[k] || this.blank); gl.uniform1i(u[k].at, unit++); }
    for (const k in values) { const a = u[k], v = values[k]; if (!a || v === undefined) continue;
      switch (a.type) {
        case gl.FLOAT: gl.uniform1f(a.at, v); break; case gl.INT: case gl.BOOL: gl.uniform1i(a.at, v); break;
        case gl.FLOAT_VEC2: gl.uniform2fv(a.at, v); break; case gl.FLOAT_VEC3: gl.uniform3fv(a.at, v); break; case gl.FLOAT_VEC4: gl.uniform4fv(a.at, v); break; case gl.FLOAT_MAT4: gl.uniformMatrix4fv(a.at, false, v); break;
      } }
  }
  quad() { this.gl.bindVertexArray(this.empty); this.gl.drawArrays(this.gl.TRIANGLES, 0, 3); }
  tex(w, h, format = this.gl.RGBA8, data = null, mips = false) {
    const gl = this.gl, t = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, t); gl.texStorage2D(gl.TEXTURE_2D, mips ? Math.floor(Math.log2(Math.max(w, h))) + 1 : 1, format, w, h);
    const f = format === gl.RGBA32F || format === gl.RGBA16F ? gl.NEAREST : gl.LINEAR;
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, mips ? gl.LINEAR_MIPMAP_LINEAR : f); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, f);
    if (mips && this.aniso) gl.texParameterf(gl.TEXTURE_2D, this.aniso.TEXTURE_MAX_ANISOTROPY_EXT, 8);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    if (data) gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, w, h, gl.RGBA, gl.UNSIGNED_BYTE, data); return t;
  }
  fbo(...t) { const gl = this.gl, f = gl.createFramebuffer(); gl.bindFramebuffer(gl.FRAMEBUFFER, f); t.forEach((x, i) => gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0 + i, gl.TEXTURE_2D, x, 0)); gl.drawBuffers(t.map((_, i) => gl.COLOR_ATTACHMENT0 + i)); return f; }
  target(f, w = this.size, h = w) { const gl = this.gl; gl.bindFramebuffer(gl.FRAMEBUFFER, f); gl.viewport(0, 0, w, h); gl.disable(gl.DEPTH_TEST); gl.disable(gl.BLEND); gl.disable(gl.CULL_FACE); gl.disable(gl.SCISSOR_TEST); }
  surface(mips = false) { const c = this.tex(this.size, this.size, this.gl.RGBA8, null, mips), f = this.tex(this.size, this.size, this.gl.RGBA8, null, mips); return { c, f, b: this.fbo(c, f) }; }
  free(s) { const gl = this.gl; gl.deleteTexture(s.c); gl.deleteTexture(s.f); gl.deleteFramebuffer(s.b); }
  async picture(url, repeat = false, mips = false) {
    const gl = this.gl, im = new Image(); im.src = url; await im.decode(); const t = this.tex(im.naturalWidth, im.naturalHeight, gl.RGBA8, null, mips);
    gl.pixelStorei(gl.UNPACK_COLORSPACE_CONVERSION_WEBGL, gl.NONE); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, gl.RGBA, gl.UNSIGNED_BYTE, im); if (mips) gl.generateMipmap(gl.TEXTURE_2D);
    if (repeat) { gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.REPEAT); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.REPEAT); } t.w = im.naturalWidth; t.h = im.naturalHeight; return t;
  }

  // ---------------------------------------------------------------- the model
  async loadModel(id) {
    const gl = this.gl, info = await (await fetch(`/data/models/${id}/model.json`)).json(), b = await (await fetch(`/data/models/${id}/model.bin`)).arrayBuffer(), L = info.lods[0];
    const n = L.vertices, v = new DataView(b, L.game[0], L.game[1]), bind = new Float32Array(n * 3), nor = new Float32Array(n * 3), uv = new Float32Array(n * 2), weight = new Float32Array(n * 4);
    for (let i = 0; i < n; i++) { const o = i * 32; for (let k = 0; k < 3; k++) bind[i * 3 + k] = v.getFloat32(o + k * 4, true); const u = v.getUint32(o + 12, true);
      const m = norm([((u << 21) >> 21) / 1023, ((u << 10) >> 21) / 1023, (u >> 22) / 511].map((x, k) => k === 2 ? ((u | 0) >> 22) / 511 : x)); nor.set(m, i * 3);
      uv[i * 2] = v.getFloat32(o + 16, true); uv[i * 2 + 1] = v.getFloat32(o + 20, true); let s = 0; for (let k = 0; k < 4; k++) s += weight[i * 4 + k] = v.getUint8(o + 28 + k); for (let k = 0; k < 4; k++) weight[i * 4 + k] /= s || 1; }
    // the game counts x to its other hand: without this the model is its own mirror picture, and letters come out reversed in the game
    for (let i = 0; i < n * 3; i += 3) { bind[i] = -bind[i]; nor[i] = -nor[i]; } info.bones = info.bones.map(([x, y, z]) => [-x, y, z]);
    this.model = { id, info, L, bind, nor, uv, weight, bones: new Uint8Array(b, L.bones[0], L.bones[1]), own: new Float32Array(b, L.own[0], L.own[1] / 4), index: new Uint32Array(b, L.index[0], L.index[1] / 4) };
    // the joints (left side), found by where they are: the skeletons of the costumes differ a little
    const near = (p) => info.bones.reduce((a, c) => (dist(c, p) < dist(a, p) ? c : a)); const J = this.joints = [near([0, .498, -.017]), near([.185, .444, -.015]), near([.431, .413, -.025]), near([.696, .379, -.034]), near([.077, 0, 0]), near([.135, -.5, .011]), near([.196, -1.03, -.017])];
    J.push([0, J[0][1] + .155, .03]); this.jointArray = new Float32Array(J.flat());
    if (this.vao) { gl.deleteVertexArray(this.vao); this.buffers.forEach((x) => gl.deleteBuffer(x)); }
    this.vao = gl.createVertexArray(); gl.bindVertexArray(this.vao); this.buffers = [];
    const put = (i, a, k) => { const q = gl.createBuffer(); this.buffers.push(q); gl.bindBuffer(gl.ARRAY_BUFFER, q); gl.bufferData(gl.ARRAY_BUFFER, a, gl.DYNAMIC_DRAW); gl.enableVertexAttribArray(i); gl.vertexAttribPointer(i, k, gl.FLOAT, false, 0, 0); };
    put(0, bind, 3); put(1, nor, 3); put(2, bind, 3); put(3, uv, 2); put(4, nor, 3); put(5, this.model.own, 2);
    const ib = gl.createBuffer(); this.buffers.push(ib); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ib); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, this.model.index, gl.STATIC_DRAW); this.setPose(this.pose);
    // texel size in units: surface against flat surface
    let A = 0, F = 0; const ix = this.model.index; for (let t = 0; t < ix.length; t += 3) { const p = [0, 1, 2].map((k) => bind.subarray(ix[t + k] * 3, ix[t + k] * 3 + 3)), q = [0, 1, 2].map((k) => uv.subarray(ix[t + k] * 2, ix[t + k] * 2 + 2));
      A += Math.hypot(...cross(sub(p[1], p[0]), sub(p[2], p[0]))); F += Math.abs((q[1][0] - q[0][0]) * (q[2][1] - q[0][1]) - (q[1][1] - q[0][1]) * (q[2][0] - q[0][0])); }
    this.texel = Math.sqrt(A / F) / this.size;
    this.pictures = {}; const all = Object.keys(info.textures).map(async (t) => { this.pictures[t] = await this.picture(`/data/models/${id}/${t}.png`, true); });
    for (const s of new Set([...L.sections.map((x) => x.sphere), info.soft || 'us_char_spheremap_noink_3', 'us_char_spheremap_ink'])) if (!this.spheres[s]) all.push(this.picture(`/data/models/spheres/${s}.png`).then((t) => { this.spheres[s] = t; }));
    await Promise.all(all); this.bake(); this.links = null; this.ids = null; this.dirty = true;
  }
  // standing with the arms down, or as the model is built (arms out)
  setPose(k) {
    this.pose = k; const m = this.model; if (!m) return; const { bind, nor, bones, weight } = m, n = bind.length / 3, P = new Float32Array(bind), N = new Float32Array(nor), J = this.joints;
    if (k) { const B = m.info.bones, a = 1.2, e = .18; const turn = (v, s, t, o) => { const c = Math.cos(t), d = Math.sin(t) * s; const x = v[0] - o[0], y = v[1] - o[1]; return [o[0] + c * x + d * y, o[1] - d * x + c * y, v[2]]; };
      const kind = B.map((b) => (Math.abs(b[0]) < J[1][0] - .01 || b[1] < .15 ? 0 : Math.abs(b[0]) < J[2][0] - .01 ? 1 : 2));
      const go = (v, b, isN) => { const q = kind[b]; if (!q) return v; const s = B[b][0] > 0 ? 1 : -1, o = isN ? [0, 0, 0] : [J[1][0] * s, J[1][1], 0], el = isN ? [0, 0, 0] : J[2].map((x, i) => (i ? x : x * s)); let r = v;
        if (q === 2) { const c = Math.cos(e), d = Math.sin(e) * s, x = r[0] - el[0], z = r[2] - el[2]; r = [el[0] + c * x - d * z, r[1], el[2] + d * x + c * z]; } return turn(r, s, a, o); };
      for (let i = 0; i < n; i++) { const p = [bind[i * 3], bind[i * 3 + 1], bind[i * 3 + 2]], q = [nor[i * 3], nor[i * 3 + 1], nor[i * 3 + 2]], sp = [0, 0, 0], sn = [0, 0, 0];
        for (let j = 0; j < 4; j++) { const w = weight[i * 4 + j]; if (!w) continue; const x = go(p, bones[i * 4 + j], false), y = go(q, bones[i * 4 + j], true); for (let c = 0; c < 3; c++) { sp[c] += w * x[c]; sn[c] += w * y[c]; } } P.set(sp, i * 3); N.set(norm(sn), i * 3); } }
    const gl = this.gl; gl.bindBuffer(gl.ARRAY_BUFFER, this.buffers[0]); gl.bufferSubData(gl.ARRAY_BUFFER, 0, P); gl.bindBuffer(gl.ARRAY_BUFFER, this.buffers[1]); gl.bufferSubData(gl.ARRAY_BUFFER, 0, N); this.moved();
  }
  bake() {
    const gl = this.gl, L = this.model.L, make = () => { const t = [this.tex(this.size, this.size, gl.RGBA32F), this.tex(this.size, this.size, gl.RGBA16F), this.tex(this.size, this.size)]; return { t, b: this.fbo(...t) }; };
    if (this.maps) for (const m of [this.maps]) { m.t.forEach((t) => gl.deleteTexture(t)); gl.deleteFramebuffer(m.b); }
    let a = make(), b = make(); this.target(a.b); gl.clearColor(0, 0, 0, 0); gl.clear(gl.COLOR_BUFFER_BIT); gl.bindVertexArray(this.vao);
    L.sections.forEach((s, i) => { this.use('bake', { uSection: i, uPlain: s.plain ? 1 : 0, uSolid: s.solid ? [...s.solid, 1] : [0, 0, 0] }, { uTex: this.pictures[s.texture] }); gl.bindVertexArray(this.vao); gl.drawElements(gl.TRIANGLES, s.indices, gl.UNSIGNED_INT, s.index * 4); });
    for (let i = 0; i < 6; i++) { this.target(b.b); this.use('grow', {}, { uPos: a.t[0], uNor: a.t[1], uTex: a.t[2] }); this.quad(); [a, b] = [b, a]; }
    b.t.forEach((t) => gl.deleteTexture(t)); gl.deleteFramebuffer(b.b); this.maps = a; [this.pos, this.nor, this.orig] = a.t; this.posCpu = null;
    if (!this.mask) { this.mask = this.tex(this.size, this.size); this.maskB = this.fbo(this.mask); this.tmp = this.surface(); this.comp = [this.surface(true), this.surface(true)]; this.shown = 0; }
  }
  places() { if (!this.posCpu) { const gl = this.gl; this.posCpu = new Float32Array(this.size * this.size * 4); gl.bindFramebuffer(gl.FRAMEBUFFER, this.maps.b); gl.readBuffer(gl.COLOR_ATTACHMENT0); gl.readPixels(0, 0, this.size, this.size, gl.RGBA, gl.FLOAT, this.posCpu); } return this.posCpu; }
  region(p) { // as the shader's
    const J = this.joints, x = Math.abs(p[0]), s = p[0] > 0 ? 1 : 0; if (p[1] > J[0][1] + .045 - Math.max(0, -p[2]) * .35 && x < J[1][0] + .02) return 2;
    if (x > J[1][0] + .012 && p[1] > J[4][1] + .16) return (x > J[3][0] ? 8 : x > J[2][0] ? 6 : 4) + s; if (p[1] < J[4][1] - .12 + x * .85) return (p[1] < J[6][1] + .035 ? 14 : p[1] < J[5][1] ? 12 : 10) + s; return 0; }

  // ---------------------------------------------------------------- layers
  addLayer(name, o = {}) { const l = { id: o.id || (Date.now().toString(36) + (this.next++).toString(36)), name, visible: true, opacity: 1, how: 0, changed: true, ...o, ...this.surface() }; this.target(l.b); this.gl.clearColor(0, 0, 0, 0); this.gl.clear(this.gl.COLOR_BUFFER_BIT); return l; }
  setLayer(l, c, f) { const gl = this.gl, n = this.size; gl.bindTexture(gl.TEXTURE_2D, l.c); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, n, n, gl.RGBA, gl.UNSIGNED_BYTE, c); if (f) { gl.bindTexture(gl.TEXTURE_2D, l.f); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, n, n, gl.RGBA, gl.UNSIGNED_BYTE, f); } l.changed = true; this.changed(); }
  original(l) { this.target(l.b); this.use('const', { uC1: [0, 0, 0, 1] }); this.quad(); const b = this.fbo(l.c); this.target(b); this.use('copy', {}, { uTex: this.orig }); this.quad(); this.gl.deleteFramebuffer(b);
    const f = this.fbo(l.f); this.target(f); this.use('finish', {}, { uNor: this.nor }); this.quad(); this.gl.deleteFramebuffer(f); l.changed = true; this.changed(); }
  clearAll() { this.layers.forEach((l) => this.free(l)); this.layers = []; for (const u of [...this.undos, ...this.redos]) u.drop?.(); this.undos = []; this.redos = []; this.active = null; this.stroke = null; }
  changed() { this.stale = true; this.dirty = true; }
  composite(final = false) {
    const gl = this.gl; let a = this.comp[0], b = this.comp[1]; this.target(a.b); this.use('const', { uC1: [.5, .5, .52, 1] }); this.quad();
    for (const l of this.layers) { if (!l.visible || !l.opacity) continue; const s = !final && this.stroke?.layer === l ? this.preview() : l; this.target(b.b); this.use('blend', { uOpacity: l.opacity, uHow: l.how }, { uBelow: a.c, uBelowF: a.f, uColour: s.c, uFinish: s.f }); this.quad(); [a, b] = [b, a]; }
    this.comp = [a, b]; for (const t of [a.c, a.f]) { gl.bindTexture(gl.TEXTURE_2D, t); gl.generateMipmap(gl.TEXTURE_2D); } this.stale = false;
  }

  // ---------------------------------------------------------------- strokes
  materialValues(m) { return { uPat: m.pat, uProj: m.proj, uC1: [...rgb(m.c1), 1], uC2: [...rgb(m.c2), 1], uScale: m.scale, uRot: m.rot * Math.PI / 180, uStrength: m.strength, uWidth: m.width, uTexel: this.texel, uFin: [m.shine, m.glow], uShading: { own: [0, 0], soft: [1, 0], ink: [1, 1] }[m.shade] || [0, 0], uLines: m.lines, uJ: this.jointArray }; }
  begin(o) { this.stroke = { layer: this.active, limit: -1, ...o }; this.target(this.maskB); this.gl.clearColor(0, 0, 0, 0); this.gl.clear(this.gl.COLOR_BUFFER_BIT); }
  wipe() { this.target(this.maskB); this.gl.clearColor(0, 0, 0, 0); this.gl.clear(this.gl.COLOR_BUFFER_BIT); }
  dabs(list, hard) { // [[ax, ay, az, ar], [bx, by, bz, br], [nx, ny, nz]] ...
    const gl = this.gl; this.target(this.maskB); gl.enable(gl.BLEND); gl.blendEquation(gl.MAX); gl.blendFunc(gl.ONE, gl.ONE);
    for (let i = 0; i < list.length; i += 24) { const k = list.slice(i, i + 24), A = new Float32Array(96), B = new Float32Array(96), N = new Float32Array(96); k.forEach((d, j) => { A.set(d[0], j * 4); B.set(d[1], j * 4); N.set(d[2], j * 4); });
      this.use('dab', { uA: A, uB: B, uN: N, uCount: k.length, uHard: hard, uTexel: this.texel, uMirror: this.mirror, uLimit: this.stroke.limit, uJ: this.jointArray }, { uPos: this.pos, uNor: this.nor }); this.quad(); }
    gl.blendEquation(gl.FUNC_ADD); gl.disable(gl.BLEND); this.changed();
  }
  fill(what, which) { this.target(this.maskB); this.use('fill', { uWhat: what, uWhich: which, uMirror: this.mirror, uLimit: -1, uJ: this.jointArray }, { uPos: this.pos }); this.quad(); this.changed(); }
  preview() {
    const s = this.stroke, l = s.layer; this.target(this.tmp.b); const st = s.stamp || {};
    this.use('apply', { ...this.materialValues(s.material), uOpacity: s.opacity, uMode: s.mode, uMirror: this.mirror && !st.single, uTint: !!st.tint, uFlip: st.flip !== false, uSc: st.c, uSt: st.t, uSb: st.b, uSn: st.n, uSs: st.size }, { uPos: this.pos, uNor: this.nor, uOrig: this.orig, uMask: this.mask, uColour: l.c, uFinish: l.f, uStamp: st.tex });
    this.quad(); return this.tmp;
  }
  read(b, x, y, w, h, i = 0) { const gl = this.gl, o = new Uint8Array(w * h * 4); gl.bindFramebuffer(gl.FRAMEBUFFER, b); gl.readBuffer(gl.COLOR_ATTACHMENT0 + i); gl.readPixels(x, y, w, h, gl.RGBA, gl.UNSIGNED_BYTE, o); return o; }
  cancel() { this.stroke = null; this.changed(); }
  commit() { // lays the stroke into its layer and remembers the tiles it changed
    const s = this.stroke, gl = this.gl, n = this.size; if (!s) return false; const l = s.layer; this.preview();
    const now = [this.read(this.tmp.b, 0, 0, n, n, 0), this.read(this.tmp.b, 0, 0, n, n, 1)], was = [this.read(l.b, 0, 0, n, n, 0), this.read(l.b, 0, 0, n, n, 1)];
    const N = now.map((x) => new Uint32Array(x.buffer)), W = was.map((x) => new Uint32Array(x.buffer)), tiles = [];
    const cut = (a, x, y) => { const o = new Uint32Array(TILE * TILE); for (let r = 0; r < TILE; r++) o.set(a.subarray((y + r) * n + x, (y + r) * n + x + TILE), r * TILE); return new Uint8Array(o.buffer); };
    for (let y = 0; y < n; y += TILE) for (let x = 0; x < n; x += TILE) { let d = false; for (let r = y; r < y + TILE && !d; r++) for (let i = r * n + x, e = i + TILE; i < e; i++) if (N[0][i] !== W[0][i] || N[1][i] !== W[1][i]) { d = true; break; }
      if (d) tiles.push({ x, y, was: [cut(W[0], x, y), cut(W[1], x, y)], now: [cut(N[0], x, y), cut(N[1], x, y)] }); }
    this.stroke = null; if (!tiles.length) { this.changed(); return false; }
    const put = (k) => { for (const t of tiles) [l.c, l.f].forEach((q, i) => { gl.bindTexture(gl.TEXTURE_2D, q); gl.texSubImage2D(gl.TEXTURE_2D, 0, t.x, t.y, TILE, TILE, gl.RGBA, gl.UNSIGNED_BYTE, t[k][i]); }); l.changed = true; this.changed(); };
    put('now'); this.remember({ undo: () => put('was'), redo: () => put('now'), bytes: tiles.length * TILE * TILE * 16, what: s.what }); return true;
  }
  remember(u) { this.redos.forEach((r) => r.drop?.()); this.redos = []; this.undos.push({ bytes: 0, ...u }); let b = this.undos.reduce((a, x) => a + x.bytes, 0); while (b > UNDO_BYTES || this.undos.length > 200) { const x = this.undos.shift(); b -= x.bytes; } this.onchange?.(); }
  undo() { const u = this.undos.pop(); if (!u) return null; u.undo(); this.redos.push(u); this.changed(); this.onchange?.(); return u; }
  redo() { const u = this.redos.pop(); if (!u) return null; u.redo(); this.undos.push(u); this.changed(); this.onchange?.(); return u; }

  // the connected region of like colour around a texel; pieces are joined where they meet on the body
  flood(x0, y0, tolerance) {
    if (this.stale) this.composite(true); const n = this.size, P = this.places(), C = this.read(this.comp[0].b, 0, 0, n, n), on = (i) => P[i * 4 + 3] > 0;
    if (!this.links) { const cell = this.texel * 2.5, map = new Map(), rim = [], key = (a, b, c) => (a + 2048) * 16777216 + (b + 2048) * 4096 + c + 2048;
      for (let y = 1; y < n - 1; y++) for (let x = 1; x < n - 1; x++) { const i = y * n + x; if (on(i) && !(on(i - 1) && on(i + 1) && on(i - n) && on(i + n))) { rim.push(i); const k = key(Math.floor(P[i * 4] / cell), Math.floor(P[i * 4 + 1] / cell), Math.floor(P[i * 4 + 2] / cell)); const l = map.get(k); if (l) l.push(i); else map.set(k, [i]); } }
      this.links = new Map(); for (const i of rim) { const p = [P[i * 4], P[i * 4 + 1], P[i * 4 + 2]], c = p.map((v) => Math.floor(v / cell)), out = [];
        for (let a = -1; a < 2; a++) for (let b = -1; b < 2; b++) for (let d = -1; d < 2; d++) for (const j of map.get(key(c[0] + a, c[1] + b, c[2] + d)) || []) if ((Math.abs(j % n - i % n) > 3 || Math.abs((j - i) / n) > 3) && Math.hypot(P[j * 4] - p[0], P[j * 4 + 1] - p[1], P[j * 4 + 2] - p[2]) < cell) out.push(j);
        if (out.length) this.links.set(i, out); } }
    const s = y0 * n + x0, ref = [C[s * 4], C[s * 4 + 1], C[s * 4 + 2]], t = tolerance * tolerance * 3 * 65025, seen = new Uint8Array(n * n), M = new Uint32Array(n * n), stack = [];
    const like = (i) => { const a = C[i * 4] - ref[0], b = C[i * 4 + 1] - ref[1], c = C[i * 4 + 2] - ref[2]; return a * a + b * b + c * c <= t; };
    const add = (i) => { if (!seen[i] && P[i * 4 + 3] !== 0) { seen[i] = 1; if (like(i)) stack.push(i); else M[i] = 0x01010101; } };
    const start = [s]; if (this.mirror) { const m = this.nearest([-P[s * 4], P[s * 4 + 1], P[s * 4 + 2]]); if (m >= 0) start.push(m); }
    start.forEach(add); while (stack.length) { const i = stack.pop(), x = i % n; M[i] = 0xffffffff; if (x) add(i - 1); if (x < n - 1) add(i + 1); if (i >= n) add(i - n); if (i < n * (n - 1)) add(i + n); const l = this.links.get(i); if (l) for (const j of l) add(j); }
    const gl = this.gl; for (let i = 0; i < M.length; i++) if (M[i] === 0x01010101) M[i] = 0x90909090;  // the edge texel half: no fringe of the old colour
    gl.bindTexture(gl.TEXTURE_2D, this.mask); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, n, n, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array(M.buffer)); this.changed();
  }
  nearest(p) { const P = this.places(); let best = 1e9, at = -1; for (let i = 0; i < P.length; i += 4) { if (P[i + 3] <= 0) continue; const d = (P[i] - p[0]) ** 2 + (P[i + 1] - p[1]) ** 2 + (P[i + 2] - p[2]) ** 2; if (d < best) { best = d; at = i / 4; } } return best < 1e-3 ? at : -1; }

  // ---------------------------------------------------------------- looking
  areas() { const w = this.canvas.width, h = this.canvas.height, x = this.mode === '3d' ? w : this.mode === 'flat' ? 0 : Math.round(w * this.split); return { solid: { x: 0, w: x, h }, flat: { x, w: w - x, h } }; }
  matrices(w, h) {
    const c = this.cam, cy = Math.cos(c.yaw), sy = Math.sin(c.yaw), cp = Math.cos(c.pitch), sp = Math.sin(c.pitch), f = [sy * cp, sp, cy * cp], e = c.at.map((v, i) => v + f[i] * c.dist), r = [cy, 0, -sy], u = cross(f, r);
    const view = new Float32Array([r[0], u[0], f[0], 0, r[1], u[1], f[1], 0, r[2], u[2], f[2], 0, -dot(r, e), -dot(u, e), -dot(f, e), 1]), k = 1 / Math.tan(c.fov / 2), n = .02, z = 20;
    return { view, proj: new Float32Array([k * h / w, 0, 0, 0, 0, k, 0, 0, 0, 0, -(z + n) / (z - n), -1, 0, 0, -2 * z * n / (z - n), 0]), right: r, up: u };
  }
  moved() { this.ids = null; this.dirty = true; }
  drawModel(prog, extra, w, h) {
    const gl = this.gl, m = this.matrices(w, h), L = this.model.L; gl.enable(gl.DEPTH_TEST); gl.depthFunc(gl.LEQUAL);
    for (const hull of prog === 'view' && this.look === 0 ? [0, .003] : [0]) { gl[hull ? 'enable' : 'disable'](gl.CULL_FACE); gl.cullFace(gl.FRONT);
      for (const s of L.sections) { if (hull && !s.outline) continue;
        this.use(prog, { uProjM: m.proj, uView: m.view, uTint: s.tint, uLight: SUN, uShade: s.mode, uHull: hull, uLook: this.look, uMirror: this.mirror, uRing: [0, 0, 0, 0], ...extra }, { uTex: this.comp[0].c, uFinish: this.comp[0].f, uBall: this.spheres[s.sphere], uInk: this.spheres.us_char_spheremap_ink, uSoft: this.spheres[this.model.info.soft || 'us_char_spheremap_noink_3'] });
        gl.bindVertexArray(this.vao); gl.drawElements(gl.TRIANGLES, s.indices, gl.UNSIGNED_INT, s.index * 4); } }
    gl.disable(gl.CULL_FACE); gl.disable(gl.DEPTH_TEST);
  }
  screen(w, h) { // smoothed: drawn with four samples
    const gl = this.gl; if (this.ms && this.ms.w === w && this.ms.h === h) return this.ms; if (this.ms) { gl.deleteFramebuffer(this.ms.b); this.ms.r.forEach((x) => gl.deleteRenderbuffer(x)); }
    const b = gl.createFramebuffer(), r = [gl.createRenderbuffer(), gl.createRenderbuffer()]; gl.bindFramebuffer(gl.FRAMEBUFFER, b);
    [[gl.RGBA8, gl.COLOR_ATTACHMENT0], [gl.DEPTH_COMPONENT24, gl.DEPTH_ATTACHMENT]].forEach(([f, a], i) => { gl.bindRenderbuffer(gl.RENDERBUFFER, r[i]); gl.renderbufferStorageMultisample(gl.RENDERBUFFER, 4, f, w, h); gl.framebufferRenderbuffer(gl.FRAMEBUFFER, a, gl.RENDERBUFFER, r[i]); }); return this.ms = { b, r, w, h };
  }
  draw(ring) {
    if (!this.model || !this.layers.length) return; if (this.stale) this.composite(); const gl = this.gl, { solid, flat } = this.areas(), H = this.canvas.height;
    if (solid.w) { const s = this.screen(solid.w, H); this.target(s.b, solid.w, H); const b = this.look === 1 ? [.2, .21, .24] : [.36, .42, .5]; gl.clearColor(...b, 1); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT); this.drawModel('view', { uRing: ring || [0, 0, 0, 0] }, solid.w, H);
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, s.b); gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, null); gl.blitFramebuffer(0, 0, solid.w, H, 0, 0, solid.w, H, gl.COLOR_BUFFER_BIT, gl.NEAREST); }
    if (flat.w) { this.target(null, 1, 1); gl.viewport(flat.x, 0, flat.w, H); const f = this.flatBox(); this.use('flat', { uOff: [flat.x + f.x, H - f.y - f.s], uSize: [f.s, f.s], uZoom: 1, uRing: ring || [0, 0, 0, 0], uMirror: this.mirror }, { uTex: this.comp[0].c, uPos: this.pos }); this.quad(); }
    this.dirty = false;
  }
  flatBox() { const { flat } = this.areas(), base = Math.min(flat.w, flat.h) * .96, s = base * this.flat.zoom; return { s, x: (flat.w - s) / 2 + this.flat.x * s, y: (flat.h - s) / 2 + this.flat.y * s }; }
  pickBuffers() { // for each pixel of the 3D view: where on the picture and on the body
    if (this.ids) return this.ids; const gl = this.gl, { solid } = this.areas(), w = solid.w, h = this.canvas.height; if (!w) return null;
    if (!this.idb || this.idb.w !== w || this.idb.h !== h) { if (this.idb) { gl.deleteFramebuffer(this.idb.b); this.idb.t.forEach((t) => gl.deleteTexture(t)); gl.deleteRenderbuffer(this.idb.z); }
      const t = [this.tex(w, h, gl.RGBA32F), this.tex(w, h, gl.RGBA32F)], b = this.fbo(...t), z = gl.createRenderbuffer(); gl.bindRenderbuffer(gl.RENDERBUFFER, z); gl.renderbufferStorage(gl.RENDERBUFFER, gl.DEPTH_COMPONENT24, w, h); gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, z); this.idb = { t, b, z, w, h }; }
    this.target(this.idb.b, w, h); gl.clearColor(0, 0, 0, 0); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT); this.drawModel('id', {}, w, h);
    const uv = new Float32Array(w * h * 4), at = new Float32Array(w * h * 4); gl.bindFramebuffer(gl.FRAMEBUFFER, this.idb.b); gl.readBuffer(gl.COLOR_ATTACHMENT0); gl.readPixels(0, 0, w, h, gl.RGBA, gl.FLOAT, uv); gl.readBuffer(gl.COLOR_ATTACHMENT1); gl.readPixels(0, 0, w, h, gl.RGBA, gl.FLOAT, at); return this.ids = { uv, at, w, h };
  }
  // what is under a pixel of the canvas (from its top left corner)
  pick(x, y) {
    const { solid } = this.areas(), n = this.size; x = Math.floor(x); y = Math.floor(y); if (x < 0 || y < 0 || x >= this.canvas.width || y >= this.canvas.height) return null; const flat = x >= solid.w; let u, v, p;
    if (!flat) { const b = this.pickBuffers(); if (!b) return null; const i = ((b.h - 1 - y) * b.w + x) * 4; if (!b.uv[i + 3]) return null; u = b.uv[i]; v = b.uv[i + 1]; p = [b.at[i], b.at[i + 1], b.at[i + 2]]; }
    else { const f = this.flatBox(); u = (x - solid.w - f.x) / f.s; v = (y - f.y) / f.s; if (u < 0 || v < 0 || u >= 1 || v >= 1) return null; }
    const tx = Math.min(n - 1, Math.floor(u * n)), ty = Math.min(n - 1, Math.floor(v * n)), P = this.places(), i = (ty * n + tx) * 4; if (flat) { if (P[i + 3] <= 0) return null; p = [P[i], P[i + 1], P[i + 2]]; }
    return { p, x: tx, y: ty, flat, section: Math.abs(P[i + 3]), region: this.region(p), n: this.normal(tx, ty) };
  }
  normal(x, y) { if (!this.norCpu || this.norCpu.of !== this.nor) { const gl = this.gl, a = new Float32Array(this.size * this.size * 4); gl.bindFramebuffer(gl.FRAMEBUFFER, this.maps.b); gl.readBuffer(gl.COLOR_ATTACHMENT1); gl.readPixels(0, 0, this.size, this.size, gl.RGBA, gl.FLOAT, a); this.norCpu = { of: this.nor, a }; } const i = (y * this.size + x) * 4, a = this.norCpu.a; return norm([a[i], a[i + 1], a[i + 2]]); }
  colour(x, y) { if (this.stale) this.composite(); const c = this.read(this.comp[0].b, x, y, 1, 1); return '#' + [0, 1, 2].map((i) => c[i].toString(16).padStart(2, '0')).join(''); }
  exportPixels() { this.composite(true); const n = this.size, o = new Uint8Array(n * n * 8 + 65536); o.set(this.read(this.comp[0].b, 0, 0, n, n, 0)); o.set(this.read(this.comp[0].b, 0, 0, n, n, 1), n * n * 4); o.set(this.icon(), n * n * 8); return o; }
  // a small picture of a material or of the model, as an address for an <img>
  shot(w, h, how) {
    const gl = this.gl, t = this.tex(w, h), b = this.fbo(t), c = document.createElement('canvas'); c.width = w; c.height = h; how(b); const px = this.read(b, 0, 0, w, h); gl.deleteFramebuffer(b); gl.deleteTexture(t);
    const d = new ImageData(w, h); for (let y = 0; y < h; y++) d.data.set(px.subarray((h - 1 - y) * w * 4, (h - y) * w * 4), y * w * 4); for (let i = 3; i < d.data.length; i += 4) d.data[i] = 255; c.getContext('2d').putImageData(d, 0, 0); return c;
  }
  swatch(m, w = 72) { return this.shot(w, w, (b) => { this.target(b, w, w); const v = this.materialValues({ ...m, proj: 1, scale: Math.max(m.scale * .55, 14) }); this.use('swatch', { ...v, uTexel: .16 / w, uSize: [w, w] }); this.quad(); }); }
  // the picture for the game's costume page, in the blue of its own: 128 x 128 RGBA
  icon() {
    const pose = this.pose; if (!pose) this.setPose(1); const big = this.thumb(512, 512, { yaw: .28, pitch: .04, dist: 1.15, at: [0, .47, 0] }); if (!pose) this.setPose(pose);
    const c = document.createElement('canvas'); c.width = c.height = 128; const x = c.getContext('2d'); x.imageSmoothingQuality = 'high'; x.drawImage(big, 0, 0, 128, 128); const d = x.getImageData(0, 0, 128, 128).data;
    for (let i = 0; i < d.length; i += 4) { const l = Math.min(1, (d[i] * .4 + d[i + 1] * .42 + d[i + 2] * .18) / 255 * 1.15); d[i] = 116 * l; d[i + 1] = 206 * l; d[i + 2] = 246 * l; } return new Uint8Array(d.buffer);
  }
  thumb(w = 300, h = 400, view = { yaw: .45, pitch: .05, dist: 4.1, at: [0, -.15, 0] }) {
    const cam = this.cam, look = this.look; if (this.stale) this.composite(true); this.cam = { ...cam, ...view }; this.look = 0;
    const c = this.shot(w, h, (b) => { const s = this.screen(w, h); this.target(s.b, w, h); this.gl.clearColor(.36, .42, .5, 1); this.gl.clear(this.gl.COLOR_BUFFER_BIT | this.gl.DEPTH_BUFFER_BIT); this.drawModel('view', {}, w, h); const gl = this.gl; gl.bindFramebuffer(gl.READ_FRAMEBUFFER, s.b); gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, b); gl.blitFramebuffer(0, 0, w, h, 0, 0, w, h, gl.COLOR_BUFFER_BIT, gl.NEAREST); });
    this.cam = cam; this.look = look; this.dirty = true; return c;
  }
}
