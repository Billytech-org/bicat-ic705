#!/usr/bin/env python3
"""Own SITOR-B (NAVTEX) test signal generator, written from ITU-R M.476-5 Annex 1 s.2 (Tables 1, 2) and s.3.2,
ITU-R M.625-4 s.4 (DX / RX 5 slots apart, phasing: phasing signal 2 (RQ) in DX, phasing signal 1 (alpha) in RX,
CR LF before traffic, end: idle alpha).  8 kHz s16 mono WAV.
  mknvx.py out.wav [--text T] [--snr DB] [--offset HZ] [--ppm P] [--swap] [--cut S] [--repeat N] [--seed S]
           [--noise-only SECONDS] [--rev]
 --swap: phasing the other way round (alpha in DX); --cut S: start the file S seconds into the transmission;
 --repeat N: N messages with phasing breaks between them.
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander"""
import argparse, math, random, struct, wave
TAB = ["BBBYYYB", "YBYYBBB", "BYBBBYY", "BBYYBYB", "YBBYBYB", "BBYBBYY", "BYBYBBY", "BYYBYBB", "BYBBYYB", "BBBYBYY",
       "YBBBBYY", "BYBYYBB", "BYYBBBY", "BYYBBYB", "BYYYBBB", "BYBBYBY", "YBBBYBY", "BYBYBYB", "BBYBYYB", "YYBYBBB",
       "YBBBYYB", "YYBBBBY", "BBBYYBY", "YBYBBBY", "BBYBYBY", "BBYYYBB"]
CR, LF, LTRS, FIGS, SP = "YYYBBBB", "YYBBYBB", "YBYBBYB", "YBBYBBY", "YYBBBYB"
ALPHA, BETA, RQ = "BBBBYYY", "BBYYBBY", "YBBYYBB"
FIG = "-?:\0003\000\000\0008\000().,9014'57=2/6+"
def encode(text):
    out, figs = [CR, LF, LTRS], False
    for ch in text.upper():
        if ch == '\n': out += [CR, LF]; continue
        if ch == ' ': out.append(SP); continue
        if 'A' <= ch <= 'Z':
            if figs: out.append(LTRS); figs = False
            out.append(TAB[ord(ch) - 65]); continue
        i = FIG.find(ch)
        if i < 0 or ch == '\0': continue
        if not figs: out.append(FIGS); figs = True
        out.append(TAB[i])
    return out
def stream(msgs, swap, nphase=16):
    """slot list: DX of signal k at slot 2k, RX at 2k + 5"""
    sigs = []                             # (dx, rx-of-the-signal) per DX position; phasing handled separately
    slots = {}
    k = 0
    def put_phasing(n):
        nonlocal k
        for _ in range(n):
            slots[2 * k] = ALPHA if swap else RQ
            slots.setdefault(2 * k + 5, None)
            slots[('ph', 2 * k + 1)] = RQ if swap else ALPHA
            k += 1
    def put(sig):
        nonlocal k
        slots[2 * k] = sig; slots[2 * k + 5] = sig; k += 1
    for i, m in enumerate(msgs):
        put_phasing(nphase if i == 0 else 6)
        for s in encode(m): put(s)
    for _ in range(30): put(ALPHA)                       # >= 2 s of idle alpha (M.625 s.4.6.7.1)
    n = 2 * k + 6; out = []
    for t in range(n):
        s = slots.get(t)
        if s is None: s = slots.get(('ph', t), ALPHA)
        out.append(s)
    return out
def main():
    ap = argparse.ArgumentParser(); ap.add_argument('out')
    ap.add_argument('--text', default='ZCZC SA42\nSPEC TEST 1/26 RANGE 52-10.5N 004-21.3E (2026). OK?\nNNNN\n')
    ap.add_argument('--snr', type=float, default=None); ap.add_argument('--offset', type=float, default=0)
    ap.add_argument('--ppm', type=float, default=0); ap.add_argument('--swap', action='store_true')
    ap.add_argument('--cut', type=float, default=0); ap.add_argument('--repeat', type=int, default=1)
    ap.add_argument('--seed', type=int, default=1); ap.add_argument('--noise-only', type=float, default=0)
    ap.add_argument('--rev', action='store_true')
    a = ap.parse_args(); fs = 8000; rnd = random.Random(a.seed)
    if a.noise_only: x = [0.0] * int(a.noise_only * fs); amp = 0
    else:
        bits = ''.join(stream([a.text] * a.repeat, a.swap))
        T = 0.01 * (1 + a.ppm * 1e-6); x = [0.0] * fs; ph = 0.0; amp = 0.3; n = int(len(bits) * T * fs)
        for i in range(n):
            b = bits[min(int(i / fs / T), len(bits) - 1)]
            f = 1000 + a.offset + (85 if (b == 'B') != a.rev else -85)
            ph += 2 * math.pi * f / fs; x.append(amp * math.sin(ph))
        x = x[int(a.cut * fs):] + [0.0] * fs
    if a.snr is not None or a.noise_only:
        snr = a.snr if a.snr is not None else 0
        # SNR in 2500 Hz: noise power in 2500 Hz = signal power / 10^(snr/10); white noise over 4000 Hz
        ps = amp * amp / 2 if amp else 0.045
        sig = math.sqrt(ps / 10 ** (snr / 10) * 4000 / 2500)
        x = [v + rnd.gauss(0, sig) for v in x]
    with wave.open(a.out, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(fs)
        w.writeframes(b''.join(struct.pack('<h', max(-32767, min(32767, int(v * 32767)))) for v in x))
main()
