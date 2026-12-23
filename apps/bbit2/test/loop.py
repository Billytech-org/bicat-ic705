#!/usr/bin/env python3
"""B-BIT 2 loop-back test for the speeds the golden data does not cover, and a long noise run (false decodes).
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

  loop.py [--modes DOMEX4,THOR11,...] [--snr 0,-6,-10] [--noise 180]
Our own transmitter (bb_host wav) -> 1 s noise + signal (offset +7 Hz) + 1.5 s noise at the given SNR (power in
2500 Hz, the golden README's definition) -> our receiver; prints the character error rate per mode and SNR.
--noise N: N seconds of noise (+ two carriers) through every receiver; prints how many characters came out."""
import argparse, os, random, struct, subprocess, sys, tempfile, wave, math
HERE = os.path.dirname(os.path.abspath(__file__))
MODES = ['DOMEX4', 'DOMEX5', 'DOMEX8', 'DOMEX11', 'DOMEX16', 'DOMEX22', 'THOR4', 'THOR5', 'THOR8', 'THOR11', 'THOR16',
         'THOR22', 'MFSK16', 'MFSK32', 'OLIVIA-8-250', 'OLIVIA-16-500', 'OLIVIA-32-1000', 'OLIVIA-8-500', 'OLIVIA-4-250',
         'CONTESTIA-8-250', 'CONTESTIA-16-500', 'CONTESTIA-32-1000', 'CONTESTIA-8-500', 'CONTESTIA-4-250']
TEXT = 'CQ CQ de N0CALL pse k\nThe quick brown fox 0123456789 /?.\n'

def lev(a, b):
    prev = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        cur = [i]
        for j, cb in enumerate(b, 1): cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb)))
        prev = cur
    return prev[-1]
def norm(s, up):
    t = ' '.join(''.join(c if ' ' <= c <= '~' else ' ' for c in s.replace('\r', '')).split())
    return t.upper() if up else t
def rd(p):
    w = wave.open(p); return list(struct.unpack('<%dh' % w.getnframes(), w.readframes(w.getnframes())))
def wr(p, x):
    w = wave.open(p, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(8000)
    w.writeframes(struct.pack('<%dh' % len(x), *[max(-32767, min(32767, int(v))) for v in x])); w.close()

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--modes', default=','.join(MODES)); ap.add_argument('--snr', default='0,-6,-10')
    ap.add_argument('--noise', type=int, default=0); ap.add_argument('--off', type=float, default=7.0)
    a = ap.parse_args(); tmp = tempfile.mkdtemp(prefix='bb2loop_'); exe = os.path.join(tmp, 'bb_host')
    subprocess.check_call(['gcc', '-O2', '-o', exe, os.path.join(HERE, 'bb_host.c')])
    rnd = random.Random(4711); sigma = 1000.0
    if a.noise:
        n = a.noise * 8000
        x = [rnd.gauss(0, sigma) + 300 * math.sin(2 * math.pi * 1000 * i / 8000) + 300 * math.sin(2 * math.pi * 1500 * i / 8000) for i in range(n)]
        p = os.path.join(tmp, 'noise.wav'); wr(p, x)
        jobs = ''.join('n%d %s 1500 170 0 20 %s\n' % (k, m, p) for k, m in enumerate(a.modes.split(',')))
        out = subprocess.run([exe, 'rx'], input=jobs, capture_output=True, text=True).stdout.splitlines()
        import json
        for m, l in zip(a.modes.split(','), out):
            t = json.loads(l)['text']; print('%-18s %3d s noise: %3d characters %r' % (m, a.noise, len(norm(t, False)), t[:40]))
        return
    for m in a.modes.split(','):
        p = os.path.join(tmp, 'tx.wav')
        subprocess.run([exe, 'wav', m, str(1500 + a.off), '170', '20', TEXT.replace('\n', '\\n'), p], check=True, capture_output=True)
        s = rd(p); ps = sum(v * v for v in s) / len(s)
        row = []
        for snr in [float(v) for v in a.snr.split(',')]:
            g = math.sqrt(sigma * sigma * 2500.0 / 4000.0 * 10 ** (snr / 10) / ps)   # noise in 2500 Hz of the 4000 Hz band
            x = [rnd.gauss(0, sigma) for _ in range(8000)] + [g * v + rnd.gauss(0, sigma) for v in s] + [rnd.gauss(0, sigma) for _ in range(12000)]
            q = os.path.join(tmp, 'rx.wav'); wr(q, x)
            out = subprocess.run([exe, 'rx'], input='x %s 1500 170 0 20 %s\n' % (m, q), capture_output=True, text=True).stdout
            import json
            t = json.loads(out)['text']; up = m.startswith('CONTESTIA')
            e = lev(norm(TEXT, up), norm(t, up)); row.append('%+g dB %5.1f%%' % (snr, 100.0 * e / len(norm(TEXT, up))))
        print('%-18s %s' % (m, '   '.join(row)))

if __name__ == '__main__':
    main()
