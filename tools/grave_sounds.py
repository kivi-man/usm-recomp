#!/usr/bin/env python3
"""The grave scene's sounds, as the user picked them: assets/grave_sounds.bin, read by sdk/runtime/app/story_moments.cpp.
  python tools/grave_sounds.py [ASSETS_FOLDER]      without it the scene keeps the sounds made by formula
heart     tools/heartbeat.py, kind A, a beat each
creak     "Squeaking parquet 1", Joseph Sardin, bigsoundbank.com/squeaking-parquet-1-s3051.html, CC0
crack     "35 wooden cracks/hits/destructions", Independent.nu, opengameart.org/content/35-wooden-crackshitsdestructions, CC0
soil,burst "Wheelbarrow of limestone reversed", Joseph Sardin, bigsoundbank.com/wheelbarrow-of-limestone-reversed-s1634.html, CC0: only
          what is poured out of it, slower and duller, so that it is earth
thunder   the game's own sfx_lightning_1-3 out of STREAMS_SFX.WBK: the file is never public because of them
The CC0 recordings lie in extracted/mezar_sesleri/kaynak. "GRV1", count, then each: kind, rate, samples, 16 bit mono."""
import os, struct, subprocess, sys, numpy as np
from scipy.signal import butter, sosfilt, resample_poly
import heartbeat, wavebank
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); SRC = os.path.join(HERE, 'extracted', 'mezar_sesleri', 'kaynak'); RATE = 48000
HEART, CREAK, CRACK, SOIL, BURST, THUNDER = range(6)

def read(name):
    b = subprocess.run(['ffmpeg', '-v', 'error', '-i', os.path.join(SRC, name), '-ac', '1', '-ar', str(RATE), '-f', 'f32le', '-'], capture_output=True, check=True).stdout
    return np.frombuffer(b, '<f4').astype(float)
def filt(x, f, kind, order=2): return sosfilt(butter(order, f, kind, fs=RATE, output='sos'), x)
def cut(x, a, b, i=0.004, o=0.08):
    x = x[int(a * RATE):int(b * RATE)].copy(); n = int(i * RATE); x[:n] *= np.linspace(0, 1, n); n = min(len(x), int(o * RATE)); x[-n:] *= np.linspace(1, 0, n) ** 2; return x
def speed(x, a, b=None):    # below 1: slower and lower; from a to b on the way
    v = np.linspace(a, a if b is None else b, int(len(x) / min(a, b or a)) + 9); at = np.cumsum(v); at = at[at < len(x) - 1]; return np.interp(at, np.arange(len(x)), x)
def lay(seconds, parts):
    out = np.zeros(int(seconds * RATE))
    for at, x in parts:
        p = int(at * RATE); n = min(len(x), len(out) - p)
        if n > 0: out[p:p + n] += x[:n]
    n = int(0.12 * RATE); out[-n:] *= np.linspace(1, 0, n); return out
def loud(x):                # its strongest tenth of a second, the deep counted for less, as the ear does
    y = filt(x, 180, 'high', 1); n = RATE // 10; return np.sqrt(np.convolve(y * y, np.ones(n) / n, 'same').max())
def level(x, to, drive=1.0):
    x = np.tanh(drive * x / np.abs(x).max()); x = x * (to / loud(x)); return 0.95 * np.tanh(x / 0.95)

def main():
    rng = np.random.default_rng(11); out = []
    kind = heartbeat.KINDS['A']; beats = heartbeat.BEATS
    for i in range(10):                                       # each beat alone, with the gap to its second sound that its pace has
        every = beats[i + 1] - beats[i]; far = [0.02, 0.02 + every]; x = heartbeat.heart(kind, far, 0.75 if every > 0.75 else every, seed=40 + i)
        x = x / np.abs(x).max() * 0.9; out.append((HEART, RATE, x))
    creak = cut(read('parke_3051.wav'), 0.225, 1.0, 0.012, 0.25)
    for a, b, c in ((0.46, 0.56, None), (0.52, 0.40, (0.70, 0.62, 0.50)), (0.42, 0.50, (0.95, 0.70, 0.60)), (0.60, 0.47, None)):
        p = [(0, speed(creak, a, b))]
        if c: p.append((c[0], 0.7 * speed(creak, c[1], c[2])))
        n = max(at + len(x) / RATE for at, x in p); out.append((CREAK, RATE, level(lay(n, p), 0.16)))
    w = {i: read(f'crack0{i}.mp3.flac') for i in range(1, 7)}; end = read('impactwood12.mp3.flac')
    for i, a, b, v in ((5, 0.40, 1.05, 0.90), (1, 0.12, 0.95, 0.92), (3, 0.10, 1.00, 0.88), (2, 0.50, 1.65, 0.94), (6, 0.08, 1.05, 0.90)): out.append((CRACK, RATE, level(speed(cut(w[i], a, b), v), 0.24, 1.8)))
    last = lay(1.5, [(0, cut(w[5], 0.42, 1.0)), (0.05, 0.9 * speed(cut(w[4], 0.22, 1.35), 0.86)), (0.05, 0.40 * filt(speed(cut(end, 0.13, 1.1), 0.8), 90, 'high'))]); out.append((CRACK, RATE, level(last, 0.34, 2.2)))
    s = filt(read('kirma_tas_1634.flac'), 70, 'high')
    earth = lambda x, top: filt(filt(x, top, 'low', 1), 9000, 'low', 1) + 0.5 * filt(x, [120, 480], 'band', 1)
    def swell(x, up, down):                                  # comes and goes, no edge anywhere
        t = np.linspace(0, 1, len(x)); return x * np.sin(np.pi / 2 * np.clip(t / up, 0, 1)) ** 2 * np.sin(np.pi / 2 * np.clip((1 - t) / down, 0, 1)) ** 2
    # earth that runs: the whole of it, or two pieces of it, one after the other; the quiet first grains stay
    for v, p in ((0.78, ((5.72, 7.46, 0, 1),)), (0.70, ((6.02, 6.62, 0, 0.7), (6.50, 7.46, 0.55, 1))), (0.88, ((6.30, 7.00, 0, 0.8), (5.95, 6.55, 0.60, 0.6), (6.75, 7.46, 1.10, 0.8))),
                 (0.66, ((5.72, 6.75, 0, 1), (6.80, 7.46, 1.20, 0.35))), (0.82, ((6.10, 7.10, 0, 0.9), (6.70, 7.46, 0.95, 0.6))), (0.74, ((6.45, 7.46, 0, 1), (5.75, 6.20, 1.0, 0.9)))):
        q = [(at, g * swell(speed(cut(s, a, b), v), 0.30, 0.55)) for a, b, at, g in p]
        out.append((SOIL, RATE, level(earth(lay(max(at + len(x) / RATE for at, x in q) + 0.05, q), 4200), 0.13)))
    # a hand or a shoulder through it: the last surge, at once, and what runs after
    for v, a, g in ((0.66, 6.80, 0.40), (0.74, 6.86, 0.30), (0.60, 6.84, 0.35), (0.80, 6.78, 0.45), (0.70, 6.90, 0.30)):
        x = speed(cut(s, a, 7.48, 0.006, 0.3), v); after = swell(speed(cut(s, 5.98 + (a - 6.78) * 2, 6.60), v * 1.1), 0.15, 0.8)
        out.append((BURST, RATE, level(earth(lay(1.6, [(0, x), (0.16, g * after)]), 5200), 0.21, 1.5)))
    got = {}
    for _, h, f, size, n, off, rate, d in wavebank.entries(wavebank.R + 'xbox/streams/STREAMS_SFX.WBK'):
        if h in (0x01706de4, 0x01706de5, 0x01706de6): got[h] = (wavebank.decode(d)[:n, 0] / 32768.0, rate)
    for h, start in ((0x01706de4, 1.27), (0x01706de5, 0.05), (0x01706de6, 0.88)):          # from just before it breaks loose
        x, r = got[h]; x = x[int(start * r):].copy(); n = int(0.03 * r); x[:n] *= np.linspace(0, 1, n); n = r // 2; x[-n:] *= np.linspace(1, 0, n)
        y = resample_poly(x, RATE // r, 1); out.append((THUNDER, r, 0.95 * np.tanh(x * 0.24 / loud(y) / 0.95)))
    to = os.path.join(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, 'dist-retail', 'assets'), 'grave_sounds.bin')
    b = b'GRV1' + struct.pack('<I', len(out))
    for k, r, x in out: b += struct.pack('<3I', k, r, len(x)) + (np.clip(x, -1, 1) * 32767).astype('<i2').tobytes(); print(['heart', 'creak', 'crack', 'soil', 'burst', 'thunder'][k], '%.2fs peak %.2f' % (len(x) / r, np.abs(x).max()), end=' | ')
    open(to, 'wb').write(b); print('\n' + to, len(b), 'bytes')

if __name__ == '__main__': main()
