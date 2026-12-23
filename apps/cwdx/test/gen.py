#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Algorithm sources: ITU-R M.1677-1 Annex 1 Part I 1.1 (code), 2.1-2.4 (timing); raised-cosine keying edges.
"""Independent CW test signals for the CWDX core (not the golden generator): several keyed carriers in white noise.

  gen.py OUTDIR [--seed S] [--n N]     writes OUTDIR/*.wav (8 kHz s16 mono) and OUTDIR/truth.json
Each file: 3-8 stations, 12-45 WPM, 300-2700 Hz >= 70 Hz apart, letter / word gaps 3 / 7 dots (ITU) or 5 / 11
(as some keyers and B-BIT send), 4 ms raised-cosine edges, optional slow drift and +-10 % timing jitter (a hand
keyer), SNR = key-down carrier power / noise power in 2500 Hz, per file one SNR step from +6 to -10 dB."""
import sys, os, json, random, math
import numpy as np

CODE = {'A': '.-', 'B': '-...', 'C': '-.-.', 'D': '-..', 'E': '.', 'F': '..-.', 'G': '--.', 'H': '....', 'I': '..',
        'J': '.---', 'K': '-.-', 'L': '.-..', 'M': '--', 'N': '-.', 'O': '---', 'P': '.--.', 'Q': '--.-', 'R': '.-.',
        'S': '...', 'T': '-', 'U': '..-', 'V': '...-', 'W': '.--', 'X': '-..-', 'Y': '-.--', 'Z': '--..',
        '0': '-----', '1': '.----', '2': '..---', '3': '...--', '4': '....-', '5': '.....', '6': '-....',
        '7': '--...', '8': '---..', '9': '----.', '/': '-..-.', '?': '..--..', '=': '-...-'}
FS = 8000

def call(r):
    pre = r.choice(['K', 'W', 'N', 'G', 'F', 'DL', 'OH', 'JA', 'VK', 'EA', 'I', 'ON', 'SM', 'PA', 'UA', 'KB', 'WA'])
    return pre + str(r.randint(0, 9)) + ''.join(r.choice('ABCDEFGHIJKLMNOPQRSTUVWXYZ') for _ in range(r.randint(1, 3)))

def message(r):
    a, b = call(r), call(r)
    return r.choice([f'CQ CQ DE {a} {a} K', f'{a} DE {b} UR RST {r.choice(["599", "579", "449"])} {r.choice(["599", "559"])} BK',
                     f'TU {a} 5NN {r.randint(1, 999):03d}', f'CQ TEST {a} {a}', f'{a} DE {b} NAME {r.choice(["BOB", "ANN", "JOE", "PETE"])} QTH {r.choice(["OHIO", "PARIS", "BERLIN"])} = HW?',
                     f'{a} TNX FER QSO 73 DE {b} SK', f'QRL? DE {a}', f'{a} {r.randint(1, 40)} 5NN TU'])

def keying(msg, wpm, gaps, jitter, r):
    """sample-level on/off envelope (0/1) at FS, plus 'VVV ' lead-in"""
    T = 1.2 / wpm
    cg, wg = gaps
    segs = []                                  # (on, units)
    words = ('VVV ' + msg).split(' ')
    for wi, w in enumerate(words):
        for li, ch in enumerate(w):
            for ei, e in enumerate(CODE[ch]):
                segs.append((1, 1 if e == '.' else 3))
                if ei < len(CODE[ch]) - 1: segs.append((0, 1))
            if li < len(w) - 1: segs.append((0, cg))
        if wi < len(words) - 1: segs.append((0, wg))
    out = []
    for on, u in segs:
        d = u * T * (1 + (r.gauss(0, jitter) if jitter else 0))
        n = max(1, int(round(d * FS)))
        out.append(np.full(n, float(on)))
    env = np.concatenate(out)
    k = int(0.004 * FS)                        # raised-cosine edges
    w = 0.5 - 0.5 * np.cos(np.pi * np.arange(k) / k)
    w = w / w.sum()
    return np.convolve(env, w, 'same')

def main():
    out = sys.argv[1]; seed = 7; n = 12
    if '--seed' in sys.argv: seed = int(sys.argv[sys.argv.index('--seed') + 1])
    if '--n' in sys.argv: n = int(sys.argv[sys.argv.index('--n') + 1])
    os.makedirs(out, exist_ok=True)
    r = random.Random(seed); npr = np.random.default_rng(seed)
    files = []
    snrs = [6, 3, 0, -2, -4, -6, -8, -10]
    for fi in range(n):
        snr = snrs[fi % len(snrs)]
        ns = r.randint(3, 8)
        freqs = []
        while len(freqs) < ns:
            f = r.uniform(350, 2650)
            if all(abs(f - g) >= 70 for g in freqs): freqs.append(f)
        dur = 40.0
        x = npr.normal(0, 1000.0, int(dur * FS))
        sigma = 1000.0
        truth = []
        for f in freqs:
            wpm = r.uniform(12, 45); gaps = r.choice([(3, 7), (3, 7), (5, 11)]); jit = r.choice([0, 0, 0.08])
            drift = r.choice([0, 0, r.uniform(-8, 8)])
            msg = message(r)
            env = keying(msg, wpm, gaps, jit, r)
            st = r.uniform(0.5, 4.0); i0 = int(st * FS)
            if i0 + len(env) > len(x): env = env[:len(x) - i0]
            A = math.sqrt(2 * sigma ** 2 * 0.625 * 10 ** (snr / 10))
            t = np.arange(len(env)) / FS
            ph = 2 * np.pi * (f * t + 0.5 * drift / max(t[-1], 1) * t * t) + r.uniform(0, 6.3)
            x[i0:i0 + len(env)] += A * env * np.cos(ph)
            truth.append(dict(msg=msg, hz=round(f, 1), wpm=round(wpm, 1), snr=snr, start_s=round(st, 2), gaps=gaps, jitter=jit, drift_hz=round(drift, 1)))
        y = np.clip(x, -32767, 32767).astype('<i2')
        name = f'gen_{fi:02d}_{snr:+d}.wav'.replace('+', 'p').replace('-', 'm')
        import wave
        with wave.open(os.path.join(out, name), 'wb') as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(FS); w.writeframes(y.tobytes())
        files.append(dict(file='inputs/' + name, snr_db=snr, truth=truth))
    files.append(dict(file='inputs/noise.wav', snr_db=None, truth=[]))
    import wave
    with wave.open(os.path.join(out, 'noise.wav'), 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(FS); w.writeframes(npr.normal(0, 1000.0, 60 * FS).astype('<i2').tobytes())
    json.dump(dict(files=files), open(os.path.join(out, 'truth.json'), 'w'), indent=1)

if __name__ == '__main__':
    main()
