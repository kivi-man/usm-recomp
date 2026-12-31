#!/usr/bin/env python3
"""The game's textures out of data/packs/amalga_xb.pak: a DDS reader shared by the UI upscale steps.
Game content: what this writes stays on the player's own PC (extracted/ is not in the repository)."""
import re, struct
import numpy as np

PAK = 'dist-retail/assets/data/packs/amalga_xb.pak'

def packs(path=PAK):
    with open(path, 'rb') as f:
        head = f.read(0x38)
        n, base = struct.unpack_from('<I', head, 4)[0], struct.unpack_from('<I', head, 0x18)[0]  # packs start after the tables
        f.seek(0x38); t = f.read(80 * n)
        for i in range(n):
            e = t[i * 80:i * 80 + 80]
            off, size = struct.unpack_from('<II', e, 8)
            f.seek(base + off)
            yield e[0x30:].split(b'\0')[0].decode('latin1'), f.read(size)

def textures(pack):
    """(offset, width, height, format, level 0 bytes, palette bytes or None)"""
    for m in re.finditer(re.escape(b'DDS \x7c\0\0\0'), pack):
        a = m.start()
        h, w = struct.unpack_from('<2I', pack, a + 12)
        flags, cc, bits = struct.unpack_from('<I4sI', pack, a + 80)
        cube = struct.unpack_from('<I', pack, a + 112)[0] & 0x200
        if cube or not (0 < w <= 4096 and 0 < h <= 4096): continue
        d = a + 128
        if cc in (b'DXT1', b'DXT3', b'DXT5'):
            n = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * (8 if cc == b'DXT1' else 16)
            yield a, w, h, cc.decode(), pack[d:d + n], None
        elif bits == 8 and flags & 0x20:
            yield a, w, h, 'P8', pack[d + 1024:d + 1024 + w * h], pack[d:d + 1024]
        elif bits == 32:
            yield a, w, h, 'RGBA', pack[d:d + w * h * 4], None
    # "DDSM": one picture with several palettes (the panels behind the menus and message boxes), names in "DDSMP"
    for m in re.finditer(re.escape(b'DDSM\x7c\0\0\0'), pack):
        a = m.start()
        h, w = struct.unpack_from('<2I', pack, a + 12)
        n = struct.unpack_from('<H', pack, a + 128)[0]
        if pack[a + 130:a + 135] != b'DDSMP' or not (0 < w <= 4096 and 0 < h <= 4096 and 0 < n < 64): continue
        d = a + (128 + 8 + 32 * n + 127 & ~127)
        for i in range(n):
            yield a, w, h, 'P8', pack[d + n * 1024:d + n * 1024 + w * h], pack[d + i * 1024:d + (i + 1) * 1024]

def decode(w, h, fmt, data, pal):
    """RGBA uint8 array"""
    if fmt == 'P8':
        p = np.frombuffer(pal, np.uint8).reshape(256, 4)
        return p[np.frombuffer(data, np.uint8).reshape(h, w)]
    if fmt == 'RGBA':
        return np.frombuffer(data, np.uint8).reshape(h, w, 4)[..., [2, 1, 0, 3]]
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    size = 8 if fmt == 'DXT1' else 16
    b = np.frombuffer(data, np.uint8).reshape(-1, size)
    c = b[:, -8:]
    c0 = c[:, 0].astype(int) | c[:, 1].astype(int) << 8
    c1 = c[:, 2].astype(int) | c[:, 3].astype(int) << 8
    rgb = lambda v: np.stack([(v >> 11 & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
    p0, p1 = rgb(c0), rgb(c1)
    pal4 = np.zeros((len(b), 4, 4), int); pal4[:, :, 3] = 255
    pal4[:, 0, :3], pal4[:, 1, :3] = p0, p1
    four = (c0 > c1) | (fmt != 'DXT1')
    pal4[:, 2, :3] = np.where(four[:, None], (2 * p0 + p1) // 3, (p0 + p1) // 2)
    pal4[:, 3, :3] = np.where(four[:, None], (p0 + 2 * p1) // 3, 0)
    pal4[:, 3, 3] = np.where(four, 255, 0)
    idx = c[:, 4:].copy().view('<u4')[:, 0].astype(np.int64)
    px = np.stack([pal4[np.arange(len(b)), idx >> (2 * i) & 3] for i in range(16)], 1)
    if fmt == 'DXT3':
        al = b[:, :8].copy().view('<u8')[:, 0]
        for i in range(16): px[:, i, 3] = ((al >> np.uint64(4 * i)) & np.uint64(15)).astype(int) * 17
    if fmt == 'DXT5':
        a0, a1 = b[:, 0].astype(int), b[:, 1].astype(int)
        t = np.zeros((len(b), 8), int); t[:, 0], t[:, 1] = a0, a1
        for k in range(1, 7): t[:, k + 1] = ((7 - k) * a0 + k * a1) // 7
        for k in range(1, 5): t[:, k + 1] = np.where(a0 > a1, t[:, k + 1], ((5 - k) * a0 + k * a1) // 5)
        t[:, 6] = np.where(a0 > a1, t[:, 6], 0); t[:, 7] = np.where(a0 > a1, t[:, 7], 255)
        al = b[:, :8].copy().view('<u8')[:, 0] >> np.uint64(16)
        for i in range(16): px[:, i, 3] = t[np.arange(len(b)), ((al >> np.uint64(3 * i)) & np.uint64(7)).astype(int)]
    out = px.reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)
    return out[:h, :w].astype(np.uint8)
