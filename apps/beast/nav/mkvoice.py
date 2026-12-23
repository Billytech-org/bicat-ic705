#!/usr/bin/env python3
"""BillyBEAST-NAV voice prompts: Piper TTS (offline) -> VOICE.PAK for the SD card (8 kHz, 8-bit mu-law).

  PYTHONPATH=<work>/tools/pylib_tts mkvoice.py VOICE.PAK [voice.onnx]

Clips (keys the radio asks for):
  t<T>        turn T at the turn ("Turn right")              T = NAV_* code in navcore.h (1..14)
  t<T>d<D>    "In <D>, turn right"  D: 0 500 ft, 1 1000 ft, 2 quarter mile, 3 half mile, 4 1 mile, 5 2 miles
  onto, then, r<PFX> (I, US, AL, MS, TN, GA, SR, CR, HWY), n0..n19, n20..n90 (tens), hundred, oh
  start, recalc, arrived, gpslost, voiceon
VOICE.PAK: "BVOX" u32 ver=1 u32 n u32 rate; n x (char key[12], u32 off, u32 len); mu-law data.
Generated speech (Piper, voice en_US-amy-medium, CC BY 4.0 / MIT per the voice card). """
import sys, struct, wave, io
import numpy as np
from piper import PiperVoice

TURN = {1: 'continue straight', 2: 'bear right', 3: 'turn right', 4: 'make a sharp right', 5: 'bear left', 6: 'turn left',
        7: 'make a sharp left', 8: 'make a U-turn', 9: 'take the ramp on the right', 10: 'take the ramp on the left',
        11: 'merge', 12: 'keep right', 13: 'keep left', 14: 'arriving at your destination'}
DIST = ['In 500 feet', 'In 1000 feet', 'In a quarter mile', 'In half a mile', 'In 1 mile', 'In 2 miles']
PFX = {'I': 'Interstate', 'US': 'U.S.', 'AL': 'Alabama', 'MS': 'Mississippi', 'TN': 'Tennessee', 'GA': 'Georgia',
       'SR': 'State Route', 'CR': 'County Road', 'HWY': 'Highway'}
ONES = 'zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen'.split()
TENS = {20: 'twenty', 30: 'thirty', 40: 'forty', 50: 'fifty', 60: 'sixty', 70: 'seventy', 80: 'eighty', 90: 'ninety'}
EVENTS = {'start': 'Route calculated. Starting route guidance.', 'recalc': 'Recalculating.', 'arrived': 'You have arrived at your destination.',
          'gpslost': 'GPS signal lost.', 'voiceon': 'Voice guidance on.', 'onto': 'onto', 'then': 'then', 'hundred': 'hundred', 'oh': 'oh'}

def clips():
    for t, s in TURN.items():
        yield f't{t}', s[0].upper() + s[1:] + '.'
        if t != 14:
            for d, ds in enumerate(DIST): yield f't{t}d{d}', f'{ds}, {s}.'
    for k, s in PFX.items(): yield 'r' + k, s
    for i, s in enumerate(ONES): yield f'n{i}', s
    for i, s in TENS.items(): yield f'n{i}', s
    yield from EVENTS.items()

def mulaw(x):                                     # int16 -> G.711 mu-law byte
    x = np.clip(x.astype(np.int32), -32635, 32635); sign = (x < 0); x = np.abs(x) + 132
    exp = np.floor(np.log2(x)).astype(np.int32) - 7; exp = np.clip(exp, 0, 7)
    man = (x >> (exp + 3)) & 0x0f
    return (~((sign.astype(np.int32) << 7) | (exp << 4) | man) & 0xff).astype(np.uint8)

def resample(a, r0, r1):                          # windowed-sinc low-pass + linear interpolation (8 kHz voice is plenty)
    fc = 0.45 * r1 / r0; n = np.arange(-32, 33); h = np.sinc(2 * fc * n) * np.hamming(len(n)); h /= h.sum()
    a = np.convolve(a, h, mode='same'); t = np.arange(0, len(a) - 1, r0 / r1)
    return np.interp(t, np.arange(len(a)), a)

def highpass(a, fc=250.0, fs=8000.0):           # RBJ biquad, Q 0.707: the radio's small speaker has no low end
    import math
    w = 2 * math.pi * fc / fs; al = math.sin(w) / (2 * 0.7071); c = math.cos(w)
    b0, b1, b2, a0, a1, a2 = (1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al
    y = np.zeros_like(a); x1 = x2 = y1 = y2 = 0.0
    for i, x in enumerate(a):
        v = (b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0; x2, x1, y2, y1 = x1, x, y1, v; y[i] = v
    return y

def main():
    out = sys.argv[1]; model = sys.argv[2] if len(sys.argv) > 2 else '<work>/tools/piper_voices/en_US-amy-medium.onnx'
    v = PiperVoice.load(model); idx = []; data = bytearray()
    for key, text in clips():
        b = io.BytesIO()
        with wave.open(b, 'wb') as w: v.synthesize_wav(text, w)
        b.seek(0)
        with wave.open(b) as w: r = w.getframerate(); a = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64)
        env = np.abs(a) > 400; nz = np.nonzero(env)[0]                       # trim silence, keep 40 ms either side
        if len(nz): a = a[max(0, nz[0] - int(0.04 * r)):nz[-1] + int(0.04 * r)]
        a = highpass(resample(a, r, 8000)); a *= 0.9 * 32767 / max(1, np.abs(a).max())   # normalise
        u = mulaw(a); idx.append((key, len(data), len(u))); data += u.tobytes()
        print(f'{key:8s} {len(u) / 8000:4.2f} s  {text}')
    hdr = struct.pack('<4sIII', b'BVOX', 1, len(idx), 8000); off0 = len(hdr) + 20 * len(idx)
    with open(out, 'wb') as f:
        f.write(hdr)
        for k, o, n in idx: f.write(struct.pack('<12sII', k.encode(), off0 + o, n))
        f.write(data)
    print(f'{out}: {len(idx)} clips, {(off0 + len(data)) / 1024:.0f} KB, {len(data) / 8000:.0f} s of speech')

if __name__ == '__main__':
    main()
