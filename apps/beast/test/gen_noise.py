#!/usr/bin/env python3
"""Synthetic APRS benchmark audio: N random APRS position frames, Bell 202 AFSK, white noise at a given SNR
(in a 3 kHz bandwidth), optional de-emphasis tilt (6 dB/oct, like a receiver's FM discriminator without flat audio),
12 kHz mono WAV.  usage: gen_noise.py OUT.wav SNR_dB [--n 100] [--tilt deemph|preemph|flat] [--seed 1]"""
import sys, random, wave, math, argparse
import numpy as np
a = argparse.ArgumentParser(); a.add_argument('out'); a.add_argument('snr', type=float)
a.add_argument('--n', type=int, default=100); a.add_argument('--tilt', default='flat'); a.add_argument('--seed', type=int, default=1)
g = a.parse_args(); rnd = random.Random(g.seed); FS = 12000
def addr(c, last=False):
    c, _, s = c.partition('-'); b = bytes(ord(x) << 1 for x in c.upper().ljust(6)[:6]); return b + bytes([0x60 | (int(s or 0) << 1) | int(last)])
def crc(d):
    c = 0xFFFF
    for b in d:
        for _ in range(8): c = (c >> 1) ^ 0x8408 if (c ^ b) & 1 else c >> 1; b >>= 1
    return c ^ 0xFFFF
def bits(f):
    out, ones = [], 0
    for b in f:
        for i in range(8):
            v = (b >> i) & 1; out.append(v); ones = ones + 1 if v else 0
            if ones == 5: out.append(0); ones = 0
    return out
def call(): return ''.join(rnd.choice('ABCDEFGHIJKLMNOPQRSTUVWXYZ') for _ in range(rnd.randint(1, 2))) + str(rnd.randint(0, 9)) + ''.join(rnd.choice('ABCDEFGHIJKLMNOPQRSTUVWXYZ') for _ in range(rnd.randint(1, 3))) + (f'-{rnd.randint(1,15)}' if rnd.random() < .6 else '')
sig = []; ph = 0.0; frames = []
def tone(f, n):
    global ph
    out = np.empty(n)
    for i in range(n): ph += 2 * math.pi * f / FS; out[i] = math.sin(ph)
    return out
spb = FS / 1200.0; acc = 0.0
for k in range(g.n):
    info = f"!{rnd.randint(20,48):02d}{rnd.randint(0,59):02d}.{rnd.randint(0,99):02d}N/{rnd.randint(70,120):03d}{rnd.randint(0,59):02d}.{rnd.randint(0,99):02d}W>{''.join(rnd.choice('abcdefghij 0123456789') for _ in range(rnd.randint(5,40)))}"
    src = call(); path = ['WIDE1-1', 'WIDE2-1'][:rnd.randint(0, 2)]
    f = addr('APRS') + addr(src, not path) + b''.join(addr(p, i == len(path) - 1) for i, p in enumerate(path)) + b'\x03\xf0' + info.encode()
    c = crc(f); f += bytes([c & 255, c >> 8]); frames.append(f)
    flag = [0, 1, 1, 1, 1, 1, 1, 0]
    bb = flag * rnd.randint(8, 25) + bits(f) + flag * 2
    sig.append(np.zeros(int(FS * rnd.uniform(0.3, 1.0))))
    lvl, cur, seg = 1, 1200, []
    for b in bb:
        if b == 0: cur = 2200 if cur == 1200 else 1200        # NRZI: 0 = change
        acc += spb; n = int(acc); acc -= n; seg.append(tone(cur, n))
    sig.append(np.concatenate(seg))
sig.append(np.zeros(FS)); x = np.concatenate(sig)
if g.tilt != 'flat':                                             # 1st-order shelf around 1200..2200: about 5 dB tilt
    X = np.fft.rfft(x); fr = np.fft.rfftfreq(len(x), 1 / FS); h = np.sqrt(1 + (fr / 1700) ** 2)
    X = X / h if g.tilt == 'deemph' else X * h / 1.6; x = np.fft.irfft(X, len(x))
on = x[np.abs(x) > 1e-6]; ps = np.mean(on ** 2)                 # signal power while transmitting
noise = np.random.default_rng(g.seed).normal(0, 1, len(x)) * math.sqrt(ps / 10 ** (g.snr / 10) * (FS / 2) / 3000)
y = x + noise; y = y / np.max(np.abs(y)) * 0.7
w = wave.open(g.out, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(FS); w.writeframes((y * 32767).astype(np.int16).tobytes()); w.close()
open(g.out + '.frames', 'w').write('\n'.join(f.hex() for f in frames))
print(g.out, g.n, 'frames', round(len(y) / FS), 's')
