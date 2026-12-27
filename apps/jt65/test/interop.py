#!/usr/bin/env python3
"""interop.py - JT65 / JT9 interoperability check against WSJT-X's programs used as black boxes (data only).

  TX: the own modulator (jt65sim_rx gen) writes minutes; the jt9 decoder of the Debian wsjtx 2.6.1 package must
      decode them (12 kHz, resampled with ffmpeg).
  RX: jt65sim (WSJT-X's JT65 simulator) writes minutes with noise at given SNRs; the own receiver (jt65sim_rx wav)
      must decode them (resampled to 8 kHz, the capture layout: 1 s before the minute).
  interop.py BUILD_DIR   (BUILD_DIR holds jt65sim_rx; work files go to BUILD_DIR/interop)
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""
import os, subprocess, sys, glob, re

B = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else '/tmp/jt65_test')
W = os.path.join(B, 'interop'); os.makedirs(W, exist_ok=True)
RX = os.path.join(B, 'jt65sim_rx')
fails = 0

def sh(cmd, cwd=W):
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True).stdout

def to12k_from_capture(src, dst):     # drop the second before the minute, 8 kHz -> 12 kHz
    sh(['ffmpeg', '-y', '-loglevel', 'error', '-ss', '1', '-i', src, '-ar', '12000', '-ac', '1', '-sample_fmt', 's16', dst])

def to8k_capture(src, dst):           # 12 kHz minute -> 8 kHz, 1 s of silence in front (capture from second 59)
    sh(['ffmpeg', '-y', '-loglevel', 'error', '-i', src, '-af', 'adelay=1000,apad=pad_dur=1', '-ar', '8000', '-ac', '1',
        '-sample_fmt', 's16', dst])

# TX: own modulator -> WSJT-X jt9
for mode, flag, sub, msg, hz in [('jt65', '-6', 0, 'CQ K1ABC FN42', 1200), ('jt65', '-6', 1, 'K1ABC W9XYZ R-09', 900),
                                 ('jt9', '-9', 0, 'W9XYZ K1ABC -11', 1500), ('jt9', '-9', 0, 'TNX BOB 73 GL', 1300)]:
    cap = os.path.join(W, 'own_%s.wav' % mode); m12 = os.path.join(W, '000000_0001.wav')
    sh([RX, 'gen', mode, str(sub), msg, str(hz), '-15', cap])
    to12k_from_capture(cap, m12)
    args = ['jt9', flag, '-b', 'ABC'[sub] if mode == 'jt65' else 'A', '-f', str(hz), '-F', '100', '-d', '3', m12]
    if mode == 'jt9': args[1:1] = ['-S', '200', '-H', '3000']
    out = sh(args)
    ok = msg in out
    fails += not ok
    print('TX %-5s %-18s -> WSJT-X jt9: %s' % (mode + 'ABC'[sub], msg, 'decoded' if ok else 'NOT decoded\n' + out))

# RX: WSJT-X jt65sim -> own receiver and WSJT-X's jt9 on the same files (decode rate per SNR)
N = int(os.environ.get('NFILES', '20'))
MSG = 'N0ABC N0XYZ EM12'   # not K1ABC W9XYZ: jt9 defaults to those calls and decodes them with a-priori help
for snr in [float(x) for x in os.environ.get('SNRS', '-26 -25 -24 -23 -22').split()]:
    for f in glob.glob(os.path.join(W, '0000*.wav')): os.remove(f)
    sh(['jt65sim', '-m', 'A', '-n', '1', '-s', ('\\%.1f' if snr < 0 else '%.1f') % snr, '-f', str(N), '-M', MSG, '-D', os.environ.get('DRIFT', '0')])
    own = ref = 0
    for src in sorted(glob.glob(os.path.join(W, '0000*.wav'))):
        dst = os.path.join(W, 'sim8k.wav'); to8k_capture(src, dst)
        own += MSG in sh([RX, 'wav', 'jt65', '0', dst])
        ref += MSG in sh(['jt9', '-6', '-b', 'A', '-d', '3', src])
    print('RX jt65sim JT65A %5.1f dB: own %2d / %d, WSJT-X jt9 %2d / %d' % (snr, own, N, ref, N))
    if snr >= -22 and own < N * 0.9: fails += 1
print('interop: %s' % ('all passed' if not fails else '%d FAILED' % fails))
sys.exit(1 if fails else 0)
