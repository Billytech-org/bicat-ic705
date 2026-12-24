#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Algorithm sources: edit distance (Levenshtein), as tests/golden/check.py.
"""Character error rate of B-BIT 2's CW receiver (apps/common/morse.h) and of CWDX (core lanes and the selected line
as CWDX shows it, t_lane.c) on the same signals (cwset.py), spaces counted: "N0X YZ" for "N0XYZ" is one error.
  cw_cer.py [--weak] [--check] [--keep DIR] [-v]       (CW_CER_CFLAGS: extra flags for the host builds)
B-BIT 2 is tuned to the station at 20 WPM (its default) and scored on the whole stream (noise letters count);
CWDX lanes / the selected line from where they start (a lane opens after the first letters).
--check: exit 1 unless the limits below hold (the 2026-12-23 fix; before it B-BIT 2 was 14 / 29 / 23 % and the
CWDX line 4.1 % clean, 4.9 % at -3..+6 dB)."""
import sys, os, json, subprocess, tempfile, collections, shutil
from concurrent.futures import ThreadPoolExecutor
HERE = os.path.dirname(os.path.abspath(__file__)); APPS = os.path.dirname(os.path.dirname(HERE))
LIMITS = {('BB2', 'clean'): 2.0, ('BB2', '-3..+6'): 4.0, ('BB2', 'second station'): 5.0,
          ('CWDX line', 'clean'): 0.5, ('CWDX line', '-3..+6'): 1.5, ('CWDX core', 'clean'): 0.5, ('CWDX core', '-3..+6'): 1.5}

def norm(s): return ' '.join(''.join(c for c in s.upper() if ' ' <= c <= '~').split())
def lev(t, o, free=False):                     # free: a lane may start late (skipping the truth's start is free)
    prev = list(range(len(o) + 1))
    for i, ct in enumerate(t, 1):
        cur = [0 if free else i]
        for j, co in enumerate(o, 1): cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ct != co)))
        prev = cur
    return prev[-1]

def build(tmp):
    cc = ['gcc', '-O2', '-fno-math-errno', '-w'] + os.environ.get('CW_CER_CFLAGS', '').split()
    subprocess.check_call(cc + ['-o', f'{tmp}/bb_host', f'{APPS}/bbit2/test/bb_host.c', '-lm'])
    subprocess.check_call(cc + ['-o', f'{tmp}/t_lane', f'{HERE}/t_lane.c'] +
                          [f'{APPS}/cwlab/{f}' for f in ('cwl_front.c', 'eng_nn.c', 'eng_mf.c', 'eng_fit.c')] + ['-lm'])

def main():
    a = sys.argv[1:]; weak = '--weak' in a; check = '--check' in a; verbose = '-v' in a
    keep = a[a.index('--keep') + 1] if '--keep' in a else None
    tmp = tempfile.mkdtemp(prefix='cwcer_'); S = keep or f'{tmp}/set'
    build(tmp)
    if not os.path.exists(f'{S}/set.json'):
        subprocess.check_call([sys.executable, f'{HERE}/cwset.py', S] + (['--weak'] if weak else []))
    F = json.load(open(f'{S}/set.json'))['files']
    jobs = ''.join(f"{i} CW {e['hz']} 0 0 20 {S}/{e['file']}\n" for i, e in enumerate(F))
    bb = {int(j['id']): j['text'] for j in map(json.loads, subprocess.run([f'{tmp}/bb_host', 'rx'], input=jobs,
                                                                         capture_output=True, text=True).stdout.splitlines())}
    def lane(e): return json.loads(subprocess.run([f'{tmp}/t_lane', f"{S}/{e['file']}"], capture_output=True, text=True).stdout)
    with ThreadPoolExecutor(os.cpu_count() or 4) as ex: cd = list(ex.map(lane, F))
    agg = collections.OrderedDict(); noise = {}; ghost = None
    for i, e in enumerate(F):
        near = lambda l, hz: abs(l['hz'] - hz) < 25
        core = ' '.join(l['text'] for l in cd[i]['lanes'] if near(l, e['hz']))
        eng = ' '.join(l['text'] for l in cd[i]['eng'] if near(l, e['hz']))
        line = eng if cd[i]['shown'] == 'eng' and near({'hz': cd[i]['sel_hz']}, e['hz']) else core
        if e['kind'] == 'imd':                 # letters on lanes that are none of the stations (the manual's "974 75W" line)
            ghost = sum(len(norm(l['text']).replace(' ', '')) for l in cd[i]['lanes'] if not any(near(l, h) for h in e['tones']))
            continue
        if e['kind'] == 'noise':
            noise = {'BB2': len(norm(bb[i]).replace(' ', '')), 'CWDX': sum(len(norm(l['text']).replace(' ', '')) for l in cd[i]['lanes'])}
            continue
        g = 'second station' if e['kind'] == 'adj' else 'clean' if e['snr'] >= 20 else '-3..+6' if e['snr'] >= -3 else f"{e['snr']:+d} dB"
        t = norm(e['truth'])
        for dec, out, free in (('BB2', bb[i], False), ('CWDX core', core, True), ('CWDX line', line, True)):
            x = agg.setdefault((dec, g), [0, 0]); x[0] += lev(t, norm(out), free); x[1] += len(t)
        if verbose: print(f"{e['file']:24s} BB2  [{norm(bb[i])}]\n{'':24s} line [{norm(line)}] ({cd[i]['shown']})")
    bad = 0
    for (dec, g), (ed, n) in agg.items():
        lim = LIMITS.get((dec, g)); ok = lim is None or 100 * ed / n <= lim; bad += not ok
        print(f"{dec:10s} {g:15s} CER {100 * ed / n:5.1f} %  ({ed}/{n}){'' if lim is None else f'  limit {lim} %' + ('' if ok else '  FAIL')}")
    if ghost is not None:
        ok = ghost <= 2; bad += not ok
        print(f"clipped three stations: CWDX {ghost} letters on intermodulation lanes  limit 2{'' if ok else '  FAIL'}")
    if noise:
        ok = noise['BB2'] <= 1 and noise['CWDX'] <= 1; bad += not ok
        print(f"noise only 60 s: B-BIT 2 {noise['BB2']} letters, CWDX {noise['CWDX']}  limit 1{'' if ok else '  FAIL'}")
    shutil.rmtree(tmp, ignore_errors=True)
    print(f"cw_cer: {'FAIL' if check and bad else 'PASS' if check else 'done'}")
    return 1 if check and bad else 0

if __name__ == '__main__':
    sys.exit(main())
