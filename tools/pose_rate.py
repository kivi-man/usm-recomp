"""How often the joints of everybody drawn change, from <dir>/agent/bones.bin (knob "poselog 1", src/retail/crowd.cpp).
  python tools/pose_rate.py dist-test/agent/bones.bin [v]    v: the changes of a few people, picture by picture
Per kind and distance: people, pictures, share of pictures with new joints (about the body) and a new place, the longest
stand, and how uneven the movement is (mean change from one step's size to the next, of the mean step; even is 0)."""
import sys, struct, collections, math
F = struct.Struct('<3I2f3f3f63f')
KIND = ['game', 'ours', 'fresh', 'other', 'hero']
data = open(sys.argv[1], 'rb').read()
who = collections.defaultdict(list)
for r in F.iter_unpack(data[:len(data) // F.size * F.size]):
    who[r[1], r[2]].append(r)
rows = collections.defaultdict(list)
for (kind, i), l in who.items():
    steps = []
    for a, b in zip(l, l[1:]):
        if b[0] - a[0] != 1: continue
        d = [math.dist(a[11 + j * 3:14 + j * 3], b[11 + j * 3:14 + j * 3]) for j in range(21)]
        steps.append((b[4], sum(d) / 21, math.hypot(b[5] - a[5], b[7] - a[7]), max(d)))
    for lo, hi in ((0, 10), (10, 25), (25, 50), (50, 100), (100, 400)):
        s = [x for x in steps if lo <= x[0] < hi]
        if len(s) < 15: continue
        stand = run = 0
        for x in s:
            run = run + 1 if x[3] < 1e-5 else 0; stand = max(stand, run)
        def rough(k):
            v = [x[k] for x in s]; m = sum(v) / len(v)
            return sum(abs(p - q) for p, q in zip(v, v[1:])) / (len(v) - 1) / m if m > 1e-4 else 0
        rows[kind, lo, hi].append((len(s), sum(x[3] >= 1e-5 for x in s), sum(x[2] >= 1e-5 for x in s), stand, rough(1), rough(2)))
    if len(sys.argv) > 2 and len(steps) > 60:
        print(KIND[kind], '%08X' % i, 'away %.0f' % steps[30][0], ' '.join('%.0f/%.0f' % (x[1] * 1e4, x[2] * 1e4) for x in steps[30:54]))
for (k, lo, hi), v in sorted(rows.items()):
    n = sum(x[0] for x in v)
    print('%-5s %3d-%3d m  people %3d  pictures %6d  new joints %3.0f%%  new place %3.0f%%  longest stand %3d  uneven joints %.2f place %.2f' % (
        KIND[k], lo, hi, len(v), n, 100 * sum(x[1] for x in v) / n, 100 * sum(x[2] for x in v) / n, max(x[3] for x in v),
        sum(x[4] for x in v) / len(v), sum(x[5] for x in v) / len(v)))
