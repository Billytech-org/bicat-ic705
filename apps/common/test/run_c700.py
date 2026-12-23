#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Codec 2 700C host test: build t_c700, decode the golden frames, encode the golden speech, run the quantiser on
the reference analysis; write the check.py candidates and run check.py freedv700 --c2dec / --c2enc.
usage: run_c700.py [WORKDIR]"""
import json, os, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
G = os.path.join(ROOT, 'tests', 'golden', 'freedv700')
W = sys.argv[1] if len(sys.argv) > 1 else '/tmp/t_c700'
os.makedirs(W, exist_ok=True)
VQ = os.path.join(ROOT, 'apps', 'freedv2', 'FDV700C.BIN')
if not os.path.exists(VQ): subprocess.check_call([sys.executable, os.path.join(ROOT, 'tools', 'mkfdv700c.py')])
exe = os.path.join(W, 't_c700')
subprocess.check_call(['gcc', '-O2', '-ffp-contract=off', '-fno-tree-loop-distribute-patterns', '-o', exe, os.path.join(HERE, 't_c700.c'), '-lm'])
C = json.load(open(os.path.join(G, 'codec700c', 'c2_expected.json')))['frames']
open(os.path.join(W, 'frames.hex'), 'w').write(''.join(f['hex'] + '\n' for f in C))
subprocess.check_call([exe, 'dec', VQ, os.path.join(W, 'frames.hex'), os.path.join(W, 'dec.wav'), os.path.join(W, 'model.bin')])
enc = subprocess.check_output([exe, 'enc', VQ, os.path.join(G, 'speech_16s.wav')]).decode().split('\n')
frames = [l.split()[0] for l in enc if l.strip()]
with open(os.path.join(W, 'quant_in.txt'), 'w') as f:
    for x in C: f.write('%r %r %d %s\n' % (x['mean'], x['Wo_sub'][3], x['voiced_sub'][3], ' '.join(repr(k) for k in x['rateK'])))
quant = subprocess.check_output([exe, 'quant', VQ, os.path.join(W, 'quant_in.txt')]).decode().split()
json.dump({'frames': frames, 'quant': quant}, open(os.path.join(W, 'enc.json'), 'w'))
chk = os.path.join(ROOT, 'tests', 'golden', 'check.py')
r1 = subprocess.call([sys.executable, chk, 'freedv700', '--c2dec', os.path.join(W, 'dec.wav'), os.path.join(W, 'model.bin')])
r2 = subprocess.call([sys.executable, chk, 'freedv700', '--c2enc', os.path.join(W, 'enc.json')])
sys.exit(r1 or r2)
