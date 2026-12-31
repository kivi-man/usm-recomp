#!/usr/bin/env python3
"""The whole city's real buildings, streets and their textures in one file, drawn far away in place of the game's boxes
(sdk/runtime/gpu/far_city.cpp). The game keeps only the districts around the player in memory.

  python tools/city_far.py OUT        OUT: dist-retail/assets/city_far.bin (reads amalga_xb.pak and assets/tex_2k or its pack)

Mesh files in the packs ("XBXM", version 0x1601): directory of 12 byte entries (type in the top byte, offset): 1 a
material (name hash, shader hash, at +0x1C four tints for the times of day, at +0x60 the texture's name hash), 2 a mesh
(sections at +0xC, sphere at +0x20). A section: material +0, primitive +0x28 (Xbox numbers: 5 list, 6 strip, 8 quads),
index count +0x2C (0: the vertices in order), indices +0x30, vertices +0x40, vertex data +0x44, size +0x48, stride +0x50 (position, texture
coordinates, colour: its red is the light baked in). The districts' meshes are in world coordinates, others are placed by a map (placed()). No light and no fog
at run time: texture x colour x tint, for USBuildingSimple also x a 256 step picture of the time of day read at height x
0.02; USM_Building blends that by the texture's alpha over a second texture (+0x68, five times larger) x another such
picture at height x 0.01. Game content: never share the result."""
import collections, ctypes, hashlib, os, re, struct, sys
import numpy as np, shapely
sys.path.insert(0, os.path.dirname(__file__))
from ui_textures import packs, decode
from ui_upscale import fnv
import tex_pack
import city_gen

TEX2K = 'dist-retail/assets/tex_2k'
TEXMAX = 256

def name_hash(n):
    r = 0
    for c in n.lower(): r = (r * 33 + ord(c)) & 0xffffffff
    return r
RAMP, WINDOWS = name_hash('USBuildingSimple'), name_hash('USM_Building')
PLAIN = 0x372147e         # a short material: the texture's name at +0x1C, no tints (the room in the castle, district UN)
GRUNGE, SHINY = name_hash('us_grunge'), name_hash('SMShiny')
# the city's cars: the parts of their models (number of vcl_modcarNNN, vcl_checkercabNNN), where they are, painted or not
WHEELS = [(26, -.852, -.471, -1.419, 0), (27, .844, -.471, 1.765, 0), (28, .902, -.471, -1.419, 0), (29, -.794, -.471, 1.765, 0)]
NOSES = [[(1, .028, .184, -.157, 1), (2, -.923, -.087, 1.244, 1), (4, .972, -.087, 1.244, 1), (3, -.727, .506, .373, 0), (5, .777, .506, .373, 0), (6, .028, -.768, -.157, 0)],
         [(7, .028, .184, -.157, 1), (8, -.912, -.106, 1.201, 1), (10, .962, -.106, 1.201, 1), (9, -.727, .527, .181, 0), (11, .777, .527, .181, 0), (12, .028, -.768, -.157, 0)],
         [(13, .028, .184, -.157, 1), (14, -.916, -.111, 1.230, 1), (16, .966, -.111, 1.230, 1), (15, -.771, .450, .352, 0), (17, .821, .450, .352, 0), (18, .028, -.768, -.157, 0)]]
BACKS = [[(19, .028, .184, -.157, 1), (20, .028, .114, -.157, 0)], [(21, .028, .184, -.157, 1), (22, .025, .032, -1.385, 0)], [(23, .028, .184, -.157, 1), (24, .025, .070, -1.228, 0)]]
CAB = [(0, 0, 0, 0, 0), (1, -.831, -.596, 1.959, 0), (2, -.831, -.596, -1.359, 0), (3, 1.027, -.596, 1.959, 0), (4, 1.027, -.596, -1.359, 0), (5, .080, -.101, 5.609, 0)]
SKIP = {name_hash(n) for n in ('USColorVol', 'us_grunge', 'USLOD')} | {0}

u32 = lambda d, o: struct.unpack_from('<I', d, o)[0]

def find_textures(pack):
    """name hash -> (w, h, format, level 0, palette)"""
    out, base = {}, u32(pack, 0x1c)
    def add(h, a):
        if h in out: return
        if pack[a:a + 4] == b'DDS ':
            H, w = struct.unpack_from('<2I', pack, a + 12); flags, cc, bits = struct.unpack_from('<I4sI', pack, a + 80); d = a + 128
            if cc in (b'DXT1', b'DXT3', b'DXT5'):
                n = max(1, (w + 3) // 4) * max(1, (H + 3) // 4) * (8 if cc == b'DXT1' else 16); out[h] = (w, H, cc.decode(), pack[d:d + n], None)
            elif bits == 8: out[h] = (w, H, 'P8', pack[d + 1024:d + 1024 + w * H], pack[d:d + 1024])
            elif bits == 32: out[h] = (w, H, 'RGBA', pack[d:d + w * H * 4], None)
        elif pack[a:a + 4] == b'DDSM':
            H, w = struct.unpack_from('<2I', pack, a + 12); n = struct.unpack_from('<H', pack, a + 128)[0]
            d = a + (128 + 8 + 32 * n + 127 & ~127)
            for i in range(n):
                out.setdefault(u32(pack, a + 136 + 32 * i), (w, H, 'P8', pack[d + n * 1024:d + n * 1024 + w * H], pack[d + i * 1024:d + i * 1024 + 1024]))
    # one picture under several palettes: hash and name of each in the file itself
    for m in re.finditer(rb'DDSM\x7c\0\0\0', pack):
        if pack[m.start() + 130:m.start() + 135] == b'DDSMP': add(None, m.start())
    for o in range(0x30, base - 16, 4):
        h, t, off, size = struct.unpack_from('<4I', pack, o)
        if t == 6 and h and base + off < len(pack) and pack[base + off:base + off + 3] == b'DDS': add(h, base + off)
        # an .ifl: names of pictures, one line for each time of day (day, night, rain, sunset)
        if t == 8 and h and base + off < len(pack):
            names = pack[base + off:base + off + 2048].split(b'\0')[0].lower()
            if b'.tga' in names[:64]: out.setdefault(h, [name_hash(n.decode('latin1')) for n in re.findall(rb'([^\s\\/]+)\.tga', names)])
    return out

def triangles(prim, ix):
    if prim == 5: return ix[:len(ix) // 3 * 3].reshape(-1, 3)
    if prim == 6:
        t = np.stack([ix[:-2], ix[1:-1], ix[2:]], 1); t[1::2] = t[1::2][:, [1, 0, 2]]
        return t[(t[:, 0] != t[:, 1]) & (t[:, 1] != t[:, 2]) & (t[:, 0] != t[:, 2])]
    if prim == 8: q = ix[:len(ix) // 4 * 4].reshape(-1, 4); return q[:, [0, 1, 2, 0, 2, 3]].reshape(-1, 3)
    return np.zeros((0, 3), np.uint16)

def mesh_files(d):
    """name hash -> (file start, mesh start, materials) of a pack's meshes"""
    out = {}
    for m in re.finditer(b'XBXM\x01\x16\0\0', d):
        h = m.start(); D = u32(d, h + 12); mats = {}
        for i in range(u32(d, h + 8)):
            t, p = d[h + D + i * 12 + 3], h + u32(d, h + D + i * 12 + 4)
            if t == 1: mats[u32(d, p)] = d[p:p + 0x80]
            elif t == 2: out.setdefault(u32(d, p), []).append((h, p, mats))
    return out

def materials_of(d):
    """name hash -> material, of all the files of a pack, those without meshes as well"""
    out = {}
    for m in re.finditer(b'XBXM\x01\x16\0\0', d):
        h = m.start(); D = u32(d, h + 12)
        for i in range(u32(d, h + 8)):
            p = h + u32(d, h + D + i * 12 + 4)
            if d[h + D + i * 12 + 3] == 1: out.setdefault(u32(d, p), d[p:p + 0x80])
    return out

def sections(d, h, p, mats):
    """(material bytes, positions, uvs, colours, triangles) of a mesh"""
    for k in range(u32(d, p + 8)):
        s = h + u32(d, h + u32(d, p + 12) + k * 8 + 4); nv, st, n = u32(d, s + 0x40), u32(d, s + 0x50), u32(d, s + 0x2c)
        mat = mats.get(u32(d, s))
        if mat is None or st not in (24, 32, 36) or not nv: continue
        v = np.frombuffer(d, np.uint8, nv * st, h + u32(d, s + 0x44)).reshape(nv, st)
        f = np.ascontiguousarray(v[:, :20] if st < 36 else v[:, [*range(12), *range(24, 32)]]).view('<f4'); ix = np.frombuffer(d, '<u2', n, h + u32(d, s + 0x30)) if n else np.arange(nv, dtype=np.uint16)
        t = triangles(u32(d, s + 0x28), ix)
        if len(t) and t.max() < nv: yield mat, f[:, :3], f[:, 3:5], v[:, st - 4:], t

def placed(d):
    """(mesh's name hash, x, y, z, degrees, materials' hashes for its four slots, 0: the mesh's own) of a district's static objects: trees, poles, signs, roof boxes. Its map: at
    +0x10 numbers of meshes, materials and objects, at +0x18 the meshes' hashes, the materials', then 32 bytes for each
    object: degrees +2, position +4, flags +0x10 (its low half: which distance it is drawn to, 0x10: no mesh), mesh +0x18, materials +0x1C, one for
    each slot (a material's slot: its byte +0x18)"""
    a = np.frombuffer(d, '<u4', len(d) // 4)
    for i in np.flatnonzero((a == 0x40) | (a == 0x38)):
        H = int(i) * 4 - 8
        if H < 12 or H + 0x40 > len(d) or a[i - 3] != 0xcdcdcdcd: continue
        meshes, materials, objects = struct.unpack_from('<3H', d, H + 0x10); E = (H + 0x18 + 4 * (meshes + materials) + 3) & ~3
        if not 0 < meshes < 3000 or not objects or E + objects * 32 > len(d): continue
        for o in range(E, E + objects * 32, 32):
            m = struct.unpack_from('<H', d, o + 0x18)[0]
            swap = tuple(u32(d, H + 0x18 + 4 * (meshes + b)) if 0 < b < materials else 0 for b in d[o + 0x1c:o + 0x20])
            if not d[o + 0x10] & 16 and m < meshes: yield (u32(d, H + 0x18 + 4 * m), *struct.unpack_from('<3f', d, o + 4), struct.unpack_from('<H', d, o + 2)[0], swap)

def picture(t, dll):
    """(w, h, BC7 levels) of a texture: a smaller level of the 2K pack's, else the game's own packed"""
    w, H, fmt, data, pal = t
    px = decode(w, H, fmt, data, pal)
    key = f'{fnv(data if fmt.startswith("DXT") else px[..., [2, 1, 0, 3]].tobytes()):016x}'
    b = tex_pack.load(TEX2K, key)
    if b:
        _, W, h, n = struct.unpack_from('<4sIII', b); o = 16
        while max(W, h) > min(TEXMAX, max(w, H) * 2) and n > 1:
            o += max(1, (W + 3) // 4) * max(1, (h + 3) // 4) * 16; W, h, n = max(1, W // 2), max(1, h // 2), n - 1
        return W, h, n, b[o:], True, int(px[..., 3].min())
    px = np.ascontiguousarray(px); n = max(w, H).bit_length(); buf = np.empty(w * H * 3 + 65536, np.uint8)
    size = dll.Pack(px.ctypes.data_as(ctypes.c_void_p), w, H, n, buf.ctypes.data_as(ctypes.c_void_p))
    return w, H, n, buf[:size].tobytes(), False, int(px[..., 3].min())

def ramp(P, name):
    h = name_hash(name)
    t = next(t for d in P.values() if struct.pack('<I', h) in d for t in [find_textures(d).get(h)] if t)
    return decode(*t)[0]

def own_of(P, name): return find_textures(P[name]), materials_of(P[name])
def I_of(I, r):
    """the solid indices of a region"""
    a, n = r[3], r[4]
    for x in I:
        if a < 0: break
        if a == 0 and len(x) == n: yield x
        a -= len(x)
VERTEX = [('p', '<f4', 3), ('uv', '<f4', 2), ('c', 'u1', 4), ('t', '<u2'), ('m', '<u2'), ('t2', '<u2'), ('r', '<u2')]

def main(out, beyond=True):
    P = dict(packs()); shared = {}
    for k in ('CITY_ARENA', 'GAME'):
        for h, t in find_textures(P[k]).items(): shared.setdefault(h, t)
    dll = ctypes.CDLL(os.path.abspath('build/bc7pack.dll')); dll.Pack.restype = ctypes.c_int64
    tex, sets, made, pics, tints, regions = {}, [], {}, [], {}, []; V, I = [], []; nv = ni = 0
    lost, stats = collections.Counter(), collections.Counter()
    def index(own, h):                                          # four pictures, by the time of day
        def find(h): return own.get(h) or shared.get(h)
        t = find(h)
        if t is None: return None
        if (h, id(t)) not in tex:
            four = [find(t[i % len(t)]) for i in range(4)] if isinstance(t, list) else [t] * 4
            four = [x or next((y for y in four if y), None) for x in four]
            if not four[0]: lost['pictures of a list'] += 1; return None
            for x in four:
                if id(x) not in made:                           # many packs hold the same picture
                    same = hashlib.md5(repr(x[:3]).encode() + x[3] + (x[4] or b'')).digest()
                    if same not in made: made[same] = len(pics); pics.append(picture(x, dll))
                    made[id(x)] = made[same]
            tex[h, id(t)] = len(sets); sets.append([made[id(x)] for x in four])
        return tex[h, id(t)]
    def put(lists, pos, uv, tri, main, tint, bits=0, second=None, light=255, opacity=255):
        """vertices and triangles of what is not a mesh of the game's"""
        nonlocal nv
        v = np.zeros(len(pos), VERTEX); v['p'], v['uv'], v['t'], v['t2'], v['m'] = pos, uv, main, main if second is None else second, tint
        v['c'][:, 0], v['c'][:, 1], v['c'][:, 2] = light, opacity, bits
        V.append(v); lists[bits & 3 >= 2].append(tri.astype(np.uint32) + nv); nv += len(v)
    def look(own, ownmats, h):
        """picture set and tint of a material by its name's hash"""
        mat = ownmats.get(h) or mats.get(h); i = index(own, u32(mat, 0x60)) if mat else None
        return None if i is None else (i, tints.setdefault(mat[0x1c:0x5c], len(tints)))
    def raise_building(lists, looks, x, y, z, deg, trim, parts, W, D, H):
        """a gen_building, y: its centre's; its box"""
        a = np.radians(deg); co, si = np.cos(a), np.sin(a)
        for slot, second, p, uv, tri in city_gen.building(W, D, H, trim, parts):
            if looks[slot] is None: lost['building'] += 1; continue
            p = np.stack([x + p[:, 0] * co - p[:, 2] * si, y + p[:, 1], z + p[:, 2] * co + p[:, 0] * si], 1)
            # the light by height as the game's; what lies on the wall or the roof goes as cut out, a little nearer
            made_by_us.append((nv, nv + len(p)))
            kind = 2 if second >= 0 else 0 if slot in (4, 5) else 1; on = slot in (1, 7) or slot == 4 and not parts & 0x40
            put(lists, p, uv, tri, *looks[slot], kind << 4 | on, looks[second][0] if second >= 0 else None)
        f = city_gen.footprint(x, z, deg, W * 5, D * 5)
        return np.array([*f.min(0), 0])[[0, 2, 1]] + [0, y - H * 2.5, 0], np.array([*f.max(0), 0])[[0, 2, 1]] + [0, y + H * 2.5 + 1, 0]
    def add(d, own, mesh, lists, swap=(), at=None, paint=0, where=False, coloured=False):
        """a mesh's vertices, its triangles into lists (solid, blended); its box. at: a car's part, put there; paint: it has the
        car's colour; where: it is where it stands in the city"""
        nonlocal nv
        lo, hi = np.full(3, 1e9), np.full(3, -1e9)
        for mat, pos, uv, col, tri in sections(d, *mesh):
            if mat[0x18] < len(swap) and swap[mat[0x18]]: mat = swap[mat[0x18]]
            sh = u32(mat, 4)
            if coloured and sh == PLAIN: mat = mat[:0x1c] + np.ones(16, '<f4').tobytes() + bytes(4) + mat[0x1c:0x20] + bytes(0x10)
            if sh in SKIP and (at is None or sh != GRUNGE): continue
            if at is not None: pos = pos + np.array(at, '<f4')
            main = index(own, u32(mat, 0x60)); second = main; kind = 0
            if main is None: lost[hex(sh)] += len(tri); continue
            if sh == RAMP: kind = 1
            if sh == WINDOWS:                                   # where the wall's alpha is 0, the second texture
                second = index(own, u32(mat, 0x68))
                if second is not None: kind = 2
                else: second = main; lost['windows'] += len(tri)
            tint = mat[0x1c:0x5c]; lit = col[:, 2]
            if coloured:                                        # the light is one number here: its colour goes to the tint
                c = col[:, 2::-1].astype(float); m = c.mean(0); lit = c.max(1).round().astype(np.uint8)
                if m.max() > 0: tint = (np.frombuffer(tint, '<f4').reshape(4, 4) * np.append(m / m.max(), 1)).astype('<f4').tobytes()
            ti = tints.setdefault(tint, len(tints))
            mode = 0 if kind == 2 else min(u32(mat, 0x70), 3)               # 1 cut out, 2 blended, 3 added
            clamp = 0 if kind == 2 else (u32(mat, 0x68) != 0) << 2 | (u32(mat, 0x6c) != 0) << 3
            if sh in (GRUNGE, SHINY): mode = clamp = 0
            v = np.zeros(len(pos), VERTEX)
            v['p'], v['uv'], v['t'], v['m'], v['t2'] = pos, uv, main, ti, second
            v['c'][:, 0], v['c'][:, 1] = lit, col[:, 3]                # light, opacity
            v['c'][:, 2] = mode | clamp | kind << 4 | paint << 6                  # clamped u, v
            if at is None and where: tri = tri[pos[tri][:, :, 1].max(1) > -3.5]       # under the sea: tunnels
            V.append(v); lists[mode >= 2].append(tri.astype(np.uint32) + nv); nv += len(v)
            lo, hi = np.minimum(lo, pos.min(0)), np.maximum(hi, pos.max(0))
            stats[hex(sh), u32(mat, 0x68) != 0, u32(mat, 0x6c), u32(mat, 0x70), pics[sets[main][0]][5] < 200] += len(tri)
        return lo, hi
    def store(lists):
        nonlocal ni
        r = []
        for l in lists:
            a = np.concatenate(l).ravel() if l else np.zeros(0, np.uint32); r += [ni, len(a)]; I.append(a); ni += len(a)
        return r
    common, mats, kept = {}, {}, []                                # kept: textures are told apart by id()
    for k in ('CITY_ARENA', 'GAME'):
        for h, l in mesh_files(P[k]).items(): common.setdefault(h, (P[k], shared, l[0]))
        mats = {**materials_of(P[k]), **mats}
    made_by_us = []                                             # vertices of raised buildings
    bases, styles = [], []                                      # the made buildings: footprints; materials and sizes
    props, shapes, objects = {}, [], []                             # a shape: index ranges, radius
    for name, d in P.items():
        m = re.fullmatch(r'([A-Z]{2})(?:_V(\d))?', name)              # a story's version of a district: _V1, _V2
        if not m: continue
        own = find_textures(d); kept.append(own); files = mesh_files(d); lists = ([], []); boxes = []
        middle = lambda mesh: struct.unpack_from('<3f', d, mesh[1] + 0x20)
        away = lambda mesh: abs(middle(mesh)[0]) + abs(middle(mesh)[2])
        # the city's own meshes are where they stand, objects around 0 0 and placed by the map. The districts around 0 0
        # have both there: a mesh within the district's bounds, not at 0 0 itself and not on the map is the city's
        for l in files.values():
            for mesh in l:
                if away(mesh) >= 150: boxes.append(add(d, own, mesh, lists, where=True, coloured=name == 'UN'))      # UN: a castle in the south under dark blue night light
        if boxes:
            low, high = np.min([b[0] for b in boxes], 0) - 5, np.max([b[1] for b in boxes], 0) + 5
            if max(low[0], low[2], -high[0], -high[2]) < 150:
                on_map = {o[0] for o in placed(d)}
                for h, l in files.items():
                    for mesh in l:
                        c = middle(mesh)
                        if h not in on_map and 2 <= away(mesh) < 150 and low[0] < c[0] < high[0] and low[2] < c[2] < high[2]:
                            boxes.append(add(d, own, mesh, lists, where=True)); print(name, hex(h), [round(x) for x in c]) if len(sys.argv) > 2 else None
        ownmats = materials_of(d)
        for x, y, z, deg, trim, parts, W, D, H, nine in city_gen.recipes(d):   # those the game makes itself
            looks = [look(own, ownmats, q) for q in nine]
            boxes.append(raise_building(lists, looks, x, y, z, deg, trim, parts, W, D, H)); bases.append((x, z, deg, W * 5, D * 5)); styles.append((name, looks, trim, parts, W, D, H))
        if lists[0] or lists[1]:
            regions.append([m[1].encode().ljust(3, b'\0') + bytes([int(m[2] or 0)]), np.min([b[0] for b in boxes], 0), np.max([b[1] for b in boxes], 0), *store(lists)])
        for h, x, y, z, turn, swap in placed(d):
            where = (d, own, files[h][0]) if h in files else common.get(h)
            if not where: lost['object'] += 1; continue
            lost['material'] += sum(1 for s in swap if s and s not in ownmats and s not in mats)
            swap = [s and (ownmats.get(s) or mats.get(s) or 0) for s in swap]
            key = h, id(where[0]), *swap, id(d) if any(swap) else 0
            if key not in props:
                lists = ([], []); lo, hi = add(where[0], own, where[2], lists, swap); props[key] = len(shapes) if lists[0] or lists[1] else None
                if props[key] is not None: shapes.append([*store(lists), float(np.linalg.norm(np.maximum(abs(lo), abs(hi))))])
            if props[key] is not None: objects.append(struct.pack('<4f2HI', x, y, z, np.radians(turn), props[key], int(m[2] or 0), *struct.unpack('<I', m[1].encode() + b'\0\0')))
    # the land under the made buildings and, beyond, more city (city_gen.plan)
    q = own_of(P, 'JL'); jl, jm = q; everywhere = np.concatenate(V)['p']; T = np.concatenate([x for r in regions for x in I_of(I, r)]).reshape(-1, 3)
    ours = np.zeros(nv + 1, int); np.add.at(ours, [a for a, b in made_by_us], 1); np.add.at(ours, [b for a, b in made_by_us], -1); T = T[np.cumsum(ours)[T[:, 0]] == 0]
    there = city_gen.occupied(everywhere, T); sea = city_gen.water(decode(*shared[city_gen.SEA_MASK])[..., 3])
    own_land = shapely.union_all([shapely.Polygon(city_gen.footprint(*b)) for b in bases]); land = city_gen.mainland(sea, there)
    def surface(h, own=jl, among=jm): return index(own, h), tints.setdefault(next(m for m in among.values() if u32(m, 0x60) == h)[0x1c:0x5c], len(tints))
    green = own_of(P, 'EF')
    looks = {'street': (surface(0x8eb413dd), 225, 5), 'lot': (surface(0xb9ade57f), 215, 5), 'yard': (surface(0x16404e87), 225, 5), 'walk': (surface(0x1717a62c), 240, 4.8),
             'grass': (surface(0x545eeb02, *green), 235, 6), 'water': ((surface(0xb9ade57f)[0], tints.setdefault(np.array(city_gen.SEA, '<f4').tobytes(), len(tints))), 255, 5)}
    looks['crossing'] = looks['street']; looks['far'] = looks['yard']
    if beyond:
        side = [[(i, s[1][5], *s[2:4]) for i, s in enumerate(styles) if city_gen.region(*bases[i][:2])[1] == k and s[1][5] and s[1][6]] for k in range(3)]
        houses, ground, trees = city_gen.plan(land, there, own_land, side)
    else: houses, trees, ground = [], [], [('lot', own_land.buffer(130).buffer(-95).intersection(land).difference(there), None, 0, 0)]
    river = sea.intersection(shapely.union_all([shapely.box(-9e3, -4200, 9e3, -1895), shapely.box(-9e3, 2495, 9e3, 4200)]))
    if beyond: ground += [('water', g, None, 0, 0) for g in shapely.get_parts(river)]
    tiles = collections.defaultdict(lambda: (([], []), []))
    for what, g, across, x, z in ground:
        v, t = city_gen.triangles(g)
        if not len(t): continue
        lists, boxes = tiles[tuple(np.floor(v.mean(0) / 500).astype(int)) if what != 'water' else ('w', v[0, 1] > 0)]; (main, tint), light, size = looks[what]
        y = -3 if what == 'water' else city_gen.GROUND; uv = v / size
        if across: k = (v[:, 0] - x if across[0] == 'x' else v[:, 1] - z) / 5; uv = np.stack([1 - k if across[1] == '-' else k, v[:, int(across[0] == 'x')].astype(float) / 5], 1)
        elif what == 'crossing': uv = np.stack([.2 + (v[:, 0] - x) / 10, v[:, 1] / 5], 1)
        put(lists, np.insert(v, 1, y, 1), uv, t, main, tint, light=light)
        boxes.append((np.insert(v.min(0), 1, -5), np.insert(v.max(0), 1, 0)))
        if what != 'water' and shapely.distance(g, sea) < 1:
            p, uv, t = city_gen.quay(g, sea)
            if len(t): put(lists, p, uv, t, *looks['yard'][0], light=170)
    for i, x, z, deg, trim, parts, W, D, H in houses:
        lists, boxes = tiles[int(x // 500), int(z // 500)]; boxes.append(raise_building(lists, styles[i][1], x, H * 2.5 + city_gen.GROUND, z, deg, trim, parts, W, D, H))
    if beyond:
        first = len(pics); pics.extend(picture((64, 4, 'RGBA', city_gen.sky(i), None), dll) for i in range(4)); sets.append([first + i for i in range(4)])
        white = tints.setdefault(np.ones(16, '<f4').tobytes(), len(tints))
        for i, (p, uv, o, t) in enumerate(city_gen.haze()): lists, boxes = tiles['haze', i]; put(lists, p, uv, t, len(sets) - 1, white, 2, opacity=o); boxes.append((p.min(0), p.max(0)))
    for lists, boxes in tiles.values(): regions.append([b'zz\0\0', np.min([b[0] for b in boxes], 0), np.max([b[1] for b in boxes], 0), *store(lists)])
    kinds = []
    for h in city_gen.TREES if trees else ():
        lists = ([], []); lo, hi = add(*common[h], lists); kinds.append(len(shapes)); shapes.append([*store(lists), float(np.linalg.norm(np.maximum(abs(lo), abs(hi))))])
    for x, z, deg, k in trees: objects.append(struct.pack('<4f2HI', x, city_gen.GROUND, z, np.radians(deg), kinds[k], 0, *struct.unpack('<I', b'zz\0\0')))
    print(len(bases), 'buildings of the game\'s own making,', len(houses), 'of ours,', len(trees), 'trees')
    def simple(lists, grid):
        """a mesh's solid triangles with the vertices of each cell made one"""
        nonlocal nv
        v = np.concatenate(V); t = np.concatenate(lists[0]); used, ix = np.unique(t, return_inverse=True); v = v[used]
        key = np.column_stack([np.floor(v['p'] / grid + 0.5).astype(int), v['t'], v['m'], v['c'][:, 2]])
        _, first, cell = np.unique(key, axis=0, return_index=True, return_inverse=True); cell = cell.ravel(); r = v[first].copy()
        for k in range(3): r['p'][:, k] = np.bincount(cell, v['p'][:, k]) / np.bincount(cell)
        t = cell[ix.reshape(-1, 3)]; t = t[(t[:, 0] != t[:, 1]) & (t[:, 1] != t[:, 2]) & (t[:, 0] != t[:, 2])]
        V.append(r); nv += len(r)
        return [t.astype(np.uint32) + nv - len(r)], []
    # the cars, each as it is and simpler: the cab, then the others by nose * 3 + back
    models = len(shapes)
    for name, parts in [('vcl_checkercab', CAB)] + [('vcl_modcar', [(0, .025, .008, .386, 0), *WHEELS, *n, *b]) for n in NOSES for b in BACKS]:
        lists = ([], []); size = 0
        for part, x, y, z, paint in parts:
            lo, hi = add(*common[name_hash(f'{name}{part:03d}')], lists, (), (x, y, z), paint); size = max(size, np.linalg.norm(np.maximum(abs(lo), abs(hi))) if part != 5 or name != 'vcl_checkercab' else 0)
        # its shadow: a black board under it
        k = V[-1][:4].copy(); k['p'] = [(-.85, -.86, -2.2), (.85, -.86, -2.2), (.85, -.86, 2.3), (-.85, -.86, 2.3)]; k['c'] = 0; lists[0].append(np.array([[0, 1, 2], [0, 2, 3]], np.uint32) + nv); V.append(k); nv += 4
        for l in (lists, simple(lists, 0.12), simple(lists, 0.4)): shapes.append([*store(l), float(size)]); print(name, len(shapes) - 1, sum(len(x) for x in l[0]), 'triangles')
    V, I = np.concatenate(V), np.concatenate(I)
    with open(out + '.tmp', 'wb') as f:
        f.write(struct.pack('<4s10I', b'FAR5', len(regions), len(pics), len(tints), len(sets), len(V), len(I), V.itemsize, len(shapes), len(objects), models))
        for n, lo, hi, a, b, c, e in regions: f.write(struct.pack('<4s6f4I', n, *lo, *hi, a, b, c, e))
        for r in shapes: f.write(struct.pack('<4If', *r))
        f.write(b''.join(objects))
        for t in tints: f.write(t)
        for kind in ('', '_window'):                            # light by height over the ground, 256 steps
            for time in ('day', 'night', 'rainy', 'sunset'): f.write((ramp(P, f'us_{time}_light{kind}')[:, :4] / 255.0).astype('<f4').tobytes())
        f.write(np.array(sets, '<f4').tobytes())
        o = 0
        for p in pics: f.write(struct.pack('<4I', p[0], p[1], p[2], o)); o += len(p[3])
        f.write(V.tobytes()); f.write(I.tobytes())
        for p in pics: f.write(p[3])
    os.replace(out + '.tmp', out)
    print(len(regions), 'districts,', len(objects), 'objects of', len(shapes), 'shapes,', len(I) // 3, 'triangles,', len(V), 'vertices,', len(pics), 'textures',
          sum(p[4] for p in pics), 'from the 2K pack,', len(tints), 'tints,', os.path.getsize(out) >> 20, 'MB; no texture:', dict(lost))
    return stats

if __name__ == '__main__':
    s = main(sys.argv[1], '--own' not in sys.argv)
    if len(sys.argv) > 2:
        for k, n in s.most_common(40): print(k, n)
