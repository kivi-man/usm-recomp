#!/usr/bin/env python3
"""The game's other textures (city, characters, cars, effects) upscaled with Upscayl to 2048 at the most: 8 times the
size, 4 times for the 512 wide ones. The 2D pictures are tools/ui_upscale.py's. Results: assets/tex_2k/<hash>.bc7 and
index.txt, loaded in the background by sdk/runtime/gpu/ui_pack.cpp.

  python tools/tex_upscale.py extract        -> extracted/tex/list.txt, extracted/tex/1/x8 and x4/<hash>.png, <hash>_a.png
  python tools/tex_upscale.py run OUT [N]    upscales and packs what OUT lacks, 200 textures at a time (N batches);
                                             the big PNGs of a batch are deleted after it. OUT: dist-retail/assets/tex_2k

Textures in extracted/tex/skip.txt (hashes) are left as the game's. Game content: never share the results."""
import os, shutil, sys
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(__file__))
import ui_upscale as u
import tex_pack
from ui_textures import packs, textures, decode

ROOT = 'extracted/tex'
PAD = u.PAD

def wraps(px, axis):
    """the picture repeats that way: its first and last lines are about as alike as neighbours inside it"""
    a = np.moveaxis(px[..., :3].astype(int), axis, 0)
    inner = np.abs(np.diff(a, axis=0)).mean((1, 2))
    return np.abs(a[0] - a[-1]).mean() <= max(np.percentile(inner, 90) * 1.5, 6)

def extract():
    ui = {l.split()[0] for l in open(f'{u.ROOT}/list.txt')}
    seen, lines, flat = set(), [], 0
    for g in ('x8', 'x4'): os.makedirs(f'{ROOT}/1/{g}', exist_ok=True)
    for name, data in packs():
        for a, w, h, fmt, d, pal in textures(data):
            if min(w, h) < 16 or max(w, h) > 512: continue
            key = hash((w, h, d, pal))
            if key in seen: continue
            seen.add(key)
            px = decode(w, h, fmt, d, pal)
            k = f'{u.fnv(d if fmt.startswith("DXT") else px[..., [2, 1, 0, 3]].tobytes()):016x}'
            if k in ui or k in seen: continue
            seen.add(k)
            if (np.ptp(px.reshape(-1, 4), axis=0) < 12).all(): flat += 1; continue
            g = 'x4' if max(w, h) == 512 else 'x8'
            m = [('wrap' if wraps(px, i) else 'edge') for i in (0, 1)]
            def pad(z):
                more = ((0, 0),) * (z.ndim - 2)
                return np.pad(np.pad(z, ((PAD, PAD), (0, 0)) + more, mode=m[0]), ((0, 0), (PAD, PAD)) + more, mode=m[1])
            # colour under clear pixels: spread from the visible ones, unless there is a picture there (alpha as a mask)
            hid = px[px[..., 3] < 8][:, :3]
            rgb = px[..., :3] if len(hid) == 0 or hid.std(0).max() > 6 else u.bleed(px)
            Image.fromarray(pad(rgb)).save(f'{ROOT}/1/{g}/{k}.png', compress_level=1)
            if np.ptp(px[..., 3]) > 0:
                Image.fromarray(np.repeat(pad(px[..., 3])[..., None], 3, 2)).save(f'{ROOT}/1/{g}/{k}_a.png', compress_level=1)
            lines.append(f'{k} {w} {h} {fmt} {name} {g} {int(px[..., 3].min())} {m[0][0]}{m[1][0]}')
    open(f'{ROOT}/list.txt', 'w').write('\n'.join(lines) + '\n'); print(len(lines), 'textures,', flat, 'of one colour')

def pack_one(job):
    import ctypes, struct
    k, w, h, g, alpha, out = job
    s = int(g[1]); p = PAD * s; src = f'{ROOT}/big/{g}/{k}'
    try:
        rgb = toned(src + '.png', f'{ROOT}/1/{g}/{k}.png', w, h, s)
        if os.path.exists(f'{ROOT}/1/{g}/{k}_a.png'):
            al = toned(src + '_a.png', f'{ROOT}/1/{g}/{k}_a.png', w, h, s)[..., 0]
        else: al = np.full(rgb.shape[:2], alpha, np.uint8)
    except (OSError, ValueError) as e: return f'{k} {e}'
    px = np.ascontiguousarray(np.dstack([rgb, al])); H, W = px.shape[:2]
    levels = max(W, H).bit_length()
    buf = np.empty(W * H * 3 // 2 + 65536, np.uint8)
    dll = ctypes.CDLL(os.path.abspath('build/bc7pack.dll')); dll.Pack.restype = ctypes.c_int64
    n = dll.Pack(px.ctypes.data_as(ctypes.c_void_p), W, H, levels, buf.ctypes.data_as(ctypes.c_void_p))
    with open(f'{out}/{k}.tmp', 'wb') as f:
        f.write(struct.pack('<4sIII', b'USM4', W, H, levels)); f.write(buf[:n].tobytes())
    os.replace(f'{out}/{k}.tmp', f'{out}/{k}.bc7')
    return ''

def toned(big, small, w, h, s):
    """ui_upscale.toned for either scale: the original's tones put back"""
    b, o = Image.open(big).convert('RGB'), np.asarray(Image.open(small).convert('RGB'), np.float32)
    if b.size != (o.shape[1] * s, o.shape[0] * s): raise ValueError(f'size {b.size}')
    p = PAD * s; a = o - np.asarray(b.reduce(s), np.float32)
    for _ in range(2):
        q = np.pad(a, ((1, 1), (1, 1), (0, 0)), mode='edge')
        a = sum(q[1 + y:q.shape[0] - 1 + y, 1 + x:q.shape[1] - 1 + x] for y in (-1, 0, 1) for x in (-1, 0, 1)) / 9
    fix = np.dstack([np.asarray(Image.fromarray(a[..., c]).resize(b.size, Image.BILINEAR)) for c in range(3)])
    cut = np.s_[p:p + h * s, p:p + w * s]
    return (np.asarray(b, np.float32)[cut] + fix[cut] + 0.5).clip(0, 255).astype(np.uint8)

def index(out):
    rows = [l.split() for l in open(f'{ROOT}/list.txt')]
    skip = set(open(f'{ROOT}/skip.txt').read().split()) if os.path.exists(f'{ROOT}/skip.txt') else set()
    ok = [r for r in rows if r[0] not in skip and tex_pack.exists(out, r[0])]
    with open(f'{out}/index.tmp', 'w') as f: f.writelines(f'{r[0]} {r[1]} {r[2]}\n' for r in ok)
    os.replace(f'{out}/index.tmp', f'{out}/index.txt')
    return len(ok), len(rows)

def run(out, batches=10 ** 6, size=200):
    from multiprocessing import Pool
    os.makedirs(out, exist_ok=True)
    only = os.environ.get('ONLY', '').split()  # pack name prefixes, for a try
    rows = [r for r in (l.split() for l in open(f'{ROOT}/list.txt'))
            if not tex_pack.exists(out, r[0]) and (not only or r[4].startswith(tuple(only)))]
    with Pool(max(1, (os.cpu_count() or 4) // 2)) as pool:
        for b in range(min(batches, (len(rows) + size - 1) // size)):
            if shutil.disk_usage('.').free < 5 << 30: sys.exit('less than 5 GB free: stopped')
            part = rows[b * size:(b + 1) * size]
            for g in ('x8', 'x4'):
                mine = [r for r in part if r[5] == g]
                for d in ('new', 'mid'): shutil.rmtree(f'{ROOT}/{d}', ignore_errors=True)
                if not os.environ.get('KEEP'): shutil.rmtree(f'{ROOT}/big/{g}', ignore_errors=True)
                if not mine: continue
                os.makedirs(f'{ROOT}/new')
                for r in mine:
                    for t in ('', '_a'):
                        f = f'{ROOT}/1/{g}/{r[0]}{t}.png'
                        if os.path.exists(f): shutil.copy(f, f'{ROOT}/new/')
                if g == 'x8': u.run(f'{ROOT}/new', f'{ROOT}/mid', 4); u.run(f'{ROOT}/mid', f'{ROOT}/big/{g}', 2)
                else: u.run(f'{ROOT}/new', f'{ROOT}/big/{g}', 4)
            bad = [e for e in pool.map(pack_one, [(r[0], int(r[1]), int(r[2]), r[5], int(r[6]), out) for r in part], chunksize=4) if e]
            print('batch', b + 1, 'failed', bad, 'have %d of %d' % index(out), flush=True)
    for d in ('new', 'mid') + (() if os.environ.get('KEEP') else ('big',)): shutil.rmtree(f'{ROOT}/{d}', ignore_errors=True)

if __name__ == '__main__':
    c = sys.argv[1] if len(sys.argv) > 1 else ''
    if c == 'extract': extract()
    elif c == 'run': run(sys.argv[2], *[int(x) for x in sys.argv[3:4]])
    elif c == 'index': print(index(sys.argv[2]))
    else: print(__doc__)
