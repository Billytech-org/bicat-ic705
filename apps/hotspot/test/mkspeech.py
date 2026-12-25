#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""HOTSPOT test speech: Piper TTS (offline, voice en_US-joe-medium; its dataset is CC0 per the model card) -> an
8 kHz 16-bit mono WAV that tools/m17_fakerefl.py serves as the N0TEST stream (after mkc2 encodes it to Codec 2 3200).

  PYTHONPATH=<work>/tools/pylib_tts python3 mkspeech.py data/n0test.wav [voice.onnx]"""
import io, sys, wave
import numpy as np
from piper import PiperVoice

TEXT = ('This is N 0 TEST, testing the B-ICAT hotspot on the M 17 test reflector, module C. '
        'One, two, three, four, five. The quick brown fox jumps over the lazy dog. N 0 TEST, clear.')


def resample(a, r0, r1):                    # windowed-sinc low-pass + linear interpolation
    fc = 0.45 * r1 / r0; n = np.arange(-32, 33); h = np.sinc(2 * fc * n) * np.hamming(len(n)); h /= h.sum()
    a = np.convolve(a, h, mode='same'); t = np.arange(0, len(a) - 1, r0 / r1)
    return np.interp(t, np.arange(len(a)), a)


def main():
    out = sys.argv[1]; model = sys.argv[2] if len(sys.argv) > 2 else '<work>/tools/piper_voices/en_US-joe-medium.onnx'
    v = PiperVoice.load(model); b = io.BytesIO()
    with wave.open(b, 'wb') as w: v.synthesize_wav(TEXT, w)
    b.seek(0)
    with wave.open(b) as w: r = w.getframerate(); a = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64)
    a = resample(a, r, 8000); a *= 0.5 * 32767 / max(1, np.abs(a).max())        # -6 dBFS peak
    a = np.concatenate([np.zeros(1600), a, np.zeros(1600)]).astype(np.int16)    # 200 ms silence either side
    with wave.open(out, 'wb') as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(8000); w.writeframes(a.tobytes())
    print(f'{out}: {len(a) / 8000:.2f} s')


if __name__ == '__main__':
    main()
