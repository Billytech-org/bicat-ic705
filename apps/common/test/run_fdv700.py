#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""FreeDV 700D / 700E host test: build t_fdv700, then
  run_fdv700.py txm  WORKDIR      golden payloads -> our modem; check.py --tx for both modes (modem bit-exact)
  run_fdv700.py tx   WORKDIR      our 700C encoder + modem from speech_16s.wav; check.py --tx (payload needs the encoder exact)
  run_fdv700.py rx   WORKDIR [-D...]   our receiver on every golden input; check.py freedv700 scorecard
  run_fdv700.py loop WORKDIR      our TX (speech) -> AWGN / offset -> our RX, payload agreement
  run_fdv700.py acq  WORKDIR      every lock on every golden input at the file's true frequency (+-3 Hz): no lock
                                  on a pilot-ambiguity alias (1 / Tf = 6.25 Hz 700D, 12.5 Hz 700E; case 700E:snr_m02)"""
import json, os, subprocess, sys
from multiprocessing.pool import ThreadPool
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
G = os.path.join(ROOT, 'tests', 'golden', 'freedv700'); CHK = os.path.join(ROOT, 'tests', 'golden', 'check.py')
VQ = os.path.join(ROOT, 'apps', 'freedv2', 'FDV700C.BIN')
cmd, W = sys.argv[1], sys.argv[2]; defs = [a for a in sys.argv[3:] if a.startswith('-D')]
os.makedirs(W, exist_ok=True)
exe = os.path.join(W, 't_fdv700')
subprocess.check_call(['gcc', '-O2', '-ffp-contract=off', '-fno-tree-loop-distribute-patterns', '-Wall', '-Wno-unused-function',
                       '-o', exe, os.path.join(HERE, 't_fdv700.c'), '-lm'] + defs)
TEXT = 'N0CALL B-ICAT test '

def txjson(mode, lines, gold):
    fr = []
    for i, l in enumerate(lines):
        p, t, c, s = l.split()
        fr.append(dict(i=i, payload=p, txt=t, codeword=c, syms=s))
    out = {k: v for k, v in gold.items() if k != 'frames'}
    out['frames'] = fr
    out['testframe_payload'] = 'ac5798e89c8162aeb66bdea2ea29'[:len(gold['testframe_payload'])]
    return out

if cmd in ('txm', 'tx'):
    rc = 0
    runs = [(m, 'tx_expected.json', TEXT) for m in ('700D', '700E')]
    if cmd == 'txm': runs += [(m, 'tx_reliable_text.json', '@N0CALL') for m in ('700D', '700E')]
    for mode, gname, text in runs:
        gold = json.load(open(os.path.join(G, mode, 'tx', gname)))
        rt = 'frames' not in gold
        if rt: gold = dict(json.load(open(os.path.join(G, mode, 'tx', 'tx_expected.json'))), **gold)
        wav = os.path.join(W, f'tx_{mode}.wav')
        if cmd == 'txm':
            ph = os.path.join(W, f'payloads_{mode}.hex'); open(ph, 'w').write(''.join(f['payload'] + '\n' for f in gold['frames']))
            out = subprocess.check_output([exe, 'txm', mode[-1], ph, text, wav]).decode().split('\n')
        else:
            out = subprocess.check_output([exe, 'tx', mode[-1], VQ, os.path.join(G, 'speech_16s.wav'), TEXT, wav]).decode().split('\n')
        cand = txjson(mode, [l for l in out if l.strip()][:len(gold['frames'])], gold)
        if rt: cand = dict(mode=mode, reliable_text=gold['reliable_text'], note=gold['note'],
                           txt=[f['txt'] for f in cand['frames']][:len(gold['txt'])], syms=[f['syms'] for f in cand['frames']][:len(gold['syms'])])
        cj = os.path.join(W, f'tx_{cmd}_{mode}_{gname}'); json.dump(cand, open(cj, 'w'), indent=0)
        r = subprocess.call([sys.executable, CHK, 'freedv700', '--tx', cj, os.path.join(G, mode, 'tx', gname)])
        rc = rc or r
    sys.exit(rc)

if cmd == 'rx':
    E = json.load(open(os.path.join(G, 'expected.json')))['files']
    def run(e):
        o = json.loads(subprocess.check_output([exe, 'rx', e['mode'][-1], os.path.join(G, e['file'])]))
        o['id'] = e['id']; o['file'] = e['file']; return o
    res = ThreadPool(8).map(run, E)
    cj = os.path.join(W, 'rx.json'); json.dump({'app': 'freedv700', 'files': res}, open(cj, 'w'), indent=0)
    sys.exit(subprocess.call([sys.executable, CHK, 'freedv700', cj]))

if cmd == 'acq':
    E = json.load(open(os.path.join(G, 'expected.json')))['files']
    def run(e):
        return e, json.loads(subprocess.check_output([exe, 'rx', e['mode'][-1], os.path.join(G, e['file'])]))['acq']
    bad, nl = [], 0
    for e, acq in ThreadPool(8).map(run, E):
        for t0, f in acq:   # true offset at the lock: the drift files run linearly from -drift/2 after the 0.37 s lead-in
            nl += 1
            want = e.get('offset_hz', 0) - e.get('drift_hz', 0) / 2 + e.get('drift_hz_per_s', 0) * max(0.0, t0 / 8000 - 0.37)
            if abs(f - want) > 3.0: bad.append(f"{e['id']}: lock at sample {t0} on {f:+.2f} Hz, true {want:+.2f} Hz")
    for b in bad: print('WRONG LOCK', b)
    print(f'acq: {nl} locks on {len(E)} files, {len(bad)} off the true frequency by > 3 Hz')
    print('RESULT:', 'PASS' if not bad else 'FAIL')
    sys.exit(1 if bad else 0)

if cmd == 'loop':
    import numpy as np, wave
    def rd(p):
        w = wave.open(p); return np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(np.float64)
    def wr(p, x):
        w = wave.open(p, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(8000)
        w.writeframes(np.clip(np.round(x), -32768, 32767).astype('<i2').tobytes()); w.close()
    rc = 0
    for mode, snrs in (('700D', (10, 2, 0, -1)), ('700E', (10, 4, 2, 1))):
        wav = os.path.join(W, f'loop_{mode}.wav')
        lines = [l for l in subprocess.check_output([exe, 'tx', mode[-1], VQ, os.path.join(G, 'speech_16s.wav'), TEXT, wav]).decode().split('\n') if l.strip()]
        sent = [l.split()[0] for l in lines]
        x = rd(wav); ps = np.mean(x[x != 0] ** 2)
        rng = np.random.default_rng(705)
        for snr in snrs:
            for foff in (0, 25):
                n = np.arange(len(x) + 4000)
                y = np.concatenate([np.zeros(2000), x, np.zeros(2000)])
                if foff:   # frequency shift by an analytic-signal mix
                    Y = np.fft.fft(y); Y[len(Y) // 2:] = 0; Y[1:len(Y) // 2] *= 2
                    y = np.real(np.fft.ifft(Y) * np.exp(2j * np.pi * foff * n / 8000))
                y = y + rng.normal(0, np.sqrt(ps / 10 ** (snr / 10) * 4000 / 3000), len(y))
                p = os.path.join(W, f'loop_{mode}_{snr}_{foff}.wav'); wr(p, y)
                o = json.loads(subprocess.check_output([exe, 'rx', mode[-1], p]))
                got = o['packets']; ok = sum(1 for s in sent if s in set(got))
                print(f'{mode} SNR {snr:+3d} dB foff {foff:2d} Hz: {ok}/{len(sent)} sent payloads received, '
                      f'{len(got)} packets, text {o["text"][:40]!r}, sync_lost {o["sync_lost"]}')
                if snr >= 4 and ok < len(sent) - 1: rc = 1
    print('RESULT:', 'PASS' if not rc else 'FAIL')
    sys.exit(rc)
