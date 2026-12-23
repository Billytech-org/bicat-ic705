#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Algorithm sources: semi-global edit distance (the golden checker's metric, tests/golden/check.py).
"""CER per SNR step of a t_golden JSON against gen.py's truth.json.  score.py truth.json cand.json"""
import sys, json, collections
def norm(s): return ' '.join(''.join(c for c in s.upper() if ' ' <= c <= '~').split())
def lev(a, b):
    prev = [0] * (len(b) + 1)
    for i, ca in enumerate(a, 1):
        cur = [i]
        for j, cb in enumerate(b, 1): cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb)))
        prev = cur
    return min(prev)
T = {e['file']: e for e in json.load(open(sys.argv[1]))['files']}
C = {e['file']: e for e in json.load(open(sys.argv[2]))['files']}
agg = collections.OrderedDict(); noise = 0
for f, e in sorted(T.items(), key=lambda kv: -(kv[1]['snr_db'] if kv[1]['snr_db'] is not None else 99)):
    lanes = C.get(f, {}).get('lanes', [])
    if not e['truth']: noise += sum(len(norm(l['text']).replace(' ', '')) for l in lanes); continue
    a = agg.setdefault(e['snr_db'], [0, 0])
    for t in e['truth']:
        best = min((l for l in lanes if abs(l['hz'] - t['hz']) < 25), key=lambda l: abs(l['hz'] - t['hz']), default=None)
        a[0] += lev(norm(t['msg']), norm(best['text'])) if best else len(norm(t['msg'])); a[1] += len(norm(t['msg']))
for s, (e, n) in agg.items(): print(f'SNR {s:+3d} dB  CER {100 * e / n:5.1f} %  ({e}/{n})')
print(f'noise: {noise} characters in 60 s')
