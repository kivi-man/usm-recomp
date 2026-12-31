#!/usr/bin/env python3
"""The game's own breaking sound (hashes e99d1979, e99d1975) made harder, three ways, for the grave scene's boards.
python tools/hard_crack.py OUT_FOLDER. Game content: never public."""
import glob, os, sys, numpy as np
from scipy.signal import butter, sosfilt, resample_poly
import wavebank as w
from heartbeat import RATE, save

def filt(x, f, kind, order=2): return sosfilt(butter(order, f, kind, fs=RATE, output='sos'), x)
def slower(x, by): return np.interp(np.arange(0, len(x) - 1, 1 / by), np.arange(len(x)), x)
def follow(x, ms):
    k = np.exp(-1 / (RATE * ms / 1000)); from scipy.signal import lfilter
    return lfilter([1 - k], [1, -k], np.abs(x)) + 1e-4
def snap(x, much):          # what rises fast is lifted, what hangs on is pressed down
    return x * np.clip((follow(x, 1.5) / follow(x, 28)) ** much, 0.05, 5)

def hard(x, pitch, much, low, drive, bright):
    x = slower(x, pitch); x = x / np.abs(x).max(); y = snap(x, much); y /= np.abs(y).max()
    body = filt(y, [90, 420], 'band'); body /= np.abs(body).max()
    y = y + low * body + bright * filt(y, 2500, 'high'); y = np.tanh(drive * y); return y / np.abs(y).max()

if __name__ == '__main__':
    want = [0xe99d1979, 0xe99d1975]; got = {}
    for p in glob.glob(w.R + '**/BOSS_ENCOUNTER.WBK', recursive=True):
        for _, h, f, size, n, off, rate, d in w.entries(p):
            if h in want: got[h] = resample_poly(w.decode(d)[:n, 0] / 32768.0, RATE // 24000, 1)
    for name, a in (('A1', (1.0, 0.8, 0.4, 2.2, 0.5)), ('A2', (1.15, 1.0, 1.1, 3.0, 0.4)), ('A3', (1.35, 1.2, 1.8, 4.2, 0.5))):
        parts = []
        for h in want: parts += [hard(got[h], *a), np.zeros(RATE // 2)]
        x = np.concatenate(parts[:-1]) * 0.85; save(f'{sys.argv[1]}/3_tahta_kirilmasi_{name}_sert.wav', x)
        X = np.abs(np.fft.rfft(x)) ** 2; f = np.fft.rfftfreq(len(x), 1 / RATE); X /= X.sum()
        print(name, '%.2fs' % (len(x) / RATE), 'centre', int((X * f).sum()), '<200 %d 200-1k %d 1-4k %d >4k %d' % tuple(100 * X[(f >= a) & (f < b)].sum() for a, b in ((0, 200), (200, 1000), (1000, 4000), (4000, 24000))), 'rms %.3f' % np.sqrt((x * x).mean()))
