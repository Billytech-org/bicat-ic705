#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Call signs CWDX would show, scored on callset.py's set (2026-12-25, work/cwpro). N0 calls only.
  call_score.py [--keep DIR] [--check] [-v]
Per file the distinct calls each method shows, against the calls sent:
  printed   every call-shaped word the core printed on any lane (what a skimmer list shows without the assistant)
  CQ spots  spot.h's CQ / TEST finder (SPOTS.TXT before 2026-12-25)
  CQ sure   the same, sent only once its call is sure (cwcall.h cc_spot; SPOTS.TXT from 2026-12-25), +list: with the list
  sure      cwcall.h, trust >= 2 (two agreeing readings), no call list
  sure+list the same with the set's MASTER.SCP (1000 random N0 calls + 85 % of the calls sent)
correct = shown and sent; wrong = shown, never sent; found = correct / calls sent; right = correct / (correct + wrong).
split files: the pile-up tracker's pattern and next listening frequency (pileup.h).
--check: exit 1 unless the tracker gets 7 of the 12 split files (the weakest callers' reports are lost, and a
back-and-forth DX looks like "up" until he turns), 'sure' is right >= 95 % and 'sure+list' >= 95 %, both with fewer wrong calls than 'printed'."""
import sys, os, json, subprocess, tempfile, shutil, collections
from concurrent.futures import ThreadPoolExecutor
HERE = os.path.dirname(os.path.abspath(__file__))

def main():
    a = sys.argv[1:]; check = '--check' in a; verbose = '-v' in a
    keep = a[a.index('--keep') + 1] if '--keep' in a else None
    tmp = tempfile.mkdtemp(prefix='cwcall_'); S = keep or f'{tmp}/set'
    exe = f'{tmp}/t_call'
    subprocess.check_call(['gcc', '-O2', '-fno-math-errno', '-w', '-o', exe, f'{HERE}/t_call.c', '-lm'])
    if not os.path.exists(f'{S}/set.json'): subprocess.check_call([sys.executable, f'{HERE}/callset.py', S])
    F = json.load(open(f'{S}/set.json'))['files']
    def run(job):
        e, lst = job
        cmd = [exe] + (['-l', f'{S}/MASTER.SCP'] if lst else []) + [f"{S}/{e['file']}"]
        return json.loads(subprocess.run(cmd, capture_output=True, text=True, check=True).stdout)
    with ThreadPoolExecutor(os.cpu_count() or 4) as ex:
        R0 = list(ex.map(run, [(e, 0) for e in F])); R1 = list(ex.map(run, [(e, 1) for e in F]))
    M = ('printed', 'CQ spots', 'CQ sure', 'CQ sure+list', 'sure', 'sure+list', 'maybe+list')
    agg = collections.OrderedDict(((m, g), [0, 0, 0]) for m in M for g in ['all'] + [f'{s:+d} dB' for s in (-1, -3, -5, -7, -9, -11)] + ['pile-up'])
    look = reads = 0
    PAT = {1: 'fixed', 2: 'up', 3: 'down', 4: 'back'}; pile_ok = pile_n = 0
    for e, r0, r1 in zip(F, R0, R1):
        if e['kind'] == 'split':                # the pile-up tracker: pattern and the next listening frequency
            p = r0['pile']; ok = PAT.get(p['pattern']) == e['pattern'] and abs(p['next'] - e['next']) < 100
            pile_n += 1; pile_ok += ok
            if verbose or not ok: print(f"{e['file']}: {p['n']} reports, {PAT.get(p['pattern'], 'none')} next {p['next']:.0f} Hz (truth {e['pattern']} {e['next']:.0f})")
            continue
        truth = {c['call'] for c in e['calls']}
        shown = {'printed': {w for l in r0['lanes'] for w in l['words']}, 'CQ spots': set(r0['spots']),
                 'CQ sure': set(r0['spots2']), 'CQ sure+list': set(r1['spots2']),
                 'sure': {c['call'] for l in r0['lanes'] for c in l['calls'] if c['trust'] >= 2},
                 'sure+list': {c['call'] for l in r1['lanes'] for c in l['calls'] if c['trust'] >= 2},
                 'maybe+list': {c['call'] for l in r1['lanes'] for c in l['calls'] if c['trust'] >= 1}}
        look += r1['lookups']; reads += r1['reads']
        for m in M:
            for g in ('all', f"{e['snr']:+d} dB") + (('pile-up',) if e['kind'] == 'pile' else ()):
                x = agg[(m, g)]; x[0] += len(shown[m] & truth); x[1] += len(shown[m] - truth); x[2] += len(truth)
        if verbose and (shown['sure+list'] - truth or truth - shown['sure+list']):
            print(f"{e['file']}: sent {sorted(truth)}  sure+list {sorted(shown['sure+list'])}  printed {sorted(shown['printed'])}")
    ncalls = sum(len({c['call'] for c in e['calls']}) for e in F)
    print(f"call_score: {len(F) - pile_n} files, {ncalls} calls sent (distinct per file)")
    if pile_n: print(f"pile-up tracker: {pile_ok} of {pile_n} split pile-ups: right pattern and next listening frequency within 100 Hz")
    print(f"{'method':11s} {'group':8s} {'correct':>7s} {'wrong':>6s} {'found':>6s} {'right':>6s}")
    for (m, g), (c, w, n) in agg.items():
        if n: print(f"{m:11s} {g:8s} {c:7d} {w:6d} {100 * c / n:5.1f}% {100 * c / max(1, c + w):5.1f}%")
    print(f"call list: {look} lookups, {reads} block reads (one per cache miss)")
    shutil.rmtree(tmp, ignore_errors=True)
    if check:
        g = lambda m: agg[(m, 'all')]
        right = lambda m: g(m)[0] / max(1, g(m)[0] + g(m)[1])
        ok = pile_ok >= pile_n - 5 and right('sure') >= 0.95 and right('sure+list') >= 0.95 and g('sure')[1] < g('printed')[1] and g('sure+list')[1] < g('printed')[1]
        print(f"call_score: {'PASS' if ok else 'FAIL'}")
        return 0 if ok else 1
    return 0

if __name__ == '__main__':
    sys.exit(main())
