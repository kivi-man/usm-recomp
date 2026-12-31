#!/usr/bin/env python3
"""assets/papers.bin: the press photographs in the newspapers at the end of the grave scene (sdk/runtime/gpu/newspapers.cpp).

  python tools/papers.py [assets folder]      (default dist-retail/assets; needs Blender, some minutes)

The game's own hero and Green Goblin, posed and photographed in a city of plain boxes (papers_models.py, papers_scene.py), then
made as a cheap press photograph is: hard, grainy, a little soft. The dots of the printing are put on by the game, at the page's size.
Without the file the game draws simple pictures instead. Derived from game content: never publish the file.

PAP1, how many pictures; each: width, height, then its bytes, one a point, 0 black. In order: the torn line, Peter, the other, the Goblin."""
import glob, os, struct, subprocess, sys, tempfile
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter
HERE = os.path.dirname(os.path.abspath(__file__))
#        name, part of the shot kept, size, dark and light end, gamma, grain
SHOTS = [('empty', (0, 0, 1, 1), (900, 540), (0.05, 0.80), 0.80, 0.03, 0), ('peter', (0.18, 0.13, 0.86, 0.803), (520, 546), (0.08, 0.98), 0.82, 0.022, 0),
         ('big', (0.05, 0.30, 0.71, 0.952), (520, 546), (0.07, 0.72), 1.0, 0.035, 3), ('killed', (0.04, 0.05, 0.92, 0.93), (900, 540), (0.05, 0.78), 0.86, 0.035, 0)]

def blender():
    found = [os.environ.get('BLENDER', '')] + sorted(glob.glob(r'C:\Program Files\Blender Foundation\*\blender.exe'), reverse=True)
    for x in found:
        if os.path.exists(x): return x
    sys.exit('Blender is needed: set BLENDER to its path')

def main():
    assets = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(HERE), 'dist-retail', 'assets')
    work = os.environ.get('PAPERS_WORK') or tempfile.mkdtemp()             # with PAPERS_WORK shots already there are kept
    if not all(os.path.exists(f'{work}/shot_{s[0]}.png') for s in SHOTS):
        subprocess.check_call([sys.executable, os.path.join(HERE, 'papers_models.py'), work])
        subprocess.check_call([blender(), '-b', '--factory-startup', '-P', os.path.join(HERE, 'papers_scene.py'), '--', work], stdout=subprocess.DEVNULL)
    out = b'PAP1' + struct.pack('<I', len(SHOTS)); rng = np.random.default_rng(3)
    for name, (x0, y0, x1, y1), size, (lo, hi), gamma, grain, shake in SHOTS:
        p = Image.open(f'{work}/shot_{name}.png').convert('L'); w, h = p.size
        a = np.asarray(p.crop((int(x0 * w), int(y0 * h), int(x1 * w), int(y1 * h))).resize(size, Image.LANCZOS), np.float32) / 255
        if shake: a = 0.25 * a + 0.75 * sum(np.roll(a, (round(k * 0.25), k), (0, 1)) for k in range(-shake // 2 + 1, shake // 2 + 1)) / shake   # a hand that was not still
        a = 0.72 * a + 0.28 * gaussian_filter(a, size[0] / 90)             # light spills on old film
        a = gaussian_filter(a, 0.55); a = ((a - lo) / (hi - lo)).clip(0, 1) ** gamma; a = a * 0.6 + a * a * (3 - 2 * a) * 0.4
        y, x = np.mgrid[-1:1:size[1] * 1j, -1:1:size[0] * 1j]; a *= 1 - 0.22 * ((x * x + y * y) / 2) ** 1.5
        a += gaussian_filter(rng.standard_normal(a.shape), 0.8) * grain * 1.8
        out += struct.pack('<2I', *size) + (a.clip(0, 1) * 255 + 0.5).astype(np.uint8).tobytes()
    to = os.path.join(assets, 'papers.bin'); open(to, 'wb').write(out); print(to, len(out), 'bytes')

if __name__ == '__main__': main()
