#!/usr/bin/env python3
"""Run the B-BIT 2 modems over the golden vectors (wave 1: PSK / QPSK / RTTY / CW; wave 2: Olivia, Contestia, DominoEX,
THOR, MFSK) and score them with tests/golden/check.py.  SPDX-License-Identifier: LicenseRef-BICAT-Proprietary
(c) 2026 Billy G. Alexander

  golden.py [--keys psk31,rtty45] [--out cand.json] [--tx]
Builds test/bb_host, writes the candidate JSON, a filtered copy of expected.json (only the keys run) next to a copy
of check.py in a scratch folder, and prints the scorecard.  --tx also checks every TX stream bit-exact."""
import json, os, subprocess, sys, shutil, tempfile, argparse
HERE = os.path.dirname(os.path.abspath(__file__))
GOLD = os.environ.get('GOLDEN', '<work>/usb-debug-monitor/tests/golden')
KEYS1 = ['psk31', 'psk63', 'psk125', 'qpsk31', 'rtty45', 'rtty50_425', 'rtty75_850', 'cw20', 'cw12', 'cw35']
KEYS2 = ['olivia8_250', 'olivia16_500', 'olivia32_1000', 'contestia8_250', 'domex16', 'domex11', 'thor16', 'thor8', 'thor22',
         'mfsk16', 'mfsk32']
KEYS = KEYS1 + KEYS2

def build(tmp):
    exe = os.path.join(tmp, 'bb_host')
    subprocess.check_call(['gcc', '-O2', '-Wall', '-o', exe, os.path.join(HERE, 'bb_host.c')])
    return exe

def opt(e, name, dflt):
    for o in e.get('opts', []):
        k, _, v = o.partition('=')
        if k == name: return int(v)
    return dflt

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--keys', default=','.join(KEYS))   # or 'wave1' / 'wave2'
    ap.add_argument('--out'); ap.add_argument('--tx', action='store_true')
    ap.add_argument('--show', action='store_true'); ap.add_argument('--txonly', action='store_true')
    a = ap.parse_args(); keys = KEYS1 if a.keys == 'wave1' else KEYS2 if a.keys == 'wave2' else a.keys.split(',')
    tmp = tempfile.mkdtemp(prefix='bb2gold_'); exe = build(tmp)
    G = json.load(open(os.path.join(GOLD, 'bbit', 'expected.json')))
    files = [e for e in G['files'] if e['key'] in keys]
    jobs = ''.join('%s %s %g %d %d %d %s\n' % (e['id'], e['mode'], e['rx_hz'], opt(e, 'shift', 170), opt(e, 'rev', 0), opt(e, 'wpm', 20),
                                              os.path.join(GOLD, 'bbit', e['file'])) for e in files)
    res = subprocess.run([exe, 'rx'], input=jobs, capture_output=True, text=True, check=True).stdout if not a.txonly else ''
    cand = [json.loads(l) for l in res.splitlines() if l.startswith('{')]
    out = a.out or os.path.join(tmp, 'cand.json')
    json.dump({'files': cand}, open(out, 'w'), indent=0)
    if a.show:
        C = {c['id']: c for c in cand}
        for e in files: print('%-40s %-44r %r' % (e['id'], e['text'][:44], C[e['id']]['text'][:60]))
    gd = os.path.join(tmp, 'golden'); os.makedirs(os.path.join(gd, 'bbit'))
    shutil.copy(os.path.join(GOLD, 'check.py'), gd)
    G2 = dict(G); G2['files'] = files; json.dump(G2, open(os.path.join(gd, 'bbit', 'expected.json'), 'w'))
    rc = subprocess.call([sys.executable, os.path.join(gd, 'check.py'), 'bbit', out]) if not a.txonly else 0
    if a.tx:
        for k in keys:
            T = json.load(open(os.path.join(GOLD, 'bbit', k, 'tx', 'tx_expected.json')))
            streams = []
            for s in T['streams']:
                txt = s['text']; shift = 170; wpm = s.get('wpm', 20)
                for o in T.get('opts', []):
                    if o.startswith('shift='): shift = int(o[6:])
                    if o.startswith('wpm='): wpm = int(o[4:])
                r = subprocess.run([exe, 'tx', s['mode'], str(s['hz']), str(shift), str(wpm), txt.replace('\n', '\\n')], capture_output=True, text=True, check=True).stdout
                streams.append(json.loads(r))
            cj = os.path.join(tmp, 'tx_%s.json' % k)
            json.dump({'mode': T['mode'], 'opts': T['opts'], 'hz': T['hz'], 'streams': streams}, open(cj, 'w'))
            r = subprocess.call([sys.executable, os.path.join(GOLD, 'check.py'), 'bbit', '--tx', cj, os.path.join(GOLD, 'bbit', k, 'tx', 'tx_expected.json')], stdout=subprocess.DEVNULL if not a.show else None)
            rc |= r
            print('TX %-12s %s' % (k, 'bit-exact' if r == 0 else 'DIFFERS (see check.py output)'))
    print('candidate:', out)
    sys.exit(rc)

if __name__ == '__main__':
    main()
