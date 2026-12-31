"""The upscaled textures as one Zstandard pack a folder, lossless (assets/ui_4k -> assets/ui_4k.pack), read by
sdk/runtime/gpu/ui_pack.cpp. The packs are game content, as the pictures are: never share or publish them.

  python tools/tex_pack.py pack FOLDER [-j 6]            -> FOLDER.pack. Goes on where it was stopped; run again after new
                                                         pictures came into FOLDER: what did not change is copied from the
                                                         old pack, and what is only in the pack stays in it
  python tools/tex_pack.py verify FOLDER [OTHER ...]     unpacks every entry of FOLDER.pack and compares it byte for byte
                                                         with FOLDER's file, and OTHER's (a second copy of the folder)
  python tools/tex_pack.py list FOLDER                   what is in FOLDER.pack
  python tools/tex_pack.py unpack FOLDER OUT [HASH ...]  the files again as they were, with index.txt, into OUT

Other tools read pictures with load(folder, hash), loose file first, as the game does.

The file, little endian:
  0     header, 64 bytes: "USMPACK\\0", version 1, entries, piece size, split, blocks (u32 each), bytes of index.txt (u32),
        index offset, index bytes, FNV of the index (u64 each; ui_pack.cpp's Hash())
  4096  each picture's pieces one after another, a picture beginning on 4096 bytes
  index entries sorted by hash, 72 bytes: hash, offset, the source file's time (u64 each; FILETIME), width << 16 | height of the
        game's texture (0: not to be shown), width, height, levels, bytes (u32), depth (float; tex_pom's), first block,
        0 (u32), BLAKE2b-128 of the source file; then the pieces' packed sizes (u32 each), then index.txt as it was
A piece is 512 KB of the picture's levels (without the 16 byte USM4 head) in a Zstandard frame of its own with a checksum, so
that several threads unpack one picture. With split 8 it holds the first 8 bytes of each 16 byte BC7 block (mostly
colours), then the last 8 (mostly indices): 3 % less on disk for next to no time.
"""
import ctypes, hashlib, json, os, shutil, struct, sys, time
import numpy as np
import zstandard

MAGIC, VERSION, PIECE, LEVEL = b'USMPACK\0', 1, 512 << 10, 19
HEAD, ENTRY = struct.Struct('<8sIIIIIIQQQ'), struct.Struct('<QQQIIIIIfII16s')
FREE = 3 << 30  # never fills the disk further than this

def idle():
    if os.name == 'nt': ctypes.windll.kernel32.SetPriorityClass(ctypes.c_void_p(-1), 0x40)

def fnv(b):
    h = 0xcbf29ce484222325
    for w in np.frombuffer(b[:len(b) // 8 * 8], '<u8').tolist():
        h = ((h ^ w) * 0x100000001b3) & 0xffffffffffffffff
        h ^= h >> 32
    return h

def filetime(st): return st.st_mtime_ns // 100 + 116444736000000000
def digest(b): return hashlib.blake2b(b, digest_size=16).digest()

def level_bytes(w, h, levels, block):
    return sum((max(w >> l, 1) + 3) // 4 * ((max(h >> l, 1) + 3) // 4) * block for l in range(levels))

def split(b): return np.frombuffer(b, '<u8').reshape(-1, 2).T.tobytes()
def join(b): return np.frombuffer(b, '<u8').reshape(2, -1).T.tobytes()

class Pack:
    def __init__(self, path):
        self.path = path
        with open(path, 'rb') as f:
            head = f.read(HEAD.size)
            magic, version, n, self.piece, self.split, blocks, text, at, size, check = HEAD.unpack(head)
            if magic != MAGIC or version != VERSION: raise ValueError(f'{path}: not a pack of version {VERSION}')
            f.seek(at); ix = f.read(size)
        if len(ix) != size or fnv(ix) != check: raise ValueError(f'{path}: index damaged')
        self.entries = {}
        for i in range(n):
            e = ENTRY.unpack_from(ix, i * ENTRY.size)
            self.entries[f'{e[0]:016x}'] = e
        self.sizes = np.frombuffer(ix, '<u4', blocks, n * ENTRY.size).tolist()
        self.text = ix[size - text:]
    def pieces(self, e): return self.sizes[e[9]:e[9] + (e[7] + self.piece - 1) // self.piece]
    def packed(self, e, f):
        f.seek(e[1]); return f.read(sum(self.pieces(e)))
    def read(self, h, f=None):
        """the file as it was, None when it is not in the pack"""
        e = self.entries.get(h)
        if not e: return None
        if f is None:
            with open(self.path, 'rb') as f: b = self.packed(e, f)
        else: b = self.packed(e, f)
        d, out, at = zstandard.ZstdDecompressor(), [struct.pack('<4sIII', b'USM4', e[4], e[5], e[6])], 0
        for s in self.pieces(e):
            p = d.decompress(b[at:at + s]); at += s
            out.append(join(p) if self.split else p)
        out = b''.join(out)
        if len(out) != e[7] + 16 or digest(out) != e[11]: raise ValueError(f'{self.path}: {h} is damaged')
        return out

_packs = {}
def load(folder, h, ext='bc7'):
    """a picture's file (16 byte head and levels): FOLDER/<h>.<ext>, else out of FOLDER.pack, else None"""
    try:
        with open(f'{folder}/{h}.{ext}', 'rb') as f: return f.read()
    except FileNotFoundError: pass
    p = folder.rstrip('/\\') + '.pack'
    if p not in _packs: _packs[p] = Pack(p) if os.path.exists(p) else None
    return _packs[p].read(h) if _packs[p] else None

def exists(folder, h, ext='bc7'):
    if os.path.exists(f'{folder}/{h}.{ext}'): return True
    p = folder.rstrip('/\\') + '.pack'
    if p not in _packs: _packs[p] = Pack(p) if os.path.exists(p) else None
    return bool(_packs[p]) and h in _packs[p].entries

# ---- pack

def files(folder):
    out = {}
    if os.path.isdir(folder):
        for x in os.scandir(folder):
            n, e = os.path.splitext(x.name)
            if e in ('.bc7', '.bc4') and len(n) == 16: out[n] = (x.path, x.stat())
    return out

def text_index(folder):
    try: b = open(f'{folder}/index.txt', 'rb').read()
    except FileNotFoundError: return b'', {}
    rows = {}
    for l in b.decode().splitlines():
        r = l.split()
        if len(r) >= 3: rows[r[0]] = (int(r[1]) << 16 | int(r[2]), float(r[3]) if len(r) > 3 else 0.0)
    return b, rows

def squeeze(job):
    h, path, spl = job
    b = open(path, 'rb').read()
    magic, w, ht, levels = struct.unpack_from('<4sIII', b)
    if magic != b'USM4' or len(b) != 16 + level_bytes(w, ht, levels, 16 if spl else 8): raise ValueError(f'{path}: not a whole picture')
    c = zstandard.ZstdCompressor(level=LEVEL, write_checksum=True)
    out = [c.compress(split(b[i:i + PIECE]) if spl else b[i:i + PIECE]) for i in range(16, len(b), PIECE)]
    return h, w, ht, levels, len(b) - 16, digest(b).hex(), list(map(len, out)), b''.join(out)

def pack(folder, jobs):
    folder = folder.rstrip('/\\'); dst = folder + '.pack'; part, journal = dst + '.part', dst + '.part.txt'
    src, (text, rows) = files(folder), text_index(folder)
    old = Pack(dst) if os.path.exists(dst) else None
    if not src and not old: sys.exit('no pictures in ' + folder)
    spl = 8 if (any(p.endswith('.bc7') for p, _ in src.values()) if src else old.split) else 0
    if old and old.split != spl: old = None
    if old and not text: text = old.text
    names = sorted(set(src) | (set(old.entries) if old else set()))
    # what an interrupted run wrote: whole entries, whose source has not changed since
    done, end = {}, 4096
    if os.path.exists(journal) and os.path.exists(part):
        room = os.path.getsize(part)
        for l in open(journal):
            try: r = json.loads(l)
            except ValueError: break
            if r['end'] > room: break
            done[r['h']] = r; end = r['end']
        for h in list(done):
            if h in src and filetime(src[h][1]) != done[h]['time']: del done[h]
    out = open(part, 'r+b' if os.path.exists(part) else 'w+b'); out.truncate(end)
    with open(journal + '~', 'w') as j: j.writelines(json.dumps(r) + '\n' for r in done.values())
    os.replace(journal + '~', journal)
    log = open(journal, 'a')
    def add(h, w, ht, levels, raw, dig, sizes, b, t):
        nonlocal end
        at = (end + 4095) & ~4095
        if shutil.disk_usage(os.path.dirname(os.path.abspath(dst))).free < FREE + len(b): sys.exit('stopped: the disk is nearly full')
        out.seek(at); out.write(b); out.flush(); end = at + len(b)
        done[h] = r = dict(h=h, at=at, end=end, w=w, ht=ht, levels=levels, raw=raw, dig=dig, sizes=sizes, time=t)
        log.write(json.dumps(r) + '\n'); log.flush()
    todo = []
    if old:
        with open(dst, 'rb') as f:
            for h in names:
                e = old.entries.get(h)
                if h in done or not e or (h in src and filetime(src[h][1]) != e[2]):
                    if h not in done: todo.append(h)
                    continue
                add(h, e[4], e[5], e[6], e[7], e[11].hex(), old.pieces(e), old.packed(e, f), e[2])
    else: todo = [h for h in names if h not in done]
    total = sum(src[h][1].st_size for h in todo); t0 = said = time.time(); seen = 0
    print(f'{folder}: {len(names)} pictures, {len(names) - len(todo)} there already, {len(todo)} to pack ({total >> 20} MB)', flush=True)
    if todo:
        from multiprocessing import Pool
        with Pool(jobs, idle) as P:
            for h, w, ht, levels, raw, dig, sizes, b in P.imap(squeeze, [(h, src[h][0], spl) for h in todo]):
                add(h, w, ht, levels, raw, dig, sizes, b, filetime(src[h][1])); seen += raw
                if time.time() - said > 15:
                    said = time.time(); print(f'  {100 * seen / total:.0f} %, {(total - seen) / seen * (said - t0) / 60:.1f} min left', flush=True)
    entries, sizes = [], []
    for h in names:
        r, o = done[h], old.entries.get(h) if old else None
        size, depth = rows.get(h) or ((o[3], o[8]) if o else (0, 0.0))
        entries.append(ENTRY.pack(int(h, 16), r['at'], r['time'], size, r['w'], r['ht'], r['levels'], r['raw'], depth, len(sizes), 0, bytes.fromhex(r['dig'])))
        sizes += r['sizes']
    ix = b''.join(entries) + np.array(sizes, '<u4').tobytes() + text
    at = (end + 4095) & ~4095
    out.seek(at); out.write(ix)
    out.seek(0); out.write(HEAD.pack(MAGIC, VERSION, len(names), PIECE, spl, len(sizes), len(text), at, len(ix), fnv(ix)))
    out.flush(); os.fsync(out.fileno()); out.close(); log.close()
    os.replace(part, dst); os.remove(journal)
    raw = sum(done[h]['raw'] + 16 for h in names)
    print(f'{dst}: {raw >> 20} -> {os.path.getsize(dst) >> 20} MB ({100 * os.path.getsize(dst) / raw:.1f} %)')

# ---- verify

def check(job):
    path, h, places = job
    if path not in _packs: _packs[path] = Pack(path)
    try: b = _packs[path].read(h)
    except Exception as x: return h, 0, [f'{h}: {x}']
    bad = []
    for p in places:
        try: same = open(p, 'rb').read() == b
        except OSError as x: same = False
        if not same: bad.append(f'{h}: differs from {p}')
    return h, len(b), bad

def verify(folder, others, jobs):
    from multiprocessing import Pool
    folder = folder.rstrip('/\\'); path = folder + '.pack'; p = Pack(path)
    ext = 'bc7' if p.split else 'bc4'; bad = []; n = compared = 0
    places = [folder] + [o.rstrip('/\\') for o in others]
    for d in places:
        there = files(d); extra = sorted(set(there) - set(p.entries)); gone = sorted(set(p.entries) - set(there))
        bad += [f'{h}: in {d}, not in the pack' for h in extra]
        if gone: print(f'  {d}: {len(gone)} of the pack have no file there'); bad += [f'{h}: no file in {d}' for h in gone] if there else []
        text, rows = text_index(d)
        if text and text != p.text: bad.append(f'{d}/index.txt differs')
        for h, (s, depth) in rows.items():
            e = p.entries.get(h)
            if not e or e[3] != s or e[8] != struct.unpack('<f', struct.pack('<f', depth))[0]: bad.append(f'{h}: listed otherwise in {d}/index.txt')
        bad += [f'{h}: shown, but not listed in {d}' for h, e in p.entries.items() if text and e[3] and h not in rows]
    have = [d for d in places if os.path.isdir(d)]
    J = [(path, h, [f'{d}/{h}.{ext}' for d in have]) for h in p.entries]
    with Pool(jobs, idle) as P:
        for h, b, x in P.imap_unordered(check, J, 4): n += b; compared += 1; bad += x
    print(f'{path}: {compared} of {len(p.entries)} entries unpacked ({n >> 20} MB), compared with {len(have)} folder(s): ' + (f'{len(bad)} WRONG' if bad else 'all the same'))
    for x in bad[:20]: print('  ' + x)
    return not bad

def main():
    a = sys.argv[1:]; jobs = 6
    if '-j' in a: i = a.index('-j'); jobs = int(a[i + 1]); del a[i:i + 2]
    if len(a) < 2: sys.exit(__doc__)
    idle()
    if a[0] == 'pack': pack(a[1], jobs)
    elif a[0] == 'verify': sys.exit(0 if verify(a[1], a[2:], jobs) else 1)
    elif a[0] == 'list':
        p = Pack(a[1].rstrip('/\\') + '.pack')
        for h, e in p.entries.items(): print(h, f'{e[3] >> 16}x{e[3] & 65535}', f'{e[4]}x{e[5]}', e[6], e[7] + 16, sum(p.pieces(e)))
    elif a[0] == 'unpack' and len(a) > 2:
        p = Pack(a[1].rstrip('/\\') + '.pack'); os.makedirs(a[2], exist_ok=True)
        for h in a[3:] or p.entries:
            b = p.read(h)
            if b is None: sys.exit(h + ' is not in the pack')
            f = f"{a[2]}/{h}.{'bc7' if p.split else 'bc4'}"
            open(f, 'wb').write(b); t = (p.entries[h][2] - 116444736000000000) * 100; os.utime(f, ns=(t, t))
        if not a[3:]: open(f'{a[2]}/index.txt', 'wb').write(p.text)
    else: sys.exit(__doc__)

if __name__ == '__main__': main()
