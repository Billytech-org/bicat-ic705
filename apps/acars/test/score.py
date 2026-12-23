#!/usr/bin/env python3
"""score.py - run achost on golden WAVs and score against their .truth.jsonl.
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
  score.py ACHOST file.wav [file.wav ...]   -> per file: frames, decoded ok, missed, false (CRC-valid but wrong), fixed
A decode counts as correct when mode, address, label, block id and text equal a truth frame whose span holds it."""
import json, subprocess, sys

def unesc(t): return t.replace('\\r', '\r').replace('\\n', '\n')

def score(achost, wav):
    truth = [json.loads(l) for l in open(wav[:-4] + '.truth.jsonl')]
    out = subprocess.run([achost, wav], capture_output=True, text=True).stdout.splitlines()
    got = []
    for l in out:
        if not l.startswith('MSG '): continue
        head, text = l.split('|', 1)
        f = head.split()
        got.append(dict(pos=int(f[1]), snr=int(f[2]), fixed=int(f[3]), mode=f[4], addr='' if f[5] == '-' else f[5],
                        label=f[7], blk=f[8], more=int(f[9]), text=unesc(text[:-1])))
    used = set(); ok = false = fixed = 0; snrs = []
    for g in got:
        hit = None
        for i, t in enumerate(truth):
            if i in used: continue
            if t['start'] - 2400 <= g['pos'] <= t['start'] + t['n'] + 2400 and g['label'] == t['label'] and \
               g['addr'] == t['addr'] and g['blk'] == t['blk'] and g['text'] == t['text'] and g['more'] == t['more']:
                hit = i; break
        if hit is None: false += 1; print('  FALSE', g, file=sys.stderr)
        else: used.add(hit); ok += 1; fixed += g['fixed'] > 0; snrs.append(g['snr'])
    stat = [l for l in out if l.startswith('STAT')]
    return dict(file=wav.split('/')[-1], frames=len(truth), ok=ok, missed=len(truth) - ok, false=false, fixed=fixed,
                snr_est=round(sum(snrs) / len(snrs), 1) if snrs else None, stat=stat[0][5:] if stat else '')

if __name__ == '__main__':
    for w in sys.argv[2:]:
        r = score(sys.argv[1], w)
        print('%-16s frames %4d  ok %4d (%5.1f %%)  missed %4d  false %d  fixed %3d  snr_est %s  [%s]' % (
            r['file'], r['frames'], r['ok'], 100.0 * r['ok'] / max(1, r['frames']), r['missed'], r['false'], r['fixed'], r['snr_est'], r['stat']))
