#!/usr/bin/env python3
"""The furniture of Peter's house (the `esya` lists of extracted/ev/ev_plani4.json) as tables for src/retail/furniture.cpp.

  python tools/furniture_plan.py            (writes src/retail/furniture_plan.inl and furniture_things.inl)

Metres of the plan: u from the front wall back, v from the north wall south, y up. Nothing of the game is in here: TAKES name
objects in the packs of its own data/packs/amalga_xb.pak (a mesh, its sections, the box of the parts that belong to it, in the
mesh's own coordinates; a connected part counts when all of it is in the box), PLACED puts them into the rooms. What the game
has not got is made here of flat pieces (QUADS) with the game's own pictures on them. THINGS holds the player and the camera."""
import math

G, U, L = 0, 1, 2                    # ground floor, upper floor, cellar
Y = {G: .79, U: 4.19, L: -2.63}
PACKS, TEX = [], []
def pack(n):
    if n not in PACKS: PACKS.append(n)
    return PACKS.index(n)
def tex(n, h):
    t = (pack(n), h)
    if t not in TEX: TEX.append(t)
    return TEX.index(t)

TAKES, PLACED, QUADS, THINGS, GLOWS, SHADES = [], [], [], [], [], []
class Take:
    """boxes: (sections, box x0 y0 z0 x1 y1 z1), one or more; front: the way it faces in the game's data, degrees from +u to +v"""
    def __init__(s, pk, mesh, parts, size, mid, front, pre=0, swap={}):
        s.n = len(TAKES); s.size, s.mid, s.front, s.pre = size, mid, front, pre
        TAKES.append((pack(pk), mesh, parts, list(swap.items())[:1]))
def sec(*n): return sum(1 << i for i in n)
ALL = (1 << 64) - 1
A, C, MJ = 'FM_INT_A', 'FM_INT_C', 'LF_INT_A'
PM, MM = 0xDAC8487F, 0x5AF38484      # Peter's room, Mary Jane's (its other mesh 82, the lamp's shades 6A)

# pictures
WOOD, DRAWER, PLANK, DARK = tex(MJ, 0xd45a7d4d), tex(A, 0x3c8a2638), tex(A, 0xd20554ac), tex(C, 0x99b4236f)
DOORS, TILE, FLOOR = tex('FL_INT_B', 0x8755ab5a), tex('FK_INT_A', 0x6fc9ec82), tex('FK_INT_A', 0x0d580773)
STONE, CHROME, OVEN = tex(MJ, 0x22264424), tex('HG_INT_A', 0x1ddb8fa6), tex('IF_INT_A', 0x7117d0bf)
FAMILY, PARKERS, VIEWS, SHADE, SHEET = tex(MJ, 0x5f27f792), tex(A, 0xd2016303), tex('FG_INT_A', 0x39670ce7), tex(A, 0x12637658), tex(MJ, 0xd0c4e293)
PIPE, BRICK, RUG, CLOTH, CLOCK, WHITE = tex(C, 0x271744e0), tex(C, 0xd89b5910), tex(A, 0xb107d6c1), tex(MJ, 0xd5ab94f0), tex(MJ, 0x56622f1e), tex('GAME', 0x96b03c9d)

# ---- objects of the game's: size along its own u and v (after `pre`) and height; the middle (x, z) and the foot y
def box(x0, x1, y0, y1, z0, z1): return (x0, y0, z0, x1, y1, z1)
SOFA = Take('FG_INT_A', 0xba9c08fc, [(ALL, box(-99, 99, 0, 99, -999, 999))], (2.80, 1.08, 1.10), (-19.96, 85.3, -881.775), 90, pre=-20)
CHAIR = Take('DG_INT_A', 0x4118420b, [(sec(0), box(-9, 9, -9, 9, -9, 9))], (.6, .64, 1.26), (0, -.63, 0), -90)
STOOL = Take('DG_INT_A', 0xc201eab5, [(sec(0), box(-9, 9, -9, 9, -9, 9))], (.52, .5, 1.0), (0, -.5, 0), 0, swap={0: WOOD})
ROUND = Take('DG_INT_A', 0xd9240cec, [(sec(0, 1), box(-9, 9, -9, 9, -9, 9))], (2.0, 2.0, .92), (-.01, -.87, -.04), 0, swap={1: WOOD})
TOILET = Take('HG_INT_A', 0xc775a1d0, [(sec(0), box(-9, 9, -9, 9, -9, 9))], (.76, 1.32, 1.14), (0, -.58, -.01), 90, swap={0: WHITE})
BASIN = Take('HG_INT_A', 0x2ed7d2d4, [(sec(0, 1), box(-9, 9, -9, 9, -9, 9))], (.68, .66, .46), (0, -.23, 0), 0, swap={0: WHITE})
TAPS = Take('HG_INT_A', 0x2ed7d2d4, [(sec(1), box(-9, 9, -9, 9, -9, 9))], (.33, .4, .15), (-.105, .08, 0), 0)
PLANT = Take('FG_INT_A', 0xac1d2d7c, [(sec(0, 1), box(-9, 9, -9, 9, -9, 9))], (1.25, 1.45, 2.2), (-.065, -1.1, -.115), 0)
LEAVES = Take('FG_INT_A', 0xac1d2d7c, [(sec(2), box(-9, 9, -9, 9, -9, 9))], (1.25, 1.45, 2.2), (-.065, -1.1, -.115), 0, swap={2: tex('CITY_ARENA', 0xb88755d9)})
BED = Take(A, PM, [(sec(13, 14, 15, 16, 17), box(-1279.25, -1277.60, 3.1, 4.27, -791.55, -789.1)), (sec(1, 2), box(-1279.2, -1277.78, 3.1, 4.27, -791.6, -789.2)),
                   (sec(12), box(-1279.25, -1277.73, 3.1, 4.3, -791.51, -791.41))], (1.6, 2.3, 1.1), (-1278.45, 3.16, -790.34), 90)
NIGHT = Take(A, PM, [(sec(2, 12), box(-1279.82, -1279.30, 3.1, 3.8, -791.54, -791.02))], (.5, .5, .63), (-1279.56, 3.16, -791.28), 90)
CHEST = Take(A, PM, [(sec(2, 12), box(-1281.82, -1281.04, 3.1, 4.17, -789.55, -788.01))], (.76, 1.52, 1.0), (-1281.43, 3.16, -788.78), 180)
MIRROR = Take(A, PM, [(sec(12, 6), box(-1281.82, -1281.77, 4.15, 5.17, -789.18, -788.41))], (.03, .75, 1.0), (-1281.795, 4.16, -788.795), 180)
BOOKS = Take(A, PM, [(sec(2, 5, 12, 34, 32, 33), box(-1281.66, -1280.54, 3.1, 5.77, -786.05, -785.53))], (1.1, .5, 2.6), (-1281.1, 3.16, -785.79), -90)
MAT = Take(A, PM, [(sec(24), box(-1280.4, -1277.8, 3.1, 3.3, -789.5, -787.4))], (2.41, 1.96, .07), (-1279.115, 3.17, -788.42), 0)
DRAPES = Take(A, PM, [(sec(7, 8), box(-1276.96, -1276.83, 3.5, 5.9, -790.6, -788.4)), (sec(2), box(-1276.88, -1276.82, 5.7, 5.8, -790.6, -788.4))], (.12, 1.98, 2.28), (-1276.89, 3.56, -789.53), 0)
VALANCE = Take(A, PM, [(sec(7), box(-1276.96, -1276.83, 3.5, 5.9, -790.6, -788.4)), (sec(2), box(-1276.88, -1276.82, 5.7, 5.8, -790.6, -788.4))], (.06, 1.98, .3), (-1276.86, 5.55, -789.53), 0)
MBED = Take(MJ, MM, [(ALL & ~sec(12, 13, 14, 16, 20, 21), box(135.2, 136.85, -25.5, -23.8, 379.4, 381.9))], (1.55, 2.37, 1.6), (136.02, -25.45, 380.62), 90)
MBASE = Take(MJ, 0x5AF38482, [(sec(0, 2), box(135.3, 136.75, -25.4, -25, 379.5, 381.8))], (1.38, 2.2, .27), (136.02, -25.45, 380.62), 90)
MNIGHT = Take(MJ, 0x5AF38482, [(sec(2), box(134.7, 135.25, -25.5, -24.7, 379.4, 380))], (.5, .5, .7), (134.985, -25.45, 379.74), 90)
MTOP = Take(MJ, MM, [(sec(2), box(134.7, 135.25, -24.8, -24.7, 379.4, 380.05))], (.5, .5, .7), (134.985, -25.45, 379.74), 90)
LAMP = Take(MJ, MM, [(sec(3), box(134.9, 135.1, -24.8, -24.4, 379.55, 379.8))], (.28, .28, .54), (134.99, -24.75, 379.665), 0)
SHADES_M = Take(MJ, 0x5AF3846A, [(ALL, box(134.8, 135.2, -24.5, -24.2, 379.5, 379.85))], (.28, .28, .54), (134.99, -24.75, 379.665), 0)
SHADES_C = Take(MJ, 0x5AF3846A, [(ALL, box(134.8, 135.2, -24.5, -24.2, 379.5, 379.85))], (.28, .28, .54), (134.99, -24.75, 379.665), 0, swap={0: SHADE})
PURPLE = Take(MJ, 0x5AF38485, [(ALL, box(138.6, 138.85, -26, -22, 380, 384))], (.1, 3.1, 2.34), (138.76, -25.12, 382.03), 0)
PURPLE2 = Take(MJ, 0x5AF38482, [(sec(4), box(138.6, 138.85, -26, -22, 380, 384))], (.1, 3.1, 2.34), (138.76, -25.12, 382.03), 0)
# the cellar's own: x = -1275.45 - u, z = v - 796.33, y - 6.37 of tools/cellar_plan.py
def cellar(u0, u1, v0, v1, y0, y1): return box(-1275.45 - u1, -1275.45 - u0, y0 - 6.37, y1 - 6.37, v0 - 796.33, v1 - 796.33)
def cmid(u, v, y): return (-1275.45 - u, y - 6.37, v - 796.33)
FRIDGE = Take(C, 0xDAEC7A0A, [(ALL, cellar(5.8, 7.02, 2.6, 3.6, -2.7, -.6))], (1.14, .86, 2.0), cmid(6.42, 3.12, -2.63), 0)
FILES = Take(C, 0xDAEC7982, [(sec(12), cellar(8.75, 9.65, .2, .9, -2.7, -.75))], (.78, .59, 1.83), cmid(9.2, .545, -2.63), 180)
SHELF = Take(C, 0xDAEC79E8, [(ALL, cellar(5.85, 7.8, .15, .9, -2.65, -.45))], (1.87, .62, 2.09), cmid(6.835, .54, -2.58), 90)
TV = Take(C, 0xDAEC7982, [(sec(16), cellar(6.0, 7.1, 6.4, 7.45, -1.6, -.7))], (.97, .95, .8), cmid(6.545, 6.925, -1.55), 0)

def put(t, fl, u, v, face, w=None, d=None, h=None, dy=0, tint=(1, 1, 1), glow=0, uv=1):
    """an object in the middle (u, v) that faces `face` (degrees from +u to +v), w wide across, d deep, h high"""
    size, mid = t.size or (1, 1, 1), t.mid or (0, 0, 0)
    along_u = abs(math.cos(math.radians(t.front))) > .5     # its depth runs along its own u
    depth, wide = (size[0], size[1]) if along_u else (size[1], size[0])
    sd, sw, sh = (d or depth) / depth, (w or wide) / wide, (h or size[2]) / size[2]
    PLACED.append((t.n, fl, mid, t.pre, (sd, sh, sw) if along_u else (sw, sh, sd), face - t.front, (u, Y[fl] + dy, v), tint, glow, uv))

# ---- flat pieces of our own
def quad(fl, t, p, n, uv, tint=(1, 1, 1), glow=0, cell=.75):
    """p: four corners (u, v, y) round it, n: the way it is seen from; large ones in smaller pieces, for the light on them"""
    a, b, c, d = p; dist = math.dist
    na, nb = (max(1, math.ceil(max(dist(a, b), dist(d, c)) / cell - .2)), max(1, math.ceil(max(dist(b, c), dist(a, d)) / cell - .2)))
    mix = lambda P, s, t: tuple((P[0][i] * (1 - s) + P[1][i] * s) * (1 - t) + (P[3][i] * (1 - s) + P[2][i] * s) * t for i in range(len(P[0])))
    for i in range(na):
        for j in range(nb):
            S = [(i / na, j / nb), ((i + 1) / na, j / nb), ((i + 1) / na, (j + 1) / nb), (i / na, (j + 1) / nb)]
            q, w = [mix(p, *s) for s in S], [mix(uv, *s) for s in S]
            e, f = [q[1][k] - q[0][k] for k in range(3)], [q[2][k] - q[0][k] for k in range(3)]
            if sum(abs(x) for x in e) < 1e-6: e = [q[3][k] - q[0][k] for k in range(3)]; e, f = f, e
            cr = (e[2] * f[1] - e[1] * f[2], e[0] * f[2] - e[2] * f[0], e[1] * f[0] - e[0] * f[1])   # in (u, y, v), as house.cpp's Put: u, v, y parts
            if cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2] < 0: q, w = q[::-1], w[::-1]
            QUADS.append((t, fl, glow, tint, q, w))
def bx(fl, t, u0, v0, y0, u1, v1, y1, tint=(1, 1, 1), fit=None, skip='', glow=0, top=None, front=None):
    """a box, y over the floor. fit: metres a picture spans (None: one picture on each side); skip: faces among u- u+ v- v+ y- y+;
    front: {face: (picture, uv box, tint)}"""
    y0 += Y[fl]; y1 += Y[fl]; sk = skip.split()
    F = {'u-': ([(u0, v0, y1), (u0, v1, y1), (u0, v1, y0), (u0, v0, y0)], (-1, 0, 0), v1 - v0, y1 - y0), 'u+': ([(u1, v1, y1), (u1, v0, y1), (u1, v0, y0), (u1, v1, y0)], (1, 0, 0), v1 - v0, y1 - y0),
         'v-': ([(u1, v0, y1), (u0, v0, y1), (u0, v0, y0), (u1, v0, y0)], (0, -1, 0), u1 - u0, y1 - y0), 'v+': ([(u0, v1, y1), (u1, v1, y1), (u1, v1, y0), (u0, v1, y0)], (0, 1, 0), u1 - u0, y1 - y0),
         'y+': ([(u0, v0, y1), (u1, v0, y1), (u1, v1, y1), (u0, v1, y1)], (0, 0, 1), u1 - u0, v1 - v0), 'y-': ([(u0, v0, y0), (u1, v0, y0), (u1, v1, y0), (u0, v1, y0)], (0, 0, -1), u1 - u0, v1 - v0)}
    for k, (p, n, a, b) in F.items():
        if k in sk: continue
        tt, uvb, ti = t, None, tint
        if front and k in front: tt, uvb, ti = front[k]
        elif top and k == 'y+': tt, ti = top
        x0, w0, x1, w1 = uvb or ((0, 0, 1, 1) if not fit else (0, 0, a / fit, b / fit))
        if not uvb and not front and a < b and fit is None and t in (WOOD, PLANK, DARK, PIPE): uv = [(0, 0), (0, 1), (1, 1), (1, 0)]     # the grain along it
        else: uv = [(x0, w0), (x1, w0), (x1, w1), (x0, w1)]
        quad(fl, tt, p, n, uv, ti, glow)
def tube(fl, t, u, v, rings, n=10, tint=(1, 1, 1), glow=0, cap=True):
    """round about (u, v): rings of (y, radius)"""
    P = lambda i, y, r: (u + r * math.cos(2 * math.pi * i / n), v + r * math.sin(2 * math.pi * i / n), Y[fl] + y)
    for i in range(n):
        m = 2 * math.pi * (i + .5) / n
        for (y0, r0), (y1, r1) in zip(rings, rings[1:]):
            s = math.hypot(y1 - y0, r1 - r0) or 1
            nn = (math.cos(m) * (y1 - y0) / s, math.sin(m) * (y1 - y0) / s, -(r1 - r0) / s)
            if r0 < 1e-4 or r1 < 1e-4:
                r0, r1 = max(r0, 1e-3), max(r1, 1e-3)
            quad(fl, t, [P(i, y0, r0), P(i + 1, y0, r0), P(i + 1, y1, r1), P(i, y1, r1)], nn, [(i / n * 2, 1), ((i + 1) / n * 2, 1), ((i + 1) / n * 2, 0), (i / n * 2, 0)], tint, glow, cell=9)
        if cap and rings[-1][1] > .01: quad(fl, t, [P(i, *rings[-1]), P(i + 1, *rings[-1]), P(i + 1, rings[-1][0], .001), P(i, rings[-1][0], .001)], (0, 0, 1), [(0, 0), (1, 0), (.5, .5), (.5, .5)], tint, glow, cell=9)
def picture(fl, wall, at, a, y, w, h, t, uv, tint=(1, 1, 1), frame=None):
    """hung on a wall: 'u-' seen from smaller u ... ; at: the wall's face, a: its middle along it, y over the floor"""
    e, b = .035, .035; s = {'u-': -1, 'v-': -1, 'u+': 1, 'v+': 1}[wall]
    def flat(a0, a1, y0, y1, d0, d1, tt, uu, ti):
        lo, hi = sorted((at + s * d0, at + s * d1))
        if wall[0] == 'u': bx(fl, tt, lo, a0, y0, hi, a1, y1, ti, skip='u+' if s < 0 else 'u-', front={wall: (tt, uu, ti)} if uu else None)
        else: bx(fl, tt, a0, lo, y0, a1, hi, y1, ti, skip='v+' if s < 0 else 'v-', front={wall: (tt, uu, ti)} if uu else None)
    fr = frame or (.7, .62, .55)
    for A0, A1, Y0, Y1 in ((a - w / 2 - b, a + w / 2 + b, y + h / 2, y + h / 2 + b), (a - w / 2 - b, a + w / 2 + b, y - h / 2 - b, y - h / 2), (a - w / 2 - b, a - w / 2, y - h / 2, y + h / 2), (a + w / 2, a + w / 2 + b, y - h / 2, y + h / 2)):
        flat(A0, A1, Y0, Y1, 0, e, WOOD, None, fr)
    flat(a - w / 2, a + w / 2, y - h / 2, y + h / 2, 0, .015, t, uv, tint)
def thing(fl, u0, v0, u1, v1, h, y0=0): THINGS.append((u0, v0, Y[fl] + y0, u1, v1, Y[fl] + h, fl))
def shade(fl, u0, v0, u1, v1, a=.5, soft=.22, dy=.012): SHADES.append((fl, u0, v0, u1, v1, Y[fl] + dy, a, soft))
def glow(fl, u, v, y, k=.7): GLOWS.append((u, v, Y[fl] + y, k))
def solid(fl, u0, v0, u1, v1, h, **k): thing(fl, u0, v0, u1, v1, h); shade(fl, u0, v0, u1, v1, **k)

def cabinet(fl, face, u0, v0, u1, v1, h, cols, rows, t=DRAWER, uv=(0, .22, 1, 1), tint=(1, 1, 1), body=PLANK, top=None, foot=.08, lap=.02):
    """a chest or cupboard: a body, a top, a foot, its front in panels"""
    tt, ti = top or (WOOD, tint)
    i = .03
    bx(fl, body, u0 + i, v0 + i, 0, u1 - i, v1 - i, foot, tuple(x * .55 for x in tint), skip='y- y+')
    bx(fl, body, u0, v0, foot, u1, v1, h - .04, tint, skip='y+ ' + face)
    lu0, lu1, lv0, lv1 = (u0 - (lap if face == 'u-' else 0), u1 + (lap if face == 'u+' else 0), v0 - (lap if face == 'v-' else 0), v1 + (lap if face == 'v+' else 0))
    bx(fl, tt, lu0, lv0, h - .04, lu1, lv1, h, ti, fit=None if tt == WOOD else .8)
    n = {'u-': (-1, 0, 0), 'u+': (1, 0, 0), 'v-': (0, -1, 0), 'v+': (0, 1, 0)}[face]
    a0, a1 = (v0, v1) if face[0] == 'u' else (u0, u1); H = h - .04 - foot
    for c in range(cols):
        for r in range(rows):
            x0, x1 = a0 + (a1 - a0) * c / cols, a0 + (a1 - a0) * (c + 1) / cols
            if face in ('u+', 'v-'): x0, x1 = a0 + a1 - x0, a0 + a1 - x1
            y1, y0 = Y[fl] + foot + H * (1 - r / rows), Y[fl] + foot + H * (1 - (r + 1) / rows)
            f = lambda a, y: (u1 if face == 'u+' else u0, a, y) if face[0] == 'u' else (a, v1 if face == 'v+' else v0, y)
            quad(fl, t, [f(x0, y1), f(x1, y1), f(x1, y0), f(x0, y0)], n, [(uv[0], uv[1]), (uv[2], uv[1]), (uv[2], uv[3]), (uv[0], uv[3])], tint)
def table_lamp(fl, u, v, dy, k=.6, mj=False, s=1):
    put(LAMP, fl, u, v, 0, .28 * s, .28 * s, .54 * s, dy); put(SHADES_M if mj else SHADES_C, fl, u, v, 0, .28 * s, .28 * s, .54 * s, dy, glow=1); glow(fl, u, v, dy + .5 * s + .12, k)
def armchair(fl, u, v, face, tint):
    put(SOFA, fl, u, v, face, 1.0, .88, .88, tint=tint, uv=.36)
def frame_on(fl, u, v, dy, face, t, uv, w=.16, h=.2):
    """a photograph that stands"""
    s = {'v-': -1, 'v+': 1, 'u-': -1, 'u+': 1}[face]
    if face[0] == 'v': bx(fl, WOOD, u - w / 2, v - .012, dy, u + w / 2, v + .012, dy + h, (.8, .7, .55), front={face: (t, uv, (1, 1, 1))})
    else: bx(fl, WOOD, u - .012, v - w / 2, dy, u + .012, v + w / 2, dy + h, (.8, .7, .55), front={face: (t, uv, (1, 1, 1))})
COUPLE, UNCLE = (.02, .03, .46, .46), (.52, .03, .98, .47)
FRIENDS, GIRL, AUNT = (.01, .02, .97, .47), (.02, .52, .5, .98), (.52, .52, .98, .98)
def view(i): return ((.02, .02, .47, .47), (.53, .02, .98, .47), (.02, .53, .47, .98), (.53, .53, .98, .98))[i]
LEATHER, OLIVE, ROSE = (.80, .47, .33), (.62, .60, .36), (.80, .50, .48)

# ---- the living room
g = G
put(SOFA, g, 10.5, 6.45, 90, 2.2, .9, .92, tint=LEATHER); thing(g, 9.4, 6.0, 11.6, 6.9, .48); thing(g, 9.4, 6.0, 11.6, 6.28, .92); shade(g, 9.4, 6.0, 11.6, 6.9)
armchair(g, 8.25, 7.75, 25, LEATHER); solid(g, 7.8, 7.32, 8.7, 8.18, .7)
armchair(g, 1.5, 8.8, -40, OLIVE); solid(g, 1.05, 8.35, 1.95, 9.25, .7)
put(MAT, g, 10.45, 7.75, 90, 3.0, 2.5, .03, .008, (1, .55, .42))
for a, b in ((9.93, 7.43), (11.0, 7.43), (9.93, 8.0), (11.0, 8.0)): bx(g, WOOD, a, b, 0, a + .07, b + .07, .40, (.8, .8, .8), skip='y- y+')
bx(g, WOOD, 9.9, 7.4, .40, 11.1, 8.1, .45); bx(g, WOOD, 9.96, 7.46, .15, 11.04, 8.04, .18, (.8, .8, .8)); solid(g, 9.9, 7.4, 11.1, 8.1, .45, a=.35, dy=.042)
bx(g, SHEET, 10.15, 7.55, .45, 10.45, 7.95, .46, front={'y+': (tex(MJ, 0x1f88dc17), (0, 0, 1, 1), (1, 1, 1))})
bx(g, SHEET, 10.62, 7.6, .45, 10.88, 7.84, .49, (.5, .62, .8))
tube(g, DARK, 8.85, 6.35, [(0, .16), (.03, .16), (.05, .03), (1.42, .018)], 10); tube(g, SHADE, 8.85, 6.35, [(1.32, .25), (1.68, .14)], 12, glow=1, cap=False); glow(g, 8.85, 6.35, 1.5, .95); solid(g, 8.73, 6.23, 8.97, 6.47, 1.6, a=.4, soft=.12)
cabinet(g, 'v-', 9.2, 9.25, 10.3, 9.78, .55, 2, 1, tint=(.9, .9, .9)); put(TV, g, 9.75, 9.5, -90, .86, .52, .68, .55); solid(g, 9.2, 9.25, 10.3, 9.8, 1.2)
cabinet(g, 'v-', 3.4, 9.28, 5.4, 9.78, .88, 4, 2); solid(g, 3.4, 9.25, 5.4, 9.8, .88); table_lamp(g, 5.05, 9.52, .88)
frame_on(g, 3.8, 9.55, .88, 'v-', FAMILY, FRIENDS, .34, .2); frame_on(g, 4.25, 9.55, .88, 'v-', PARKERS, COUPLE)
picture(g, 'v-', 9.8, 4.4, 1.85, .95, .72, VIEWS, view(0)); picture(g, 'v-', 9.8, 2.75, 1.75, .5, .5, VIEWS, view(3))
picture(g, 'v+', 4.45, 5.4, 1.75, .8, .62, VIEWS, view(2)); picture(g, 'u-', 12.3, 7.9, 1.75, .9, .7, VIEWS, view(1))
[put(t, g, 5.4, 4.98, 90, .8, .8, 1.35) for t in (PLANT, LEAVES)]; solid(g, 5.15, 4.72, 5.65, 5.22, .8, a=.4)
# the fireplace: shelf, sides, hearth and logs before the bricks of the plan
bx(g, WOOD, 10.42, 9.0, 1.28, 12.18, 9.16, 1.36); bx(g, WOOD, 10.5, 9.07, 1.18, 12.1, 9.15, 1.28, (.85, .85, .85))
for a in (10.52, 11.88): bx(g, WOOD, a, 9.09, 0, a + .2, 9.15, 1.18, (.9, .9, .9), skip='v+')
bx(g, STONE, 10.6, 8.85, 0, 12.0, 9.15, .05, (.75, .72, .7), fit=.7); thing(g, 10.42, 9.0, 12.18, 9.16, 1.36, 1.15)
for i, (b, y, r) in enumerate(((9.32, .10, .06), (9.48, .10, .065), (9.40, .20, .055))): bx(g, PLANK, 11.02, b - r, y - r, 11.58, b + r, y + r, (.75, .62, .5))
frame_on(g, 10.8, 9.1, 1.36, 'v-', PARKERS, UNCLE, .2, .24); frame_on(g, 11.85, 9.1, 1.36, 'v-', FAMILY, AUNT, .18, .2); picture(g, 'v-', 9.15, 11.3, 2.15, .95, .75, PARKERS, COUPLE)
bx(g, WOOD, 11.2, 9.05, 1.36, 11.4, 9.13, 1.6, front={'v-': (CLOCK, (0, 0, 1, 1), (1, 1, 1))})
def drapes(fl, wall, at, a, w, sill, top, t=DRAPES, tint=(1, 1, 1), long=.35):
    """curtains of a window: the top of them a little over it"""
    face = {'u+': 0, 'v+': 90, 'u-': 180, 'v-': -90}[wall]; s = 1 if wall[1] == '+' else -1; h = top - sill + .14 + long
    for x in (t if isinstance(t, tuple) else (t,)): put(x, fl, *((at + s * .07, a) if wall[0] == 'u' else (a, at + s * .07)), face, w + .4, None, h, sill - long - Y[fl], tint)
def valance(fl, wall, at, a, w, top, tint=(1, 1, 1)):
    face = {'u+': 0, 'v+': 90, 'u-': 180, 'v-': -90}[wall]; s = 1 if wall[1] == '+' else -1
    put(VALANCE, fl, *((at + s * .05, a) if wall[0] == 'u' else (a, at + s * .05)), face, w + .3, None, .38, top - .24 - Y[fl], tint)
drapes(g, 'u+', .2, 6.66, 3.0, 1.29, 3.68); drapes(g, 'v-', 9.8, 1.365, 1.25, 1.29, 3.68); drapes(g, 'v-', 9.8, 7.73, 1.5, 1.6, 3.3)
# ---- the hall
put(MAT, g, 1.4, 2.7, 0, 2.0, 1.6, .025, .008, (.95, .45, .36))
cabinet(g, 'v+', 5.0, 1.55, 6.8, 1.95, .86, 3, 2); solid(g, 5.0, 1.55, 6.8, 1.97, .86)
put(MIRROR, g, 5.9, 1.575, 90, 1.1, None, 1.0, 1.05); table_lamp(g, 5.25, 1.76, .86, .5); frame_on(g, 6.5, 1.7, .86, 'v+', FAMILY, GIRL)
bx(g, CLOTH, 6.05, 1.68, .86, 6.3, 1.86, .91, (.55, .5, .5))
picture(g, 'v-', 4.3, 5.4, 1.75, .8, .6, FAMILY, FRIENDS)
for i, (t, uv) in enumerate(((PARKERS, COUPLE), (PARKERS, UNCLE), (FAMILY, AUNT))): picture(g, 'v+', .2, 3.2 + i * 1.15, 2.05 + i * 1.15 / .27 * .179, .42, .48, t, uv)
# ---- the dining place
put(BOOKS, g, 12.95, .42, 90, .9, .4, 2.1); solid(g, 12.5, .2, 13.4, .62, 2.1)
put(MAT, g, 14.6, 1.8, 0, 2.3, 2.3, .025, .008, (1, .72, .45))
put(ROUND, g, 14.6, 1.8, 0, 1.2, 1.2, .75, tint=(1, 1, 1)); thing(g, 14.12, 1.32, 15.08, 2.28, .75); shade(g, 14.25, 1.45, 14.95, 2.15, a=.4, soft=.35, dy=.038)
for u, v, f in ((14.6, .92, 90), (14.6, 2.68, -90), (13.72, 1.8, 0), (15.48, 1.8, 180)):
    put(CHAIR, g, u, v, f, .46, .48, 1.0); thing(g, u - .21, v - .21, u + .21, v + .21, .48); shade(g, u - .18, v - .18, u + .18, v + .18, a=.35, soft=.15, dy=.038)
for u in (14.15, 14.9, 15.65): put(STOOL, g, u, 4.15, 0, .4, .4, .76, tint=(1, .8, .7), uv=.4); thing(g, u - .15, 4.0, u + .15, 4.3, .76); shade(g, u - .14, 4.01, u + .14, 4.29, a=.4, soft=.12)
tube(g, SHEET, 14.6, 1.8, [(.75, .06), (.77, .13), (.83, .18)], 12, (.95, .8, .6), cap=False)
for a, b, c in ((14.55, 1.76, (1, .35, .2)), (14.66, 1.8, (1, .75, .2)), (14.58, 1.87, (.6, .85, .3))): tube(g, SHEET, a, b, [(.77, .02), (.80, .05), (.84, .05), (.87, .02)], 8, c)
valance(g, 'v+', .2, 14.2, 1.2, 3.3, (1, .85, .7)); picture(g, 'u-', 16.8, 2.6, 1.8, .85, .66, VIEWS, view(0)); picture(g, 'v+', .2, 12.0, 1.8, .4, .4, FAMILY, GIRL)
# ---- the kitchen
quad(g, FLOOR, [(12.45, 4.6, .796), (16.8, 4.6, .796), (16.8, 9.8, .796), (12.45, 9.8, .796)], (0, 0, 1), [(0, 0), (4.35 / 1.1, 0), (4.35 / 1.1, 5.2 / 1.1), (0, 5.2 / 1.1)], (1, .95, .88))
KIT, TOP = dict(t=DOORS, uv=(0, 0, .5, 1), tint=(1, .93, .82), body=PLANK), (STONE, (1, .98, .94))
cabinet(g, 'v+', 13.75, 4.6, 16.0, 5.2, .92, 4, 1, top=TOP, **KIT); solid(g, 13.75, 4.6, 16.0, 5.22, .92)
bx(g, CHROME, 14.45, 4.72, .92, 15.2, 5.1, .935); bx(g, DARK, 14.5, 4.78, .935, 14.8, 5.05, .938, (.45, .45, .5)); bx(g, DARK, 14.85, 4.78, .935, 15.15, 5.05, .938, (.45, .45, .5)); put(TAPS, g, 14.82, 4.74, 90, .26, .22, .2, .935)
cabinet(g, 'u-', 16.15, 4.62, 16.8, 5.32, 2.3, 1, 1, **{**KIT, 'uv': (0, .16, .48, 1)}); solid(g, 16.13, 4.6, 16.8, 5.32, 2.3)
put(FRIDGE, g, 16.43, 5.81, 180, .78, .74, 1.95, tint=(1, 1, 1)); solid(g, 16.08, 5.4, 16.8, 6.22, 1.95)
cabinet(g, 'u-', 16.2, 6.3, 16.8, 9.8, .92, 7, 1, top=TOP, **KIT); solid(g, 16.18, 6.3, 16.8, 9.8, .92)
# the cooker and its hood stand clear of the window's boards and its valance (13.85 to 15.35)
c0, c1 = 12.85, 13.70; cm = (c0 + c1) / 2
cabinet(g, 'v-', c1, 9.2, 16.2, 9.8, .92, 4, 1, top=TOP, **KIT); solid(g, c0, 9.18, 16.2, 9.8, .92)
bx(g, STONE, c0, 9.18, 0, c1, 9.8, .92, (1, 1, .97), fit=.6, front={'v-': (OVEN, (0, .27, .735, 1), (1, 1, 1))}); bx(g, STONE, c0, 9.72, .92, c1, 9.8, 1.08, (1, 1, .97))
for a in (cm - .205, cm + .205):
    for b in (9.36, 9.6): tube(g, DARK, a, b, [(.92, .085), (.935, .08)], 10, (.35, .35, .38))
tube(g, CHROME, cm - .205, 9.6, [(.935, .10), (1.06, .11)], 12); bx(g, DARK, cm - .105, 9.585, 1.02, cm + .095, 9.615, 1.04, (.4, .4, .4))
bx(g, CHROME, c0, 9.38, 2.0, c1, 9.8, 2.12); bx(g, CHROME, cm - .205, 9.55, 2.12, cm + .205, 9.8, 2.95); bx(g, CHROME, cm - .25, 9.5, 2.93, cm + .25, 9.8, 3.0); thing(g, c0, 9.38, c1, 9.8, 3.0, 2.0)
def wallbox(face, u0, v0, u1, v1, y0, y1, n):
    bx(g, PLANK, u0, v0, y0, u1, v1, y1, KIT['tint'], skip=face); a = (v0, v1) if face[0] == 'u' else (u0, u1)
    for i in range(n):
        x0, x1 = a[0] + (a[1] - a[0]) * i / n, a[0] + (a[1] - a[0]) * (i + 1) / n; f = (lambda x, y: (u0, x, Y[g] + y)) if face == 'u-' else (lambda x, y: (x, v0, Y[g] + y))
        quad(g, DOORS, [f(x0, y1), f(x1, y1), f(x1, y0), f(x0, y0)], (-1, 0, 0) if face == 'u-' else (0, -1, 0), [(0, .16), (.25, .16), (.25, 1), (0, 1)] if i % 2 else [(.25, .16), (.49, .16), (.49, 1), (.25, 1)], KIT['tint'])
    thing(g, u0, v0, u1, v1, y1, y0)
wallbox('v-', 15.35, 9.45, 16.8, 9.8, 1.5, 2.4, 4); wallbox('u-', 16.45, 8.1, 16.8, 9.45, 1.5, 2.4, 4)
for p, n in (([(12.85, 9.795), (16.8, 9.795)], (0, -1, 0)), ([(16.795, 6.22), (16.795, 9.8)], (-1, 0, 0))):          # tiles over the counters, up to the windows' boards
    (a, b), (c, d) = p; w = math.hypot(c - a, d - b) / .6; quad(g, TILE, [(a, b, 1.70), (c, d, 1.70), (c, d, 1.75 if 0 else 2.0 - .27), (a, b, 2.0 - .27)], n, [(0, .05), (w, .05), (w, 0), (0, 0)])
for a, b, r, h, c in ((15.6, 9.55, .07, .22, (.9, .35, .3)), (15.8, 9.6, .06, .18, (.9, .35, .3)), (15.97, 9.62, .05, .14, (.9, .35, .3)), (16.5, 6.55, .06, .26, (.8, .9, 1))): tube(g, SHEET, a, b, [(.92, r), (.92 + h, r * .95), (.94 + h, r * .5)], 10, c)
picture(g, 'u+', 12.45, 7.4, 1.95, .36, .36, CLOCK, (0, 0, 1, 1)); valance(g, 'u-', 16.8, 7.2, 1.5, 3.2, (1, .85, .7)); valance(g, 'v-', 9.8, 14.6, 1.2, 3.2, (1, .85, .7))
# ---- the upper hall
g = U
put(MAT, g, 11.13, 5.0, 90, 1.0, 4.6, .02, .008, (.95, .45, .36)); picture(g, 'u+', 10.36, 3.2, 1.65, .5, .5, FAMILY, FRIENDS); picture(g, 'u-', 11.9, 7.6, 1.65, .7, .54, VIEWS, view(2)); picture(g, 'v-', 9.8, 11.13, 1.65, .7, .54, VIEWS, view(3))
# ---- the bathroom
z = Y[U] + .006; quad(g, FLOOR, [(5.21, 7.88, z), (10.21, 7.88, z), (10.21, 9.8, z), (5.21, 9.8, z)], (0, 0, 1), [(0, 0), (5, 0), (5, 1.92), (0, 1.92)], (.92, .97, 1))
def tiles(a, b, n, top=1.3):
    (u0, v0), (u1, v1) = a, b; w = math.hypot(u1 - u0, v1 - v0); q = Y[U]; o = (n[0] * .012, n[1] * .012)
    P = lambda p, y: (p[0] + o[0], p[1] + o[1], q + y)
    quad(U, TILE, [P(a, top), P(b, top), P(b, .0), P(a, .0)], n, [(0, 0), (w / .8, 0), (w / .8, top / .8), (0, top / .8)], (.9, 1, .98))
    bx(U, STONE, min(u0, u1) - .0, min(v0, v1), top, max(u0, u1) + (.03 if n[0] > 0 else 0), max(v0, v1) + (.03 if n[1] > 0 else 0), top + .04, (.7, .85, .85), fit=.5) if n[0] > 0 or n[1] > 0 else bx(U, STONE, min(u0, u1) - (.03 if n[0] < 0 else 0), min(v0, v1) - (.03 if n[1] < 0 else 0), top, max(u0, u1), max(v0, v1), top + .04, (.7, .85, .85), fit=.5)
tiles((5.21, 9.8), (10.21, 9.8), (0, -1, 0)); tiles((5.21, 7.88), (5.21, 9.8), (1, 0, 0)); tiles((5.21, 7.88), (6.08, 7.88), (0, 1, 0)); tiles((7.34, 7.88), (10.21, 7.88), (0, 1, 0)); tiles((10.21, 7.88), (10.21, 8.47), (-1, 0, 0))
a0, b0, a1, b1, h, r = 5.25, 8.95, 6.85, 9.78, .58, .09
bx(g, WHITE, a0, b0, 0, a1, b1, h - .05, (.92, .96, .97), skip='y- y+ v+ u-')
for q in ((a0, b0, a1, b0 + r), (a0, b1 - r, a1, b1), (a0, b0 + r, a0 + r, b1 - r), (a1 - r, b0 + r, a1, b1 - r)): bx(g, WHITE, q[0], q[1], h - .05, q[2], q[3], h, (1, 1, 1))
for n, p in (((0, 1, 0), [(a0 + r, b0 + r), (a1 - r, b0 + r)]), ((0, -1, 0), [(a0 + r, b1 - r), (a1 - r, b1 - r)]), ((1, 0, 0), [(a0 + r, b0 + r), (a0 + r, b1 - r)]), ((-1, 0, 0), [(a1 - r, b0 + r), (a1 - r, b1 - r)])):
    (c, d), (e, f) = p; quad(g, WHITE, [(c, d, Y[U] + h), (e, f, Y[U] + h), (e - .08 * (0 if n[0] else 1 if e > c else 0) + n[0] * .08, f + n[1] * .08, Y[U] + .15), (c + n[0] * .08 + (.08 if not n[0] else 0), d + n[1] * .08, Y[U] + .15)], n, [(0, 0), (1, 0), (1, 1), (0, 1)], (.8, .85, .87))
quad(g, WHITE, [(a0 + r, b0 + r, Y[U] + .15), (a1 - r, b0 + r, Y[U] + .15), (a1 - r, b1 - r, Y[U] + .15), (a0 + r, b1 - r, Y[U] + .15)], (0, 0, 1), [(0, 0), (1, 0), (1, 1), (0, 1)], (.7, .75, .78))
for x in (0, 1): bx(g, DARK, a0, b0 - .004, (h - .05) * x, a1, b0, (h - .05) * x + .02, (.2, .2, .22), skip='v+')
put(TAPS, g, 5.42, 9.37, 0, .3, .26, .16, h); solid(g, a0, b0, a1, 9.8, h)
put(BASIN, g, 7.65, 9.54, -90, .66, .5, .34, .60, (1, 1, 1)); tube(g, WHITE, 7.65, 9.62, [(0, .13), (.05, .10), (.62, .09)], 10, (.88, .93, .94), cap=False); solid(g, 7.32, 9.28, 7.98, 9.8, .92, a=.35)
put(TOILET, g, 8.78, 9.36, -90, .46, .82, .82, tint=(1, 1, 1)); solid(g, 8.55, 8.98, 9.01, 9.8, .5); thing(g, 8.55, 9.5, 9.01, 9.8, .82)
put(MAT, g, 7.6, 8.75, 0, .7, 1.1, .02, .008, (.75, .9, 1)); bx(g, CHROME, 7.7, 7.91, 1.42, 8.6, 7.93, 1.44); quad(g, CLOTH, [(7.8, 7.945, 5.63), (8.45, 7.945, 5.63), (8.45, 7.95, 4.95), (7.8, 7.95, 4.95)], (0, 1, 0), [(0, 0), (1, 0), (1, 1), (0, 1)], (1, 1, 1))
# ---- the guest room, later Gwen's
put(BED, g, 15.66, 2.1, 180, 1.3, 2.15, 1.05, tint=(1, .96, .9)); solid(g, 14.6, 1.5, 16.75, 2.72, .62); thing(g, 16.62, 1.5, 16.8, 2.72, 1.05)
put(NIGHT, g, 16.5, 3.12, 180, .5, .5, .6); solid(g, 16.24, 2.86, 16.8, 3.38, .6); table_lamp(g, 16.52, 3.12, .6)
put(CHEST, g, 12.38, 1.2, 0, 1.52, .56, .95); solid(g, 12.05, .43, 12.68, 1.97, .95); put(MIRROR, g, 12.075, 1.2, 0, .75, None, .95, .98)
put(MAT, g, 14.4, 3.3, 0, 2.2, 1.8, .025, .008, (.62, .85, .9)); drapes(g, 'v+', .2, 14.4, 1.5, 5.0, 6.6, tint=(1, 1, 1), long=.3); picture(g, 'v-', 4.75, 14.4, 1.6, .8, .62, VIEWS, view(1)); picture(g, 'u-', 16.8, 2.1, 1.75, .5, .5, FAMILY, FRIENDS)
frame_on(g, 12.3, .75, .95, 'u+', FAMILY, GIRL); bx(g, SHEET, 12.25, 1.45, .95, 12.5, 1.68, 1.0, (.8, .5, .45))
# ---- Aunt May's room
for t in (MBED, MBASE): put(t, g, 15.6, 7.8, 180, t.size[0] * 1.1, t.size[1] * .95, t.size[2] * .95)
solid(g, 14.5, 6.95, 16.78, 8.65, .66); thing(g, 16.66, 6.95, 16.8, 8.65, 1.3)
for v in (6.55, 9.08):
    for t in (MNIGHT, MTOP): put(t, g, 16.48, v, 180, .5, .5, .66)
    solid(g, 16.22, v - .26, 16.8, v + .26, .66); table_lamp(g, 16.5, v + .02, .66, .55, True)
frame_on(g, 16.36, 6.42, .66, 'u-', PARKERS, COUPLE, .14, .17)
armchair(g, 12.68, 9.18, -45, ROSE); solid(g, 12.22, 8.72, 13.1, 9.64, .7)
cabinet(g, 'u+', 12.05, 7.4, 12.52, 8.2, .6, 1, 2); put(TV, g, 12.3, 7.8, 0, .62, .42, .5, .6); solid(g, 12.05, 7.38, 12.55, 8.22, 1.05)
put(MAT, g, 14.1, 6.1, 0, 1.3, 2.4, .025, .008, (1, .62, .66)); drapes(g, 'v-', 9.8, 14.6, 1.5, 5.0, 6.6, t=(PURPLE, PURPLE2), long=.3)
picture(g, 'u-', 16.8, 7.8, 1.95, .62, .5, PARKERS, COUPLE); picture(g, 'v+', 4.9, 14.4, 1.65, .8, .62, VIEWS, view(3)); picture(g, 'u+', 12.05, 6.8, 1.65, .4, .48, PARKERS, UNCLE)
# ---- the cellar: what the plan adds to the game's own
g = L
put(FILES, g, 6.26, 7.82, 0, .59, .76, 1.6); solid(g, 5.85, 7.51, 6.66, 8.13, 1.6)
for u in (10.55, 12.45): put(SHELF, g, u, 8.92, -90, 1.87, .42, 2.05)
solid(g, 9.6, 8.7, 13.4, 9.14, 2.09)

if __name__ == '__main__':
    import os
    to = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'retail', '')
    one = lambda x: ('%.3f' % x).rstrip('0') + ('0f' if ('%.3f' % x).rstrip('0')[-1] == '.' else 'f')
    F = lambda t: ', '.join(one(x) for x in t)
    with open(to + 'furniture_plan.inl', 'w', newline='\n') as o:
        w = lambda *a: print(*a, file=o)
        w('// made by tools/furniture_plan.py: do not edit')
        w('constexpr const char* kPacks[] = {' + ', '.join(f'"{p}"' for p in PACKS) + '};')
        w('constexpr Shown kShown[] = {' + ', '.join(f'{{{p}, 0x{h:08X}}}' for p, h in TEX) + '};')
        boxes = []; w('constexpr Take kTakes[] = {  // pack, mesh, the first of its boxes and how many, the section that has another picture and which')
        for p, m, parts, sw in TAKES:
            a, b = sw[0] if sw else (-1, 0)
            w(f'    {{{p}, 0x{m:08X}, {len(boxes)}, {len(parts)}, {a}, {b}}},'); boxes += parts
        w('};\nconstexpr Within kWithin[] = {'); [w(f'    {{0x{s:08X}ull, {{{F(b)}}}}},') for s, b in boxes]
        w('};\nconstexpr Placed kPlaced[] = {')
        for t, fl, mid, pre, sc, turn, at, tint, gl, uv in PLACED: w(f'    {{{t}, {fl}, {gl}, {{{F(mid)}}}, {one(pre)}, {{{F(sc)}}}, {one(turn)}, {{{F(at)}}}, {{{F(tint)}}}, {one(uv)}}},')
        w('};\nconstexpr Flat kFlat[] = {')
        for t, fl, gl, tint, q, x in QUADS: w(f'    {{{t}, {fl}, {gl}, {{{F(tint)}}}, {{' + ', '.join('{' + F(p) + '}' for p in q) + '}, {' + ', '.join('{' + F(p) + '}' for p in x) + '}},')
        w('};\nconstexpr Shade kShades[] = {'); [w(f'    {{{s[0]}, {F(s[1:])}}},') for s in SHADES]; w('};')
    with open(to + 'furniture_things.inl', 'w', newline='\n') as o:
        w = lambda *a: print(*a, file=o)
        w('// made by tools/furniture_plan.py: do not edit')
        w('constexpr Block kThings[] = {  // u, v, y of two corners; the floor'); [w(f'    {{{F(t[:6])}, {t[6]}}},') for t in THINGS]
        w('};\nconstexpr float kGlows[][4] = {  // u, v, y, how strong'); [w(f'    {{{F(t)}}},') for t in GLOWS]; w('};')
