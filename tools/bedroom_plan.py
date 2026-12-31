"""Peter's room on the upper floor out of the game's own (district FM_INT_A, 1006): tables as those of tools/cellar_plan.py, which
writes them into src/retail/cellar_plan.inl. It is the plan's `yatak_odasi_tasima`: only raised and moved; all in it stands where the
game has it. The game's piece of hall behind the open door, that door and the shut one of the bath end at the walls: ours are there."""
SHIFT = (-.5, -.45, 1.03)
CLIP = (5.0, 1.5, 4.1, 10.215, 7.665, 7.5)
MOVES = [  # as in cellar_plan.py; None: left out
    ('the picture of a window, with bars', 0, (5.10, 2.75, 4.9, 5.12, 4.55, 6.75), None),
    ('the cord of the blind', 0, (5.18, 3.55, 5.7, 5.22, 3.75, 5.97), None),
    ('the blind, nearly down', 0, (5.18, 2.8, 5.9, 5.22, 4.52, 6.72), None),
    ("the bath door's knob", 0, (7.05, 7.6, 5.1, 7.22, 7.75, 5.25), None),
]
COPIES = [  # the blind rolled up
    ('the blind', 0, (5.18, 2.8, 5.9, 5.22, 4.52, 6.72), (0, 0, 0), (5.1, 2.7, 6.5, 5.3, 4.6, 6.8)),
]
CUTS = [(0, 0, 0, 0, 0, 0)]  # none
