#!/usr/bin/env python3
"""The first half of assets/papers.bin (tools/papers.py): the hero, the hero's suit on a much bigger body and the Green Goblin, posed, for Blender.

  python tools/papers_models.py OUT_FOLDER      -> <name>.npz (places, triangles, texture coordinates) and <name>.png

From the player's own data (data/packs/amalga_xb.pak, tex_2k). Peter's swing is one picture of the game's own movement: agent knob
"skinlog 1" while he swings, one record of agent/skin.bin kept as extracted/papers/swing.bin; without it a pose made here.
Sizes in metres: Peter 1.72, the other 1.92, the Goblin as the game's model is and a fifth more. Game content: never publish what this writes."""
import os, struct, sys
import numpy as np
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path[:0] = [HERE, os.path.join(HERE, 'suit_painter')]
from ui_textures import packs, decode
from ui_upscale import fnv
from city_far import u32, mesh_files, find_textures
from extract import lod, floats, normals, picture_2k, PAK

def unit(v): return v / max(np.linalg.norm(v), 1e-9)
def about(axis, a):
    x, y, z = unit(np.array(axis, float)); c, s = np.cos(a), np.sin(a); k = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
    return np.eye(3) + s * k + (1 - c) * k @ k
def onto(a, b):
    a, b = unit(a), unit(b); x = np.cross(a, b); c = float(a @ b)
    return about(x if np.linalg.norm(x) > 1e-6 else [0, 0, 1], np.arctan2(np.linalg.norm(x), c))

# side 0 is at -x, side 1 at +x; it looks to +z
HERO = dict(trunk=[0, 1, 2, 3, 4, 5], clav=(7, 31), upper=(8, 32), fore=(9, 33), hand=(10, 34), fingers=((11, 12, 13), (14, 15, 16), (17, 18, 19), (20, 21, 22), (23, 24, 25)), off=24,
            thigh=(58, 62), calf=(59, 63), foot=(60, 64), toe=(61, 65), more={6: 5, 27: 7, 51: 31, 30: 3, 54: 3, 28: 9, 29: 9, 52: 33, 53: 33, 26: 10, 50: 34, 55: 3, 56: 2, 57: 1})
GOBLIN = dict(trunk=[0, 1, 2, 3, 4, 5], clav=(7, 29), upper=(8, 30), fore=(9, 31), hand=(10, 32), fingers=((11, 12, 13), (14, 15, 16), (17, 18, 19), (20, 21, 22), (23, 24, 25)), off=22,
              thigh=(51, 63), calf=(52, 64), foot=(53, 65), toe=None, more={6: 5, 27: 9, 28: 9, 49: 31, 50: 31, 26: 10, 48: 32, **{i: 53 for i in range(54, 63)}, **{i: 65 for i in range(66, 75)}})

class Body:
    def __init__(self, pack, mesh, bones):
        d = pack; self.b = bones; secs, rest = lod(d, mesh_files(d)[mesh][0]); self.rest = rest.astype(float)
        self.v, self.t, self.uv, self.w, self.i, self.tex = [], [], [], [], [], []; n = 0
        for s in secs:
            v = s['v']; w = v[:, 28:32].astype(float); w /= np.maximum(w.sum(1, keepdims=True), 1)
            names = np.append(s['bones'], np.zeros(256 - len(s['bones']), int))
            self.v.append(floats(v, 0, 3).astype(float)); self.uv.append(floats(v, 16, 2)); self.w.append(w); self.i.append(names[np.where(w > 0, v[:, 24:28], 0)])
            self.t.append(s['t'] + n); self.tex.append(np.full(len(s['t']), s['texture'], np.int64)); n += len(v)
        for k in ('v', 't', 'uv', 'w', 'i', 'tex'): setattr(self, k, np.concatenate(getattr(self, k)))
        up = {}
        T = bones['trunk']
        for a, b in zip(T, T[1:]): up[b] = a
        for k in (0, 1):
            up.update({bones['clav'][k]: T[3], bones['upper'][k]: bones['clav'][k], bones['fore'][k]: bones['upper'][k], bones['hand'][k]: bones['fore'][k], bones['thigh'][k]: 0, bones['calf'][k]: bones['thigh'][k], bones['foot'][k]: bones['calf'][k]})
            if bones['toe']: up[bones['toe'][k]] = bones['foot'][k]
            for f in bones['fingers']:
                a = bones['hand'][k]
                for j in f: up[j + k * bones['off']] = a; a = j + k * bones['off']
        up.update(bones['more']); up[0] = -1; self.up = up
        self.order = []
        while len(self.order) < len(up): self.order += [i for i in up if i not in self.order and (up[i] < 0 or up[i] in self.order)]
        self.scale = {i: np.eye(3) for i in up}; self.new = self.rest.copy()
    def grow(self, wide, limbs, legs, neck, head, long):
        """the same suit on a bigger body: each bone thicker across, the shoulders farther apart"""
        b = self.b; r = self.rest; S = self.scale
        def across(i, j, k, l=1.0): d = unit(r[j] - r[i]); return k * np.eye(3) + (l - k) * np.outer(d, d)
        for j, i in enumerate(b['trunk'][:4]): S[i] = np.diag([wide[j], long, wide[j] * 0.97])
        S[b['trunk'][4]] = np.diag([neck, 1.0, neck]); S[b['trunk'][5]] = np.eye(3) * head
        for k in (0, 1):
            S[b['clav'][k]] = np.diag([wide[3], wide[3] * 0.95, wide[3]])
            S[b['upper'][k]] = across(b['upper'][k], b['fore'][k], limbs, long); S[b['fore'][k]] = across(b['fore'][k], b['hand'][k], limbs * 0.98, long)
            S[b['thigh'][k]] = across(b['thigh'][k], b['calf'][k], legs, long); S[b['calf'][k]] = across(b['calf'][k], b['foot'][k], legs * 0.95, long)
            S[b['foot'][k]] = np.eye(3) * 1.25; S[b['hand'][k]] = np.eye(3) * 1.32
        for i in self.order:
            p = self.up[i]
            if i in b['more'] or (p >= 0 and i not in b['trunk'] and np.allclose(S[i], np.eye(3))): S[i] = S[p]
            if p >= 0: self.new[i] = self.new[p] + S[p] @ (r[i] - r[p])
    def pose(self, turns, aims):
        """turns: bone -> a turn in the world, on top of the parent's; aims: bone -> (its end's bone, the way it goes, a twist about it)"""
        R, p = {}, {}
        for i in self.order:
            a = self.up[i]; R[i] = np.eye(3) if a < 0 else R[a]; p[i] = np.zeros(3) if a < 0 else p[a] + R[a] @ (self.new[i] - self.new[a])
            if i in turns: R[i] = turns[i] @ R[i]
            if i in aims:
                j, way, twist = aims[i]; R[i] = about(way, twist) @ onto(R[i] @ (self.new[j] - self.new[i]), np.array(way, float)) @ R[i]
        out = np.zeros_like(self.v)
        for c in range(4):
            for i in np.unique(self.i[:, c]):
                k = (self.i[:, c] == i) & (self.w[:, c] > 0); i = int(i)
                out[k] += self.w[k, c][:, None] * (p[i] + (self.v[k] - self.rest[i]) @ (R[i] @ self.scale[i]).T)
        self.p = p; return out

X, Y, Z = np.eye(3)

def limb(b, k, upper, fore, thigh, calf, foot, twist=(0, 0, 0, 0)):
    a = {b['upper'][k]: (b['fore'][k], upper, twist[0]), b['fore'][k]: (b['hand'][k], fore, twist[1]), b['thigh'][k]: (b['calf'][k], thigh, twist[2]), b['calf'][k]: (b['foot'][k], calf, twist[3])}
    if b['toe'] and foot is not None: a[b['foot'][k]] = (b['toe'][k], foot, 0)
    return a

def stand(body):
    """upright over something, the head down, the arms hanging away from the body"""
    b = body.b; T = b['trunk']
    turns = {T[1]: about(X, 0.05), T[2]: about(X, 0.06), T[3]: about(X, 0.04), T[4]: about(X, -0.10), T[5]: about(Y, 0.30) @ about(X, 0.10)}
    aims = {}
    aims.update(limb(b, 0, (-0.50, -0.86, 0.02), (-0.14, -0.95, 0.30), (-0.26, -0.96, 0.10), (-0.10, -0.98, -0.10), (-0.42, -0.42, 0.85)))
    aims.update(limb(b, 1, (0.50, -0.86, 0.06), (0.10, -0.93, 0.36), (0.30, -0.95, 0.02), (0.12, -0.98, -0.12), (0.42, -0.42, 0.85)))
    return turns, aims

def loom(body):
    """heavy and low at a roof's edge: one fist down before him, the head up, straight at whoever looks"""
    b = body.b; T = b['trunk']
    turns = {T[0]: about(Y, -0.12) @ about(X, 0.80), T[1]: about(X, 0.16), T[2]: about(X, 0.18), T[3]: about(X, 0.08), T[4]: about(X, -0.52), T[5]: about(Y, 0.05) @ about(X, -0.60)}
    aims = {}
    aims.update(limb(b, 0, (-0.26, -0.95, 0.12), (0.10, -0.99, 0.02), (-0.70, 0.02, 0.70), (0.02, -0.93, -0.36), (-0.50, -0.30, 0.82)))
    aims.update(limb(b, 1, (0.66, -0.70, 0.10), (0.05, -0.72, 0.62), (0.74, 0.04, 0.66), (0.04, -0.95, -0.30), (0.55, -0.30, 0.80)))
    return turns, aims

def swing(body):
    b = body.b; T = b['trunk']; turns = {T[0]: about(Z, -0.35) @ about(X, 0.15), T[5]: about(X, -0.25)}; aims = {}
    aims.update(limb(b, 1, (0.60, 0.80, 0.10), (0.55, 0.83, 0.05), (0.10, -0.95, -0.30), (-0.05, -0.55, -0.83), (0.1, -0.8, -0.5)))
    aims.update(limb(b, 0, (-0.75, -0.60, 0.20), (-0.60, -0.55, 0.55), (-0.45, -0.75, 0.50), (-0.35, -0.92, -0.15), (-0.2, -0.9, 0.3)))
    return turns, aims

def of_the_game(body, mesh, pack, file):
    """the pose of one record of the agent's skin.bin, about the hips"""
    b = open(file, 'rb').read(); n = struct.unpack_from('<I', b)[0]; m = np.frombuffer(b, '<f4', (n + 1) * 16, 4).reshape(-1, 4, 4).astype(float)
    h, p, _ = mesh_files(pack)[mesh][0]; rest = np.frombuffer(pack, '<f4', n * 16, h + u32(pack, p + 0x14)).reshape(n, 4, 4).astype(float)
    sk = np.linalg.inv(rest) @ m[1:]; v = np.c_[body.v, np.ones(len(body.v))]
    out = sum(body.w[:, c][:, None] * np.einsum('ij,ijk->ik', v, sk[body.i[:, c]]) for c in range(4))[:, :3] - m[1, 3, :3]
    ahead = m[0, 2, :3] * [1, 0, 1]; ahead /= np.linalg.norm(ahead); turn = np.array([[ahead[2], 0, -ahead[0]], [0, 1, 0], ahead])
    body.p = {i: turn @ (m[i + 1, 3, :3] - m[1, 3, :3]) for i in range(n)}
    return out @ turn.T

def lie(body):
    """on his back, an arm thrown up, one knee a little bent, the head fallen to the side"""
    b = body.b; T = b['trunk']; down = about(X, -np.pi / 2 + 0.24)
    turns = {T[0]: about(Y, 0.10) @ down, T[2]: about(Z, 0.10), T[4]: about(Z, 0.25), T[5]: about(Z, 0.55) @ about(X, -0.10)}
    aims = {}                                   # lying: up of the body is -z, its front +y
    aims.update(limb(b, 0, (-0.80, -0.13, -0.45), (-0.55, 0.04, -0.80), (-0.30, 0.0, 0.95), (-0.10, -0.24, 0.96), None))
    aims.update(limb(b, 1, (0.93, -0.16, 0.25), (0.80, 0.0, 0.60), (0.35, 0.60, 0.74), (0.10, -0.80, 0.62), None))
    return turns, aims

def main():
    out = sys.argv[1]; os.makedirs(out, exist_ok=True); P = {n: x for n, x in packs(PAK) if n in ('ULTIMATE_SPIDERMAN', 'CH_VWR_GREEN_GOBLIN')}
    def save(name, body, places, **more):
        np.savez(f'{out}/{name}.npz', v=places.astype(np.float32), t=body.t, uv=body.uv, tex=body.tex, **more)
        print(name, places.min(0).round(2), places.max(0).round(2))
    for n, d in P.items():
        for h, t in find_textures(d).items():
            if isinstance(t, list) or h not in (0x02eb5fd4, 0x0886002b, 0xaff0b3eb, 0x4c9a4a8c): continue
            w, H, f, dat, pal = t; px = decode(w, H, f, dat, pal); fine = picture_2k('%016x' % fnv(dat if f.startswith('DXT') else px[..., [2, 1, 0, 3]].tobytes()))
            (fine or Image.fromarray(px)).convert('RGB').save(f'{out}/{h:08x}.png'); print('%08x' % h, (fine or Image.fromarray(px)).size)
    def hero(big):
        h = Body(P['ULTIMATE_SPIDERMAN'], 0xeef8a4b7, HERO)
        if big: h.grow((1.24, 1.34, 1.46, 1.50), 1.52, 1.36, 1.85, 1.05, 1.0)
        return h
    h = hero(False); own = os.path.join(os.path.dirname(HERE), 'extracted', 'papers', 'swing.bin')
    v = of_the_game(h, 0xeef8a4b7, P['ULTIMATE_SPIDERMAN'], own) if os.path.exists(own) else h.pose(*swing(h))
    save('peter_swing', h, v, hands=np.array([h.p[k] for k in HERO['hand']]))
    h = hero(True); save('big_loom', h, h.pose(*loom(h))); h = hero(True); save('big_stand', h, h.pose(*stand(h)))
    g = Body(P['CH_VWR_GREEN_GOBLIN'], 0x4c99829b, GOBLIN); save('goblin_lie', g, g.pose(*lie(g)))

if __name__ == '__main__': main()
