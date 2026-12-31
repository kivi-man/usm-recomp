#!/usr/bin/env python3
"""The unlockable comic covers from pictures of the player's own: a folder with 1.png .. 75.png (and 1w, 1df, 2b, 54v)
-> OUT/<hash>.bc7 and index.txt, drawn in place of the game's (sdk/runtime/gpu/ui_pack.cpp). assets/ui_4k_tr is the one
the game takes while its language is Turkish.

  python tools/ui_covers.py PICTURES OUT          (needs build/bc7pack.dll)

In the game each is a 512x256 texture: the cover on its side, 395x256, then a plain colour. Never share the results."""
import ctypes, os, struct, sys
from multiprocessing import Pool
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ui_textures import packs, textures, decode
from ui_upscale import fnv, SCALE, LEVELS

ORDER = {'A': '10 1 1w 1df 11 2 2b 12 3 13 4 14 5 15 6 16 7 17 8 9', 'B': '20 30 21 31 22 32 23 33 24 34 25 35 26 36 27 37 18 28 19 29',
         'C': '40 50 41 51 42 52 43 53 44 54 54v 45 55 46 56 47 38 48 39 49', 'D': '60 70 61 71 62 72 63 73 64 74 65 75 66 57 67 58 68 59 69'}
WIDE = 395

def one(job):
    issue, key, plain, src, out = job
    im = Image.open(src).convert('RGB').resize((256 * SCALE, WIDE * SCALE), Image.LANCZOS)
    px = np.full((256 * SCALE, 512 * SCALE, 4), 255, np.uint8)
    px[..., :3] = plain
    px[:, :WIDE * SCALE, :3] = np.asarray(im.rotate(90, expand=True))
    buf = np.empty(px.shape[0] * px.shape[1] * 3 // 2 + 4096, np.uint8)
    dll = ctypes.CDLL(os.path.abspath('build/bc7pack.dll')); dll.Pack.restype = ctypes.c_int64
    n = dll.Pack(px.ctypes.data_as(ctypes.c_void_p), px.shape[1], px.shape[0], LEVELS, buf.ctypes.data_as(ctypes.c_void_p))
    dst = f'{out}/{key}.bc7'
    with open(dst + '.tmp', 'wb') as f:
        f.write(struct.pack('<4sIII', b'USM4', px.shape[1], px.shape[0], LEVELS)); f.write(buf[:n].tobytes())
    os.replace(dst + '.tmp', dst)
    return issue

def main(src, out):
    os.makedirs(out, exist_ok=True); jobs, rows, missing = [], [], []
    for name, data in packs():
        name = name.upper()
        if not name.startswith('UNLOCKABLES_COVERS_TEXTURES_'): continue
        for issue, (_, w, h, fmt, d, pal) in zip(ORDER[name[-1]].split(), textures(data)):
            key = f'{fnv(d):016x}'
            if not os.path.exists(f'{src}/{issue}.png'): missing.append(issue); continue
            rows.append(f'{key} {w} {h}\n')
            jobs.append((issue, key, decode(w, h, fmt, d, pal)[128, -4, :3].copy(), f'{src}/{issue}.png', out))
    with Pool(max(1, (os.cpu_count() or 4) // 2)) as p: done = p.map(one, jobs, chunksize=1)
    open(f'{out}/index.txt', 'w').writelines(rows)
    print(len(done), 'covers, none for', ' '.join(missing) or '-')

if __name__ == '__main__':
    if len(sys.argv) == 3: main(*sys.argv[1:])
    else: print(__doc__)
