#!/usr/bin/env python3
"""Peter's cellar: how src/retail/cellar.cpp makes the room under the house out of the game's own (district FM_INT_C), as tables.

  python tools/cellar_plan.py > src/retail/cellar_plan.inl

Metres of the plan (extracted/ev/ev_plani4.json): u from the house's front wall back, v from the north wall south, y up; the
game's room is first put where the plan has it (du -4.35, dv 2.69, dy 6.37). Then each connected part of its meshes that lies
within the box of a line of MOVES is turned about the height (degrees, u towards v) and shifted, the first line that fits
counts; the rest stays. A line of COPIES is drawn once more, shifted, only within its second box. CUTS are taken out of
everything. No model is in here: the parts are read from the game's memory. Peter's room upstairs, made in the same way, is
tools/bedroom_plan.py, which this one writes out too."""
import math

SHIFT = (-4.35, 2.69, 6.37)
CLIP = (5.6, .05, -2.8, 18.85, 9.4, .75)
STAIR, ROOF = 0xDAEC79EB, 0xDAEC79A4
MOVES = [  # what, mesh or 0, box (u0 v0 y0 u1 v1 y1), degrees, du, dv, dy; None: left out
    ('the hatch in the north wall', 0xDAEC79EC, (0, -9, -9, 99, 99, 9), None),
    ('the shaft of the old stair', 0xDAEC79ED, (0, -9, -9, 99, 99, 9), None),
    ('its skirting', 0, (10.05, 3.1, -2.52, 11.65, 3.25, -2.4), None),
    ('the old stair', STAIR, (13.0, 3.1, -2.7, 18.7, 5.09, .75), None),
    ('beams that ended at it', STAIR, (14.85, 5.1, .1, 18.75, 9.9, .65), None),
    ('sink', 0, (17.8, 5.4, -2.7, 18.7, 6.86, -1.3), (180, 24.54, 9.4, 0)),
    ('boxes where the doorway comes', 0, (17.9, 6.85, -2.7, 18.65, 7.9, -1.5), (0, -9.05, -5.36, 0)),
    ('fridge', 0, (5.83, 2.65, -2.7, 7.02, 3.58, -.4), (0, .02, 1.36, 0)),
    ('bookcase', 0, (5.88, .15, -2.65, 7.8, .9, -.45), (-90, 5.64, 12.72, 0)),
    ('filing cabinet', 0, (8.79, .2, -2.7, 9.62, .86, -.75), (180, 15.46, 7.72, 0)),
    ('cork board', 0, (9.54, 1.4, -1.2, 9.61, 2.75, -.28), (90, 9.73, -.49, -.37)),
    ('picture', 0, (9.5, .85, -.8, 9.62, 1.35, -.18), (0, 0, .9, 0)),
    ('computer desk', 0, (8.28, .95, -2.7, 9.65, 3.16, -.7), (90, 9.73, -.49, 0)),
    ('work desk', 0, (7.9, 4.55, -2.7, 9.86, 8.03, -.7), (0, 0, -.58, 0)),
    ('bench', 0, (5.84, 4.55, -2.7, 7.27, 7.96, .1), (90, 20.89, -2.66, 0)),
    ('small table', 0, (11.8, 4.9, -2.7, 12.55, 6.2, -1.35), (0, -.45, 0, 0)),
    ('chest', 0, (9.5, 7.8, -2.7, 11.02, 9.26, -1.35), 'chest'),
    ('boxes of the corner', 0, (5.7, 3.6, -2.7, 6.5, 4.56, -.85), (0, 0, 4.55, 0)),
    ('boxes of the south wall', 0, (6.4, 8.4, -2.7, 8.6, 9.14, -1.2), (0, 8.6, 0, 0)),
    ('mop', 0, (16.95, 8.35, -2.7, 17.5, 9.15, -1.1), (0, .15, 0, 0)),
    ('blackboard', 0, (11.1, 7.9, -2.7, 13.7, 8.8, -.4), (-90, 6.28, 20.26, 0)),
    ('clothes line', 0xDAEC7983, (0, -9, -9, 99, 99, 9), (90, 23.72, -13.09, 0)),
]
a = math.radians(34.7); c, s = math.cos(a), math.sin(a)     # the chest stands askew: straight, its middle from (10.21, 8.445) to the plan's
MOVES = [(n, m, b, (34.7, 8.975 - (c * 10.21 - s * 8.445), 3.62 - (s * 10.21 + c * 8.445), 0) if t == 'chest' else t) for n, m, b, t in MOVES]
COPIES = [  # mesh, box of the parts, shift, the box it is seen in
    ('beams', STAIR, (10.3, 3.1, .1, 14.2, 9.9, .65), (4.535, 0, 0), CLIP),
    ('the beam along', STAIR, (5.3, 3.7, .25, 14.1, 3.9, .75), (4.9, 0, 0), (14.07, 3, 0, 18.85, 5, .75)),
    ('ceiling', ROOF, (0, -9, -9, 99, 99, 9), (0, -1.87, 0), (14.17, 3.21, .5, 18.65, 5.08, .7)),
    ('wall', 0xDAEC79E5, (0, -9, -9, 99, 99, 9), (-1.49, 0, 0), (10.11, 3.1, -2.7, 11.60, 3.3, .7)),
    ('wall', 0xDAEC7982, (5, 0, -2.7, 19, 9.3, .62), (-1.49, 0, 0), (10.11, 3.18, -2.7, 11.60, 3.23, .7)),
    ('lamps for the dark south side', 0xDAEC7987, (6.6, 6.1, 0, 17, 6.7, .7), (0, 1.7, 0), CLIP),
]
LAMPS = [(7.75, 8.1, -.02), (12.2, 8.1, -.02), (15.84, 8.1, -.02)]  # their light: cellar.cpp paints it on the room, house_plan.py on ours
CUTS = [(18.55, 6.35, -2.7, 18.8, 7.65, -.43),               # the doorway to the garden stair
        # the house stair, through ceiling, beams (their lower sides are at .17) and wall; the north wall (v .2) stays
        (7.41, .1, .17, 11.4, .21, .75), (7.41, .21, .1, 11.4, 1.40, .75), (9.4, .21, -.62, 9.75, 1.40, .75)]

f = lambda t: ', '.join(f'{x:.3f}f' for x in t)
def tables(name, shift, clip, moves, copies, cuts, lamps=()):
    """the lines of a Layout of cellar.cpp"""
    print(f'constexpr Move {name}Moves[] = {{')
    for n, m, b, t in moves: print(f'    {{0x{m:08X}, {{{f(b)}}}, {int(t is not None)}, {f(((t or (0,))[0],))}, {{{f((t or (0, 0, 0, 0))[1:])}}}}},  // {n}')
    print(f'}};\nconstexpr Copied {name}Copies[] = {{')
    for n, m, b, t, w in copies: print(f'    {{0x{m:08X}, {{{f(b)}}}, {{{f(t)}}}, {{{f(w)}}}}},  // {n}')
    print(f'}};\nconstexpr Cut {name}Cuts[] = {{')
    for c in cuts: print(f'    {{{{{f(c)}}}}},')
    print('};')
    if lamps: print(f'constexpr std::array<float, 3> {name}Lamps[] = {{' + ', '.join(f'{{{f(l)}}}' for l in lamps) + '};')
    print(f'constexpr Layout {name}{{{{{f(shift)}}}, {{{f(clip)}}}, {name}Moves, {name}Copies, {name}Cuts, {name + "Lamps" if lamps else "{}"}}};  // u, v, y')

if __name__ == '__main__':
    print('// made by tools/cellar_plan.py: do not edit')
    tables('kCellar', SHIFT, CLIP, MOVES, COPIES, CUTS, LAMPS)
    print('// Peter\'s room: tools/bedroom_plan.py')
    import bedroom_plan as B
    tables('kBedroom', B.SHIFT, B.CLIP, B.MOVES, B.COPIES, B.CUTS)
