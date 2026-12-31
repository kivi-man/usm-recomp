#!/usr/bin/env python3
"""Every Spider-Man model of the game for the suit painter, out of the player's own data files.

  python tools/suit_painter/extract.py [--only ID]     -> extracted/suit_painter/models/<id>/{model.json,model.bin,*.png}

Reads data/packs/amalga_xb.pak and assets/tex_2k (never writes there). Blender (blender.exe, found by itself in Program
Files) lays the models out flat: the game's own texture coordinates cannot be painted on, as the arms and legs of most
suits have a single point of the picture for their colour and the left half shares its texels with the right one.

model.bin, one after another as model.json says ("lods", 0 the near model, 1 the far one):
  vertices  32 bytes each as the game has them (position, normal 11:11:10, texture, bones, weights) with OUR texture
            coordinates; then for each the game's own coordinates (2 floats), a number of its part (section), a float
  indices   uint32 triangles, in the order of the sections
  far.bin: for the far model's own 512 picture, where each texel's colour is on the near model's (2 floats, -1 none).
Game content: never share or publish what this writes."""
import io, json, os, re, struct, subprocess, sys, tempfile
import numpy as np
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.dirname(HERE))
from ui_textures import packs, decode
from ui_upscale import fnv
import tex_pack
from city_far import u32, name_hash, mesh_files, find_textures, triangles

OUT = os.path.join(ROOT, 'extracted', 'suit_painter', 'models')
TEX2K = os.path.join(ROOT, 'dist-retail', 'assets', 'tex_2k')
PAK = os.path.join(ROOT, 'dist-retail', 'assets', 'data', 'packs', 'amalga_xb.pak')
FAR = 512
# Peter in the suit without the mask is only in the October 2005 debug build's files; left out when they are not there
DEBUG = os.path.join(ROOT, 'dist', 'assets', 'data', 'packs', 'amalga_xb.pak')
# id, pack, near mesh, far mesh, names
MODELS = [('klasik', 'ULTIMATE_SPIDERMAN', 0xeef8a4b7, 0xeef8a4b8, 'Klasik kostüm', 'Classic suit'),
          ('siyah', 'USM_BLACKSUIT_COSTUME', 0x9ce9e726, 0x9ce9e727, 'Siyah kostüm', 'Black suit'),
          ('gures', 'USM_WRESTLING_COSTUME', 0x30cc68e3, 0x30cc68e4, 'Güreşçi kostümü', 'Wrestling suit'),
          ('arachno', 'ARACHNO_MAN_COSTUME', 0xa33ea207, 0xa33ea208, 'Arachno-Man', 'Arachno-Man'),
          ('kapusonlu', 'PETER_HOODED', 0x0e1838c2, 0x0e1838c3, 'Peter Parker (kapüşonlu)', 'Peter Parker (hooded)'),
          ('peter', 'PETER_PARKER', 0xbdac9c74, 0xbdac9c75, 'Peter Parker (ceketli)', 'Peter Parker (jacket)')]
# models that stand in for one of the game's: id -> the game's model, the meshes; the kinds of their sections by material:
# (piece of their own, colour factor for the light of the game's section, read with the soft round shading)
STAND_IN = {'maskesiz': ('klasik', 'ULTIMATE_SPIDERMAN', (0xeef8a4b7, 0xeef8a4b8), 'us_char_spheremap_noink_2b')}
if os.path.exists(DEBUG): MODELS.append(('maskesiz', 'CH_USM_PETERHEAD', 0xdb91d6d6, 0xdb91d6d7, 'Maskesiz Spider-Man', 'Spider-Man without the mask'))
KIND = {'a70b126c': (1, 1.2, 1), 'd65af865': (1, 1.2, 1), 'a704dfbb': (2, .8, 1), '0cd1907a': (3, 1., 1)}
SPHERES = {name_hash(a + b + c): a + b + c for a in ('us_char_spheremap_', 'us_char_sphrmap_') for b in ('ink', 'noink')
           for c in ('', 'b', '_2', '_2b', '_3', '_3b', '_4', '_4b')}
SOLID = name_hash('uspersonsolid')

def picture_2k(key):
    """the largest level of a picture of the 2K pack, None when it is not there"""
    b = tex_pack.load(TEX2K, key)
    if not b: return None
    _, W, H, n = struct.unpack_from('<4sIII', b)
    head = struct.pack('<4s7I44x', b'DDS ', 124, 0x81007, H, W, W * H, 0, 1) + struct.pack('<2I4s5I', 32, 4, b'DX10', 0, 0, 0, 0, 0)
    head += struct.pack('<5I', 0x1000, 0, 0, 0, 0) + struct.pack('<5I', 98, 3, 0, 1, 0)
    return Image.open(io.BytesIO(head + b[16:16 + W * H])).convert('RGBA')

def lod(d, mesh):
    """a mesh's sections: the game's vertices as bytes, triangles, material; and its bones' places"""
    h, p, mats = mesh; out = []
    n, at = u32(d, p + 0x10), h + u32(d, p + 0x14)
    bones = np.frombuffer(d, '<f4', n * 16, at).reshape(n, 4, 4)[:, 3, :3]
    for k in range(u32(d, p + 8)):
        s = h + u32(d, h + u32(d, p + 12) + k * 8 + 4)
        if u32(d, s + 0x50) != 32: continue
        nv, ni = u32(d, s + 0x40), u32(d, s + 0x2c); m = mats[u32(d, s)]
        v = np.frombuffer(d, np.uint8, nv * 32, h + u32(d, s + 0x44)).reshape(nv, 32)
        ix = np.frombuffer(d, '<u2', ni, h + u32(d, s + 0x30)) if ni else np.arange(nv, dtype=np.uint16)
        names = np.frombuffer(d, '<u2', u32(d, s + 8), h + u32(d, s + 0xc))
        w = struct.unpack_from('<6I', m, 0x38); solid = u32(m, 4) == SOLID
        out.append(dict(v=v, t=triangles(u32(d, s + 0x28), ix).astype(np.int64), bones=names, nv=nv, ni=ni, prim=u32(d, s + 0x28),
                        first=[float(x) for x in np.frombuffer(v[0, :12].tobytes(), '<f4')], texture=u32(m, 0x18), sphere=u32(m, 0x20),
                        tint=[round(x, 4) for x in struct.unpack_from('<3f', m, 0x28)], mode=int(w[2] != 0) + 2 * int(w[1] != 0), outline=bool(w[4]),
                        solid=[round(x, 4) for x in struct.unpack_from('<2f', m, 0x50)] if solid else None, material='%08x' % u32(m, 0)))
    return out, bones

def stand_in(secs, bones, game, game_bones):
    """another model's sections as parts of the game's: each triangle goes to a section of the game's whose bones it needs, with
    that one's bones, light and round shading. Bones are the same when they are at the same place; the skeletons were
    built in the same pose, the head's few differ in number and height alone"""
    to = [int(np.argmin(np.linalg.norm(game_bones - b, axis=1) + (np.abs(np.arange(len(game_bones)) - i) > 1))) for i, b in enumerate(bones)]
    to[5] = 5; out = []                                 # the head: the only one the game's own is not within 2 cm of
    off = [float(np.linalg.norm(game_bones[t] - b)) for t, b in zip(to, bones)]; assert max(o for i, o in enumerate(off) if i != 5) < .03, off
    for i, s in enumerate(secs):
        kind = KIND.get(s['material'], (0, 1., 0)); v = s['v']; w = v[:, 28:32]; b = np.array(to)[s['bones'][np.where(w > 0, v[:, 24:28], 0)]]
        left = np.ones(len(s['t']), bool); body = [k for k, g in enumerate(game) if g['mode'] == 3]
        for k in sorted(body, key=lambda k: (game[k]['sphere'] != s['sphere'], k)):
            has = np.isin(b, game[k]['bones']) | (w == 0); mine = left & has.all(1)[s['t']].all(1); left &= ~mine
            if not mine.any(): continue
            used, t = np.unique(s['t'][mine], return_inverse=True); g = game[k]; n = v[used].copy()
            at = np.array([{int(x): j for j, x in enumerate(g['bones'])}.get(int(x), 0) for x in b[used].ravel()]).reshape(-1, 4)
            n[:, 24:28] = np.where(w[used] > 0, at, 0)
            out.append({**g, 'v': n, 't': t.reshape(-1, 3).astype(np.int64), 'texture': s['texture'], 'solid': None, 'material': s['material'], 'verts': len(n), 'into': k, 'kind': kind, 'plain': bool(kind[2])})
        assert not left.any(), f'section {i}: {left.sum()} triangles with bones no section has'
    return out

def floats(v, a, n): return np.ascontiguousarray(v[:, a:a + 4 * n]).view('<f4').reshape(len(v), n)

def normals(v):
    u = np.ascontiguousarray(v[:, 12:16]).view('<u4')[:, 0].astype(np.int64)
    s = lambda x, b: np.where(x >= 1 << (b - 1), x - (1 << b), x)
    n = np.stack([s(u & 0x7ff, 11) / 1023, s(u >> 11 & 0x7ff, 11) / 1023, s(u >> 22, 10) / 511], 1)
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-6)

def charts(P, T, own, bones):
    """a number for each triangle: which flat piece it goes to. Pieces a person can recognise: front and back of the head, the
    body, each arm and leg, the hands' and feet's upper and lower sides"""
    n = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]]); area = np.linalg.norm(n, axis=1); n /= np.maximum(area, 1e-12)[:, None]
    c = P[T].mean(1); x, y = np.abs(c[:, 0]), c[:, 1]; right = (c[:, 0] > 0).astype(int)
    low, high = P[:, 1].min(), P[:, 1].max(); H = high - low; q = (y - low) / H
    head = (q > 0.86) & (x < 0.1 * H); arm = (x > 0.115 * H) & (q > 0.6) & ~head; hand = arm & (x > 0.365 * H); leg = q < 0.5; foot = q < 0.055
    part = np.zeros(len(T), int)
    part[head] = 1; part[arm] = 2 + right[arm]; part[hand] = 4 + right[hand]; part[leg] = 6 + right[leg]; part[foot & leg] = 8 + right[foot & leg]
    # which way it looks, evened out over the neighbours so that the borders are not ragged
    axis = np.where(np.isin(part, (4, 5, 8, 9)), 1, 2); s = n[np.arange(len(T)), axis]
    edges = np.sort(np.concatenate([T[:, [0, 1]], T[:, [1, 2]], T[:, [2, 0]]]), 1); f = np.tile(np.arange(len(T)), 3)
    o = np.lexsort((edges[:, 1], edges[:, 0])); e, f = edges[o], f[o]; same = (e[1:] == e[:-1]).all(1)
    a, b = f[:-1][same], f[1:][same]; k = (part[a] == part[b]) & (own[a] == own[b]); a, b = a[k], b[k]
    w = s * 1.0; deg = np.bincount(a, minlength=len(T)) + np.bincount(b, minlength=len(T))
    for _ in range(5): w = 0.35 * s + 0.65 * (np.bincount(a, w[b], len(T)) + np.bincount(b, w[a], len(T))) / np.maximum(deg, 1)
    side = (w > 0).astype(int)
    for _ in range(8):                                   # lone triangles go with their neighbours
        v = (np.bincount(a, side[b] * 2.0 - 1, len(T)) + np.bincount(b, side[a] * 2.0 - 1, len(T)))
        side = np.where(np.abs(v) >= 2, v > 0, side).astype(int)
    key = own * 1000 + part * 2 + side
    # connected pieces of the same key
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    k = key[a] == key[b]
    _, comp = connected_components(coo_matrix((np.ones(k.sum()), (a[k], b[k])), (len(T), len(T))), directed=False)
    # the same triangle again (cloth seen from both sides): each further one is in a piece of its own
    tri = np.column_stack([comp, np.sort(T, 1)]); _, inv = np.unique(tri, axis=0, return_inverse=True); inv = inv.ravel()
    o = np.argsort(inv, kind='stable'); start = np.r_[True, inv[o][1:] != inv[o][:-1]]; at = np.arange(len(o))
    again = np.empty(len(o), int); again[o] = at - np.maximum.accumulate(np.where(start, at, 0))
    comp = np.unique(comp + again * (comp.max() + 1), return_inverse=True)[1].ravel()
    return comp, part, key

def blender():
    if os.environ.get('BLENDER'): return os.environ['BLENDER']
    base = r'C:\Program Files\Blender Foundation'
    found = sorted(os.path.join(base, x, 'blender.exe') for x in os.listdir(base)) if os.path.isdir(base) else []
    if not found: sys.exit('Blender is needed once, to lay the models out flat: set BLENDER to its path')
    return found[-1]

def lay_out(P, T, own, bones):
    """our texture coordinates for each corner of each triangle"""
    comp, part, key = charts(P, T, own, bones)
    with tempfile.TemporaryDirectory() as tmp:
        np.savez(f'{tmp}/in.npz', P=P, T=T, comp=comp, part=part, own=own)
        r = subprocess.run([blender(), '-b', '--factory-startup', '--python', os.path.join(HERE, 'unwrap.py'), '--', tmp], capture_output=True, text=True, errors='replace')
        if not os.path.exists(f'{tmp}/out.npz'): sys.exit('Blender: ' + r.stdout[-3000:] + r.stderr[-3000:])
        uv = np.load(f'{tmp}/out.npz')['uv']; print(*[l for l in r.stdout.splitlines() if l.startswith(('worst', 'pieces'))], sep=' | ')
    return uv, comp, part

def weld(secs):
    pos = np.concatenate([floats(s['v'], 0, 3) for s in secs]); base = np.cumsum([0] + [len(s['v']) for s in secs])
    T = np.concatenate([s['t'] + b for s, b in zip(secs, base)]); sec = np.concatenate([np.full(len(s['t']), i) for i, s in enumerate(secs)])
    _, first, inv = np.unique(np.round(pos, 4), axis=0, return_index=True, return_inverse=True); inv = inv.ravel()
    W = inv[T]; ok = (W[:, 0] != W[:, 1]) & (W[:, 1] != W[:, 2]) & (W[:, 0] != W[:, 2])
    return pos[first], W[ok], T[ok], sec[ok], base

def build(secs, uv, T, sec, base):
    """vertices split where our coordinates differ: (bytes, own uv, section) and the triangles; and the ranges of each section"""
    allv = np.concatenate([s['v'] for s in secs]); corner = T.reshape(-1); c = uv.reshape(-1, 2).astype('<f4')
    key = np.column_stack([corner, np.round(c * 65536).astype(np.int64)])
    _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True); inv = inv.ravel()
    v = allv[corner[first]].copy(); own = floats(v, 16, 2).copy()
    v[:, 16:24] = np.ascontiguousarray(c[first]).view(np.uint8).reshape(-1, 8)
    s = np.repeat(sec, 3)[first]
    # sections one after another, vertices as well
    order = np.argsort(s, kind='stable'); back = np.empty_like(order); back[order] = np.arange(len(order))
    v, own, s = v[order], own[order], s[order]; ix = back[inv].reshape(-1, 3)
    to = np.argsort(sec, kind='stable'); ix, sec = ix[to], sec[to]
    ranges = [dict(vertex=int(np.searchsorted(s, i)), vertices=int((s == i).sum()), index=int(np.searchsorted(sec, i) * 3), indices=int((sec == i).sum() * 3)) for i in range(len(secs))]
    return v, own, s, ix, ranges, to

def raster(uv, size):
    """(triangle, barycentric) at each texel's middle, -1 where there is none"""
    tri = np.full((size, size), -1, np.int32); bar = np.zeros((size, size, 3), np.float32)
    for i, q in enumerate(uv * size):
        lo = np.maximum(np.floor(q.min(0) - .5).astype(int), 0); hi = np.minimum(np.ceil(q.max(0) + .5).astype(int), size - 1)
        if (hi < lo).any(): continue
        X, Y = np.meshgrid(np.arange(lo[0], hi[0] + 1) + .5, np.arange(lo[1], hi[1] + 1) + .5)
        d = (q[1, 1] - q[2, 1]) * (q[0, 0] - q[2, 0]) + (q[2, 0] - q[1, 0]) * (q[0, 1] - q[2, 1])
        if abs(d) < 1e-12: continue
        a = ((q[1, 1] - q[2, 1]) * (X - q[2, 0]) + (q[2, 0] - q[1, 0]) * (Y - q[2, 1])) / d
        b = ((q[2, 1] - q[0, 1]) * (X - q[2, 0]) + (q[0, 0] - q[2, 0]) * (Y - q[2, 1])) / d
        k = (a >= -1e-6) & (b >= -1e-6) & (a + b <= 1 + 1e-6); r, c = np.nonzero(k)
        tri[lo[1] + r, lo[0] + c] = i; bar[lo[1] + r, lo[0] + c] = np.stack([a[k], b[k], 1 - a[k] - b[k]], 1)
    return tri, bar

def far_map(v0, ix0, v1, ix1):
    """for each texel of the far model's picture the place on the near one's whose surface is nearest and looks the same way"""
    import trimesh
    P0, P1, uv0, uv1 = floats(v0, 0, 3), floats(v1, 0, 3), floats(v0, 16, 2), floats(v1, 16, 2); N1 = normals(v1)
    tri, bar = raster(uv1[ix1], FAR); on = tri >= 0; t, b = ix1[tri[on]], bar[on]
    p = (P1[t] * b[..., None]).sum(1); n = (N1[t] * b[..., None]).sum(1)
    from scipy.spatial import cKDTree
    # points strewn over the near model, about as dense as its texels at 1024
    A = np.linalg.norm(np.cross(P0[ix0[:, 1]] - P0[ix0[:, 0]], P0[ix0[:, 2]] - P0[ix0[:, 0]]), axis=1); r = np.random.default_rng(1)
    pick = r.choice(len(ix0), 1200000, p=A / A.sum()); g = r.random((len(pick), 2)); g[g.sum(1) > 1] = 1 - g[g.sum(1) > 1]
    w = np.column_stack([1 - g.sum(1), g]); q = (P0[ix0[pick]] * w[..., None]).sum(1); quv = (uv0[ix0[pick]] * w[..., None]).sum(1); qn = (normals(v0)[ix0[pick]] * w[..., None]).sum(1)
    d, i = cKDTree(np.column_stack([q, qn * 0.03])).query(np.column_stack([p, n * 0.03]))
    out = np.full((FAR, FAR, 2), -1, '<f4'); out[on] = quv[i]
    from scipy.ndimage import distance_transform_edt     # its border repeated around the pieces, for the filtering
    dist, (y, x) = distance_transform_edt(~on, return_indices=True); near = dist < 12; out[near] = out[y[near], x[near]]
    return out

def extract(only):
    models = [m for m in MODELS if m[0] == only]; want = {m[1] for m in models} | {'ULTIMATE_SPIDERMAN', 'GAME', 'CITY_ARENA'}; P = {n: d for n, d in packs(PAK) if n in want}; pics = {}
    if only in STAND_IN: P.update({n: d for n, d in packs(DEBUG) if n == models[0][1]})
    os.makedirs(OUT, exist_ok=True)
    for id, pack, near, far, tr, en in models:
        d = P[pack]; dir = f'{OUT}/{id}'; os.makedirs(dir, exist_ok=True); tex = {}
        for x in P.values():
            for h, t in find_textures(x).items():
                if not isinstance(t, list): tex.setdefault(h, t)
        tex.update({h: t for h, t in find_textures(d).items() if not isinstance(t, list)})
        files = mesh_files(d); info = dict(id=id, tr=tr, en=en, lods=[], textures={}); other = STAND_IN.get(id); gain = {};
        if other: info.update(game=other[0], soft=other[3])
        blob = b''; kept = []
        for level, mesh in enumerate((near, far)):
            secs, bones = lod(d, files[mesh][0]); whole_game = None
            if other:
                whole_game, game_bones = lod(P[other[1]], mesh_files(P[other[1]])[other[2][level]][0]); secs, bones = stand_in(secs, bones, whole_game, game_bones), game_bones
                gain.update({'%08x' % s['texture']: s['kind'][1] for s in secs})
            eye = [('eye' in SECTION.get(s['material'], '')) for s in secs]
            W, w, T, sec, base = weld(secs)
            # Peter's clothes, hair and skin are pieces of their own; a suit's red and blue parts share theirs
            clothes = id in ('kapusonlu', 'peter')
            own = np.array([secs[i]['kind'][0] if other else 100 + i if eye[i] else i if clothes else 0 for i in range(len(secs))])[sec]
            if other:                                    # the mouth's inside, of a single colour, is a piece of its own: it would lie over the lip
                c = np.concatenate([floats(s['v'], 16, 2) for s in secs])[T]; own = np.where((own == 1) & (np.ptp(c, axis=1).max(1) < .01), 9, own)
            uv, comp, part = lay_out(W, w, own, bones)
            v, own, s, ix, ranges, to = build(secs, uv, T, sec, base); kept.append((v, ix, part[to]))
            # bones in the numbers of the whole skeleton, for posing the model in the tool
            whole = v[:, 24:28].copy()
            for i, x in enumerate(secs):
                k = s == i; whole[k] = np.append(x['bones'], np.zeros(256 - len(x['bones']), int)).astype(np.uint8)[whole[k]]
            L = dict(vertices=len(v), indices=ix.size, sections=[])
            if other: L['draws'] = [dict(vertices=g['nv'], indices=g['ni'], first=g['first']) for g in whole_game]
            for x, r in zip(secs, ranges):
                L['sections'].append({**r, 'game_vertices': x['nv'], 'game_indices': x['ni'], 'prim': x['prim'], 'first': x['first'], 'texture': '%08x' % x['texture'],
                                      'sphere': SPHERES.get(x['sphere'], '%08x' % x['sphere']), 'tint': x['tint'], 'mode': x['mode'], 'outline': x['outline'],
                                      'solid': x['solid'], 'name': SECTION.get(x['material'], x['material']), **({'into': x['into'], 'plain': x['plain']} if other else {})})
                for t in (x['texture'], x['sphere']): pics.setdefault(t, tex.get(t))
                info['textures']['%08x' % x['texture']] = None
            for name, a in (('game', v.tobytes()), ('own', own.astype('<f4').tobytes()), ('section', s.astype('<u1').tobytes()), ('bones', whole.tobytes()), ('index', ix.astype('<u4').tobytes())):
                L[name] = [len(blob), len(a)]; blob += a + b'\0' * (-len(a) % 4)
            info['lods'].append(L); P0 = floats(v, 0, 3)
            if level == 0: info['bones'] = [[round(float(c), 5) for c in b] for b in bones]; info['box'] = [P0.min(0).tolist(), P0.max(0).tolist()]
            print(id, level, len(secs), 'sections', len(v), 'vertices', len(ix), 'triangles', len(np.unique(comp)), 'pieces', flush=True)
        open(f'{dir}/far.bin', 'wb').write(far_map(kept[0][0], kept[0][1], kept[1][0], kept[1][1]).tobytes())
        for t in info['textures']:
            w, H, f, dat, pal = tex[int(t, 16)]; px = decode(w, H, f, dat, pal)
            im = picture_2k(f'{fnv(dat if f.startswith("DXT") else px[..., [2, 1, 0, 3]].tobytes()):016x}')
            info['textures'][t] = [w, H, im is not None]; im = im or Image.fromarray(px)
            if gain.get(t, 1.) != 1.: a = np.asarray(im.convert('RGBA')).astype(float); a[..., :3] *= gain[t]; im = Image.fromarray(a.clip(0, 255).astype(np.uint8))
            im.save(f'{dir}/{t}.png', compress_level=3)
        open(f'{dir}/model.bin', 'wb').write(blob); json.dump(info, open(f'{dir}/model.json', 'w', encoding='utf-8'), ensure_ascii=False)
    os.makedirs(f'{OUT}/spheres', exist_ok=True)
    for h, n in SPHERES.items():
        if pics.get(h): w, H, f, dat, pal = pics[h]; Image.fromarray(decode(w, H, f, dat, pal)).save(f'{OUT}/spheres/{n}.png')

def emblems():
    """the spiders of the game's own costumes, cut out"""
    from scipy.ndimage import label
    from PIL import ImageDraw
    dir = os.path.join(os.path.dirname(OUT), 'emblems'); os.makedirs(dir, exist_ok=True)
    P = {n: d for n, d in packs(PAK) if n in ('VENOM_SPIDER', 'USM_BLACKSUIT_COSTUME')}
    w, H, f, dat, pal = find_textures(P['VENOM_SPIDER'])[0xa98b5bcb]
    im = picture_2k(f'{fnv(dat):016x}') or Image.fromarray(decode(w, H, f, dat, pal)); a = np.asarray(im.convert('RGB')).astype(int)
    purple = (a[..., 2] > a[..., 1] + 50) & (a[..., 0] > a[..., 1] + 25); n, _ = label(~purple); h, w = purple.shape
    k = n == n[int(h * .3), 4]; k[: int(h * .12)] = False
    ink = np.dstack([a, k * 255]).astype(np.uint8); ys = np.flatnonzero(k.any(1)); ink = ink[ys[0]:ys[-1] + 1]
    whole = Image.fromarray(np.concatenate([ink[:, ::-1], ink], 1)); whole.thumbnail((1024, 1024)); whole.save(f'{dir}/oyun_ortakyasar.png')
    secs, _ = lod(P['USM_BLACKSUIT_COSTUME'], mesh_files(P['USM_BLACKSUIT_COSTUME'])[0x9ce9e726][0]); s = secs[2]; p = floats(s['v'], 0, 3)
    for name, front in (('gogus', True), ('sirt', False)):
        t = s['t'][(p[s['t']][:, :, 1].max(1) < .52)]; z = p[t][:, :, 2].mean(1); t = t[(z > 0.02) if front else (z < 0.02)]
        q = p[t][:, :, :2] * [1 if front else -1, -1]; lo, hi = q.reshape(-1, 2).min(0), q.reshape(-1, 2).max(0); k = 3900 / (hi - lo).max()
        im = Image.new('L', tuple(((hi - lo) * k + 100).astype(int).tolist())); D = ImageDraw.Draw(im)
        for tri in (q - lo) * k + 50: D.polygon([tuple(x) for x in tri.tolist()], fill=255, outline=255)
        im = im.reduce(4); out = Image.new('RGBA', im.size, (236, 236, 228, 255)); out.putalpha(im); out.save(f'{dir}/oyun_siyah_{name}.png')

def main():
    """a process for each model, side by side"""
    if '--only' in sys.argv: return extract(sys.argv[sys.argv.index('--only') + 1])
    if '--emblems' in sys.argv: return emblems()
    run = [(m[0], subprocess.Popen([sys.executable, os.path.abspath(__file__), '--only', m[0]])) for m in MODELS]
    emblems()
    bad = [id for id, p in run if p.wait()]
    json.dump([dict(id=m[0], tr=m[4], en=m[5]) for m in MODELS if m[0] not in bad], open(f'{OUT}/list.json', 'w', encoding='utf-8'), ensure_ascii=False)
    if bad: sys.exit('failed: ' + ', '.join(bad))

SECTION = {'%08x' % name_hash(n): n for n in ('muscle', 'eye', 'solid blue spidey', 'solid red spidey', 'eye no effects', 'usm_blacksuit body', 'usm_blacksuit white', 'lod solid black',
    'lod solid white', 'solid red', 'solid blue', 'smbody', 'solid yellow', 'solid green', 'arachno_man body', 'arachno_man limbs', 'peter hooded_skin', 'peter hooded_skin_morph',
    'peter hooded_shirt', 'peter hooded_pants', 'peter hooded_skin_no_outlin', 'peter hooded_eye', 'peterhooded solid jacket', 'peterhooded solid cuffs', 'peterhooded solid pants',
    'peterhooded solid shirt', 'peterhooded solid skin', 'peter_skin', 'peter_skin_morph', 'peter_hair', 'peter_jacket', 'peter_shirt', 'peter_pants', 'peter_skin_no_outline',
    'peter_parker_eye', 'peter solid pants', 'peter solid blacks', 'peter solid shirt', 'peter solid jacket', 'peter solid flesh', 'peter solid hair')}

if __name__ == '__main__': main()
