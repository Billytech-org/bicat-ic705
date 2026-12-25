#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Algorithm sources: ITU-R M.1677-1 (code, timing) through cwset.py's keying and render; usual CW calling and pile-up
# practice (a caller sends its call once or twice, a CQ sends it twice).
"""Call sign test set for CWDX's call assistant (apps/common/cwcall.h), N0 calls only (2026-12-25, work/cwpro).
  callset.py OUTDIR [--n FILES] [--seed S]   -> OUTDIR/*.wav (8 kHz s16 mono), OUTDIR/set.json, OUTDIR/MASTER.SCP
Each file: one station (CQ, TEST, a caller, an exchange) or a pile-up of 3-4 callers at once 120-250 Hz apart,
key-down SNR -1 .. -11 dB in 2500 Hz (tests/golden convention), 16-32 WPM, ITU or wide spacing, a little drift.
split_*: a DX working a split pile-up (pile-up tracker, apps/common/pileup.h), 12 files.
MASTER.SCP: 1000 random N0 calls plus 85 % of the calls sent (a real list misses some stations), sorted. With N0 calls
only the list is far denser than a real one (MASTER.SCP: ~40,000 calls among millions of possible ones): a wrong reading
is confirmed by chance far more often here than on the air."""
import sys, os, json, random
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cwset import keying, render, FS                                      # noqa: E402

L = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ'
def call(r):
    c = 'N0' + ''.join(r.choice(L) for _ in range(r.choice((1, 2, 3, 3, 3))))
    return c + '/P' if r.random() < 0.06 else c

FORMS = [('CQ CQ DE {C} {C} K', 1), ('CQ TEST {C} {C} TEST', 1), ('{C} {C}', 1), ('TEST {C} {C}', 1),
         ('{D} DE {C} {C} K', 2), ('{D} 5NN {NR} {NR} {D}', 1), ('QRZ? DE {C}', 1)]
SNRS = (-1, -3, -5, -7, -9, -11)

def main():
    a = sys.argv[1:]; out = a[0]; os.makedirs(out, exist_ok=True)
    n = int(a[a.index('--n') + 1]) if '--n' in a else 240
    r = random.Random(int(a[a.index('--seed') + 1]) if '--seed' in a else 1225)
    files, sent = [], []
    for i in range(n):
        snr = SNRS[i % len(SNRS)]; wpm = r.choice((16, 18, 20, 22, 25, 28, 32)); gaps = r.choice(((3, 7), (5, 11)))
        parts, truth, kind = [], [], 'one'
        if i % 5 == 4:                                  # a pile-up: 3-4 callers at once
            kind = 'pile'; k = r.choice((3, 4)); base = r.uniform(450, 650); t = 1.0
            for j in range(k):
                c = call(r); hz = base + j * r.uniform(120, 250); w = r.choice((18, 22, 25, 28, 30))
                msg = f'{c} {c}' if r.random() < 0.7 else c
                parts.append((keying(msg, w, gaps), t + r.uniform(0, 1.5), hz, snr + r.uniform(-2, 2)))
                truth.append(dict(call=c, hz=round(hz, 1), n=msg.split().count(c)))
            dur = max(p[1] + len(p[0]) / FS for p in parts) + 2.0
        else:
            form, _ = r.choice(FORMS); c = call(r); d = call(r)
            msg = form.replace('{C}', c).replace('{D}', d).replace('{NR}', f'{r.randint(1, 999):03d}'.replace('0', 'T'))
            hz = 700 + r.uniform(-60, 60)
            e = keying(msg, wpm, gaps); parts.append((e, 1.5, hz, snr)); dur = 1.5 + len(e) / FS + 2.0
            for x in (c, d):
                if x in msg.split(): truth.append(dict(call=x, hz=round(hz, 1), n=msg.split().count(x)))
            if r.random() < 0.5:                        # the same over again after a pause (a second listen)
                e2 = keying(msg, wpm, gaps); parts.append((e2, dur + 2.0, hz, snr)); dur += 2.0 + len(e2) / FS + 1.0
                for t_ in truth: t_['n'] *= 2
        name = f'call_{i:03d}_{kind}_{"p" if snr >= 0 else "m"}{abs(snr):02d}.wav'
        render(parts, dur, 9000 + i, os.path.join(out, name))
        files.append(dict(file=name, kind=kind, snr=snr, wpm=wpm, calls=truth))
        sent += [t['call'] for t in truth]
    # split pile-ups (after the call files, so they keep their seeds): the DX at ~450 Hz works callers who answer
    # "TU 5NN" where he listens; the listening frequency moves up, down, stays or goes back and forth
    for i, pat in enumerate(('up', 'down', 'fixed', 'back') * 3):
        snr = (3, -1, -5)[i // 4]; dxhz = 450 + r.uniform(-20, 20); t = 1.0; parts = []; fs = []
        f0, st = {'up': (800, 220), 'down': (2300, -220), 'fixed': (1400, 0), 'back': (900, 450)}[pat]
        for j in range(5):
            f = f0 + st * j if pat != 'back' else (900, 1350, 1800, 1350, 900)[j]
            fs.append(f + r.uniform(-15, 15))
        for j in range(4):
            c = call(r)
            e = keying(f'{c} 5NN', 28, (3, 7)); parts.append((e, t, dxhz, snr)); t += len(e) / FS + 0.6
            e = keying('TU 5NN', r.choice((22, 25, 28)), (3, 7)); parts.append((e, t, fs[j], snr - 2)); t += len(e) / FS + 0.6
            e = keying('TU UP', 28, (3, 7)); parts.append((e, t, dxhz, snr)); t += len(e) / FS + 0.8
        name = f'split_{i:02d}_{pat}_{"p" if snr >= 0 else "m"}{abs(snr):02d}.wav'
        render(parts, t + 2.0, 9500 + i, os.path.join(out, name))
        files.append(dict(file=name, kind='split', snr=snr, pattern=pat, listen=[round(f, 1) for f in fs[:4]], next=round(fs[4], 1), calls=[]))
    lst = set(r.sample(sorted(set(sent)), int(0.85 * len(set(sent)))))
    while len(lst) < 1000 + int(0.85 * len(set(sent))): lst.add(call(r).split('/')[0])
    with open(os.path.join(out, 'MASTER.SCP'), 'w') as f:
        f.write('# test list: random N0 calls (callset.py)\n'); f.write('\n'.join(sorted(lst)) + '\n')
    json.dump(dict(files=files, list_calls=len(lst)), open(os.path.join(out, 'set.json'), 'w'), indent=1)

if __name__ == '__main__':
    main()
