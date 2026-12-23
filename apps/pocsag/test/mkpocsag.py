#!/usr/bin/env python3
"""POCSAG test audio (as the radio's FM audio: NRZ, band-limited 300-3000 Hz, noise), 24 kHz mono WAV.
  mkpocsag.py out.wav [--snr DB] [--inv] [--flip N]   (N random bit errors per codeword-batch)
Messages: 512 / 1200 / 2400 Bd, numeric and alphanumeric, fictitious RICs."""
import argparse, wave
import numpy as np
SYNC, IDLE = 0x7CD215D8, 0x7A89C197
def bch(d21):
    r = d21 << 10
    for i in range(30, 9, -1):
        if r >> i & 1: r ^= 0x769 << (i - 10)
    cw = (d21 << 10 | r) << 1
    return cw | (bin(cw).count('1') & 1)
def addr_cw(ric, func): return bch((ric >> 3) << 2 | func)
def msg_cws(bits):
    out = []
    for i in range(0, len(bits), 20):
        chunk = bits[i:i + 20] + [0] * (20 - len(bits[i:i + 20]))
        v = 1
        for b in chunk: v = v << 1 | b
        out.append(bch(v))
    return out
def alpha_bits(t): return [ (ord(c) >> k) & 1 for c in t for k in range(7) ]
def num_bits(t):
    D = "0123456789*U -)("; out = []
    for c in t: v = D.index(c); out += [(v >> k) & 1 for k in range(4)]
    return out
def batches(pages):                                      # pages: (ric, func, codewords)
    cws = []                                             # flat list of (frame position aware) codewords
    slots = [IDLE] * 16 * 8
    pos = 0; frames = []
    stream = []
    for ric, func, mc in pages:
        f = ric & 7
        while (len(stream) // 2) % 8 != f: stream.append(IDLE)
        stream.append(addr_cw(ric, func)); stream += mc
    while len(stream) % 16: stream.append(IDLE)
    out = []
    for i in range(0, len(stream), 16): out += [SYNC] + stream[i:i + 16]
    return out
def bits_of(cws): return [w >> (31 - k) & 1 for w in cws for k in range(32)]
a = argparse.ArgumentParser(); a.add_argument('out'); a.add_argument('--snr', type=float); a.add_argument('--inv', action='store_true')
a.add_argument('--flip', type=int, default=0); a.add_argument('--hpf', type=float, default=300, help='radio audio high-pass, Hz (0 = none)')
o = a.parse_args(); fs = 24000; rng = np.random.default_rng(1)
plan = [ (512, [(123456, 0, msg_cws(num_bits("0123456789"))), (200001, 3, msg_cws(alpha_bits("TEST 512 BAUD ALPHA")))]),
         (1200, [(1234567, 3, msg_cws(alpha_bits("Hello from POCSAG 1200, B-ICAT test"))), (55555, 0, msg_cws(num_bits("911 4321")))]),
         (2400, [(777777, 3, msg_cws(alpha_bits("2400 baud message ok"))), (888, 1, [])]) ]
x = [np.zeros(fs // 2)]
for baud, pages in plan:
    b = [1, 0] * 288 + bits_of(batches(pages))
    if o.flip:
        b = list(b); pre = 576
        for i in range(pre, len(b), 32):
            for _ in range(o.flip): j = i + int(rng.integers(0, 32)); b[min(j, len(b) - 1)] ^= 1
    sig = np.repeat(np.array(b, float) * 2 - 1, 1)
    t = np.arange(int(len(b) * fs / baud)); idx = (t * baud // fs).astype(int)
    v = sig[idx] * (-1 if o.inv else 1)
    x.append(v); x.append(np.zeros(fs // 2))
y = np.concatenate(x) * 0.4
Y = np.fft.rfft(y); f = np.fft.rfftfreq(len(y), 1 / fs); Y[f > 3000] = 0
if o.hpf: Y = Y * (1j * f / o.hpf) / (1 + 1j * f / o.hpf)          # first-order high-pass (the radio's audio coupling)
y = np.fft.irfft(Y, len(y))
if o.snr is not None: y = y + rng.normal(0, np.sqrt(np.mean(y ** 2) / 10 ** (o.snr / 10)), len(y))
y = np.clip(y / max(1e-9, np.max(np.abs(y))) * 0.8, -1, 1)
w = wave.open(o.out, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(fs); w.writeframes((y * 32767).astype(np.int16).tobytes()); w.close()
print('%.1f s' % (len(y) / fs))
