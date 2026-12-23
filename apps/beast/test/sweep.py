#!/usr/bin/env python3
"""Coordinate search over the BillyBEAST demodulator parameters (struct bm_cfg) on the WA8LMF TNC test CD,
tracks 1 + 2 at 12 kHz (score = frames decoded on both). usage: sweep.py [rounds]"""
import subprocess, os, sys, itertools
from concurrent.futures import ThreadPoolExecutor
B = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'beast_atest')
D = '<work>/recordings/tnc_test'
names = ['pre_sym', 'f_lo', 'f_hi', 'cor_sym', 'att', 'dec_s', 'g_lo', 'g_hi', 'in_lock', 'in_search']
cfg = [2.3, 1000, 2500, 1.0, 0.70, 0.7, -6, 6, 0.74, 0.50]
mult = {'pre_sym': [0.6, 0.8, 1.25, 1.6, 2.2, 3.2], 'f_lo': [-300, -150, -75, 75, 150], 'f_hi': [-300, -150, 150, 300, 500],
        'cor_sym': [0.7, 0.85, 1.15, 1.3, 1.5], 'att': [0.3, 0.6, 1.3], 'dec_s': [0.15, 0.3, 0.5, 2, 4],
        'g_lo': [-6, -3, 3], 'g_hi': [-3, 3, 6, 12], 'in_lock': [-0.14, -0.07, 0.06, 0.12], 'in_search': [-0.2, -0.1, 0.1, 0.2]}
add = {'f_lo', 'f_hi', 'g_lo', 'g_hi', 'in_lock', 'in_search'}
cache = {}
def score(c):
    k = tuple(round(v, 4) for v in c)
    if k in cache: return cache[k]
    env = dict(os.environ, BM_CFG=' '.join(str(v) for v in c))
    out = subprocess.run([B, '-q', '-r', '0', f'{D}/12k_Track_1.wav', f'{D}/12k_Track_2.wav'], env=env, capture_output=True, text=True).stdout
    n = [int(l.split()[0]) for l in out.splitlines() if ' from ' in l]
    cache[k] = (sum(n), n); return cache[k]
best = score(cfg); print('start', cfg, best, flush=True)
for rnd in range(int(sys.argv[1]) if len(sys.argv) > 1 else 3):
    improved = False
    for i, nm in enumerate(names):
        cands = []
        for m in mult[nm]:
            c = list(cfg); c[i] = round(c[i] + m if nm in add else c[i] * m, 4)
            if nm == 'in_lock' or nm == 'in_search': c[i] = min(max(c[i], 0.05), 0.98)
            cands.append(c)
        with ThreadPoolExecutor(16) as ex: res = list(ex.map(score, cands))
        for c, r in zip(cands, res):
            if r[0] > best[0]: best, cfg, improved = r, c, True
        print(f'round {rnd} {nm:9s} -> {cfg[i]}  best {best}', flush=True)
    if not improved: break
print('BEST', ' '.join(str(v) for v in cfg), best)
