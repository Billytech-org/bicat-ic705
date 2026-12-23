#!/usr/bin/env python3
"""PTT voice TX check: the speech decoded back from the emulator's TX audio (voxdec) against the microphone WAV:
20 ms envelopes, best lag, correlation; figure.  Usage: txvoice_cmp.py DECODED.wav MIC.wav OUT.png TITLE"""
import sys, wave, numpy as np
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
def rd(f):
    w = wave.open(f); x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).reshape(-1, w.getnchannels())[:, 0].astype(float); return x, w.getframerate()
def env(x, r): n = r // 50; return np.array([np.sqrt(np.mean(x[i:i + n] ** 2)) for i in range(0, len(x) - n, n)])
d, dr = rd(sys.argv[1]); m, mr = rd(sys.argv[2]); ed, em = env(d, dr), env(m, mr)
best = (-1, 0)
for lag in range(0, 150):
    n = min(len(ed), len(em) - lag)
    if n < 50: break
    c = np.corrcoef(ed[:n], em[lag:lag + n])[0, 1]
    if c > best[0]: best = (c, lag)
c, lag = best; n = min(len(ed), len(em) - lag)
print('%s: %.1f s decoded, envelope correlation with the microphone %.3f (microphone offset %.2f s)' % (sys.argv[4], len(d) / dr, c, lag / 50))
fig, ax = plt.subplots(2, 1, figsize=(10, 4.5))
ax[0].plot(np.arange(n * mr // 50) / mr, m[lag * mr // 50: lag * mr // 50 + n * mr // 50], lw=0.4, color='#999'); ax[0].set_title(sys.argv[4] + ': microphone (injected)')
ax[1].plot(np.arange(len(d)) / dr, d, lw=0.4, color='#d04a8a'); ax[1].set_title('decoded back from the transmitted audio (own receiver + own vocoder), envelope corr. %.2f' % c)
ax[1].set_xlabel('s'); plt.tight_layout(); plt.savefig(sys.argv[3], dpi=100)
