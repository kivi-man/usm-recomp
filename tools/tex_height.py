"""Height maps for the surface depth of walls, paving, planks and roof tiles (parallax occlusion mapping), made from
the 2K textures (tools/tex_upscale.py) on the player's own PC.

  python tools/tex_height.py OUT            all of extracted/tex/pom/<kind>.txt (hashes), OUT: dist-retail/assets/tex_pom
  python tools/tex_height.py --sheet PNG [HASH ...]     colour | height side by side, nothing written to OUT

The joints between bricks, stones and boards are dark lines narrower than what they part: a closing minus the picture
finds them, and leaves wide dark areas (windows) flat. Blocks are flat with a sharp edge: rounded ones look like cushions.
Results: OUT/<hash>.bc4 ("USM4", width, height, levels, then BC4 levels, 255 the surface and 0 the deepest) and
index.txt lines `hash width height depth`: the size is the game's texture's, depth is in tile widths.
Game content: never share the results."""
import io, os, struct, sys
from multiprocessing import Pool
import cv2
import numpy as np
from PIL import Image
import tex_pack

LISTS = 'extracted/tex/pom'
SRC = 'dist-retail/assets/tex_2k'
SMOOTH = 'extracted/tex/2k_smooth'  # as they were before tools/tex_grain.py
SIZE = 1024
# line: joint width at the most, in parts of the tile; depth: of a joint, in half block sizes, with a cap in tile widths;
# run: the shortest straight joint, in parts of the tile
KINDS = {
    'tas_parke': dict(line=1 / 22, depth=.26, cap=.016, run=1 / 16, square=.84),
    'tugla': dict(line=1 / 28, depth=.36, cap=.012, run=1 / 45),
    'tahta': dict(line=1 / 26, depth=.24, cap=.012, run=1 / 7),
    'kiremit': dict(line=1 / 20, depth=.35, cap=.018, run=1 / 20),
}
# boards and shingles in rows that lie over the row below: they lean out towards their lower edge
LAPPED = ('aaf22755', '4176d685', '6142c0f0', '8f9ca672', '32837a49', '11b6bd51', 'b81fa6fa', 'b61b8237', 'b359a0da')

def colour(h):
    b = tex_pack.load(SMOOTH, h) or tex_pack.load(SRC, h)
    _, w, H, n = struct.unpack_from('<4sIII', b)
    o = 16
    while max(w, H) > SIZE and n > 1:
        o += max(1, (w + 3) // 4) * max(1, (H + 3) // 4) * 16
        w, H, n = max(1, w // 2), max(1, H // 2), n - 1
    s = max(1, (w + 3) // 4) * max(1, (H + 3) // 4) * 16
    d = b'DDS ' + struct.pack('<7I44x', 124, 0x81007, H, w, s, 0, 0) + struct.pack('<2I4s5I', 32, 4, b'DX10', 0, 0, 0, 0, 0)
    d += struct.pack('<5I', 0x1000, 0, 0, 0, 0) + struct.pack('<5I', 98, 3, 0, 1, 0)
    return np.asarray(Image.open(io.BytesIO(d + b[o:o + s])).convert('RGBA'))

def height(px, k, wrap='ww', lapped=False):
    H, W = px.shape[:2]
    T = max(W, H)
    pad = T // 8
    a = px[..., 3] > 100
    g = px[..., :3].astype(np.float32).mean(2)
    if not a.all(): g[~a] = np.median(g[a]) if a.any() else 0
    # an axis that does not tile is mirrored: its two borders are no neighbours, and would look like a joint
    g = np.pad(g, ((pad, pad), (0, 0)), mode='wrap' if wrap[0] == 'w' else 'symmetric')
    g = np.pad(g, ((0, 0), (pad, pad)), mode='wrap' if wrap[1] == 'w' else 'symmetric')
    n = max(3, int(T * k['line'])) | 1
    el = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (n, n))
    g = cv2.GaussianBlur(g, (0, 0), T / 700)
    dark = cv2.morphologyEx(g, cv2.MORPH_CLOSE, el) - g
    ref = max(np.percentile(dark, 98), 10)
    m = (dark > ref * .42).astype(np.uint8)
    # laid in rows and columns: only straight joints count, so cracks, stains and grain stay flat. Else (rubble, hexagons)
    # every line that is long enough
    r = max(5, int(T * k['run'])) | 1
    fat = cv2.dilate(m, np.ones((3, 3), np.uint8))
    straight = cv2.morphologyEx(fat, cv2.MORPH_OPEN, np.ones((1, r), np.uint8)) | cv2.morphologyEx(fat, cv2.MORPH_OPEN, np.ones((r, 1), np.uint8))
    _, lab, st, _ = cv2.connectedComponentsWithStats(m, connectivity=8)
    long = np.maximum(st[:, 2], st[:, 3]) >= r * 1.5
    long[0] = False
    every = long[lab].astype(np.uint8)
    rows = (straight & every).sum() > k.get('square', .62) * every.sum()
    m = m & straight if rows else every
    if m.sum() < T: return None, 0, 0
    # a joint is often drawn as two lines with mortar between: the mortar is low too, not a ridge
    w = cv2.distanceTransform(1 - m, cv2.DIST_L2, 5)
    n = int(np.clip(float(np.percentile(w[pad:-pad, pad:-pad], 65)) / .65 * .45, 3, T / 36)) | 1
    add = cv2.morphologyEx(m, cv2.MORPH_CLOSE, np.ones((n, n), np.uint8)) & (1 - m)
    _, lab, st, _ = cv2.connectedComponentsWithStats(add, connectivity=8)
    strip = np.maximum(st[:, 2], st[:, 3]) >= 4 * n     # not the corner between a joint and a crack beside it
    strip[0] = False
    m = m | strip[lab].astype(np.uint8)
    c = cv2.distanceTransform(1 - m, cv2.DIST_L2, 5)[pad:-pad, pad:-pad]
    # half a block's narrow size: distances spread evenly from a joint to a block's middle
    half = max(float(np.percentile(c, 65)) / .65, T / 200)
    # as wide as most of the joints are, across: no deeper than that, or the far side hides the line that was drawn
    d = cv2.distanceTransform(m, cv2.DIST_L2, 5)
    ridge = d[(d >= cv2.dilate(d, np.ones((3, 3)))) & (m > 0)]
    wide = 2 * float(np.percentile(ridge, 60))
    z = 1 - m.astype(np.float32)                    # flat blocks, flat joints, a wall between
    if lapped:
        # from each row's joint down to the next one
        j = m[:, pad:-pad].mean(1) > .5
        since = np.zeros(len(j)); n = 0
        for y in range(len(j)): n = 0 if j[y] else n + 1; since[y] = n
        until = np.zeros(len(j)); n = 0
        for y in range(len(j) - 1, -1, -1): n = 0 if j[y] else n + 1; until[y] = n
        z *= (.15 + .85 * since / np.maximum(since + until, 1)).astype(np.float32)[:, None]
    z = cv2.GaussianBlur(z, (0, 0), T / 1100)[pad:-pad, pad:-pad]
    return z, min(k['depth'] * half / T, k['cap'], (2.5 if lapped else 1.1) * wide / T), rows

def bc4(z):
    H, W = z.shape
    p = np.pad(z, ((0, -H % 4), (0, -W % 4)), mode='edge')
    b = p.reshape(p.shape[0] // 4, 4, p.shape[1] // 4, 4).swapaxes(1, 2).reshape(-1, 16).astype(np.int32)
    hi, lo = b.max(1), b.min(1)
    t = np.rint((hi[:, None] - b) * 7 / np.maximum(hi - lo, 1)[:, None]).astype(np.uint64)  # 0 hi .. 7 lo
    code = np.where(t == 0, 0, np.where(t == 7, 1, t + 1)).astype(np.uint64)
    code[hi == lo] = 0
    bits = (code << (np.arange(16, dtype=np.uint64) * 3)).sum(1, dtype=np.uint64)
    return (hi.astype(np.uint64) | lo.astype(np.uint64) << np.uint64(8) | bits << np.uint64(16)).astype('<u8').tobytes()

def one(job):
    h, kind, wrap, out = job
    px = colour(h)
    z, depth, part = height(px, KINDS[kind], wrap, h[:8] in LAPPED)
    if z is None: return h, 0, None
    if out is None: return h, depth, np.hstack([px[..., :3], np.repeat((z * 255).astype(np.uint8)[..., None], 3, 2)])
    H, W = z.shape
    data, levels = b'', 0
    while True:
        data += bc4(np.rint(z * 255)); levels += 1
        if max(z.shape) <= 4: break
        z = cv2.resize(z, (max(1, z.shape[1] // 2), max(1, z.shape[0] // 2)), interpolation=cv2.INTER_AREA).reshape(max(1, z.shape[0] // 2), -1)
    open(f'{out}/{h}.bc4', 'wb').write(struct.pack('<4sIII', b'USM4', W, H, levels) + data)
    return h, depth, None

if __name__ == '__main__':
    size = {l.split()[0]: l.split()[1:3] for l in open('extracted/tex/list.txt')}
    wrap = {l.split()[0]: l.split()[7] for l in open('extracted/tex/list.txt')}
    kinds = {h: k for k in KINDS for h in open(f'{LISTS}/{k}.txt').read().split()}
    if sys.argv[1] == '--sheet':
        with Pool(8) as p: R = p.map(one, [(h, kinds[h], wrap[h], None) for h in (sys.argv[3:] or kinds)], 4)
        C = 8; w = 200; z = Image.new('RGB', (C * w, ((len(R) - 1) // C + 1) * 112), (70, 20, 70))
        from PIL import ImageDraw
        for j, (h, d, m) in enumerate(R):
            x, y = j % C * w, j // C * 112
            ImageDraw.Draw(z).text((x, y), f'{j} {kinds[h][:4]} {d:.4f}', fill=(255, 255, 0))
            if m is None: continue
            m = Image.fromarray(m); m.thumbnail((w - 4, 98)); z.paste(m, (x, y + 11))
        z.save(sys.argv[2])
    else:
        out = sys.argv[1]; os.makedirs(out, exist_ok=True)
        with Pool(8) as p: R = p.map(one, [(h, k, wrap[h], out) for h, k in kinds.items()], 4)
        L = [f'{h} {size[h][0]} {size[h][1]} {d:.5f}' for h, d, _ in R if d > 0]
        open(f'{out}/index.txt', 'w').write('\n'.join(L) + '\n'); print(len(L), 'of', len(R))
