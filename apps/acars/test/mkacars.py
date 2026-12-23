#!/usr/bin/env python3
"""mkacars.py - own ARINC 618 VHF ACARS frame generator for the acars_rx.h golden vectors.

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
Written from the public descriptions listed in docs/rewrite/acars.md (no third-party code):
  block   pre-key (16 x 0xFF) '+' '*' SYN SYN SOH | mode, address(7), ack, label(2), block id, STX, text, ETX|ETB |
          BCS (CRC-16 0x1021 reflected, init 0, over mode..ETX with parity, low byte first) | DEL
  chars   7-bit ASCII + odd parity, LSB first (pre-key and BCS without parity)
  signal  NRZI: a bit equal to the previous one = one cycle of 2400 Hz, a changed bit = half a cycle of 1200 Hz,
          phase-continuous (MSK, 2400 bps); then what an AM receiver hands the app: audio + receiver noise through
          an audio passband (300-3400 Hz), optional high-frequency tilt.
Messages are made up: registrations .N0xxxx (no real N-number starts with 0), flights ZZ0nnn, test texts.

  mkacars.py sweep OUT_DIR [--frames N] [--seed S]     Eb/N0 sweep 0..14 dB, random offsets per frame
  mkacars.py offsets OUT_DIR [--frames N]              fixed 10 dB: tone offset and clock offset sweeps
  mkacars.py noise OUT.wav --sec S                     receiver noise only (false-decode test)
  mkacars.py emu OUT.wav                               a short clean set for the emulator (loops well)
Each WAV gets a .truth.jsonl (one frame per line: start sample, fields, text).
SNR is Eb/N0 = signal power / noise power in 2400 Hz (both measured before the receiver's audio response:
the 300-3400 Hz passband and an optional tilt that shapes signal and noise alike).
sweep: per frame random clock offset +-300 ppm and start phase; files ebn0_NN (flat) and tilt3_ebn0_NN (3 dB tilt).
"""
import json, os, sys, wave
import numpy as np

FS = 24000
SOH, STX, ETX, ETB, SYN, DEL, NAK = 0x01, 0x02, 0x03, 0x17, 0x16, 0x7F, 0x15


def par(c):                                   # odd parity in bit 7
    c &= 0x7F
    return c | (0x80 if bin(c).count('1') % 2 == 0 else 0)


def crc16(data):
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0x8408 if c & 1 else c >> 1
    return c


def block(mode, addr, ack, label, blk, text, end=ETX):
    addr = addr.rjust(7, '.')[:7]
    body = [ord(mode)] + [ord(c) for c in addr] + [ack if isinstance(ack, int) else ord(ack)] + \
           [ord(c) if c != 'd' or label[0] != '_' else DEL for c in label] + [ord(blk)]
    body += [STX] + [ord(c) for c in text] + [end] if text else [ETX]
    body = [par(b) for b in body]
    c = crc16(body)
    return [0xFF] * 16 + [par(0x2B), par(0x2A), par(SYN), par(SYN), par(SOH)] + body + [c & 0xFF, c >> 8, par(DEL)]


def bits_of(chars):
    return [(b >> i) & 1 for b in chars for i in range(8)]


def msk(bits, fs=FS, ppm=0.0, df=0.0, t0=0.0):
    """phase-continuous MSK audio: same bit -> 2400 Hz full cycle, changed bit -> 1200 Hz half cycle.
    ppm scales the modem clock (bit rate and tones together); df shifts both tones; t0 = start delay (s)."""
    rb = 2400.0 * (1 + ppm * 1e-6)
    f_hi, f_lo = 2400.0 * (1 + ppm * 1e-6) + df, 1200.0 * (1 + ppm * 1e-6) + df
    n = int((len(bits) / rb + t0) * fs) + 2
    t = np.arange(n) / fs - t0
    k = np.floor(t * rb).astype(int)
    prev = np.concatenate([[1], bits[:-1]])
    same = (np.array(bits) == prev)
    freq = np.where(same, f_hi, f_lo)
    ok = (k >= 0) & (k < len(bits))
    f = np.where(ok, freq[np.clip(k, 0, len(bits) - 1)], 0.0)
    ph = 2 * np.pi * np.cumsum(f) / fs
    return np.where(ok, np.cos(ph), 0.0)


def bandpass(x, fs=FS, lo=300.0, hi=3400.0, taps=129):
    n = np.arange(taps) - (taps - 1) / 2
    h = (2 * hi / fs) * np.sinc(2 * hi / fs * n) - (2 * lo / fs) * np.sinc(2 * lo / fs * n)
    h *= np.hamming(taps)
    return np.convolve(x, h, 'same')


def tilt(x, fs, db):                          # first-order low-pass whose loss at 2400 Hz is db more than at 1200 Hz
    if db <= 0:
        return x
    r2 = 10 ** (-db / 10)                     # (1 + u^2) / (1 + 4 u^2) = r2, u = 1200 / fc; needs db < 6.02
    fc = 1200.0 / np.sqrt((1 - r2) / (4 * r2 - 1))
    a = np.exp(-2 * np.pi * fc / fs)
    h = (1 - a) * a ** np.arange(int(np.ceil(np.log(1e-4) / np.log(a))) + 1)   # first-order IIR, truncated at -80 dB
    return np.convolve(x, h)[:len(x)]


# ------------------------------------------------------------------ made-up but realistic messages
STNS = ['KORD', 'KLAX', 'KATL', 'KDFW', 'KJFK', 'KSEA', 'KDEN', 'KBNA', 'KMEM', 'KSFO', 'KIAH', 'KBOS']


def adsc_hex(rng, lat, lon, alt):
    """ADS-C basic report (tag 7) in the bit layout acars_rx.h assumes (unverified, see docs/rewrite/acars.md)."""
    la = int(round(lat / (180.0 / 2 ** 20))) & 0x1FFFFF
    lo = int(round(lon / (180.0 / 2 ** 20))) & 0x1FFFFF
    al = int(round(alt / 4)) & 0xFFFF
    ts = int(rng.integers(0, 28800)) & 0x7FFF
    fom = int(rng.integers(0, 32))
    v = (((((la << 21 | lo) << 16 | al) << 15 | ts) << 5 | fom) << 2)       # 80 bits
    b = [7] + [(v >> (8 * (9 - i))) & 0xFF for i in range(10)]
    c = crc16(b)
    return ''.join('%02X' % x for x in b + [c & 0xFF, c >> 8])


def dm(d):                                    # 41.5 -> "41300" (deg + minutes with tenths)
    a = abs(d); g = int(a); m = int(round((a - g) * 600))
    if m == 600:
        g += 1; m = 0
    return g, m


def pos_txt(lat, lon):
    g, m = dm(lat); h, n = dm(lon)
    return 'POS%s%02d%03d%s%03d%03d' % ('N' if lat >= 0 else 'S', g, m, 'E' if lon >= 0 else 'W', h, n)


def message(rng, i, kind=None):
    """one random block: dict(mode, addr, ack, label, blk, text, end, truth extras)"""
    reg = 'N0%s' % ''.join(rng.choice(list('ABCDEFGHJKLMNPRSTUVXYZ0123456789'), 4))
    flt = 'ZZ%04d' % rng.integers(1, 9999)
    msn = '%s%02d%s' % (rng.choice(list('MDL')), rng.integers(0, 99), rng.choice(list('ABCDEFG')))
    hh, mm = int(rng.integers(0, 24)), int(rng.integers(0, 60))
    org, dst = rng.choice(STNS, 2, replace=False)
    lat, lon = float(rng.uniform(33.0, 38.0)), float(rng.uniform(-91.0, -84.0))
    alt = int(rng.integers(20, 410)) * 100
    kind = int(rng.integers(0, 12)) if kind is None else kind
    blk = str(rng.integers(0, 10)); ack = NAK; label = 'H1'; text = ''; up = False; end = ETX
    if kind == 0:
        label, text = 'Q0', msn + flt
    elif kind == 1:
        label = str(rng.choice(['QA', 'QB', 'QC', 'QD']))
        kw = {'QA': 'OUT', 'QB': 'OFF', 'QC': 'ON', 'QD': 'IN'}[label]
        text = msn + flt + '%s/%s %s %02d%02d FOB %04d' % (org, dst, kw, hh, mm, rng.integers(50, 300))
    elif kind == 2:
        label = 'H1'
        text = msn + flt + '#M1B' + pos_txt(lat, lon) + ',TEST1,%02d%02d00,%d,TEST2,%02d%02d00,TEST3,M%d,%05d' % (
            hh, mm, alt // 100, hh, (mm + 7) % 60, rng.integers(10, 60), rng.integers(0, 99999))
    elif kind == 3:
        label = 'H1'
        text = msn + flt + '#CFB/%02d%02d//%d//0//TEST-1\r\nVHF-3//%02dDEC//%02d%02d//52//158//VHF3\r\nDU-6 TEST REPORT..' % (
            hh, mm, rng.integers(10, 40), rng.integers(1, 28), hh, mm)
    elif kind == 4:
        label = '5Z'
        text = msn + flt + '/WB %s %s CREW TEST %d' % (org, dst, rng.integers(100, 999))
    elif kind == 5:
        label = 'B6'
        text = '/%sXXXX.ADS.%s' % (org[1:], ('.' + reg).rjust(7, '.')[-7:]) + adsc_hex(rng, lat, lon, alt)
    elif kind == 6:
        label = 'B9'
        text = msn + flt + '/%s.TI2/024%sA%04X' % (dst, dst, rng.integers(0, 65535))
    elif kind == 7:
        label, text = '_d', ''
    elif kind == 8:                            # uplink: block id letter, ack = a block id of the aircraft
        up = True; label = str(rng.choice(['C1', 'H1', '5Z', 'RA'])); blk = str(rng.choice(list('ABCDEFGHIJKLMNOPQRSTUVWXYZ')))
        ack = str(rng.integers(0, 10)) if rng.random() < .5 else NAK
        text = 'TEST UPLINK %s %s GATE B%d WX %s 1%02d/%02d KT' % (flt, dst, rng.integers(1, 40), dst, rng.integers(0, 99), rng.integers(5, 30))
    elif kind == 9:                            # long text, sometimes ETB (first of several blocks)
        words = ['TEST', 'WIND', 'FUEL', 'GATE', 'ROUTE', 'CHECK', 'DATA', 'BLOCK', 'CREW', 'NOTE']
        t = ' '.join(rng.choice(words, 60))
        text = (msn + flt + t)[:int(rng.integers(120, 221))]
        end = ETB if rng.random() < .5 else ETX
        label = '80'
    elif kind == 10:
        label = str(rng.choice(['10', '15', '16', '20', 'H1']))
        text = msn + flt + pos_txt(lat, lon) + ',%d,%02d%02d' % (alt // 100, hh, mm)
    else:
        label = 'SQ'; up = True; blk = 'A'; ack = NAK
        text = '02XS%s%s' % (org[1:], org)
    mode = '2'
    addr = '.' + reg if not up or label != 'SQ' else ''
    return dict(mode=mode, addr=addr, ack=ack, label=label, blk=blk, text=text, end=end, lat=lat, lon=lon)


def truth_text(m):
    return m['text']


def write_wav(path, x, fs=FS):
    y = np.clip(np.round(x * 32767), -32768, 32767).astype('<i2')
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(fs); w.writeframes(y.tobytes())


def render(path, msgs, rng, ebn0, ppm=None, df=None, tilt_db=None, fs=FS, gap=(0.25, 0.9), lead=0.5):
    """frames back to back with gaps; per-frame offsets drawn when None"""
    sig = [np.zeros(int(lead * fs))]; truth = []; pos = len(sig[0])
    for m in msgs:
        ch = block(m['mode'], m['addr'], m['ack'], m['label'], m['blk'], m['text'], m['end'])
        p = float(rng.uniform(-300, 300)) if ppm is None else ppm
        f = 0.0 if df is None else df
        t0 = float(rng.uniform(0, 1 / 2400.0))
        a = 10 ** (float(rng.uniform(-20, -8)) / 20)          # level (dBFS of the tone peak)
        x = msk(bits_of(ch), fs, p, f, t0) * a
        td = tilt_db or 0.0
        truth.append(dict(start=pos, n=len(x), ebn0=ebn0, ppm=round(p, 1), df=f, tilt=round(td, 2), amp=a,
                          mode=m['mode'], addr=m['addr'].lstrip('.'), label=m['label'], blk=m['blk'],
                          text=m['text'], more=int(m['end'] == ETB)))
        sig.append(x); pos += len(x)
        g = np.zeros(int(float(rng.uniform(*gap)) * fs)); sig.append(g); pos += len(g)
    s = np.concatenate(sig)
    # noise: Eb/N0 per frame -> one noise density for the file, from the mean signal power (all frames same SNR)
    pw = np.mean([t['amp'] ** 2 / 2 for t in truth])             # tone power a^2 / 2
    n0 = pw / 2400.0 / (10 ** (ebn0 / 10))                       # W/Hz
    sigma = np.sqrt(n0 * fs / 2)                                 # real white noise over 0..fs/2
    # per-frame level differs, so scale each frame to the file's mean power: simpler to set every frame's level equal
    s = s + rng.normal(0, sigma, len(s))
    s = bandpass(tilt(s, fs, tilt_db or 0.0), fs)         # the receiver's audio response shapes signal and noise alike
    write_wav(path, s, fs)
    with open(path[:-4] + '.truth.jsonl', 'w') as f:
        for t in truth:
            t.pop('amp')
            f.write(json.dumps(t) + '\n')


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__); sys.exit(2)
    def opt(k, d):
        if k in a:
            i = a.index(k); v = a[i + 1]; del a[i:i + 2]; return type(d)(v)
        return d
    nfr = opt('--frames', 200); seed = opt('--seed', 1); sec = opt('--sec', 600.0)
    cmd, out = a[0], a[1]
    rng = np.random.default_rng(seed)
    if cmd == 'sweep':
        os.makedirs(out, exist_ok=True)
        for snr in range(0, 15):
            msgs = [message(rng, i) for i in range(nfr)]
            # same level for every frame of a file (the file's Eb/N0 is exact); level differs between files
            r2 = np.random.default_rng(seed * 100 + snr)
            render(os.path.join(out, 'ebn0_%02d.wav' % snr), msgs, _fixed_level(r2), snr)
            msgs = [message(rng, i) for i in range(nfr)]
            render(os.path.join(out, 'tilt3_ebn0_%02d.wav' % snr), msgs, _fixed_level(r2), snr, tilt_db=3.0)
            print('ebn0_%02d.wav' % snr)
    elif cmd == 'offsets':
        os.makedirs(out, exist_ok=True)
        for df in (-100, -50, -25, 25, 50, 100):
            msgs = [message(rng, i) for i in range(nfr)]
            render(os.path.join(out, 'df_%+04d.wav' % df), msgs, _fixed_level(rng), 10, ppm=0.0, df=float(df), tilt_db=0)
        for ppm in (-2000, -1000, -500, 500, 1000, 2000):
            msgs = [message(rng, i) for i in range(nfr)]
            render(os.path.join(out, 'ppm_%+05d.wav' % ppm), msgs, _fixed_level(rng), 10, ppm=float(ppm), tilt_db=0)
        for td in (0, 2, 3, 4):
            msgs = [message(rng, i) for i in range(nfr)]
            render(os.path.join(out, 'tilt_%02d.wav' % td), msgs, _fixed_level(rng), 10, tilt_db=float(td))
    elif cmd == 'noise':
        n = rng.normal(0, 0.05, int(sec * FS))
        write_wav(out, bandpass(n), FS)
        open(out[:-4] + '.truth.jsonl', 'w').close()
    elif cmd == 'emu':
        msgs = [message(rng, k, kind=k) for k in range(12)]       # every kind once
        render(out, msgs, _fixed_level(rng), 20, ppm=0.0, tilt_db=2.0, gap=(1.0, 1.5), lead=1.0)
    else:
        print(__doc__); sys.exit(2)


class _fixed_level:
    """rng wrapper: frame level fixed at -12 dBFS (so a file's Eb/N0 holds for every frame), other draws random"""
    def __init__(self, rng):
        self.r = rng

    def uniform(self, lo, hi=None):
        if (lo, hi) == (-20, -8):
            return -12.0
        return self.r.uniform(lo, hi)

    def __getattr__(self, k):
        return getattr(self.r, k)


if __name__ == '__main__':
    main()
