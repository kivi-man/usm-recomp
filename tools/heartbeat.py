#!/usr/bin/env python3
"""A designed heartbeat for the grave scene, in layers. python tools/heartbeat.py OUT_FOLDER -> three kinds, about 10 s each,
quickening as the scene does (src/retail/story_moments.cpp, kBeats). Nothing recorded in it: free of anybody's rights.
A: near, plain. B: deeper and heavier, more of the chest. C: heard in one's own ears, with the rush of the blood."""
import sys, wave, numpy as np
from scipy.signal import butter, sosfilt, fftconvolve
RATE = 48000
BEATS = [0.6, 1.65, 2.65, 3.6, 4.45, 5.2, 5.9, 6.5, 7.05, 7.55, 8.03, 8.5, 8.96, 9.42]
KINDS = {  # first: pitch from, to, length; second: the same; chest, click, noise, blood, drive, the coffin's share
    'A': dict(one=(64, 47, 0.110), two=(92, 70, 0.060), second=0.66, chest=1.50, click=0.110, noise=0.12, blood=0.0, drive=1.5, room=0.16, top=700),
    'B': dict(one=(56, 40, 0.170), two=(80, 58, 0.085), second=0.74, chest=1.05, click=0.040, noise=0.20, blood=0.0, drive=2.4, room=0.26, top=520),
    'C': dict(one=(62, 48, 0.105), two=(88, 66, 0.065), second=0.50, chest=1.15, click=0.010, noise=0.10, blood=2.60, drive=1.8, room=0.08, top=330)}

def band(x, lo, hi, order=2):
    return sosfilt(butter(order, [lo, hi], 'band', fs=RATE, output='sos'), x)

def thump(k, spec, rng, hard):
    """one of the two sounds: a skin that is struck and gives way, the chest around it, the valve"""
    a, b, long = spec; long *= rng.uniform(0.92, 1.08); shift = rng.uniform(0.97, 1.03); n = int(RATE * 0.5); t = np.arange(n) / RATE
    rise = 1 - np.exp(-t / 0.007)
    pitch = shift * (b + (a - b) * np.exp(-t / 0.035)); x = np.sin(2 * np.pi * np.cumsum(pitch) / RATE) * rise * np.exp(-(t / long) ** 1.35)
    for f, share, d in ((84, 0.55, 0.070), (118, 0.42, 0.052), (163, 0.27, 0.038), (205, 0.14, 0.028)):   # what a small speaker can still give
        f *= rng.uniform(0.96, 1.04) * (a / 62) ** 0.4; x += k['chest'] * share * np.sin(2 * np.pi * f * t + rng.uniform(-0.5, 0.5)) * rise * np.exp(-t / d) * (0.6 + 0.4 * hard)
    w = rng.standard_normal(n)
    x += k['noise'] * band(w, 45, 260) * 6 * rise * np.exp(-t / (long * 0.8))
    x += k['click'] * band(w, 380, 1100) * 4 * np.exp(-((t - 0.009) / 0.006) ** 2) * hard
    return np.tanh(k['drive'] * x) / np.tanh(k['drive'])

def heart(k, beats=BEATS, seconds=10.2, seed=7):
    rng = np.random.default_rng(seed); out = np.zeros(int(RATE * seconds)); blood = np.zeros_like(out); t = np.arange(len(out)) / RATE
    for i, at in enumerate(beats):
        every = (beats[i + 1] - at) if i + 1 < len(beats) else at - beats[i - 1]; hard = min(1.0, 0.55 + 0.05 * i) * rng.uniform(0.93, 1.04)
        gap = 0.165 + 0.15 * every + rng.uniform(-0.006, 0.006)                                       # shrinks a little as it quickens
        for when, s in ((at, thump(k, k['one'], rng, hard) * hard), (at + gap, thump(k, k['two'], rng, hard) * hard * k['second'] * rng.uniform(0.92, 1.06))):
            p = int(when * RATE); m = min(len(s), len(out) - p)
            if m > 0: out[p:p + m] += s[:m]
        blood += hard * np.exp(-np.clip((t - at - 0.10) / 0.13, -6, 6) ** 2)
    w = band(rng.standard_normal(len(out)), 110, 420)
    out += k['blood'] * w * blood * 0.9 + band(rng.standard_normal(len(out)), 30, 120) * 0.012
    # the box around him: a few boards less than a metre away, dull, gone within a tenth of a second
    r = np.zeros(int(RATE * 0.14)); ts = np.arange(len(r)) / RATE
    for ms, g in ((1.9, 0.6), (3.1, -0.5), (4.6, 0.42), (6.7, 0.33), (9.4, -0.27), (13.1, 0.2)): r[int(ms * RATE / 1000)] += g
    r += rng.standard_normal(len(r)) * 0.045 * np.exp(-ts / 0.026)
    wet = sosfilt(butter(2, 480, 'low', fs=RATE, output='sos'), fftconvolve(out, r)[:len(out)])
    out = sosfilt(butter(2, k['top'], 'low', fs=RATE, output='sos'), out) + k['room'] * wet
    out = sosfilt(butter(2, 28, 'high', fs=RATE, output='sos'), out); f = int(RATE * 0.25); out[-f:] *= np.linspace(1, 0, f)
    return out * (0.7 / np.abs(out).max())

def save(name, x, rate=RATE):
    with wave.open(name, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes((np.clip(x, -1, 1) * 32767).astype('<i2').tobytes())

if __name__ == '__main__':
    for n, k in KINDS.items(): save(f'{sys.argv[1]}/1_kalp_{n}.wav', heart(k))
