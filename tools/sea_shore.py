#!/usr/bin/env python3
"""Where the sea meets quays, piers and pillars: assets/sea_shore.bin for our water (sdk/runtime/gpu/sea.cpp), some 20 s.

  python tools/sea_shore.py [CITY_FAR] [OUT]      dist-retail/assets/city_far.bin, dist-retail/assets/sea_shore.bin

The city's triangles (tools/city_far.py) are cut at the sea's height; the file holds how far each place is from the nearest cut, 1 m a
step, and the game's own mask (texture 0xafc4d683), which says where there is sea at all. Game content: never share the result.
File: "SEA1", width, height, mask width, mask height (uint32), left x, first z, metres a step (float), what 255 is in metres (float), the distances
(a byte each, x going down from the left, z up), the mask."""
import struct, sys, time
import numpy as np
sys.path.insert(0, 'tools')

LEVEL, FAR = -2.8, 12.75      # a little over the sea: some walls end just at it
X0, X1, Z0, Z1 = 1600, -1900, -1900, 2500

def cuts(tri):
    """the segments in which triangles (n, 3, 3) pass through the sea's height"""
    up = tri[..., 1] > LEVEL
    tri = tri[(up.sum(1) == 1) | (up.sum(1) == 2)]; up = tri[..., 1] > LEVEL
    lone = np.where(up.sum(1) == 1, up.argmax(1), (~up).argmax(1)); k = np.arange(len(tri))
    a = tri[k, lone]; ends = []
    for i in (1, 2):
        b = tri[k, (lone + i) % 3]; t = (LEVEL - a[:, 1]) / (b[:, 1] - a[:, 1]); ends.append(a[:, [0, 2]] + (b - a)[:, [0, 2]] * t[:, None])
    return np.stack(ends, 1)

def main(src='dist-retail/assets/city_far.bin', out='dist-retail/assets/sea_shore.bin', mask='protos/city_gen/sea_afc4d683.npy'):
    t0 = time.time(); d = open(src, 'rb').read()
    magic, nr, npic, nt, ns, nV, nI, vs, nsh, nob, nmod = struct.unpack_from('<4s10I', d); assert magic == b'FAR5'; o = 44
    reg = [struct.unpack_from('<4s6f4I', d, o + 44 * i) for i in range(nr)]; o += 44 * nr
    shapes = [struct.unpack_from('<4If', d, o + 20 * i) for i in range(nsh)]; o += 20 * nsh
    objects = [struct.unpack_from('<4f2H4s', d, o + 24 * i) for i in range(nob)]; o += 24 * nob
    o += nt * 64 + 8 * 256 * 16 + ns * 16 + npic * 16
    P = np.frombuffer(d, np.uint8, nV * vs, o).reshape(nV, vs)[:, :12].copy().view('<f4'); o += nV * vs
    I = np.frombuffer(d, '<u4', nI, o); segs = []
    for r in reg:
        if r[0][3] == 0: segs.append(cuts(P[I[r[7]:r[7] + r[8]]].reshape(-1, 3, 3)))        # the districts as they are without the story's changes
    flat = {}
    for x, y, z, turn, sh, variant, name in objects:
        if sh not in flat:
            s = shapes[sh]; flat[sh] = P[I[s[0]:s[0] + s[1]]].reshape(-1, 3, 3)
        t = flat[sh]
        if variant or not len(t) or not t[..., 1].min() + y < LEVEL < t[..., 1].max() + y: continue
        c, s = np.cos(turn), -np.sin(turn); q = t.copy(); q[..., 0] = x + t[..., 0] * c + t[..., 2] * s; q[..., 1] += y; q[..., 2] = z + t[..., 2] * c - t[..., 0] * s
        segs.append(cuts(q))
    S = np.concatenate(segs); S = S[np.hypot(*(S[:, 1] - S[:, 0]).T) > 1e-3]
    m = np.load(mask)[..., 3].astype(float) / 255; n, w = m.shape
    c = np.clip(((X0 - S[..., 0]) / (X0 - X1) * w).astype(int), 2, w - 3); r = np.clip(((S[..., 1] - Z0) / (Z1 - Z0) * n).astype(int), 2, n - 3)
    wet = np.pad(m > 0, 1)
    wet = np.any([np.roll(wet, (i, j), (0, 1)) for i in (-1, 0, 1) for j in (-1, 0, 1)], 0)[1:-1, 1:-1]
    S = S[wet[r, c].any(1)]; print(len(S), 'cuts at the sea', round(time.time() - t0, 1), 's')
    W, H = X0 - X1, Z1 - Z0; D = np.full((H, W), FAR, np.float32)
    for (ax, az), (bx, bz) in S.astype(float):
        ax, bx, az, bz = X0 - ax - .5, X0 - bx - .5, az - Z0 - .5, bz - Z0 - .5       # in steps, a texel's middle a whole number
        i0, i1, j0, j1 = int(max(0, min(ax, bx) - 13)), int(min(W, max(ax, bx) + 14)), int(max(0, min(az, bz) - 13)), int(min(H, max(az, bz) + 14))
        if i0 >= i1 or j0 >= j1: continue
        x = np.arange(i0, i1)[None] - ax; z = np.arange(j0, j1)[:, None] - az; ux, uz = bx - ax, bz - az
        t = np.clip((x * ux + z * uz) / (ux * ux + uz * uz), 0, 1); box = D[j0:j1, i0:i1]
        np.minimum(box, np.hypot(x - t * ux, z - t * uz), out=box)
    with open(out, 'wb') as f:
        f.write(struct.pack('<4s4I4f', b'SEA1', W, H, w, n, X0, Z0, 1, FAR)); f.write(np.rint(D / FAR * 255).astype(np.uint8).tobytes())
        q = m.copy(); q[:2], q[-2:] = q[2], q[-3]; q[:, :2], q[:, -2:] = q[:, 2:3], q[:, -3:-2]; f.write(np.rint(q * 255).astype(np.uint8).tobytes())
    print(out, W, H, round(time.time() - t0, 1), 's'); return D, m

if __name__ == '__main__': main(*sys.argv[1:])
