#!/usr/bin/env python3
"""WEFAX test signal (8 kHz mono WAV): start tone, phasing, a test chart, stop tone.
  mkwefax.py out.wav [--lines 200] [--lpm 120] [--ioc 576] [--snr DB] [--ppm P] [--offset HZ]   also writes out.pgm
FM 1500 Hz black .. 2300 Hz white, phase-continuous. Phasing: black lines with a white pulse in the first 5 %."""
import argparse, wave
import numpy as np
a = argparse.ArgumentParser(); a.add_argument('out'); a.add_argument('--lines', type=int, default=200)
a.add_argument('--lpm', type=int, default=120); a.add_argument('--ioc', type=int, default=576)
a.add_argument('--snr', type=float); a.add_argument('--ppm', type=float, default=0); a.add_argument('--offset', type=float, default=0)
o = a.parse_args()
fs = 8000; W = 904
L = fs * 60.0 / o.lpm * (1 + o.ppm * 1e-6)                  # samples per line at the sender
def chart(y):                                              # 0..1 grey for the W pixels of line y
    x = np.arange(W) / W
    g = np.full(W, 1.0)                                    # white paper
    if y % 40 < 2: g[:] = 0.0                              # horizontal grid
    g[(np.arange(W) % 113) < 3] = 0.0                      # vertical grid
    if 60 <= y < 100: g = x.copy()                         # grey ramp
    if 120 <= y < 160: g[(np.arange(W) // 8 + y // 8) % 2 == 0] = 0.0   # checkerboard
    return g
seg = []
seg.append(np.full(int(2 * fs), 0.5))                      # 2 s mid grey (receiver settles)
apt = 300 if o.ioc == 576 else 675
t = np.arange(int(5 * fs)); seg.append((np.sin(2 * np.pi * apt * t / fs) > 0).astype(float))   # start tone
def lines(n, fn):
    out = []; acc = 0.0
    for y in range(n):
        start = int(round(acc)); acc += L; end = int(round(acc)); m = end - start
        g = fn(y); idx = (np.arange(m) * W // m).clip(0, W - 1); out.append(g[idx])
    return np.concatenate(out)
ph = np.zeros(W); ph[: W // 20] = 1.0                       # phasing: white pulse at the line start
seg.append(lines(int(30 * o.lpm / 60), lambda y: ph))
seg.append(lines(o.lines, chart))
t = np.arange(int(5 * fs)); seg.append((np.sin(2 * np.pi * 450 * t / fs) > 0).astype(float))  # stop tone
seg.append(np.zeros(int(3 * fs)))
g = np.concatenate(seg)
f = 1500 + 800 * g + o.offset
ph_ = np.cumsum(2 * np.pi * f / fs); x = 0.5 * np.sin(ph_)
if o.snr is not None:
    n = 0.125 / 10 ** (o.snr / 10) * (fs / 2) / 2500; x = x + np.random.default_rng(2).normal(0, np.sqrt(n), len(x))
x = np.clip(x, -1, 1)
w = wave.open(o.out, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(fs); w.writeframes((x * 32767).astype(np.int16).tobytes()); w.close()
img = np.array([chart(y) for y in range(o.lines)]) * 255
open(o.out.rsplit('.', 1)[0] + '.pgm', 'wb').write(b'P5 %d %d 255\n' % (W, o.lines) + img.astype(np.uint8).tobytes())
print('%.1f s' % (len(x) / fs))
