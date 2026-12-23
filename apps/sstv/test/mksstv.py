#!/usr/bin/env python3
"""SSTV test signals (16-bit mono WAV), phase-continuous, written from the published mode tables, not from our C code:
JL Barber N7CXI, "Proposal for SSTV mode specifications" (Dayton SSTV forum, 2000): VIS, Martin M1/M2, Scottie
S1/S2/DX, Robot 36/72, Wraase SC2-180, Pasokon P3/P5/P7, PD 50-290, appendix B colour; M. Bruchanov OK2MNM, "Image
Communication on Short Waves" (sstv-handbook.com): Martin M3/M4, Scottie S3/S4 (tables 4.4/4.5), Robot 12/24 colour
(table 4.3), Robot B/W 8/12/24 and AVT 90 (chapter 5, table 4.6, section 4.2.5).
NOTE: the same person wrote this and the C encoder from the same tables, so it is not an independent reference; the
independent one is the `sstv` package (apps/sstv/test/xref.py).

  mksstv.py MODE out.wav [--snr DB] [--offset HZ] [--rate 8000] [--clock PPM] [--pre S] [--fade S,LEN] [--pic bars|smooth]
also writes out.ppm: the picture as an ideal receiver shows it (pixels / lines doubled where the mode says so).
  mksstv.py --list       the modes"""
import sys, wave, argparse
import numpy as np

# name: (vis, kind, order, w, h, xd, yd, sync, porch, scan, sep, p2)       times in ms
MODES = {
    'M1':   (44, 'martin', 'GBR', 320, 256, 1, 1, 4.862, 0.572, 146.432, 0.572, 0),
    'M2':   (40, 'martin', 'GBR', 320, 256, 1, 1, 4.862, 0.572, 73.216, 0.572, 0),
    'M3':   (36, 'martin', 'GBR', 320, 128, 1, 2, 4.862, 0.572, 146.432, 0.572, 0),
    'M4':   (32, 'martin', 'GBR', 320, 128, 1, 2, 4.862, 0.572, 73.216, 0.572, 0),
    'S1':   (60, 'scottie', 'GBR', 320, 256, 1, 1, 9.0, 1.5, 138.240, 1.5, 0),
    'S2':   (56, 'scottie', 'GBR', 320, 256, 1, 1, 9.0, 1.5, 88.064, 1.5, 0),
    'S3':   (52, 'scottie', 'GBR', 320, 128, 1, 2, 9.0, 1.5, 138.240, 1.5, 0),
    'S4':   (48, 'scottie', 'GBR', 320, 128, 1, 2, 9.0, 1.5, 88.064, 1.5, 0),
    'SDX':  (76, 'scottie', 'GBR', 320, 256, 1, 1, 9.0, 1.5, 345.6, 1.5, 0),
    'R12':  (0, 'robot36', '', 160, 120, 2, 2, 7.0, 0.0, 60.0, 3.0, 0),
    'R24':  (4, 'robot72', '', 320, 120, 1, 2, 9.0, 3.0, 88.0, 4.5, 1.5),
    'R36':  (8, 'robot36', '', 320, 240, 1, 1, 9.0, 3.0, 88.0, 4.5, 1.5),
    'R72':  (12, 'robot72', '', 320, 240, 1, 1, 9.0, 3.0, 138.0, 4.5, 1.5),
    'BW8':  (2, 'bw', '', 160, 120, 2, 2, 7.0, 0.0, 60.0, 0, 0),
    'BW12': (6, 'bw', '', 320, 120, 1, 2, 7.0, 0.0, 93.0, 0, 0),
    'BW24': (10, 'bw', '', 320, 240, 1, 1, 7.0, 0.0, 93.0, 0, 0),
    'PD50': (93, 'pd', '', 320, 256, 1, 1, 20.0, 2.08, 91.520, 0, 0),
    'PD90': (99, 'pd', '', 320, 256, 1, 1, 20.0, 2.08, 170.240, 0, 0),
    'PD120': (95, 'pd', '', 640, 496, 1, 1, 20.0, 2.08, 121.600, 0, 0),
    'PD160': (98, 'pd', '', 512, 400, 1, 1, 20.0, 2.08, 195.584, 0, 0),
    'PD180': (96, 'pd', '', 640, 496, 1, 1, 20.0, 2.08, 183.040, 0, 0),
    'PD240': (97, 'pd', '', 640, 496, 1, 1, 20.0, 2.08, 244.480, 0, 0),
    'PD290': (94, 'pd', '', 800, 616, 1, 1, 20.0, 2.08, 228.800, 0, 0),
    'SC2180': (55, 'martin', 'RGB', 320, 256, 1, 1, 5.5225, 0.5, 235.0, 0, 0),
    'P3':   (113, 'martin', 'RGB', 640, 496, 1, 1, 25 / 4.8, 5 / 4.8, 640 / 4.8, 5 / 4.8, 0),
    'P5':   (114, 'martin', 'RGB', 640, 496, 1, 1, 37.5 / 4.8, 7.5 / 4.8, 960 / 4.8, 7.5 / 4.8, 0),
    'P7':   (115, 'martin', 'RGB', 640, 496, 1, 1, 50 / 4.8, 10 / 4.8, 1280 / 4.8, 10 / 4.8, 0),
    'AVT90': (68, 'avt', 'RGB', 256, 240, 1, 1, 0, 0, 125.0, 0, 0),
}
# index in the C table (sstv_rx.h SSTV_MODES), for the test scripts
C_INDEX = ['M1', 'M2', 'S1', 'S2', 'SDX', 'R36', 'PD90', 'PD120', 'PD180', 'M3', 'M4', 'S3', 'S4', 'R12', 'R24', 'R72',
           'PD50', 'PD160', 'PD240', 'PD290', 'SC2180', 'P3', 'P5', 'P7', 'BW8', 'BW12', 'BW24', 'AVT90']

def picture(w, h, kind='bars'):
    y, x = np.mgrid[0:h, 0:w]
    img = np.zeros((h, w, 3), np.uint8)
    if kind == 'smooth':                       # photo-like: soft gradients and discs, no hard edges
        img[..., 0] = 128 + 100 * np.sin(x / w * 5.1) * np.cos(y / h * 2.3)
        img[..., 1] = 128 + 90 * np.cos(x / w * 3.3 + y / h * 1.7)
        img[..., 2] = 128 + 110 * np.sin(y / h * 4.2 + 1)
        for cx, cy, r, c in ((0.3, 0.4, 0.15, (230, 200, 40)), (0.7, 0.6, 0.2, (40, 90, 220))):
            d = np.hypot(x / w - cx, (y / h - cy) * h / w)
            a = np.clip((r - d) / (0.25 * r), 0, 1)[..., None]
            img[:] = (img * (1 - a) + np.array(c) * a).astype(np.uint8)
        return img
    bars = [(255,255,255),(255,255,0),(0,255,255),(0,255,0),(255,0,255),(255,0,0),(0,0,255),(0,0,0)]
    for xx in range(w):
        img[:h//2, xx] = bars[xx * 8 // w]
        img[h//2:3*h//4, xx] = int(255 * xx / (w - 1))
    img[3*h//4:, :w//2] = (220, 30, 30); img[3*h//4:, w//2:] = (30, 30, 220)
    for yy in range(0, h, max(1, h // 8)): img[yy, :] = (255, 255, 255)
    return img

class Sig:
    """segments (Hz, ms) -> phase-continuous samples; durations accumulate exactly (sample n at n / rate)"""
    def __init__(s): s.f, s.d = [], []
    def __call__(s, f, ms):
        if ms > 0: s.f.append(f); s.d.append(ms)
    def scan(s, vals, ms):
        vals = np.asarray(vals, float); s.f.extend(1500 + 800 * vals / 255); s.d.extend([ms / len(vals)] * len(vals))
    def render(s, rate, offset=0.0, k=1.0):
        f = np.asarray(s.f) + offset; f[np.asarray(s.f) == 0] = 0
        ends = np.cumsum(np.asarray(s.d) * k) / 1000.0
        n = int(ends[-1] * rate) + 1
        t = np.arange(n) / rate
        idx = np.minimum(np.searchsorted(ends, t, side='right'), len(f) - 1)
        inst = f[idx]
        ph = np.cumsum(2 * np.pi * inst / rate)
        return np.where(inst > 0, np.sin(ph), 0.0)

def yuv(rgb):
    r, g, b = [rgb[..., i].astype(float) for i in range(3)]
    y = 16 + (65.738 * r + 129.057 * g + 25.064 * b) / 256          # Barber appendix B
    ry = 128 + (112.439 * r - 94.154 * g - 18.285 * b) / 256
    by = 128 + (-37.945 * r - 74.494 * g + 112.439 * b) / 256
    return np.clip(y, 0, 255), np.clip(ry, 0, 255), np.clip(by, 0, 255)

def build(mode, img):
    vis, kind, order, w, h, xd, yd, sync, porch, scan, sep, p2 = MODES[mode]
    S = Sig()
    S(1900, 300); S(1200, 10); S(1900, 300); S(1200, 30)                # Barber: calibration header with VIS
    par = 0
    for b in range(7):
        bit = vis >> b & 1; par ^= bit; S(1100 if bit else 1300, 30)
    S(1100 if par else 1300, 30); S(1200, 30)
    Y, RY, BY = yuv(img)
    ch = {'GBR': (1, 2, 0), 'RGB': (0, 1, 2)}.get(order)
    if kind == 'scottie': S(1200, sync)                                 # the first line's starting sync
    if kind == 'avt':                                                   # OK2MNM 4.2.5: 32 frames of 1900 + 16 bits
        tb = 1000 / 102.4
        for k in range(32):
            word = 0b101 << 5 | k; w16 = word << 8 | (~word & 0xff)
            S(1900, tb)
            for b in range(15, -1, -1): S(2200 if w16 >> b & 1 else 1600, tb)
    for y in range(h):
        if kind in ('martin', 'avt'):
            S(1200, sync); S(1500, porch)
            for c in ch: S.scan(img[y, :, c], scan); S(1500, sep)
        elif kind == 'scottie':
            S(1500, sep); S.scan(img[y, :, 1], scan); S(1500, sep); S.scan(img[y, :, 2], scan)
            S(1200, sync); S(1500, porch); S.scan(img[y, :, 0], scan)
        elif kind == 'robot36':
            S(1200, sync); S(1500, porch); S.scan(Y[y], scan)
            if y % 2 == 0: S(1500, sep); S(1900, p2); S.scan((RY[y] + RY[min(y + 1, h - 1)]) / 2, scan / 2)
            else: S(2300, sep); S(1900, p2); S.scan((BY[y - 1] + BY[y]) / 2, scan / 2)
        elif kind == 'robot72':
            S(1200, sync); S(1500, porch); S.scan(Y[y], scan)
            S(1500, sep); S(1900, p2); S.scan(RY[y], scan / 2)
            S(2300, sep); S(1500, p2); S.scan(BY[y], scan / 2)             # Barber: "(8) Porch 1.5 ms 1500 Hz"
        elif kind == 'bw':
            S(1200, sync); S(1500, porch); S.scan((77 * img[y, :, 0].astype(int) + 150 * img[y, :, 1].astype(int) + 29 * img[y, :, 2].astype(int)) >> 8, scan)
        elif kind == 'pd':
            if y % 2: continue
            S(1200, sync); S(1500, porch)
            S.scan(Y[y], scan); S.scan((RY[y] + RY[y + 1]) / 2, scan); S.scan((BY[y] + BY[y + 1]) / 2, scan); S.scan(Y[y + 1], scan)
    S(1500, 50)
    return S

def main():
    if '--list' in sys.argv:
        for i, m in enumerate(C_INDEX): print(i, m, MODES[m][3] * MODES[m][5], 'x', MODES[m][4] * MODES[m][6])
        return
    a = argparse.ArgumentParser(); a.add_argument('mode'); a.add_argument('out')
    a.add_argument('--snr', type=float, help='SNR in 3 kHz'); a.add_argument('--offset', type=float, default=0); a.add_argument('--rate', type=int, default=8000)
    a.add_argument('--clock', type=float, default=0, help='sender clock error, ppm (slant)'); a.add_argument('--pre', type=float, default=1.0)
    a.add_argument('--fade', help='START,LEN seconds of signal replaced by noise only (sync recovery test)')
    a.add_argument('--pic', default='bars'); a.add_argument('--seed', type=int, default=1)
    o = a.parse_args()
    vis, kind, order, w, h, xd, yd = MODES[o.mode][:7]
    img = picture(w, h, o.pic)
    sig = build(o.mode, img).render(o.rate, o.offset, 1 + o.clock * 1e-6)
    x = np.concatenate([np.zeros(int(o.pre * o.rate)), sig * 0.5, np.zeros(o.rate // 2)])
    if o.fade:
        f0, fl = [float(v) for v in o.fade.split(',')]; x[int(f0 * o.rate):int((f0 + fl) * o.rate)] = 0
    if o.snr is not None:   # SNR in a 3 kHz bandwidth (signal power 0.125)
        p = 0.125; n = p / 10 ** (o.snr / 10) * (o.rate / 2) / 3000
        x = x + np.random.default_rng(o.seed).normal(0, np.sqrt(n), len(x))
    x = np.clip(x, -1, 1)
    ww = wave.open(o.out, 'wb'); ww.setnchannels(1); ww.setsampwidth(2); ww.setframerate(o.rate)
    ww.writeframes((x * 32767).astype(np.int16).tobytes()); ww.close()
    if kind == 'bw':                           # a B/W mode shows the luminance
        img = np.repeat(((77 * img[..., 0].astype(int) + 150 * img[..., 1].astype(int) + 29 * img[..., 2].astype(int)) >> 8).astype(np.uint8)[..., None], 3, axis=2)
    ref = np.repeat(np.repeat(img, yd, axis=0), xd, axis=1)
    with open(o.out.rsplit('.', 1)[0] + '.ppm', 'wb') as f:
        f.write(b'P6 %d %d 255\n' % (ref.shape[1], ref.shape[0])); f.write(ref.tobytes())
    print(o.mode, '%.1f s' % (len(x) / o.rate))

if __name__ == '__main__':
    main()
