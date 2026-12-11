# finds the pushed draws whose depth clamp changes a region of the picture (agent knobs zclamplo/zclamphi)
import subprocess, sys, os
from PIL import Image, ImageChops
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
A = os.path.join(R, "dist-test", "agent")
box = (80, 90, 380, 420)
def ag(*a): subprocess.run([sys.executable, os.path.join(R, "tools", "agent.py"), *a], capture_output=True)
def shot(name, cmds):
    ag("do", *cmds, "wait 0.5"); ag("shot", name)
    return Image.open(os.path.join(A, name + ".png")).convert("L").crop(box)
def diff(a, b): return sum(1 for p in ImageChops.difference(a, b).get_flattened_data() if p > 10)
ref = shot("bs_ref", ["set zclamplo 0", "set zclamphi 0", "set zclamp 1"])
base = shot("bs_base", ["set zclamp 0"])
print("base vs ref", diff(base, ref))
lo, hi = 0, int(sys.argv[1])
while hi - lo > 0:
    mid = (lo + hi) // 2
    im = shot("bs_try", [f"set zclamplo {lo}", f"set zclamphi {mid}"])
    d = diff(im, ref); print(lo, mid, d)
    if d < diff(base, ref) / 3: hi = mid
    else: lo = mid + 1
print("first draw", lo)
ag("do", "set zclamplo 0", "set zclamphi 0")
