"""Gives the 2K textures back the roughness the upscaler smooths away, as fine grain: they look like plastic without.

  python tools/tex_grain.py IN OUT          the ground's and buildings' <hash>.bc7 of IN again into OUT (IN: dist-retail/assets/tex_2k)
  python tools/tex_grain.py --sheet PNG HASH ...     original | upscaled | with grain, nothing else written

What the picture lost is the original minus the upscaled one shrunk to its size. Part of it goes back as it was, and it
sets how strong new grain at the full size is, so glass and paint stay smooth. Wood gets streaks along its grain.
Game content: never share the results."""
import ctypes, io, os, struct, sys
from multiprocessing import Pool
import cv2
import numpy as np
from PIL import Image
import tex_pack

PAD = 16  # of the pictures in extracted/tex/1

def read(folder, h, most=4096):
    b = tex_pack.load(folder, h)
    _, w, H, n = struct.unpack_from('<4sIII', b)
    levels, o = n, 16
    while max(w, H) > most and n > 1:
        o += max(1, (w + 3) // 4) * max(1, (H + 3) // 4) * 16
        w, H, n = max(1, w // 2), max(1, H // 2), n - 1
    s = max(1, (w + 3) // 4) * max(1, (H + 3) // 4) * 16
    d = b'DDS ' + struct.pack('<7I44x', 124, 0x81007, H, w, s, 0, 0) + struct.pack('<2I4s5I', 32, 4, b'DX10', 0, 0, 0, 0, 0)
    d += struct.pack('<5I', 0x1000, 0, 0, 0, 0) + struct.pack('<5I', 98, 3, 0, 1, 0)
    return np.asarray(Image.open(io.BytesIO(d + b[o:o + s])).convert('RGBA')), levels

def original(h, w, H, g):
    m = np.asarray(Image.open(f'extracted/tex/1/{g}/{h}.png').convert('RGB'))
    return m[PAD:PAD + H, PAD:PAD + w].astype(np.float32)

def noise(H, W, seed, streak):
    """grain of a pixel and a few, tiling, mean 0 and deviation 1; streak: 0 none, 1 along x, 2 along y"""
    r = np.random.default_rng(seed)
    z = np.zeros((H, W), np.float32)
    for size, share in ((.6, .55), (1.4, .6), (3.2, .45)):
        n = np.pad(r.standard_normal((H, W)).astype(np.float32), 64, mode='wrap')
        sx, sy = (size * 9 if streak == 1 else size), (size * 9 if streak == 2 else size)
        n = cv2.GaussianBlur(n, (0, 0), sigmaX=sx, sigmaY=sy)[64:-64, 64:-64]
        z += share * n / max(n.std(), 1e-6)
    return z / z.std()

def grain(px, o, h, least=0.0, wood=False):
    H, W = px.shape[:2]
    h0, w0 = o.shape[:2]
    n = px[..., :3].astype(np.float32)
    lost = o - cv2.resize(n, (w0, h0), interpolation=cv2.INTER_AREA)
    p = 4
    up = lambda m: cv2.resize(np.pad(m, ((p, p), (p, p)) + ((0, 0),) * (m.ndim - 2), mode='wrap'), None, fx=W / w0, fy=H / h0,
                              interpolation=cv2.INTER_CUBIC)[p * H // h0:p * H // h0 + H, p * W // w0:p * W // w0 + W]
    # edges the upscaler sharpened differ too: they are no roughness
    g = o.mean(2)
    edge = cv2.dilate(g, np.ones((3, 3))) - cv2.erode(g, np.ones((3, 3)))
    calm = np.clip(1.6 - edge / 34, 0, 1)
    e = cv2.GaussianBlur(np.abs(lost).mean(2) * calm, (0, 0), 1.5)
    strength = np.clip(up(e) * 1.5, least, 13)
    gx, gy = np.abs(np.diff(g, axis=1)).mean(), np.abs(np.diff(g, axis=0)).mean()
    streak = 0 if not wood else 1 if gy > gx else 2
    lum = n.mean(2)
    strength = strength * np.clip(.35 + lum / 110, .35, 1.3)          # grain is light: black lines stay black
    out = n + .45 * up(lost * calm[..., None]) + (noise(H, W, int(h[:8], 16), streak) * strength)[..., None]
    return np.dstack([np.clip(np.rint(out), 0, 255).astype(np.uint8), px[..., 3]])

def one(job):
    h, w, H, g, src, dst, least, wood = job
    if not tex_pack.exists(src, h): return 0
    px, levels = read(src, h)
    z = np.ascontiguousarray(grain(px, original(h, w, H, g), h, least, wood))
    dll = ctypes.CDLL(os.path.abspath('build/bc7pack.dll')); dll.Pack.restype = ctypes.c_int64
    buf = np.empty(z.shape[0] * z.shape[1] * 2 + 4096, np.uint8)
    n = dll.Pack(z.ctypes.data_as(ctypes.c_void_p), z.shape[1], z.shape[0], levels, buf.ctypes.data_as(ctypes.c_void_p))
    with open(f'{dst}/{h}.tmp', 'wb') as f:
        f.write(struct.pack('<4sIII', b'USM4', z.shape[1], z.shape[0], levels)); f.write(buf[:n].tobytes())
    os.replace(f'{dst}/{h}.tmp', f'{dst}/{h}.bc7')
    return 1

def sorted_as(*dirs):
    """hashes of the pictures (<pack>_<size>_<hash>.png) under these folders of extracted/tex/harita"""
    return {f[:-4].split('_')[-1] for d in dirs for _, _, files in os.walk(f'extracted/tex/harita/{d}') for f in files if f.endswith('.png')}

if __name__ == '__main__':
    L = {l.split()[0]: l.split() for l in open('extracted/tex/list.txt')}
    R = sorted_as('pom'); wood = sorted_as('pom/tahta')          # these get some grain even where the original is flat
    M = R | sorted_as('sehir/zemin', 'sehir/bina')              # signs, people and rooms' things stay as they are
    if sys.argv[1] == '--sheet':
        S = sys.argv[3:]; z = np.zeros((len(S) * 300, 1600, 3), np.uint8)
        for i, h in enumerate(S):
            l = L[h]; o = original(h, int(l[1]), int(l[2]), l[5]); px, _ = read('dist-retail/assets/tex_2k', h)
            f = grain(px, o, h, 3.0 if h in R else 0, h in wood); a = cv2.resize(o, (px.shape[1], px.shape[0]), interpolation=cv2.INTER_LINEAR)
            for j, m in enumerate((a, px, f)): m = m[:297, :530, :3]; z[i * 300:i * 300 + m.shape[0], j * 533:j * 533 + m.shape[1]] = m
        Image.fromarray(z).save(sys.argv[2])
    else:
        src, dst = sys.argv[1:3]; os.makedirs(dst, exist_ok=True)
        J = [(h, int(l[1]), int(l[2]), l[5], src, dst, 3.0 if h in R else 0.0, h in wood) for h, l in L.items() if h in M and not os.path.exists(f'{dst}/{h}.bc7')]
        J = J[:int(sys.argv[3])] if len(sys.argv) > 3 else J
        with Pool(8) as p: print(sum(p.imap_unordered(one, J, 8)), 'of', len(J))
