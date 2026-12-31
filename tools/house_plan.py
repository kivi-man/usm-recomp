#!/usr/bin/env python3
"""The plan of Peter's house (extracted/ev/ev_plani4.json, drawn with the user) as tables for src/retail/house.cpp.

  python tools/house_plan.py [PLAN] > src/retail/house_plan.inl

Metres: u from the front wall to the back, v from the north wall to the south, y up; city x = -1271.10 - u, z = v - 793.64.
kOpen: the air of the house, boxes that may touch or overlap; all else is wall. kSolid: what stands in it again. A room's
number is its line in kLooks. The ground floor is parted from the upper one (kUp...) at the height kMid."""
import json, sys

P = json.load(open(sys.argv[1] if len(sys.argv) > 1 else 'extracted/ev/ev_plani4.json', encoding='utf8'))
K = {k['id']: k for k in P['katlar']}
ROOMS = ['hol', 'salon', 'yemek', 'mutfak', 'merdiven']        # order of house.cpp's kLooks
opens, solids, windows, doors, trims, lamps, ramps = [], [], [], [], [], [], []
f = lambda *a: ', '.join(f'{x:.3f}f' for x in a)

def rects(poly):
    """a polygon of right angles as boxes"""
    us, vs = sorted({p[0] for p in poly}), sorted({p[1] for p in poly}); out = []
    def inside(u, v):
        n = False
        for (a, b), (c, d) in zip(poly, poly[1:] + poly[:1]):
            if (b > v) != (d > v) and u < a + (v - b) * (c - a) / (d - b): n = not n
        return n
    for v0, v1 in zip(vs, vs[1:]):
        run = None
        for u0, u1 in zip(us, us[1:]):
            if inside((u0 + u1) / 2, (v0 + v1) / 2): run = (run[0] if run else u0, u1)
            elif run: out.append((run[0], v0, run[1], v1)); run = None
        if run: out.append((run[0], v0, run[1], v1))
    return out

def floor(k, head=2.55, door=2.2):
    lo, hi = k['kot'], k['tavan']
    for r in k['odalar']:
        if r['id'] not in ROOMS or r['id'] == 'merdiven': continue
        n = ROOMS.index(r['id'])
        for b in rects(r['poly']): opens.append((*b[:2], lo, *b[2:], hi, n))
        big = max(rects(r['poly']), key=lambda b: (b[2] - b[0]) * (b[3] - b[1]))
        size = max(b[2] for b in rects(r['poly'])) - min(b[0] for b in rects(r['poly']))
        for i in range(2 if size > 8 else 1):                   # a long room has two lamps
            t = .5 if size <= 8 else (.25, .75)[i]
            lamps.append((big[0] + (big[2] - big[0]) * t, (big[1] + big[3]) / 2, hi))
    for d in k['kapilar']:
        u0, v0, u1, v1 = d['r']; along_u = u1 - u0 > v1 - v0
        if d['tip'] == 'aciklik' and min(u1 - u0, v1 - v0) < .1: continue      # no wall there at all
        note = d.get('not', '')
        if d['tip'] == 'kapi':
            kind = {'ÖN KAPI': 1, 'BODRUM KAPISI': 2}.get(note, 0); top = lo + (3.0 if kind == 1 else door)     # 1, 2 open
            if kind: opens.append((u0, v0, lo, u1, v1, top, -1))
            doors.append((u0, v0, lo, u1, v1, top, kind)); trims.append((u0, v0, lo, u1, v1, top, 1 if kind == 1 or note == 'YAN KAPI' else 0))
        else:
            sill = lo + (1.05 if d['tip'] == 'bar' else 0)
            opens.append((u0, v0, sill, u1, v1, lo + head, -1)); trims.append((u0, v0, sill, u1, v1, lo + head, 0))
    for w in P['pencere_tablosu']:
        if w['kat'] == k['id']:
            u0, v0, u1, v1 = w['r']; opens.append((u0, v0, w['kot'][0], u1, v1, w['kot'][1], -2)); windows.append((u0, v0, w['kot'][0], u1, v1, w['kot'][1]))

g = K['zemin']; lo, hi = g['kot'], g['tavan']
floor(g)
# the main stair: 19 risers in one flight to the upper hall, its shaft (the shell's front roof is low over its first metre)
s = next(m for m in g['merdivenler'] if m['ad'] == 'ana')['r']; n = 19; up = K['ust']['kot']; run = (s[2] - s[0]) / (n - 1); rise = (up - lo) / n
S = ROOMS.index('merdiven'); vm = 1.42; top = K['ust']['tavan']
opens.append((s[0], s[1], lo, s[2], s[3], hi, S)); opens.append((s[0], s[3], lo, 4.6, vm, hi, 0))    # open to the hall, a banister there
opens.append((3.7, s[1], hi, 5.0, s[3], 5.35, S)); opens.append((5.0, s[1], hi, s[2], s[3], top, S))
for i in range(n - 1): solids.append((s[0] + run * i, s[1], lo, s[0] + run * (i + 1), s[3], lo + rise * (i + 1), 1))
ramps.append((s[0] - run, s[1], lo, s[2], s[3], up))
lamps.append((6.4, .8, top))
# the way down to the cellar: from the door in the dining place under the main stair
bm = next(o for o in g['odalar'] if o['id'] == 'bmerd')['poly']; SPLIT = lo - .1       # under this height it is the cellar's
opens.append((bm[0][0], .2, SPLIT, 11.3, 1.4, hi, S)); lamps.append((9.6, .8, hi))
# the fireplace's body, with its hearth
c = next(e for e in g['esya'] if e['ad'] == 'Şömine')['r']; m = (c[0] + c[2]) / 2
for a, b, y0, y1 in ((c[0], m - .42, lo, hi), (m + .42, c[2], lo, hi), (m - .42, m + .42, lo + .85, hi)): solids.append((a, c[1], y0, b, c[3], y1, 2))
solids.append((m - .42, c[3] - .12, lo, m + .42, c[3], lo + .85, 2))

# ---- the upper floor. Peter's room is the game's own, put there by cellar.cpp (tools/bedroom_plan.py): here only what holds in it;
# its walls, its window and the frames of its two doors are where the game's are, some centimetres off the plan's
w = K['ust']; MID = (hi + up) / 2; UHALL, PETER, BATH, GUEST, MAY = 8, 9, 10, 11, 12; THING = 3
R = {r['id']: r for r in w['odalar']}
for name, n in (('ust_hol', UHALL), ('banyo', BATH), ('gwen', GUEST), ('may', MAY)):
    for b in rects(R[name]['poly']): opens.append((*b[:2], up, *b[2:], top, n))
opens.append((5.21, 1.66, up, 10.21, 7.66, top, PETER))
swings, head = [], up + 2.25                          # the doors: box, hinge, the way it points open, the rooms on both sides
for d, rooms, box in zip([d for d in w['kapilar'] if d['tip'] == 'kapi'], ((PETER, UHALL), (PETER, BATH), (BATH, UHALL), (UHALL, GUEST), (UHALL, MAY)),
                         (None, (6.21, 7.66, 7.21, 7.88), None, None, None)):
    u0, v0, u1, v1 = box or d['r']; (hu, hv), (tu, tv) = d['mentese'], d['uc']; along_u = u1 - u0 > v1 - v0
    opens.append((u0, v0, up, u1, v1, head, -1)); trims.append((u0, v0, up, u1, v1, head, 0 if PETER not in rooms else 2))   # 2: boards on the far side only
    way = (0, 1 if tv > hv else -1) if along_u else (1 if tu > hu else -1, 0); low_end = (hu - u0 < u1 - hu) if along_u else (hv - v0 < v1 - hv)
    end = (u0 + .045 if low_end else u1 - .045) if along_u else (v0 + .045 if low_end else v1 - .045)
    face = ((v1 - .045) if tv > hv else v0 + .045) if along_u else ((u1 - .045) if tu > hu else u0 + .045)
    swings.append((u0, v0, up, u1, v1, head, *((end, face) if along_u else (face, end)), *way, *rooms))
for q in P['pencere_tablosu']:
    if q['kat'] != 'ust': continue
    u0, v0, u1, v1 = q['r']; y0, y1 = q['kot']; own = q['harf'] == 'J'
    if own: v0, v1, y0, y1 = 2.81, 4.50, 4.93, 6.70; u1 = 5.21; opens.append((4.0, 2.4, 4.6, u0, 4.9, top, -4))    # the game's own window; before it the street
    opens.append((u0, v0, y0, u1, v1, y1, -2)); windows.append((u0, v0, y0, u1, v1, y1, int(own)))
lamps += [(11.13, 1.3, top), (11.13, 5.1, top), (11.13, 8.4, top), (7.9, 8.84, top), (14.425, 2.475, top), (14.425, 7.35, top)]
hatch = (10.75, 2.9, 11.5, 3.7)                       # to the attic, shut
solids.append((s[2], s[1], lo + rise * (n - 1) - .01, s[2] + .04, s[3], MID, 1))                                   # the last riser is of wood too
things = [(s[2], s[1], MID, s[2] + .04, s[3], up, 1),
          (6.12, 1.70, up, 7.63, 3.94, 4.80, THING), (6.15, 1.66, up, 7.63, 1.80, 5.29, THING), (6.11, 1.66, 5.79, 7.46, 1.93, 6.08, THING),   # bed, its head, the shelf over it
          (5.57, 1.66, up, 6.11, 2.18, 5.18, THING), (7.71, 1.66, up, 8.21, 2.16, 5.25, THING),                                     # the tables beside it
          (5.21, 5.13, up, 6.09, 7.19, 5.19, THING), (5.30, 5.55, up, 5.87, 6.12, 5.76, THING), (6.02, 5.62, up, 6.55, 6.12, 4.77, THING),       # desk, screen, chair
          (9.45, 3.65, up, 10.21, 5.17, 5.19, THING), (10.15, 4.02, up, 10.21, 4.77, 6.19, THING),                                  # chest of drawers, mirror
          (7.80, 7.10, up, 8.85, 7.66, 4.70, THING), (7.47, 7.19, up, 7.80, 7.66, 4.70, THING), (8.95, 7.15, up, 10.05, 7.66, 6.79, THING)]       # trunk, bag, bookcase

# ---- the cellar: the game's own room put there by cellar.cpp, which draws itself; here what holds in it, the stair and the hall
w = K['bodrum']; b0 = w['kot']; beams = w['tavan']; ROOM, SHAFT, HALL = 5, 6, 7; UNSEEN, TREAD = 3, 4; u9 = 9.6
low, lows, lowl, rails, ramps2 = [], [], [], [], []
low += [(5.85, .2, b0, u9, 3.23, beams, ROOM), (5.85, 3.23, b0, 18.65, 9.14, beams, ROOM)]
low += [(bm[0][0], .2, beams, 11.3, 1.4, SPLIT, SHAFT), (u9, .2, b0, 11.3, 1.4, SPLIT, SHAFT)]
low += [(18.65, 6.35, b0, 18.9, 7.65, b0 + 2.2, -1), (18.9, 6.2, b0, 23.44, 7.84, 0, HALL), (20.38, 7.84, b0, 23.44, 9.5, 0, -3)]
s2 = next(m for m in w['merdivenler'] if m['ad'] == 'ev')['r']; n2 = 18; run2 = (s2[2] - s2[0]) / (n2 - 1); rise2 = (lo - b0) / n2
for i in range(n2 - 1): lows.append((s2[0] + run2 * i, .2, b0, s2[0] + run2 * (i + 1), 1.4, b0 + rise2 * (i + 1), TREAD))
ramps2 += [(s2[0] - run2, .2, b0, s2[2], 1.4, lo, 1), (20.08, 7.98, b0, 23.74, 11.94, .24, 2)]     # the second: the garden stair, along v
for i in range(5):                                                                                 # its banister holds the player only
    u = s2[0] + .02 + .5 * i; rails.append((u, 1.37, b0, min(u + .5, u9), 1.44, b0 + (u + .25 - s2[0]) / run2 * rise2 + .95, 0))
for u0, v0, u1, v1, top in (                      # the game's furniture, where tools/cellar_plan.py puts it
        (5.85, 2.55, 6.71, 3.95, -1.69), (5.85, 4.05, 6.95, 4.91, -.63), (5.85, 4.95, 6.49, 6.82, -.49), (5.85, 6.88, 6.65, 7.47, -.80),   # sink, fridge, books, files
        (5.85, 8.2, 6.46, 9.14, -.90), (6.59, 8.18, 8.70, 9.14, -1.63), (7.21, 8.4, 8.0, 9.14, -1.06), (7.25, 7.85, 7.72, 8.2, -1.70),     # boxes, computer desk, its screen, chair
        (8.49, 4.05, 9.84, 7.16, -1.55), (7.96, 4.71, 8.50, 5.25, -1.74), (8.45, 3.27, 9.5, 3.97, -1.41), (8.86, 1.52, 9.6, 2.53, -1.60),  # work desk, stool, chest, boxes
        (11.64, 3.23, 13.03, 3.75, -.46), (13.15, 3.23, 16.26, 4.6, -1.55), (13.45, 3.4, 14.5, 4.4, -.60), (11.4, 4.93, 12.06, 6.18, -1.76),  # metal cabinet, bench, television, table
        (12.81, 5.68, 14.17, 7.04, -.86), (13.2, 6.0, 13.75, 6.85, beams), (14.41, 6.08, 14.65, 6.30, beams), (10.02, 6.08, 10.25, 6.30, beams),  # boiler, its pipes, posts
        (14.50, 6.58, 14.82, 9.14, -.47), (15.02, 8.47, 17.15, 9.14, -1.72), (16.3, 8.47, 16.95, 9.14, -1.26), (17.15, 8.39, 17.57, 9.14, -2.27),  # blackboard, boxes, mop
        (17.71, 8.31, 18.32, 9.14, beams), (16.10, 3.23, 18.49, 4.05, -1.47), (16.42, 3.95, 17.36, 4.87, -1.47), (17.55, 4.01, 18.65, 4.91, -1.54),  # water heater, boxes
        (18.15, 4.81, 18.65, 5.61, -.95)):                                                                                                # planks
    lows.append((u0, v0, b0, u1, v1, top, UNSEEN))
lowl += [(7.75, 6.4, .45), (7.75, 4.5, .45), (7.75, 2.83, .45), (12.2, 6.4, .45), (12.2, 4.5, .45), (15.84, 6.4, .45), (20.9, 7.0, 0), (10.9, .8, 2.6), (7.75, 8.1, .45), (12.2, 8.1, .45), (15.84, 8.1, .45)]  # the last three: LAMPS of cellar_plan.py

def split(rows, upper):
    return [(*r[:2], max(r[2], MID) if upper else r[2], *r[3:5], r[5] if upper else min(r[5], MID), *r[6:]) for r in rows if (r[5] > MID if upper else r[2] < MID)]

print('// made by tools/house_plan.py from the plan: do not edit')
def table(t, name, rows, tail=1):
    print(f'constexpr {t} {name}[] = {{')
    for r in rows: print('    {' + f(*r[:len(r) - tail]) + (', ' + ', '.join(map(str, r[len(r) - tail:])) if tail else '') + '},')
    print('};')
table('Block', 'kOpen', split(opens, 0)); table('Block', 'kSolid', solids); table('Block', 'kUpOpen', split(opens, 1)); table('Block', 'kUpSolid', things); table('Block', 'kDoors', doors); table('Block', 'kTrims', trims)
table('Block', 'kWindows', [w if len(w) == 7 else (*w, 0) for w in windows]); table('Block', 'kRamps', [(*r, 0) for r in ramps])
print('constexpr float kLamps[][3] = {'); [print('    {' + f(*l) + '},') for l in lamps]; print('};')
table('Block', 'kLowOpen', low); table('Block', 'kLowSolid', lows); table('Block', 'kLowRamps', ramps2 + rails)
print('constexpr float kLowLamps[][3] = {'); [print('    {' + f(*l) + '},') for l in lowl]; print('};')
print(f'constexpr float kMid = {MID:.3f}f, kHatch[] = {{{f(*hatch)}}};')
print('constexpr Swing kSwings[] = {'); [print('    {{' + f(*q[:6]) + ', 0}, {' + f(*q[6:8]) + '}, {' + f(*q[8:10]) + f'}}, {{{q[10]}, {q[11]}}}}},') for q in swings]; print('};')
print(f'constexpr float kLowStair[] = {{{f(s2[0], b0, run2, rise2, u9)}}}, kSplit = {SPLIT:.3f}f;  // u, y, a step\'s run and rise, the end of its open side')
print(f'constexpr float kStair[] = {{{f(s[0], s[1], lo, run, rise, vm, 4.6)}}};  // u, v, y, a step\'s run and rise, the banister\'s v and its end')
