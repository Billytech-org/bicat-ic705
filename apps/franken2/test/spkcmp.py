#!/usr/bin/env python3
"""Compare an emulator speaker recording (DR_AF, 48 kHz stereo, speaker on R) with the host decode of the same golden
file (voxdec: the voice of all calls back to back, 8 kHz). Per call (lengths in s given), the 20 ms RMS envelope of the
host decode is searched in the recording (best normalised correlation); prints and plots each call.
Usage: spkcmp.py REC.wav REF.wav OUT.png TITLE len1,len2,... t0_1,t0_2,...   (call starts in the golden file, s:
each call is searched within +-0.6 s of its place relative to the first sound in the recording)"""
import sys, wave, numpy as np
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
def rd(f, ch):
    w = wave.open(f); x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).reshape(-1, w.getnchannels())[:, ch].astype(float)
    return x, w.getframerate()
def env(x, r): n = r // 50; return np.array([np.sqrt(np.mean(x[i:i + n] ** 2)) for i in range(0, len(x) - n, n)])
rec, rr = rd(sys.argv[1], 1); ref, fr = rd(sys.argv[2], 0)
er, ef = env(rec, rr), env(ref, fr)
lens = [float(v) for v in sys.argv[5].split(',')]
fig, ax = plt.subplots(2, 1, figsize=(11, 4.8))
t = np.arange(len(rec)) / rr; ax[0].plot(t, rec, lw=0.4, color='#2a7fd4'); ax[0].set_xlabel('s')
ax[0].set_title(sys.argv[4] + ': emulator speaker (R) while the golden file plays')
ax[1].plot(np.arange(len(er)) / 50, er / er.max(), color='#2a7fd4', lw=0.8, label='speaker envelope')
t0s = [float(v) for v in sys.argv[6].split(',')]
first = int(np.argmax(er > 0.02 * er.max()))
o = 0; res = []
for k, L in enumerate(lens):
    seg = ef[o:o + int(L * 50)]; o += int(L * 50)
    best = (-1, 0)
    c0 = first + int((t0s[k] - t0s[0]) * 50)
    for p in range(max(0, c0 - 30), min(len(er) - len(seg), c0 + 30)):
        c = np.corrcoef(er[p:p + len(seg)], seg)[0, 1]
        if c > best[0]: best = (c, p)
    res.append(best[0])
    ax[1].plot((best[1] + np.arange(len(seg))) / 50, seg / ef.max(), color='#d04a8a', lw=1, label='host decode, placed' if k == 0 else None)
ax[1].set_title('envelope correlation per call: ' + ', '.join('%.2f' % c for c in res)); ax[1].legend(fontsize=8); ax[1].set_xlabel('s')
plt.tight_layout(); plt.savefig(sys.argv[3], dpi=100)
print(sys.argv[4], 'per call:', ' '.join('%.3f' % c for c in res))
