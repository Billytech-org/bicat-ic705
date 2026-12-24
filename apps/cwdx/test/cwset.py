#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Algorithm sources: ITU-R M.1677-1 Annex 1 Part I 1.1 (code), 2.1-2.4 (timing); raised-cosine keying edges (gen.py).
"""CW noise-character test set (2026-12-23, the manual tour's noise around calls), N0 calls only.
  cwset.py OUTDIR [--weak]   -> OUTDIR/*.wav (8 kHz s16 mono) + OUTDIR/set.json
one_*: one station at ~700 Hz, two overs 4 s apart, 12-35 WPM, ITU (3 / 7) or wide (5 / 11, as B-BIT's keyer) spacing,
+20 (clean), +6, 0, -3 dB (--weak: -5, -7, -9 dB) key-down SNR in 2500 Hz (tests/golden convention);
adj_*: 22 WPM at 700 Hz with a second station 80 Hz below or above, 3 dB weaker, 26 WPM, sending while ours pauses 6 s;
imd_clip.wav: the manual tour's three stations clipped (x 2), twice: intermodulation at 2 x 840 - 700 Hz etc.;
noise.wav: 60 s of noise only."""
import sys, os, json, math, random, wave
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__))))
from gen import CODE, FS

def keying(msg, wpm, gaps):
    T = 1.2 / wpm; cg, wg = gaps; segs = []
    words = msg.split(' ')
    for wi, w in enumerate(words):
        for li, ch in enumerate(w):
            for ei, e in enumerate(CODE[ch]):
                segs.append((1, 1 if e == '.' else 3))
                if ei < len(CODE[ch]) - 1: segs.append((0, 1))
            if li < len(w) - 1: segs.append((0, cg))
        if wi < len(words) - 1: segs.append((0, wg))
    env = np.concatenate([np.full(max(1, int(round(u * T * FS))), float(on)) for on, u in segs])
    k = int(0.004 * FS); w = 0.5 - 0.5 * np.cos(np.pi * np.arange(k) / k); w /= w.sum()
    return np.convolve(env, w, 'same')

MSGS = ['CQ CQ DE N0ABC N0ABC K', 'N0XYZ DE N0LOC TNX FER CALL UR 579 579 BK', 'CQ TEST N0WX N0WX TEST',
        'N0ABC DE N0DIG R TU 73 N0DIG SK']
SIG = 1000.0

def amp(snr): return math.sqrt(2 * SIG ** 2 * 0.625 * 10 ** (snr / 10))

def render(parts, dur, seed, out):
    """parts: [(env, start_s, hz, snr)]"""
    rng = np.random.default_rng(seed); x = rng.normal(0, SIG, int(dur * FS))
    for env, st, hz, snr in parts:
        i0 = int(st * FS); env = env[:len(x) - i0]; t = np.arange(len(env)) / FS
        x[i0:i0 + len(env)] += amp(snr) * env * np.cos(2 * np.pi * hz * t + rng.uniform(0, 6.3))
    with wave.open(out, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(FS); w.writeframes(np.clip(x, -32767, 32767).astype('<i2').tobytes())

WEAK = '--weak' in sys.argv
def main():
    out = sys.argv[1]; os.makedirs(out, exist_ok=True); files = []; seed = 100 if not WEAK else 500
    for wpm in (12, 18, 22, 26, 30, 35):
        for sp, gaps in (('itu', (3, 7)), ('wide', (5, 11))):
            for snr in ((20, 6, 0, -3) if not WEAK else (-5, -7, -9)):
                seed += 1; r = random.Random(seed)
                m1, m2 = r.sample(MSGS, 2)
                e1, e2 = keying(m1, wpm, gaps), keying(m2, wpm, gaps)
                t2 = 1.5 + len(e1) / FS + 4.0; dur = t2 + len(e2) / FS + 2.5
                hz = 700 + r.uniform(-8, 8)
                name = f'one_{wpm}_{sp}_{"p" if snr >= 0 else "m"}{abs(snr):02d}.wav'
                render([(e1, 1.5, hz, snr), (e2, t2, hz, snr)], dur, seed, os.path.join(out, name))
                files.append(dict(file=name, kind='one', wpm=wpm, spacing=sp, snr=snr, hz=round(hz, 1), truth=m1 + ' ' + m2))
    for sp, gaps in ((('itu', (3, 7)), ('wide', (5, 11))) if not WEAK else ()):
        for snr in (20, 6):
            for dn in (-80, 80):
                seed += 1
                m1, m2 = MSGS[0], MSGS[2]
                e1, e2 = keying(m1, 22, gaps), keying(m2, 22, gaps)
                t2 = 1.5 + len(e1) / FS + 6.0; dur = t2 + len(e2) / FS + 2.5
                eb = keying(' '.join([MSGS[1], MSGS[3], MSGS[1]]), 26, gaps)
                name = f'adj_{sp}_{"p" if snr >= 0 else "m"}{abs(snr):02d}_{"lo" if dn < 0 else "hi"}.wav'
                render([(e1, 1.5, 700, snr), (e2, t2, 700, snr), (eb, 0.4, 700 + dn, snr - 3)], dur, seed, os.path.join(out, name))
                files.append(dict(file=name, kind='adj', wpm=22, spacing=sp, snr=snr, hz=700, truth=m1 + ' ' + m2, other_hz=700 + dn))
    if not WEAK:   # the tour's three stations (5 / 11 spacing, cw_n0.wav levels), clipped: intermodulation products
        rng = np.random.default_rng(7); st = [('CQ CQ DE N0ABC N0ABC K', 700, 20, 0.35), ('N0XYZ DE N0LOC TNX FER CALL UR 579 579 BK', 620, 26, 0.25),
                                              ('CQ TEST N0WX N0WX TEST', 840, 15, 0.2)]
        env = [keying(m, w, (5, 11)) for m, _, w, _ in st]; n = max(len(e) for e in env) + 16000
        x = rng.normal(0, 300, n)
        for k, (e, (m, hz, w, a)) in enumerate(zip(env, st)):
            t = np.arange(len(e)) / FS; x[2000 * k:2000 * k + len(e)] += 26214 * a * e * np.sin(2 * np.pi * hz * t)
        x = np.clip(np.tile(x, 2) * 2, -32767, 32767)
        with wave.open(os.path.join(out, 'imd_clip.wav'), 'wb') as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(FS); w.writeframes(x.astype('<i2').tobytes())
        files.append(dict(file='imd_clip.wav', kind='imd', hz=700, truth='', tones=[700, 620, 840]))
    seed += 1; render([], 60, seed, os.path.join(out, 'noise.wav'))
    files.append(dict(file='noise.wav', kind='noise', hz=700, truth=''))
    json.dump(dict(files=files), open(os.path.join(out, 'set.json'), 'w'), indent=1)

if __name__ == '__main__':
    main()
