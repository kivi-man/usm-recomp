"""assets/night_sounds.bin: what is heard on "the night of his death" (src/retail/story_moments.cpp), read on the player's own PC out of
the game's own recordings; only the fire and the spider-sense are made here from nothing (the game's effect for it has no sound of its own). So the file is the game's: never publish it.
python tools/night_sounds.py [assets folder]     without a folder: dist-retail/assets
Format as grave_sounds.bin: "GRV1", how many, then each: kind (6 fire, 7 spider-sense, 8 voices in the order they are said), rate, samples, 16 bit."""
import os, sys, glob, struct, numpy as np
from scipy.signal import butter, sosfilt, resample_poly
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, os.path.join(HERE, 'tools'))
import wavebank
RATE = 48000
# line of subtitles.tsv: hash. What is said, how far off (metres), how loud beside the others
LINES = [(0x7A91BCA5, 24, 0.75),   # 2286 OH MY GOD!, low and long
         (0x421917C1, 7, 0.95),    # 4392 I'm calling the police!
         (0x57646D78, 9, 0.85),    # 4019 Spider-Man!, a man's low voice
         (0x412E1FCB, 6, 1.35)]    # 2046 WATCH OUT!
def filt(x, f, kind, n=2): return sosfilt(butter(n, np.array(f) / (RATE / 2), kind, output='sos'), x)
def loud(x): e = np.sqrt(np.convolve(x ** 2, np.ones(4800) / 4800, 'same')); return e.max() + 1e-9
def find(want):
    got = {}
    for p in glob.glob(wavebank.R + '**/*.WBK', recursive=True):
        for _, h, f, size, n, off, rate, d in wavebank.entries(p):
            if h in want and h not in got and len(d) >= min(size, 72): got[h] = resample_poly(wavebank.decode(d, 2 if f >> 16 else 1)[:n].mean(1) / 32768.0, RATE // 1000, rate // 1000)
    return got
def street(x, far):
    """a voice in a street at night: the way takes its brightness, the houses throw it back"""
    x = filt(np.concatenate([x, np.zeros(int(1.1 * RATE))]), 110, 'high'); dry = filt(x, max(1800, 12000 - 380 * far), 'low', 1)
    rng = np.random.default_rng(4); t = np.arange(int(0.9 * RATE)) / RATE
    tail = rng.standard_normal(len(t)) * np.exp(-t * 7.5) * (t > 0.028); tail = filt(tail, [250, 2600], 'band'); tail /= np.sqrt((tail ** 2).sum())
    wet = np.convolve(x, tail)[:len(x)]
    for at, g in ((0.041, 0.30), (0.067, 0.22), (0.113, 0.15)): k = int(at * RATE); wet[k:] += g * filt(x, 3000, 'low', 1)[:-k]
    y = dry + wet * min(0.9, 0.22 + 0.026 * far); n = int(0.25 * RATE); y[-n:] *= np.linspace(1, 0, n); return y
def fire(s=6.0):
    rng = np.random.default_rng(11); n = int(s * RATE); t = np.arange(n) / RATE; w = rng.standard_normal(n)
    slow = np.interp(t, np.arange(0, s + 1, 0.11), 0.65 + 0.35 * rng.random(len(np.arange(0, s + 1, 0.11))))
    x = filt(w, [40, 170], 'band') * 2.4 * slow + filt(w, [300, 1500], 'band', 1) * 0.16 * slow ** 2      # it roars low, and hisses
    for _ in range(int(26 * s)):                                                                      # sap and splinters
        k = int(rng.random() * (n - 3000)); m = int(RATE * (0.002 + 0.010 * rng.random() ** 2)); f = 900 + 4200 * rng.random(); u = np.arange(m) / RATE
        x[k:k + m] += rng.standard_normal(m) * np.exp(-u * 5 / (m / RATE)) * np.cos(2 * np.pi * f * u) * (0.25 + 1.5 * rng.random() ** 5)
    m = int(0.05 * RATE); x[:m] *= np.linspace(0, 1, m); return x
def sense(s=1.15):
    """high notes that beat against each other, there at once, going up a little"""
    n = int(s * RATE); t = np.arange(n) / RATE; x = np.zeros(n); rng = np.random.default_rng(3)
    for f, a in ((1870, 1), (1897, 0.9), (2790, 0.7), (2838, 0.6), (4210, 0.4), (4275, 0.35), (6330, 0.16)):
        x += a * np.sin(2 * np.pi * f * (t + 0.022 * t ** 2) + rng.random() * 6) * (0.72 + 0.28 * np.sin(2 * np.pi * (15 + 9 * t) * t))
    x += 5 * np.sin(2 * np.pi * (62 * t + 26 * (1 - np.exp(-t * 16)))) * np.exp(-t * 11)      # and a blow below it
    return x * np.minimum(1, t / 0.012) * np.exp(-t * 2.4) * np.minimum(1, (s - t) / 0.1)
def main():
    out = [(6, fire(), 0.10)]; out.append((7, sense(), 0.13)); got = find({h for h, _, _ in LINES})
    for h, far, g in LINES: out.append((8, street(got[h], far), 0.17 * g))
    b = b'GRV1' + struct.pack('<I', len(out))
    for k, x, want in out:
        x = x * want / loud(x); x = 0.85 * np.tanh(x / 0.85); print(k, '%.2f s peak %.2f' % (len(x) / RATE, abs(x).max())); b += struct.pack('<3I', k, RATE, len(x)) + (x * 32767).astype('<i2').tobytes()
    to = os.path.join(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, 'dist-retail', 'assets'), 'night_sounds.bin'); open(to, 'wb').write(b); print(to, len(b))
if __name__ == '__main__': main()
