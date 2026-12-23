#!/usr/bin/env python3
"""Stress test of navtex_rx.h on our own generator (mknvx.py), beyond the golden set: SNR sweep with several seeds,
both phasing orientations, tune-in during traffic, clock error, offsets, three messages back to back, long noise.
  stress.py [--quick]        prints CER per case and characters on noise
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander"""
import os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, '<work>/usb-debug-monitor/tests/golden')
from check import lev, norm
T = 'ZCZC SA42\nSPEC TEST 1/26 RANGE 52-10.5N 004-21.3E (2026). OK?\nNNNN\n'
exe = os.path.join(HERE, 'nvxhost'); tmp = tempfile.mkdtemp()
subprocess.check_call(['gcc', '-O2', '-o', exe, os.path.join(HERE, 'nvxhost.c')] + os.environ.get('NVX_CFLAGS', '').split())
def run(args, rev=0, truth=T):
    w = os.path.join(tmp, 'x.wav'); subprocess.check_call(['python3', os.path.join(HERE, 'mknvx.py'), w] + args)
    t = subprocess.run([exe, w, str(rev)], capture_output=True, text=True).stdout
    return lev(norm(truth, True), norm(t, True)), len(norm(truth, True)), t
quick = '--quick' in sys.argv
low = '--low' in sys.argv
seeds = range(1, 3 if quick else (11 if low else 6))
for snr in ((-8, -10, -11) if low else (-4, -6, -8, -10, -12)):
    e = n = 0
    for s in seeds:
        a, b, _ = run(['--snr', str(snr), '--seed', str(s)]); e += a; n += b
    print('snr %+3d  CER %5.1f %%' % (snr, 100 * e / n))
if low: sys.exit(0)
for name, args in (('swap -6', ['--swap', '--snr', '-6']), ('tune-in -3', ['--cut', '4', '--snr', '-3']),
                   ('ppm 300 -6', ['--ppm', '300', '--snr', '-6']), ('offset +40 -6', ['--offset', '40', '--snr', '-6']),
                   ('offset -40 -6', ['--offset', '-40', '--snr', '-6']), ('3 msgs -6', ['--repeat', '3', '--snr', '-6'])):
    tr = T * 3 if '3 msgs' in name else (T[T.index('SPEC'):] if 'tune' in name else T)
    a, b, t = run(args, truth=tr); print('%-14s CER %5.1f %%  %s' % (name, 100 * a / b, repr(t[-40:])))
a, b, t = run(['--rev', '--snr', '-6'], rev=1); print('%-14s CER %5.1f %%' % ('rev -6', 100 * a / b))
a, b, t = run(['--rev', '--snr', '0'], rev=0, truth=''); print('%-14s chars %d' % ('rev, NORM', len(norm(t))))
for s in (5, 6) if not quick else (5,):
    for rev in (0, 1):
        a, b, t = run(['--noise-only', '600', '--seed', str(s)], rev=rev, truth='')
        print('noise 600 s seed %d rev %d: %d chars %r' % (s, rev, len(norm(t)), t[:40]))
