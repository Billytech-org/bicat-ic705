#!/usr/bin/env python3
"""Figures for docs/rewrite/franken.md from the golden data and a receiver run (cand.jsonl):
eye diagrams per mode (RRC filter of dv_taps.h at the truth symbol times), frames per C/N (current vs rewrite),
carrier offset / level / polarity tolerance.   python3 figs.py cand.jsonl OUTDIR"""
import sys, json, wave, re, numpy as np
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
sys.path.insert(0, '<work>/usb-debug-monitor/tests/golden'); import check
GD = '<work>/usb-debug-monitor/tests/golden/franken/'
G = json.load(open(GD + 'expected.json')); C = {}
for l in open(sys.argv[1]): e = json.loads(l); C[e['id']] = e
OUT = sys.argv[2]
taps = open('../../common/dv_taps.h').read()
def tab(name): b = taps[taps.index(name):]; b = b[:b.index('};')]; return np.array([float(x.rstrip('f')) for x in re.findall(r'[-0-9.]+e[-+][0-9]+f', b)])
lv = {'01': 3, '00': 1, '10': -1, '11': -3}
def rd(f): w = wave.open(GD + f); return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(float)
# 1. eye diagrams, C/N 20 dB, 24 kHz
fig, ax = plt.subplots(1, 5, figsize=(16, 3.2))
for k, mode in enumerate(['dmr', 'p25', 'nxdn', 'ysf', 'm17']):
    sps = 10 if mode == 'nxdn' else 5; h = tab('dv_rrc2400' if sps == 10 else 'dv_rrc4800')
    x = -np.convolve(rd('inputs/24k/%s_cn20.wav' % mode), h, mode='same')
    T = G['truth'][mode][:8]; a = []
    for t in T:
        p0 = t['pos24'] + (-2 if mode == 'p25' else 0)
        b = ''.join(format(int(c, 16), '04b') for c in t['air']); s = np.array([lv[b[i:i + 2]] for i in range(0, len(b), 2)])
        v = x[p0 + np.arange(len(s)) * sps]; g = np.dot(v, s) / np.dot(s, s)
        for i in range(2, len(s) - 2):
            seg = x[p0 + (i - 1) * sps: p0 + (i + 1) * sps + 1] / g
            ax[k].plot(np.arange(len(seg)) / sps - 1, seg, color='#2a7fd4', alpha=0.03, lw=0.6)
    ax[k].set_title(mode.upper() + ' (C/N 20 dB)'); ax[k].set_ylim(-5, 5); ax[k].set_xlabel('symbols'); ax[k].grid(alpha=0.3)
plt.tight_layout(); plt.savefig(OUT + '/eye_per_mode.png', dpi=110); plt.close()
# 2. frames per C/N, current vs rewrite
def frames(e, dec):
    T = G['truth'][e['truth']]; m = check.fr_match(dec, T, e['rate']); return len({i for i, b, d in m if i is not None}), len(T)
fig, ax = plt.subplots(2, 5, figsize=(17, 6), sharey=True)
for r, rate in enumerate((24, 8)):
    for k, mode in enumerate(['dmr', 'p25', 'nxdn', 'ysf', 'm17']):
        pts = []
        for e in G['files']:
            if e['mode'] != mode or e['category'] != 'cn' or e['rate'] != rate * 1000: continue
            cu, n = frames(e, e['decodes']); ca, _ = frames(e, C[e['id']]['decodes']); pts.append((e['cn_db'], 100 * cu / n, 100 * ca / n))
        pts.sort(); a = np.array(pts)
        ax[r][k].plot(a[:, 0], a[:, 1], 'o-', color='#999', label='FRANKEN v0.22'); ax[r][k].plot(a[:, 0], a[:, 2], 's-', color='#d04a8a', label='rewrite')
        ax[r][k].set_title('%s %dk' % (mode.upper(), rate)); ax[r][k].set_xlabel('C/N in 12.5 kHz (dB)'); ax[r][k].grid(alpha=0.3); ax[r][k].set_xlim(3.5, 20.5)
    ax[r][0].set_ylabel('frames decoded (%)')
ax[0][0].legend(); plt.tight_layout(); plt.savefig(OUT + '/frames_per_cn.png', dpi=110); plt.close()
# 3. offset / level / polarity tolerance (24 kHz and 8 kHz together)
cats = [('foff', -1000), ('foff', -500), ('foff', 500), ('foff', 1000), ('level', 0.1), ('level', 1.25), ('inverted', None)]
labels = ['-1 kHz', '-500 Hz', '+500 Hz', '+1 kHz', 'level x0.1', 'level x1.25', 'inverted']
fig, ax = plt.subplots(1, 5, figsize=(17, 3.4), sharey=True)
for k, mode in enumerate(['dmr', 'p25', 'nxdn', 'ysf', 'm17']):
    cu, ca = [], []
    for cat, v in cats:
        s1 = s2 = s3 = 0
        for e in G['files']:
            if e['mode'] != mode or e['category'] != cat: continue
            if cat == 'foff' and e['foff_hz'] != v: continue
            if cat == 'level' and e['level'] != v: continue
            a, n = frames(e, e['decodes']); b, _ = frames(e, C[e['id']]['decodes']); s1 += a; s2 += b; s3 += n
        cu.append(100 * s1 / s3); ca.append(100 * s2 / s3)
    x = np.arange(len(cats)); ax[k].bar(x - 0.2, cu, 0.4, color='#999', label='FRANKEN v0.22'); ax[k].bar(x + 0.2, ca, 0.4, color='#d04a8a', label='rewrite')
    ax[k].set_xticks(x); ax[k].set_xticklabels(labels, rotation=45, ha='right', fontsize=8); ax[k].set_title(mode.upper() + ' (C/N 20 dB)')
ax[0].set_ylabel('frames decoded (%)'); ax[0].legend(fontsize=8); plt.tight_layout(); plt.savefig(OUT + '/offset_level_polarity.png', dpi=110); plt.close()
print('ok')
