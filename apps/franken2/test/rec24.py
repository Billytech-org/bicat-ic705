#!/usr/bin/env python3
"""Emulator DR_AF recording (48 kHz stereo; app TX audio on L) -> 24 kHz mono WAV for dv_host (FIR low-pass 6 kHz,
every 2nd sample, scaled to the golden receive level). Usage: rec24.py IN.wav OUT.wav"""
import sys, wave, numpy as np
w = wave.open(sys.argv[1]); x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).reshape(-1, w.getnchannels())[:, 0].astype(float)
n = np.arange(-32, 33); h = np.sinc(n * 12000 / 48000 * 2 * 0.5) * np.hamming(65); h /= h.sum()
y = np.convolve(x, h, mode='same')[::2]
g = 6000.0 / max(1.0, np.percentile(np.abs(y), 99.5)); y = np.clip(y * g, -32000, 32000).astype(np.int16)
o = wave.open(sys.argv[2], 'wb'); o.setnchannels(1); o.setsampwidth(2); o.setframerate(24000); o.writeframes(y.tobytes()); o.close()
