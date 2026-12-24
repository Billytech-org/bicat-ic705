#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""A DTMF test signal for DTMF.APP (emulator RX audio and the golden host run): 8 kHz 16-bit mono WAV, a CW station ID
of the test call N0TEST (20 WPM, 700 Hz) and then DTMF sequences (ITU-T Q.23 tones, 70 ms tone / 70 ms gap), each
followed by silence, in light noise.   mkdtmfwav.py OUT.wav [SEQ[@GAP_S] ...]
Default: "*471121#@7 *000021#@2 *000121#@2 *000221#@2 *471121#@3": a command, three wrong PINs (the lock), the right
PIN while locked. PIN 4711 is a test value."""
import math, random, struct, sys, wave

FS = 8000
ROW, COL = (697, 770, 852, 941), (1209, 1336, 1477, 1633)
KEYS = ('123A', '456B', '789C', '*0#D')
MORSE = {'N': '-.', '0': '-----', 'T': '-', 'E': '.', 'S': '...', 'D': '-..', ' ': ' '}


def tone(out, f1, f2, ms, a):
    for i in range(int(ms * FS / 1000)):
        t = (len(out)) / FS
        out.append(a * (math.sin(2 * math.pi * f1 * t) + (math.sin(2 * math.pi * f2 * t) if f2 else 0)))


def silence(out, s): out.extend([0.0] * int(s * FS))


def cw(out, text, wpm=20, f=700):
    dot = 1.2 / wpm
    for ch in text:
        if ch == ' ': silence(out, 4 * dot); continue
        for el in MORSE[ch]:
            tone(out, f, 0, (dot if el == '.' else 3 * dot) * 1000, 0.25); silence(out, dot)
        silence(out, 2 * dot)


def main(argv):
    path = argv[0]
    seqs = argv[1:] or ['*471121#@7', '*000021#@2', '*000121#@2', '*000221#@2', '*471121#@3']
    out = []; silence(out, 0.5); cw(out, 'DE N0TEST'); silence(out, 1.0)
    for s in seqs:
        keys, _, gap = s.partition('@')
        for k in keys:
            r = next(i for i, row in enumerate(KEYS) if k in row); c = KEYS[r].index(k)
            tone(out, ROW[r], COL[c], 70, 0.25); silence(out, 0.07)
        silence(out, float(gap or 2))
    rnd = random.Random(1)
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(FS)
        w.writeframes(b''.join(struct.pack('<h', max(-32768, min(32767, int(32767 * (v + 0.01 * rnd.gauss(0, 1)))))) for v in out))
    print(f'{path}: {len(out) / FS:.1f} s, sequences {" ".join(seqs)}')


if __name__ == '__main__':
    main(sys.argv[1:]) if sys.argv[1:] else sys.exit(__doc__)
