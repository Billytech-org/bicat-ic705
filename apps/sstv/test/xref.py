#!/usr/bin/env python3
"""Independent cross-check of the SSTV modes against the `sstv` Python package (0.2.0, MIT; its own encoder and
decoder, written by others: pip install sstv). Not our code, not our tables.
  1. their TX -> our RX: sstv.encode(picture, mode, 8000) [+ noise] -> sstvhost (our sstv_rx.h) -> PSNR
  2. our TX -> their RX: sstvtx (our sstv_tx.h) -> WAV -> sstv.decode -> PSNR
  xref.py BUILD_DIR [--snr DB] [--modes NAME,...]   (BUILD_DIR holds the host binaries sstvhost and sstvtx)
Their package covers 18 of our 28 modes (no Martin M3/M4, Scottie S3/S4, Robot 12/24, Robot B/W, AVT 90)."""
import sys, os, subprocess, re, io, wave, argparse, tempfile
import numpy as np
import sstv
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mksstv import picture, C_INDEX

PAIRS = [('MARTIN_1', 'M1'), ('MARTIN_2', 'M2'), ('SCOTTIE_1', 'S1'), ('SCOTTIE_2', 'S2'), ('SCOTTIE_DX', 'SDX'),
         ('ROBOT_36', 'R36'), ('ROBOT_72', 'R72'), ('WRASSE_SC2_180', 'SC2180'), ('PASOKON_P3', 'P3'),
         ('PASOKON_P5', 'P5'), ('PASOKON_P7', 'P7'), ('PD_50', 'PD50'), ('PD_90', 'PD90'), ('PD_120', 'PD120'),
         ('PD_160', 'PD160'), ('PD_180', 'PD180'), ('PD_240', 'PD240'), ('PD_290', 'PD290')]

def psnr(a, b):
    a = np.asarray(a, float); b = np.asarray(b, float)
    if a.shape != b.shape:   # nearest scale b to a
        ys = np.arange(a.shape[0]) * b.shape[0] // a.shape[0]; xs = np.arange(a.shape[1]) * b.shape[1] // a.shape[1]
        b = b[ys][:, xs]
    m = a.shape[1] // 80
    e = ((a[:, m:a.shape[1] - m] - b[:, m:a.shape[1] - m]) ** 2).mean()
    return 10 * np.log10(255 ** 2 / (e + 1e-9))

def psnr_fit(a, b):
    """PSNR after a per-channel gain / offset fit (least squares): separates timing / geometry from colour scaling
    (the sstv package sends Robot / PD colour full range, Barber appendix B is BT.601 studio range)"""
    a = np.asarray(a, float).copy(); b = np.asarray(b, float)
    for c in range(3):
        A = np.vstack([a[..., c].ravel(), np.ones(a[..., c].size)]).T
        g, o = np.linalg.lstsq(A, b[..., c].ravel(), rcond=None)[0]; a[..., c] = a[..., c] * g + o
    return psnr(np.clip(a, 0, 255), b)

def wavbytes(x, rate=8000):
    bb = io.BytesIO(); w = wave.open(bb, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(x.astype(np.int16).tobytes()); w.close()
    return bb.getvalue()

def noise(x, snr, rate=8000):
    if snr is None: return x
    p = (x.astype(float) ** 2).mean()            # signal power over the whole transmission
    n = p / 10 ** (snr / 10) * (rate / 2) / 3000
    return np.clip(x + np.random.default_rng(1).normal(0, np.sqrt(n), len(x)), -32768, 32767).astype(np.int16)

def wav(path, x, rate=8000):
    w = wave.open(path, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(x.astype(np.int16).tobytes()); w.close()

def main():
    a = argparse.ArgumentParser(); a.add_argument('build'); a.add_argument('--snr', type=float); a.add_argument('--modes')
    a.add_argument('--pic', default='smooth')
    o = a.parse_args()
    sel = o.modes.split(',') if o.modes else None
    tmp = tempfile.mkdtemp()
    print('| mode | their TX -> our RX: PSNR (after gain fit) | our TX -> their RX | their TX -> their RX (baseline) |\n|---|---|---|---|')
    for theirs, ours in PAIRS:
        if sel and ours not in sel: continue
        M = getattr(sstv.Mode, theirs); w, h = M.image_width, M.image_height
        img = picture(w, h, o.pic)
        # 1. their encoder, our decoder
        x = sstv.encode(img, M, 8000)
        x = np.concatenate([np.zeros(8000, np.int16), (x.astype(float) * 0.5).astype(np.int16), np.zeros(8000, np.int16)])
        wav(f'{tmp}/a.wav', noise(x, o.snr))
        Image.fromarray(img).save(f'{tmp}/src.ppm')
        r = subprocess.run([f'{o.build}/sstvhost', f'{tmp}/a.wav', f'{tmp}/rx.ppm', f'{tmp}/src.ppm'], capture_output=True, text=True).stdout
        mm = re.search(r'start: (.*?) \(', r); pp = re.search(r'PSNR ([\d.]+)', r)
        fit = f' ({psnr_fit(np.asarray(Image.open(f"{tmp}/rx.ppm")), img):.2f})' if pp else ''
        a1 = f'{mm.group(1) if mm else "no VIS"}, {pp.group(1) if pp else "-"} dB{fit}'
        try:
            ims = sstv.decode_from_wav(wavbytes(noise(x, o.snr)))
            a3 = f'{psnr(np.asarray(ims[0].convert("RGB")), img):.2f} dB' if ims else 'nothing decoded'
        except Exception as e: a3 = f'error {e}'
        # 2. our encoder, their decoder
        k = C_INDEX.index(ours)
        subprocess.run([f'{o.build}/sstvtx', str(k), '--wav', f'{tmp}/b.wav', '--src', f'{tmp}/src2.ppm'] + (['--snr', str(o.snr)] if o.snr is not None else []), capture_output=True)
        src2 = np.asarray(Image.open(f'{tmp}/src2.ppm'))
        try:
            ims = sstv.decode_from_wav(f'{tmp}/b.wav')
            if ims:
                im = ims[0]; got = np.asarray(im.convert('RGB'))
                a2 = f'{im.info.get("sstv_mode")}, {psnr(got, src2):.2f} dB' + ('' if im.info.get('sstv_complete', True) else ' (incomplete)')
            else: a2 = 'nothing decoded'
        except Exception as e: a2 = f'error {e}'
        print(f'| {ours} | {a1} | {a2} | {a3} |', flush=True)

main()
