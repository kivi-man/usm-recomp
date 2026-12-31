#!/usr/bin/env python3
"""assets/peter_head.bin: Peter Parker's bare head for Spider-Man without his mask (sdk/runtime/gpu/unmasked.cpp).

  python -I tools/peter_head.py [assets folder]      (default dist-retail/assets)

Everything comes from the player's own retail files: the head of the pack PETER_PARKER (skin, face, lashes, eyes, hair) out of
data/packs/amalga_xb.pak, its pictures from tex_2k where that has them. It is the same head as the unmasked Spider-Man
(CH_USM_PETERHEAD) of the October 2005 debug build has, only at another place: OFFSET puts it where that one is on the suit's body.
Game content: never publish the file.

PHD1, numbers of parts and pictures; a part: 12 numbers (vertices, indices, picture, sphere, outline 0/1, mode, tint 3 floats, lids,
0, 0), its vertices (32 bytes as the game's; bones 0 head, 1 neck, 2 chest), indices (uint16 triangles, padded to 4 bytes), then
for each vertex that blinking moves its number and its place with the eye shut (uint32, 3 floats); a picture: width, height, levels, format
(0 RGBA, 1 BC7), bytes, the data."""
import os, re, struct, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path[:0] = [HERE, os.path.join(HERE, 'suit_painter')]
from ui_textures import packs, decode
from ui_upscale import fnv
import tex_pack
from city_far import mesh_files, find_textures
from extract import lod, floats

OFFSET = np.array([0.0006, 0.0011, 0.0190], np.float32)
MESH = 0xbdac9c74
PARTS = (0, 1, 6, 7, 2)            # skin, face, lashes and brows, eyes, hair
BONES = {6: 0, 5: 1, 4: 1, 3: 2, 8: 2, 32: 2}
BLINK = 20

def collar(p): return np.interp(p[:, 2], [-0.025, 0.005, 0.02, 0.042], [0.562, 0.535, 0.518, 0.4855])   # as Above() in unmasked.cpp

def blink(packs_of):
    """the game's own shut eyes for this mesh: shape 20 of the 40 its cut scenes' face files (type 3 in an XBXM) have for it.
    {part: how far each point goes}. A shape is per part runs of (how many, how many to leave out after them), the moves of the many"""
    for d in packs_of:
        for m in re.finditer(rb'XBXM\x01\x16\0\0', d):
            h = m.start(); u = lambda o: struct.unpack_from('<I', d, h + o)[0]
            for i in range(u(8)):
                e = u(12) + 12 * i
                if d[h + e + 3] != 3 or u(u(e + 4)) != MESH: continue
                p = u(e + 4); parts, at = u(u(p + 8) + 12 * BLINK + 4), u(u(p + 8) + 12 * BLINK + 8); out = {}
                for n in range(parts):
                    many, _, q = struct.unpack_from('<3I', d, h + at + 0x88 * n)
                    if not q: continue
                    move = np.zeros((many, 3), np.float32); k = 0; q += h
                    while k < many:
                        c, leave = struct.unpack_from('<2H', d, q); q += 4
                        if not c and not leave: break
                        move[k:k + c] = np.frombuffer(d, '<f4', c * 3, q).reshape(c, 3); q += 12 * c; k += c + leave
                    out[n] = move
                return out
    return {}

def split(v, p, t, under):
    """the triangles cut in two along the collar's line, or so far under it"""
    v, p, new, made = list(v), list(p), [], {}; d = list(collar(np.array(p)) - np.array(p)[:, 1] - under)
    def between(a, b):
        k = (min(a, b), max(a, b))
        if k not in made:
            a, b = k; f = d[a] / (d[a] - d[b]); x = v[a if f < 0.5 else b].copy(); uv = [np.frombuffer(v[i][16:24].tobytes(), '<f4') for i in k]
            x[16:24] = np.frombuffer((uv[0] + (uv[1] - uv[0]) * f).astype('<f4').tobytes(), np.uint8)
            made[k] = len(v); v.append(x); p.append((p[a] + (p[b] - p[a]) * f).astype(np.float32)); d.append(0.0)
        return made[k]
    for tri in t:
        rings = ([], [])
        for j in range(3):
            a, b = int(tri[j]), int(tri[(j + 1) % 3])
            for k in ((0, 1) if d[a] == 0 else (int(d[a] > 0),)): rings[k].append(a)
            if d[a] * d[b] < 0: m = between(a, b); rings[0].append(m); rings[1].append(m)
        for ring in rings: new += [(ring[0], ring[j], ring[j + 1]) for j in range(1, len(ring) - 1)]
    return np.array(v), np.array(p, np.float32), np.array(new)

def main():
    assets = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(HERE), 'dist-retail', 'assets')
    P, scenes = {}, []
    for n, x in packs(os.path.join(assets, 'data', 'packs', 'amalga_xb.pak')):
        if n in ('PETER_PARKER', 'ULTIMATE_SPIDERMAN', 'GAME', 'CITY_ARENA'): P[n] = x
        elif n in ('S10_P3', 'S10_P6', 'S02_IGC1_PACK') and not scenes: scenes.append(x)
    shape = blink(scenes)
    d = P['PETER_PARKER']; tex = {}
    for x in [d] + list(P.values()):
        for h, t in find_textures(x).items():
            if not isinstance(t, list): tex.setdefault(h, t)
    secs, _ = lod(d, mesh_files(d)[MESH][0]); pictures, parts = [], []
    def picture(h):
        if h not in pictures: pictures.append(h)
        return pictures.index(h)
    for n in PARTS:
        s = secs[n]; v = s['v'].copy(); p = floats(v, 0, 3) - OFFSET; t = s['t']
        if n in PARTS[:2]:             # his jacket hides that the throat lies deeper than the suit's collar: up to it
            throat = np.clip((0.53 - p[:, 1]) / 0.045, 0, 1) * np.clip((p[:, 2] - 0.005) / 0.02, 0, 1) * np.clip((0.055 - np.abs(p[:, 0])) / 0.03, 0, 1)
            p[:, 2] += (0.0155 * throat * throat * (3 - 2 * throat)).astype(np.float32)
        above = (p[:, 1] - collar(p) > -0.035) & (np.abs(p[:, 0]) < 0.2)
        t = t[above[t].all(1)]
        if n in PARTS[:2]:             # under the collar a little slimmer: no skin through the cloth
            v, p, t = split(v, p, t, 0); v, p, t = split(v, p, t, 0.004)
            w = np.clip((collar(p) - p[:, 1]) / 0.004, 0, 1) * 0.008; r = p[:, [0, 2]] - [0, -0.01]
            p[:, [0, 2]] -= (r / np.maximum(np.linalg.norm(r, axis=1, keepdims=True), 1e-4) * w[:, None]).astype(np.float32)
        used, ix = np.unique(t, return_inverse=True); ix = ix.reshape(-1, 3); move = np.zeros((len(v), 3), np.float32)
        if n in shape: move[:len(shape[n])] = shape[n]
        v, p, move = v[used], p[used], move[used]
        v[:, :12] = np.ascontiguousarray(p.astype('<f4')).view(np.uint8).reshape(-1, 12)
        bones = np.append(s['bones'], np.zeros(256 - len(s['bones']), int))[v[:, 24:28]]; weights = v[:, 28:32]
        bad = {int(b) for b in np.unique(bones[weights > 0])} - set(BONES)
        if bad: sys.exit(f'part {n}: bones {bad}')
        v[:, 24:28] = np.vectorize(lambda b: BONES.get(int(b), 0))(bones)
        shut = {int(k): p[k] + move[k] for k in np.flatnonzero(np.abs(move).max(1) > 1e-5)}
        head = struct.pack('<6I3f3I', len(v), ix.size, picture(s['texture']), picture(s['sphere']), int(s['outline']), s['mode'], *s['tint'], len(shut), 0, 0)
        parts.append(head + v.tobytes() + ix.astype('<u2').tobytes().ljust((ix.size * 2 + 3) & ~3, b'\0') + b''.join(struct.pack('<I3f', k, *x) for k, x in shut.items()))
        print(n, len(v), 'vertices', len(shut), 'of the lids', len(ix), 'triangles, mode', s['mode'], 'tint', s['tint'][0], 'outline', s['outline'], 'weights', v[0, 28:32], 'bones', np.unique(v[:, 24:28]))
    out = b'PHD1' + struct.pack('<2I', len(parts), len(pictures)) + b''.join(parts)
    for h in pictures:
        w, H, f, dat, pal = tex[h]; px = decode(w, H, f, dat, pal); b = tex_pack.load(f'{assets}/tex_2k', f'{fnv(dat if f.startswith("DXT") else px[..., [2, 1, 0, 3]].tobytes()):016x}')
        if b:
            _, w, H, levels = struct.unpack_from('<4sIII', b); data, form = b[16:], 1
        else:
            data, form, levels, q = b'', 0, 0, px.astype(np.float32)
            while True:
                data += (q + .5).clip(0, 255).astype(np.uint8).tobytes(); levels += 1
                if min(q.shape[:2]) == 1: break
                q = (q[::2, ::2] + q[1::2, ::2] + q[::2, 1::2] + q[1::2, 1::2]) / 4
        print('%08x' % h, w, H, levels, 'BC7' if form else 'RGBA'); out += struct.pack('<5I', w, H, levels, form, len(data)) + data
    to = os.environ.get('PETER_HEAD') or os.path.join(assets, 'peter_head.bin')
    open(to, 'wb').write(out); print(to, len(out), 'bytes')

if __name__ == '__main__': main()
