#!/usr/bin/env python3
"""The game's 2D pictures (HUD, menus, fonts, mini-map, loading screens, unlockables, comic words) upscaled 8 times
with Upscayl (its own upscayl-bin and digital-art model, run twice: 4x, then 4x brought to 2x), so a 512 wide one is
4096 wide and the 640x480 interface is past 4K. Results: <out>/<hash>.bc7 with mip levels and index.txt, which the game loads
in place of its own (sdk/runtime/gpu/ui_pack.cpp). The hash is FNV-1a 64 of the texture's level 0 as uploaded.

  python tools/ui_upscale.py extract              -> extracted/ui/list.txt, extracted/ui/1/<hash>.png, <hash>_a.png (alpha)
  python tools/ui_upscale.py upscale              -> extracted/ui/2 (4x), extracted/ui/3 (8x)
  python tools/ui_upscale.py pack OUT             -> OUT/<hash>.bc7 (needs tools/bc7pack.cpp built); OUT: assets/ui_4k

Game content: never share the results."""
import hashlib, os, subprocess, sys, struct, glob
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(__file__))
from ui_textures import packs, textures, decode
import tex_pack

ROOT = 'extracted/ui'
UPSCAYL = r'C:\Program Files\Upscayl\resources'
MODEL = 'digital-art-4x'
PAD = 16   # replicated border, so pieces of a bigger picture meet without a seam
SCALE = 8

# whole packs of 2D pictures
def ui_pack(n):
    return n.startswith(('TS_', 'UNLOCK')) or n in ('GAME', 'SPIDERMANLOGO', 'CITY_CAR_COMBAT_PANEL_PACK', 'CITY_ITEM_HEALTH_ICON')

# 2D pictures in the story and race packs (boss portraits, medals, comic words, captions), picked by eye from the
# single level textures outside those packs: positions in that list
EXTRA = set([231, 233, 234, 235, 236, 239, 244, 255, 256, 257, 260, 262, 265, 271, 278, 280, 286, 289, 292, 295, 296,
             312, 331, 332, 338, 339, 347, 366, 367, 368, 384, 385, 388, 389, 391, 405, 406, 407, 408, 412, 413, 414,
             415, 416, 419, 423, 424, 441, 443, 444, 445, 457, 458, 459, 486, 487, 488, 489, 516, 517, 540, 541, 543,
             544, 545, 546, 547, 549, 550, 551, 554, 567, 609, 610, 611, 612, 619, 637, 691, 692, 693, 696, 697, 710,
             711, 714, 717, 759, 821, 822, 829, 831, 834, 836, 870, 872, 875, 876, 878, 879, 880, 881, 889, 890, 904,
             911, 912, 913, 915, 916])

def fnv(b):
    # FNV-1a over 8 byte words, as ui_pack.cpp does it
    h = 0xcbf29ce484222325
    n = len(b) // 8
    for w in struct.unpack_from(f'<{n}Q', b):
        h = ((h ^ w) * 0x100000001b3) & 0xffffffffffffffff
        h ^= h >> 32
    return h

def minimap(w, h, fmt, px):
    """the mini-map's tiles: 64x64, greens on black and navy water only"""
    if (w, h, fmt) != (64, 64, 'DXT1'): return False
    p = px[..., :3].reshape(-1, 3).astype(int)
    pal = np.array([[0, 0, 0], [40, 120, 100], [70, 170, 140], [24, 48, 74], [30, 85, 80], [55, 145, 120]])
    return (np.abs(p[:, None] - pal[None]).sum(-1).min(1) < 60).mean() > 0.97

def picked():
    ps = list(packs())
    seen, out, n = set(), [], 0
    # as the sheet the list was picked from: every 2D pack's textures count as seen from their place in the file on
    for name, data in ps:
        ui = ui_pack(name) and name != 'CITY_ITEM_HEALTH_ICON' or name in ('FE', 'GLOBALTEXT_ENGLISH')
        for a, w, h, fmt, d, pal in textures(data):
            mips = struct.unpack_from('<I', data, a + 28)[0]
            k = hashlib.md5(d + (pal or b'')).digest()
            if ui:
                if k in seen: continue
                seen.add(k)
                if name == 'FE' or name == 'GLOBALTEXT_ENGLISH':
                    if fmt != 'P8' and minimap(w, h, fmt, decode(w, h, fmt, d, pal)): out.append((name, w, h, fmt, d, pal))
                    continue
                if min(w, h) >= 16: out.append((name, w, h, fmt, d, pal))
                continue
            if mips > 1 or fmt == 'P8' or min(w, h) < 16 or k in seen: continue
            seen.add(k)
            i, n = n, n + 1
            if i in EXTRA or minimap(w, h, fmt, decode(w, h, fmt, d, pal)): out.append((name, w, h, fmt, d, pal))
    res = []
    for name, w, h, fmt, d, pal in out:
        px = decode(w, h, fmt, d, pal)
        if (np.ptp(px.reshape(-1, 4), axis=0) < 12).all() or not (px[..., 3] > 8).any(): continue  # one flat colour
        raw = d if fmt.startswith('DXT') else px[..., [2, 1, 0, 3]].tobytes()
        res.append((f'{fnv(raw):016x}', name, w, h, fmt, px))
    return res

def bleed(px):
    """the colour of the nearest visible pixels spread under the transparent ones: no dark fringe after upscaling"""
    rgb = px[..., :3].astype(np.float32); m = (px[..., 3] > 24).astype(np.float32)
    if m.all() or not m.any(): return px[..., :3]
    acc, w = rgb * m[..., None], m.copy()
    out, done = rgb * m[..., None], m > 0
    for _ in range(max(px.shape[:2])):
        if done.all(): break
        a = np.pad(acc, ((1, 1), (1, 1), (0, 0))); b = np.pad(w, 1)
        s = sum(a[1 + y:a.shape[0] - 1 + y, 1 + x:a.shape[1] - 1 + x] for y in (-1, 0, 1) for x in (-1, 0, 1))
        c = sum(b[1 + y:b.shape[0] - 1 + y, 1 + x:b.shape[1] - 1 + x] for y in (-1, 0, 1) for x in (-1, 0, 1))
        new = (c > 0) & ~done
        out[new] = s[new] / c[new][:, None]; done |= new
        acc = out * done[..., None]; w = done.astype(np.float32)
    return out.clip(0, 255).astype(np.uint8)

def extract():
    os.makedirs(f'{ROOT}/1', exist_ok=True); lines = []
    for k, name, w, h, fmt, px in picked():
        lines.append(f'{k} {w} {h} {fmt} {name}')
        pad = lambda a: np.pad(a, ((PAD, PAD), (PAD, PAD)) + ((0, 0),) * (a.ndim - 2), mode='edge')
        Image.fromarray(pad(bleed(px))).save(f'{ROOT}/1/{k}.png')
        if (px[..., 3] < 255).any():
            Image.fromarray(np.repeat(pad(px[..., 3])[..., None], 3, 2)).save(f'{ROOT}/1/{k}_a.png')
    open(f'{ROOT}/list.txt', 'w').write('\n'.join(lines) + '\n'); print(len(lines), 'textures')

def run(src, dst, scale):
    os.makedirs(dst, exist_ok=True)
    subprocess.run([UPSCAYL + r'\bin\upscayl-bin.exe', '-i', src, '-o', dst, '-m', UPSCAYL + r'\models', '-n', MODEL,
                    '-z', '4', '-s', str(scale), '-f', 'png', '-j', '4:2:6'], stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL)
    miss = [f for f in os.listdir(src) if not os.path.exists(f'{dst}/{f}')]
    print(dst, len(os.listdir(dst)), 'missing', len(miss))

def upscale():
    """what has no result yet"""
    import shutil
    new = [f for f in os.listdir(f'{ROOT}/1') if not os.path.exists(f'{ROOT}/3/{f}')]
    if not new: return print('nothing new')
    for d in ('new', '2'): shutil.rmtree(f'{ROOT}/{d}', ignore_errors=True)
    os.makedirs(f'{ROOT}/new')
    for f in new: shutil.copy(f'{ROOT}/1/{f}', f'{ROOT}/new/{f}')
    run(f'{ROOT}/new', f'{ROOT}/2', 4); run(f'{ROOT}/2', f'{ROOT}/3', 2)
    for d in ('new', '2'): shutil.rmtree(f'{ROOT}/{d}')

LEVELS = 5  # from 8 times the size down to half of the game's

def toned(path, w, h, p):
    """the upscaled picture with the original's tones: the model lifts greys and contrast, so the difference to the
    original, smoothed over a couple of its pixels, is put back"""
    big = Image.open(path).convert('RGB')
    old = Image.open(path.replace('/3/', '/1/')).convert('RGB')
    small = np.asarray(big.reduce(SCALE), np.float32)
    diff = np.asarray(old, np.float32) - small
    out = np.asarray(big, np.float32)[p:p + h * SCALE, p:p + w * SCALE]
    fix = []
    for c in range(3):
        d = Image.fromarray(diff[..., c])
        a = np.asarray(d)
        for _ in range(2):
            q = np.pad(a, 1, mode='edge')
            a = sum(q[1 + y:q.shape[0] - 1 + y, 1 + x:q.shape[1] - 1 + x] for y in (-1, 0, 1) for x in (-1, 0, 1)) / 9
        d = Image.fromarray(a.astype(np.float32)).resize(big.size, Image.BILINEAR)
        fix.append(np.asarray(d)[p:p + h * SCALE, p:p + w * SCALE])
    return (out + np.dstack(fix) + 0.5).clip(0, 255).astype(np.uint8)

def pack_one(job):
    import ctypes
    k, w, h, out = job
    dst = f'{out}/{k}.bc7'
    if tex_pack.exists(out, k): return 1
    src = f'{ROOT}/3/{k}.png'
    if not os.path.exists(src) or (os.path.exists(f'{ROOT}/1/{k}_a.png') and not os.path.exists(f'{ROOT}/3/{k}_a.png')):
        return 0  # not upscaled (yet)
    p = PAD * SCALE
    cut = lambda f: toned(f, w, h, p)
    rgb = cut(src)
    al = cut(f'{ROOT}/3/{k}_a.png')[..., 0] if os.path.exists(f'{ROOT}/1/{k}_a.png') else np.full(rgb.shape[:2], 255, np.uint8)
    if rgb.shape[:2] != (h * SCALE, w * SCALE): return 0
    px = np.ascontiguousarray(np.dstack([rgb, al]))
    buf = np.empty(px.shape[0] * px.shape[1] * 3 // 2 + 4096, np.uint8)
    dll = ctypes.CDLL(os.path.abspath('build/bc7pack.dll')); dll.Pack.restype = ctypes.c_int64
    n = dll.Pack(px.ctypes.data_as(ctypes.c_void_p), px.shape[1], px.shape[0], LEVELS, buf.ctypes.data_as(ctypes.c_void_p))
    with open(dst + '.tmp', 'wb') as f:
        f.write(struct.pack('<4sIII', b'USM4', px.shape[1], px.shape[0], LEVELS)); f.write(buf[:n].tobytes())
    os.replace(dst + '.tmp', dst)
    return 1

def pack(out):
    from multiprocessing import Pool
    os.makedirs(out, exist_ok=True)
    rows = [l.split() for l in open(f'{ROOT}/list.txt')]
    with Pool(max(1, (os.cpu_count() or 4) // 2)) as pool:
        ok = pool.map(pack_one, [(r[0], int(r[1]), int(r[2]), out) for r in rows], chunksize=4)
    with open(f'{out}/index.txt', 'w') as f:
        f.writelines(f'{r[0]} {r[1]} {r[2]}\n' for r, o in zip(rows, ok) if o)
    print(sum(ok), 'of', len(rows), 'packed')

if __name__ == '__main__':
    c = sys.argv[1] if len(sys.argv) > 1 else ''
    if c == 'extract': extract()
    elif c == 'upscale': upscale()
    elif c == 'pack': pack(sys.argv[2])
    else: print(__doc__)
