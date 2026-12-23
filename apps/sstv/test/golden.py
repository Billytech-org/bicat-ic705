#!/usr/bin/env python3
"""Golden vectors for all 28 SSTV modes: encoder at a known SNR -> our decoder (sstvhost, ../../common/sstv_rx.h) ->
PSNR of the received picture against the source.
  golden.py BUILD_DIR OUT_DIR [--modes M1,R36,...] [--jobs N] [--keep]
Per mode: the spec generator (mksstv.py, 'smooth' photo-like picture) clean, 20, 10 and 5 dB SNR in 3 kHz, and a
stress case (10 dB, +80 Hz tuning error, +150 ppm sender clock, a 2 s fade in the middle); our own C transmitter
(sstvtx, ../../common/sstv_tx.h, colour-bar picture) clean and at 10 dB. WAVs and decoded PPMs go to OUT_DIR (keep
them outside the repository: 4-5 MB each), the table to stdout (markdown) and OUT_DIR/golden.md, the WAV SHA-256s to
OUT_DIR/SHA256SUMS."""
import sys, os, re, subprocess, argparse, hashlib, wave
from multiprocessing import Pool
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mksstv

def wav_write(p, x, rate=8000):
    w = wave.open(p, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
    w.writeframes((np.clip(x, -1, 1) * 32767).astype(np.int16).tobytes()); w.close()

def run_host(b, wav, ppm, src):
    r = subprocess.run([f'{b}/sstvhost', wav, ppm, src], capture_output=True, text=True).stdout
    m = re.search(r'start: (.*?) \(', r); p = re.search(r'PSNR ([\d.]+)', r); s = re.search(r'end: (\d+) syncs found of (\d+)', r)
    name = m.group(1) if m else 'no VIS'
    return f'{p.group(1)}' if p else '-', name, (f'{s.group(1)}/{s.group(2)}' if s else '')

def one(args):
    mode, b, out, keep = args
    vis, kind, order, w, h, xd, yd = mksstv.MODES[mode][:7]
    img = mksstv.picture(w, h, 'smooth')
    sig = mksstv.build(mode, img)
    ref = np.repeat(np.repeat(img, yd, axis=0), xd, axis=1)
    if kind == 'bw':
        g = ((77 * ref[..., 0].astype(int) + 150 * ref[..., 1].astype(int) + 29 * ref[..., 2].astype(int)) >> 8).astype(np.uint8); ref = np.repeat(g[..., None], 3, axis=2)
    src = f'{out}/{mode}.src.ppm'
    with open(src, 'wb') as f: f.write(b'P6 %d %d 255\n' % (ref.shape[1], ref.shape[0])); f.write(ref.tobytes())
    rate = 8000; res = {}; sums = []
    def pad(x): return np.concatenate([np.zeros(rate), x * 0.5, np.zeros(rate // 2)])
    clean = pad(sig.render(rate))
    rng = np.random.default_rng(1)
    for snr in (None, 20, 10, 5):
        x = clean if snr is None else clean + rng.normal(0, np.sqrt(0.125 / 10 ** (snr / 10) * (rate / 2) / 3000), len(clean))
        tag = 'clean' if snr is None else f'{snr}dB'
        p = f'{out}/{mode}_{tag}.wav'; wav_write(p, x)
        res[tag] = run_host(b, p, f'{out}/{mode}_{tag}.rx.ppm', src)
        sums.append((p, hashlib.sha256(open(p, 'rb').read()).hexdigest()))
    x = pad(sig.render(rate, 80.0, 1 + 150e-6))                       # stress: offset, clock, fade, 10 dB
    mid = len(x) // 2; x[mid:mid + 2 * rate] = 0
    x = x + rng.normal(0, np.sqrt(0.125 / 10 ** 1.0 * (rate / 2) / 3000), len(x))
    p = f'{out}/{mode}_stress.wav'; wav_write(p, x)
    res['stress'] = run_host(b, p, f'{out}/{mode}_stress.rx.ppm', src)
    sums.append((p, hashlib.sha256(open(p, 'rb').read()).hexdigest()))
    k = mksstv.C_INDEX.index(mode)
    for tag, extra in (('ctx', []), ('ctx10', ['--snr', '10'])):
        r = subprocess.run([f'{b}/sstvtx', str(k), '--ppm', f'{out}/{mode}_{tag}.rx.ppm'] + extra, capture_output=True, text=True).stdout
        m = re.search(r'received (.*?)\s{2,}', r); pp = re.search(r'PSNR\s+([\d.]+)', r)
        res[tag] = (pp.group(1) if pp else '-', m.group(1).strip() if m else 'no VIS', '')
    for f in os.listdir(out):
        if f.startswith(mode + '_') and f.endswith('.wav') and not keep and 'clean' not in f and '10dB' not in f: os.remove(f'{out}/{f}')
    return mode, res, sums

def main():
    a = argparse.ArgumentParser(); a.add_argument('build'); a.add_argument('out'); a.add_argument('--modes'); a.add_argument('--jobs', type=int, default=6)
    a.add_argument('--keep', action='store_true')
    ARGS = a.parse_args(); os.makedirs(ARGS.out, exist_ok=True)
    modes = ARGS.modes.split(',') if ARGS.modes else mksstv.C_INDEX
    with Pool(ARGS.jobs) as p:
        rows = p.map(one, [(m, ARGS.build, ARGS.out, ARGS.keep) for m in modes])
    hdr = ('| mode | VIS | size | spec gen clean | 20 dB | 10 dB | 5 dB | stress (10 dB, +80 Hz, +150 ppm, 2 s fade) | our TX clean | our TX 10 dB |\n'
           '|---|---|---|---|---|---|---|---|---|---|')
    lines = [hdr]; bad = 0
    for mode, res, sums in rows:
        vis, kind, order, w, h, xd, yd = mksstv.MODES[mode][:7]
        name = mksstv.C_INDEX.index(mode)
        cells = []
        for t in ('clean', '20dB', '10dB', '5dB', 'stress', 'ctx', 'ctx10'):
            ps, nm, syn = res[t]
            ok = nm != 'no VIS'
            if not ok: bad += 1
            cells.append(f'{ps} dB' + ('' if ok else ' (no VIS)') + (f' ({syn} syncs)' if t == 'stress' and syn else ''))
        lines.append(f'| {res["clean"][1]} | {vis} | {w * xd}x{h * yd} | ' + ' | '.join(cells) + ' |')
    t = '\n'.join(lines)
    print(t); open(f'{ARGS.out}/golden.md', 'w').write(t + '\n')
    with open(f'{ARGS.out}/SHA256SUMS', 'w') as f:
        for _, _, sums in rows:
            for p, s in sums: f.write(f'{s}  {os.path.basename(p)}\n')
    sys.exit(1 if bad else 0)

if __name__ == '__main__':
    main()
