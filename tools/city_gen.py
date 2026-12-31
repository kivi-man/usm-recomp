"""The buildings the game makes itself on the far shores (its class gen_building: a size, nine materials and some flags in
the districts' maps, no mesh), as triangles, and the land under them. For tools/city_far.py.

A record (32 bytes, type 9, flag 0x10 at +0x10): degrees +2, centre +4, floors between bands of trim +0x12, parts +0x13,
nine material numbers +0x14 (into the map's table, see city_far.placed), width, depth, height +0x1D in units of 5 m.
building() makes what the game's 0x0001AD30 draws (compared with it for all the flags in use, protos/city_gen/check.py)."""
import json, os, re, struct
import numpy as np, shapely
from shapely.geometry import Polygon, box

u32 = lambda d, o: struct.unpack_from('<I', d, o)[0]
SEA_MASK = 0xafc4d683       # the texture that tells the game's sea where land is: x 1600 to -1900, z -1900 to 2500

def recipes(d):
    """(x, y, z, degrees, trim, parts, W, D, H, nine material hashes) of a district's gen_buildings"""
    a = np.frombuffer(d, np.uint8); a = a[:len(a) // 4 * 4]
    is9 = a[::4] == 9; n = len(is9) - 8; out = []; seen = {}
    for i in np.flatnonzero(is9[:n] & ((a[16::4][:n] & 0xf0) == 0x10)):
        o = int(i) * 4; x, y, z = struct.unpack_from('<3f', d, o + 4); deg, = struct.unpack_from('<H', d, o + 2); W, D, H = d[o + 0x1d:o + 0x20]
        if not (150 < abs(x) + abs(z) < 8000 and .01 < abs(y) < 400 and deg < 360 and 0 < min(W, D, H) and max(W, D, H) <= 60 and d[o + 0x13] < 128): continue
        E = o
        while E >= 32 and d[E - 32] == 9: E -= 32
        if E not in seen:                                       # the map's header: its numbers must lead here
            seen[E] = None
            for k in range(1, min(4000, (E - 0x18) // 4)):
                s = E - 0x18 - 4 * k; me, ma, ob = struct.unpack_from('<3H', d, s + 0x10)
                if me + ma == k and 0 < ob < 4000 and E + 32 * ob <= len(d) and o < E + 32 * ob and (a[E:E + 32 * ob:32] == 9).all(): seen[E] = s + 0x18 + 4 * me, ma; break
        if seen[E]: t, ma = seen[E]; out.append((x, y, z, deg, d[o + 0x12], d[o + 0x13], W, D, H, tuple(u32(d, t + 4 * m) if m < ma else 0 for m in d[o + 0x14:o + 0x1d])))
    return out

def building(W, D, H, trim, parts):
    """[(material slot, second slot or -1, positions around the centre, uvs, triangles)]. 0 plain wall, 1 corner stones, 2 and 3 the
    parapet's inner and outer side, 4 its top, 5 roof, 6 front with windows (8 behind them), 7 bands of trim"""
    w, d, h = W * 2.5, D * 2.5, H * 2.5; out = []
    def quads(slot, q, second=-1):
        v = np.array(q, '<f4').reshape(-1, 5); n = np.arange(0, len(v), 4)[:, None]
        out.append((slot, second, v[:, :3], v[:, 3:], (n[:, None] + np.array([[0, 1, 2], [0, 2, 3]])).reshape(-1, 3)))
    ring = lambda w, d: [(w, -d), (w, d), (-w, d), (-w, -d)]    # corners, side by side
    c = ring(w, d); k = .2 if parts & 0x20 else 0; u = [-k, D + k, -k, D + k]
    walls = {0: [], 6: []}
    for i, bit in enumerate((8, 1, 2, 4)):
        j = (i + 1) % 4
        walls[0 if parts & bit else 6] += [(c[i][0], -h, c[i][1], u[i], H), (c[j][0], -h, c[j][1], u[j], H), (c[j][0], h, c[j][1], u[j], 0), (c[i][0], h, c[i][1], u[i], 0)]
    for slot, q in walls.items():
        if q: quads(slot, q, 8 if slot == 6 else -1)
    top = h + (1 if parts & 0x40 else 0); size = [D, W, D, W]
    if parts & 0x40:
        a, b = [], []; e = ring(w - .3, d - .3)
        for i in range(4):
            j = (i + 1) % 4; L = 4 * size[i]
            a += [(c[i][0], h, c[i][1], L, 1), (c[j][0], h, c[j][1], 0, 1), (c[j][0], top, c[j][1], 0, 0), (c[i][0], top, c[i][1], L, 0)]
            b += [(e[j][0], h, e[j][1], L, 0), (e[i][0], h, e[i][1], 0, 0), (e[i][0], top, e[i][1], 0, 1), (e[j][0], top, e[j][1], L, 1)]
        quads(3, a); quads(2, b)
    if parts & 0x20:
        q = []
        for x, z in c:
            for x2, z2 in ((x - np.sign(x), z), (x, z - np.sign(z))): q += [(x, h, z, 0, 0), (x, -h, z, 0, 4 * H), (x2, -h, z2, 1, 4 * H), (x2, h, z2, 1, 0)]
        quads(1, q)
    if trim:                                                    # between the corner stones: the game draws it over them
        q = []; U = [0, 4 * D, 4 * D + 4 * W, 4 * W]; s = 1. if parts & 0x20 else 0.
        for f in range(-(-H // trim)):
            y = h - 5 * trim * f
            for i in range(4):
                j = (i + 1) % 4; L = 5 * size[i]; m = lambda p, q, t: p + (q - p) * t / L
                l = [(m(c[i][0], c[j][0], t), m(c[i][1], c[j][1], t), m(U[i], U[j], t)) for t in (s, L - s)]
                q += [(l[0][0], y, l[0][1], l[0][2], 0), (l[0][0], y - 1, l[0][1], l[0][2], 1), (l[1][0], y - 1, l[1][1], l[1][2], 1), (l[1][0], y, l[1][1], l[1][2], 0)]
        quads(7, q)
    if parts & 0x10:
        q = []; e = ring(w - .3, d - .3)
        for i in range(4):
            j = (i + 1) % 4; L = 4 * size[i]
            q += [(c[i][0], top, c[i][1], 0, 0), (c[j][0], top, c[j][1], L, 0), (e[j][0], top, e[j][1], L - .06, 1), (e[i][0], top, e[i][1], .06, 1)]
        quads(4, q)
    quads(5, [(w, h, -d, 0, 0), (w, h, d, D, 0), (-w, h, d, D, W), (-w, h, -d, 0, W)])
    return out

def footprint(x, z, deg, w, d):
    """corners of a rectangle w by d (whole sizes) turned as the game turns things"""
    a = np.radians(deg); p = np.array([(-w, -d), (w, -d), (w, d), (-w, d)]) / 2
    return np.stack([x + p[:, 0] * np.cos(a) - p[:, 1] * np.sin(a), z + p[:, 1] * np.cos(a) + p[:, 0] * np.sin(a)], 1)

def water(alpha):
    """the sea as polygons, in metres, from its mask; over the mask's edge it goes on as there, as in the game"""
    n, m = alpha.shape; f = np.pad(alpha[2:-2, 2:-2].astype(float) / 255, 118, mode='edge'); polys = []        # its rim is black
    X = lambda c: 1600 - (c - 116 + .5) / m * 3500; Z = lambda r: -1900 + (r - 116 + .5) / n * 4400
    for r in range(f.shape[0] - 1):
        c = 0; run = None
        q = np.stack([f[r, :-1], f[r, 1:], f[r + 1, 1:], f[r + 1, :-1]], 1) >= .5; s = q.sum(1)
        for c in np.flatnonzero((s > 0) & (s < 4)):             # a coast: the cell's part over one half
            p = [(c, r), (c + 1, r), (c + 1, r + 1), (c, r + 1)]; v = [f[r, c], f[r, c + 1], f[r + 1, c + 1], f[r + 1, c]]; g = []
            for i in range(4):
                a, b = v[i], v[(i + 1) % 4]; pa, pb = p[i], p[(i + 1) % 4]
                if a >= .5: g.append(pa)
                if (a >= .5) != (b >= .5): t = (.5 - a) / (b - a); g.append((pa[0] + (pb[0] - pa[0]) * t, pa[1] + (pb[1] - pa[1]) * t))
            if len(g) > 2: polys.append(Polygon([(X(a), Z(b)) for a, b in g]))
        full = np.flatnonzero(np.diff(np.concatenate([[0], s == 4, [0]]).astype(int)))
        polys += [box(X(b), Z(r), X(a), Z(r + 1)) for a, b in full.reshape(-1, 2)]
    sea = shapely.union_all([p.buffer(.01, join_style='mitre') for p in polys]).simplify(4)
    # north of the mask only the river between the two shores goes on, not the bay as well
    return sea.difference(box(-9e3, -9e3, 9e3, -1880)).union(box(500, -9e3, 840, -1879))

def triangles(poly):
    """positions in the plane and triangles of a polygon"""
    t = np.array([p.exterior.coords[:3] for g in shapely.get_parts(poly) if g.geom_type == 'Polygon' and g.area > .5 for p in shapely.constrained_delaunay_triangles(g).geoms]).reshape(-1, 2)
    v, i = np.unique(t.round(3), axis=0, return_inverse=True)
    return v, i.reshape(-1, 3)

CELL = 5
def occupied(P, T):
    """where the city's own ground and buildings are, as polygons: triangles near the ground on a grid of CELL metres"""
    q = P[T]; q = q[(q[:, :, 1].max(1) > -1.5) & (q[:, :, 1].min(1) < 2)][:, :, [0, 2]]
    lo = np.floor(q.min((0, 1)) / CELL).astype(int) - 2; hi = np.ceil(q.max((0, 1)) / CELL).astype(int) + 2
    g = np.zeros((hi - lo)[::-1], bool); rng = np.random.default_rng(1)
    e, f = q[:, 1] - q[:, 0], q[:, 2] - q[:, 0]; n = np.minimum(np.abs(e[:, 0] * f[:, 1] - e[:, 1] * f[:, 0]) / 2 / CELL ** 2 * 8 + 4, 40000).astype(int)
    for s in np.array_split(np.arange(len(q)), 40):
        k = np.repeat(s, n[s]); u = rng.random((len(k), 2)); u = np.where(u.sum(1, keepdims=True) > 1, 1 - u, u)
        c = np.floor((q[k, 0] + e[k] * u[:, :1] + f[k] * u[:, 1:]) / CELL).astype(int) - lo; g[c[:, 1], c[:, 0]] = True
    from scipy import ndimage
    g = ndimage.binary_closing(g, np.ones((3, 3)))
    # small islands of it are lamps, boats, crossed-out leftovers of a mesh: not ground
    l, m = ndimage.label(g); size = np.bincount(l.ravel()); g &= size[l] > 40
    r = []
    for z in range(g.shape[0]):
        s = np.flatnonzero(np.diff(np.concatenate([[0], g[z], [0]]).astype(int))).reshape(-1, 2)
        r += [box((a + lo[0]) * CELL, (z + lo[1]) * CELL, (b + lo[0]) * CELL, (z + lo[1] + 1) * CELL) for a, b in s]
    return shapely.union_all(r)

GROUND = -.2
def quay(poly, sea):
    """the wall down into the water along a ground polygon's coast: positions, uvs, triangles"""
    p, uv, t = [], [], []; near = shapely.prepare(b := sea.buffer(1)) or b
    for g in shapely.get_parts(poly):
        if g.geom_type != 'Polygon': continue
        for r in (g.exterior, *g.interiors):
            c = np.array(r.coords); mid = (c[1:] + c[:-1]) / 2; wet = shapely.contains_xy(near, mid[:, 0], mid[:, 1]); at = 0.
            for a, b, w in zip(c[:-1], c[1:], wet):
                L = float(np.hypot(*(b - a)))
                if w: n = len(p); p += [(a[0], GROUND, a[1]), (b[0], GROUND, b[1]), (b[0], -5, b[1]), (a[0], -5, a[1])]; uv += [(at / 5, 0), ((at + L) / 5, 0), ((at + L) / 5, 1), (at / 5, 1)]; t += [(n, n + 1, n + 2), (n, n + 2, n + 3)]
                at += L
    return np.array(p, '<f4').reshape(-1, 3), np.array(uv, '<f4').reshape(-1, 2), np.array(t, np.uint32).reshape(-1, 3)

# ---------------------------------------------------------------- beyond the edge of the game's city: our own, always the same
SEED = 20261227
QUEENS = [(-1480, -1150, -420, -505), (-1680, -505, -420, -315), (-1385, -315, -420, -110), (-1285, -110, -420, 88)]    # its own land, made whole
# the sea's look from afar, for the river beyond the game's own sea; to multiply a texture of 133: day, night, rain, sunset
SEA = ((.72, .82, .88, 1), (.15, .22, .25, 1), (.44, .43, .55, 1), (.54, .41, .23, 1))
END = (-3700, -4350, 3050, 4100)                              # the end of the land made here
TREES = (0x4836c602, 0x483639a1, 0x48386b25, 0x4837dec4)

def mainland(sea, there):
    """(the land around the rivers without Queens, where the city's own ground is not)"""
    parts = [g for g in shapely.get_parts(box(*END).difference(sea)) if g.bounds[0] <= END[0] + 1 or g.bounds[2] >= END[2] - 1]
    # what stands in Manhattan and on the islands is no business of ours; Queens is one piece with the land in the mask
    return shapely.union_all(parts).difference(shapely.union_all([box(*q) for q in QUEENS]))

CASTLE = (-1290, 2200)      # the game's hidden castle (district UN), 151 m high: it stands alone in a park, low houses around it

def region(x, z):
    """whose heights a place has, and whose materials"""
    if x > 700: return 'east', 0
    if z < -1850 and x > -300: return 'north', 1
    if z < -900: return 'northwest', 1
    return ('southwest' if z > 450 else 'queens'), 2

def plan(land, there, own, styles):
    """land: mainland(); there: polygons of the city's own ground; own: footprints of the buildings the game makes (polygon);
    styles: for each of region()'s three, [(anything, roof, trim, parts)]. Returns buildings (style, x, z, degrees, trim, parts, W, D, H), ground
    [(what, polygon, across, x, z)] and trees (x, z, degrees, kind).
    Everything is laid out as in the real Queens (measured by protos/city_gen/measure.py into city_blocks.json): its whole blocks are the patterns,
    turned and mirrored; streets 10 m, walls 5 m behind the block's rim; heights drawn from the real ones of the same region, near the
    height the pattern has there; one kind of roof in a block (0.87 of real neighbours share it), the same walls for a tenth of the neighbours"""
    from scipy import ndimage
    rng = np.random.default_rng(SEED); queens = shapely.union_all([box(*q) for q in QUEENS])
    real = json.load(open(os.path.join(os.path.dirname(__file__), 'city_blocks.json'))); heights = {k: np.array(v) for k, v in real['heights'].items()}
    # each block both ways round: along (first axis), across, buildings (middle along, middle across, size along, size across, height)
    PATTERNS = []
    for n, o in enumerate(real['blocks']):
        q = np.array(o['b']); PATTERNS += [(n, o['w'], o['d'], q), (n, o['d'], o['w'], q[:, [1, 0, 3, 2, 4]])]
    deep = [p[2] for p in PATTERNS if 44 <= p[2] <= 130]
    X, Z = np.arange(END[0] + 10, END[2], 20), np.arange(END[1] + 10, END[3], 20); gx, gz = np.meshgrid(X, Z)
    old = shapely.union_all([there, own, queens]).buffer(5); shapely.prepare(old)
    far = ndimage.distance_transform_edt(~shapely.contains_xy(old, gx, gz)) * 20                 # how far from the old city
    def away(x, z): return float(far[int(np.clip((z - END[1]) // 20, 0, len(Z) - 1)), int(np.clip((x - END[0]) // 20, 0, len(X) - 1))])
    free = land.buffer(-9).difference(shapely.union_all([there, own]).buffer(5)).difference(shapely.Point(CASTLE).buffer(170))
    shapely.prepare(free); bare = land.difference(there); shapely.prepare(bare)
    hills = [(-2350, -250, 420), (-1950, 1000, 380), (-2350, 1750, 300), (1580, -500, 380), (1600, 900, 380), (-1000, -2650, 380), (1550, -1900, 300)]
    houses, ground, trees, used = [], [], [], []
    ROAD, WALK = 5., 4.
    def rect(what, r, across=None):
        b = box(*r)
        if not shapely.intersects(bare, b): return
        g = b if shapely.contains(bare, b) else shapely.intersection(bare, b)
        ground.append((what, g, across, *r[:2]))
    def block(a, c, b, e, swap):
        """one block with half of the streets around it: a to c along the band, b to e across"""
        x0, z0, x1, z1 = (b, a, e, c) if swap else (a, b, c, e)
        if x1 <= END[0] or x0 >= END[2] or z1 <= END[1] or z0 >= END[3] or not shapely.intersects(bare, box(x0, z0, x1, z1)): return
        mx, mz = (x0 + x1) / 2, (z0 + z1) / 2; d = away(mx, mz)
        if d > 1350: return rect('far', (x0, z0, x1, z1))              # only land from here on
        if d > 700:                                                    # farther off a street is one strip
            rect('crossing', (x0, z0, x0 + 2 * ROAD, z1)); rect('crossing', (x0 + 2 * ROAD, z0, x1, z0 + 2 * ROAD)); rect(('lot', 'lot', 'yard')[rng.integers(3)], (x0 + 2 * ROAD, z0 + 2 * ROAD, x1, z1))
        else:
          rect('street', (x0, z0 + ROAD, x0 + ROAD, z1 - ROAD), 'x-'); rect('street', (x1 - ROAD, z0 + ROAD, x1, z1 - ROAD), 'x+')
          rect('street', (x0 + ROAD, z0, x1 - ROAD, z0 + ROAD), 'z-'); rect('street', (x0 + ROAD, z1 - ROAD, x1 - ROAD, z1), 'z+')
          for p, q in ((x0, z0), (x1 - ROAD, z0), (x1 - ROAD, z1 - ROAD), (x0, z1 - ROAD)): rect('crossing', (p, q, p + ROAD, q + ROAD))
        i0, j0, i1, j1 = x0 + ROAD, z0 + ROAD, x1 - ROAD, z1 - ROAD; castle = np.hypot(mx - CASTLE[0], mz - CASTLE[1]); park = rng.random() < .035 and d < 700 or castle < 260
        if d < 700:
            rect('walk', (i0, j0, i1, j0 + WALK)); rect('walk', (i0, j1 - WALK, i1, j1)); rect('walk', (i0, j0 + WALK, i0 + WALK, j1 - WALK)); rect('walk', (i1 - WALK, j0 + WALK, i1, j1 - WALK))
            rect('grass' if park else ('lot', 'lot', 'yard')[rng.integers(3)], (i0 + WALK, j0 + WALK, i1 - WALK, j1 - WALK))
        if park:
            n = int((i1 - i0) * (j1 - j0) / 700); trees.extend((rng.uniform(i0 + 6, i1 - 6), rng.uniform(j0 + 6, j1 - 6), int(rng.integers(360)), int(rng.integers(len(TREES)))) for _ in range(n)); return
        L, M = c - a - 2 * ROAD, e - b - 2 * ROAD; where, side = region(mx, mz); hs = heights[where]; shore = where != 'queens'
        # a pattern that fits and has not stood near
        fit = [p for p in PATTERNS if L - 24 <= p[1] <= L + 1 and M - 14 <= p[2] <= M + 1] or [p for p in PATTERNS if p[1] <= L + 1 and p[2] <= M + 1]
        def seen(p): return min((np.hypot(mx - x, mz - z) for n, x, z in used if n == p[0]), default=1e9)
        fit = max(fit, key=lambda p: min(seen(p), 900) * rng.uniform(.6, 1) - 6 * (L - p[1] + M - p[2]))
        used.append((fit[0], mx, mz)); n, w, m, q = fit; q = q[np.argsort(q[:, 0])].copy()
        if rng.random() < .5: q[:, 0] = w - q[:, 0]
        if rng.random() < .5: q[:, 1] = m - q[:, 1]
        # more room than the pattern has goes to its middle: the walls stay at the street
        q[:, 0] += (q[:, 0] > w / 2) * (L - w); q[:, 1] += (q[:, 1] > m / 2) * (M - m)
        t = np.clip((d - 250) / 1100, 0, 1); roofs = styles[side][rng.integers(len(styles[side]))][1]; same = [s for s in styles[side] if s[1] == roofs]; s = None
        ranks = np.searchsorted(heights['queens'], q[:, 4]) / len(heights['queens'])
        for (u, v, wu, wv, h), rank in zip(q, ranks):
            if rng.random() < (.12 if shore else .03) + (.5 if d > 900 else .15 if d > 700 else 0): continue
            if s is None or rng.random() > .1: l = same if rng.random() < .93 else styles[side]; s = l[rng.integers(len(l))]
            if shore and rng.random() < .33: wu, u = (wu - 5, u + float(rng.choice((-2.5, 2.5)))) if wu > 12 else (wu, u)       # the shores' houses stand apart more
            if shore and rng.random() < .33: wv, v = (wv - 5, v + float(rng.choice((-2.5, 2.5)))) if wv > 12 else (wv, v)
            rank = abs(rank + rng.normal(0, .16)); rank = min(rank, 2 - rank); h = hs[int(np.clip(rank, 0, .999) * len(hs))] / 5 * (1 - .45 * t)
            x, z, W, D = (b + ROAD + v, a + ROAD + u, wv, wu) if swap else (a + ROAD + u, b + ROAD + v, wu, wv)
            up = max((1 - np.hypot(x - hx, z - hz) / hr for hx, hz, hr in hills), default=0)
            if up > 0: h = h * (1 + 1.2 * up) + 5 * up * rng.random()
            if d > 300 and rng.random() < .008: h += rng.uniform(5, 10)
            if castle < 900: h = min(h, 3 + castle / 300)
            W, D = max(1, round(W / 5)), max(1, round(D / 5)); trim, parts = s[2], s[3]
            if d > 250: trim = 0
            if d > 400: parts &= ~0x20
            if d > 700: parts &= 0x0f
            houses.append((s[0], x, z, 0, trim, parts, W, D, int(np.clip(round(h), 1, 24))))
        if d < 350 and rng.random() < .35:
            trees.extend((x, float(rng.choice((j0 + 2, j1 - 2))), int(rng.integers(360)), int(rng.integers(2))) for x in np.arange(i0 + 15, i1 - 10, 24))
    def band(b, e, start, end, swap, cuts=()):
        """blocks side by side from start to end, across b to e; cuts: streets there are already"""
        at = start; M = e - b - 2 * ROAD; l = [p[1] for p in PATTERNS if M - 14 <= p[2] <= M + 1] or [p[1] for p in PATTERNS if p[2] <= M + 1]
        for c in cuts: block(at, c, b, e, swap); at = c
        while at < end: c = at + float(rng.choice(l)) + 2 * ROAD; block(at, c, b, e, swap); at = c
    def depths(at, end, first=()):
        r = [at]
        for f in first: r.append(r[-1] + f)
        while r[-1] < end: r.append(r[-1] + float(rng.choice(deep)) + 2 * ROAD)
        return r
    # west of the rivers: bands along x. Next to Queens its own streets go on; elsewhere each band is cut where its blocks end, as Queens' north is
    south = depths(105, END[3], (64, 137))
    for i in range(len(south) - 1):
        z0, z1 = south[i], south[i + 1]
        if i < 3: band(z0, z1, -430, 0, False); mirror = [-430, -605, -765, -965, -1165]; [block(b, a, z0, z1, False) for a, b in zip(mirror, mirror[1:])]; start = -1165
        else: start = rng.uniform(-420, -260); band(z0, z1, start, 300, False)
        west(block, rng, PATTERNS, z0, z1, start, ROAD)
    north = [100, -31, -95, -220, -345]
    while north[-1] > END[1]: north.append(north[-1] - float(rng.choice(deep)) - 2 * ROAD)
    for z1, z0 in zip(north, north[1:]):
        start = -1165 if z1 > -900 else rng.uniform(-420, -260); west(block, rng, PATTERNS, z0, z1, start, ROAD)
        if z1 < -900: band(z0, z1, start, 480, False)
    # the east shore: bands along z
    xs = depths(740, END[2])
    for x0, x1 in zip(xs, xs[1:]): band(x0, x1, END[1] - rng.uniform(0, 150), END[3], True)
    f = shapely.polygons([footprint(h[1], h[2], h[3], h[6] * 5, h[7] * 5) for h in houses]); keep = shapely.contains_properly(free, f)
    houses = [h for h, k in zip(houses, keep) if k]
    k = shapely.contains_xy(free, [t[0] for t in trees], [t[1] for t in trees]); trees = [t for t, y in zip(trees, k) if y]
    return houses, ground, trees

def west(block, rng, patterns, z0, z1, at, road):
    """a band's blocks from a street westwards to the end of the land"""
    M = z1 - z0 - 2 * road; l = [p[1] for p in patterns if M - 14 <= p[2] <= M + 1] or [p[1] for p in patterns if p[2] <= M + 1]
    while at > END[0]: c = at - float(rng.choice(l)) - 2 * road; block(c, at, z0, z1, False); at = c

# the haze: rings of see-through walls around the old city, each at (metres beyond it, how much it hides), in the colour of the sky over the
# horizon, fading upwards. The last hides the land's end. No fog in the shader, so it costs a few triangles and nothing near
OLD = (-1800, -2500, 1120, 2150)
HAZE = ((480, .10), (720, .13), (960, .17), (1200, .22), (1430, .30), (1640, .42), (1800, 1.))
# the sky over the horizon, by the direction (degrees from south over east), read from pictures of the game
SUNSET = ((-180, 140, 105, 112), (-160, 118, 95, 106), (-140, 110, 95, 110), (-95, 100, 88, 108), (-50, 112, 90, 108), (-25, 130, 100, 107), (0, 155, 117, 115), (20, 200, 148, 122),
          (35, 225, 165, 118), (50, 245, 200, 135), (70, 250, 225, 170), (95, 235, 205, 130), (110, 222, 168, 115), (140, 195, 150, 124), (160, 160, 120, 122), (180, 140, 105, 112))
def sky(time):
    """a picture (64 by 4, BGRA) of the horizon all around: day, night, rain, sunset"""
    a = np.linspace(-180, 180, 64, endpoint=False) + 180 / 64; t = np.array(SUNSET, float)
    c = np.stack([np.interp(a, t[:, 0], t[:, i]) for i in (3, 2, 1)], 1) if time == 3 else np.tile([(255, 229, 177), (121, 79, 45), (62, 38, 46)][time], (64, 1))
    return np.tile(np.concatenate([c, np.full((64, 1), 255)], 1).round().astype(np.uint8), (4, 1, 1)).tobytes()

def haze():
    """for each ring: positions, uvs, opacity, triangles"""
    for d, much in HAZE:
        r = shapely.segmentize(box(*OLD).buffer(d, quad_segs=5).exterior, 350); c = np.array(r.coords); m = np.array([(OLD[0] + OLD[2]) / 2, 0]); last = much == 1
        u = np.unwrap(np.arctan2(*(c - m).T)) / (2 * np.pi) + .5; p, uv, o, t = [], [], [], []
        rows = ((-45, 1), (300, 1), (430, .5), (620, 0)) if last else ((-45, 1), (110, 1), (330, 0))
        for y, k in rows: p += [(x, y, z) for x, z in c]; uv += [(q, .5) for q in u]; o += [round(255 * much * k)] * len(c)
        n = len(c)
        for j in range(len(rows) - 1):
            for i in range(n - 1): a = j * n + i; t += [(a, a + 1, a + n + 1), (a, a + n + 1, a + n)]
        yield np.array(p, '<f4'), np.array(uv, '<f4'), np.array(o, np.uint8), np.array(t, np.uint32)
