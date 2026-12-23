#!/usr/bin/env python3
"""Independent check of apps/common/qr.h: read the format bits, unmask, read the codewords back in zigzag order,
check every Reed-Solomon syndrome is zero and the data decodes to the input; plus OpenCV decodes the image.
python3 qr_verify.py   (needs opencv-python-headless for the image check)"""
import subprocess, os, sys
H = os.path.dirname(os.path.abspath(__file__)); exe = '/tmp/qr_host'
subprocess.check_call(['gcc', '-O2', '-Wall', os.path.join(H, 'qr_host.c'), '-o', exe])
EXP = [1] * 512; LOG = [0] * 256
for i in range(1, 255):
    EXP[i] = EXP[i - 1] << 1
    if EXP[i] & 256: EXP[i] ^= 0x11d
for i in range(255): LOG[EXP[i]] = i
for i in range(255, 512): EXP[i] = EXP[i - 255]
def mul(a, b): return 0 if a == 0 or b == 0 else EXP[LOG[a] + LOG[b]]
DATA = {1: 19, 2: 34, 3: 55, 4: 80}; ECC = {1: 7, 2: 10, 3: 15, 4: 20}
MASK = [lambda x, y: (x + y) % 2 == 0, lambda x, y: y % 2 == 0, lambda x, y: x % 3 == 0, lambda x, y: (x + y) % 3 == 0,
        lambda x, y: (x // 3 + y // 2) % 2 == 0, lambda x, y: x * y % 2 + x * y % 3 == 0,
        lambda x, y: (x * y % 2 + x * y % 3) % 2 == 0, lambda x, y: ((x + y) % 2 + x * y % 3) % 2 == 0]
def check(t):
    m = [[int(c) for c in r] for r in subprocess.check_output([exe, t]).decode().split()]
    n = len(m); v = (n - 17) // 4
    f = 0
    for i in range(6): f |= m[i][8] << i
    f |= m[7][8] << 6 | m[8][8] << 7 | m[8][7] << 8
    for i in range(9, 15): f |= m[8][14 - i] << i
    f ^= 0x5412; ecl, mk = f >> 13, f >> 10 & 7
    f2 = 0
    for i in range(8): f2 |= m[8][n - 1 - i] << i
    for i in range(8, 15): f2 |= m[n - 15 + i][8] << i
    assert f2 ^ 0x5412 == f, 'format copies differ'
    assert ecl == 1, 'level not L'
    fn = [[False] * n for _ in range(n)]
    def mark(x, y):
        if 0 <= x < n and 0 <= y < n: fn[y][x] = True
    for cx, cy in ((3, 3), (n - 4, 3), (3, n - 4)):
        for dy in range(-4, 5):
            for dx in range(-4, 5): mark(cx + dx, cy + dy)
    for i in range(n): mark(i, 6); mark(6, i)
    if v > 1:
        for dy in range(-2, 3):
            for dx in range(-2, 3): mark(n - 7 + dx, n - 7 + dy)
    for i in range(9): mark(8, i); mark(i, 8)
    for i in range(8): mark(n - 1 - i, 8); mark(8, n - 1 - i)
    bits = []
    right = n - 1
    while right >= 1:
        if right == 6: right = 5
        for vert in range(n):
            for j in range(2):
                x = right - j; up = ((right + 1) & 2) == 0; y = n - 1 - vert if up else vert
                if not fn[y][x]: bits.append(m[y][x] ^ int(MASK[mk](x, y)))
        right -= 2
    cw = [int(''.join(map(str, bits[i * 8:i * 8 + 8])), 2) for i in range(DATA[v] + ECC[v])]
    for i in range(ECC[v]):                                   # syndromes: c(a^i) == 0
        s = 0
        for c in cw: s = mul(s, EXP[i]) ^ c
        assert s == 0, f'syndrome {i} = {s}'
    b = ''.join(f'{c:08b}' for c in cw[:DATA[v]])
    assert b[:4] == '0100', 'not byte mode'
    ln = int(b[4:12], 2); txt = bytes(int(b[12 + 8 * k:20 + 8 * k], 2) for k in range(ln)).decode()
    assert txt == t, f'data {txt!r}'
    ok_cv = None
    try:
        import numpy as np, cv2
        img = np.full(((n + 8) * 8, (n + 8) * 8), 255, np.uint8)
        for y in range(n):
            for x in range(n):
                if m[y][x]: img[(y + 4) * 8:(y + 5) * 8, (x + 4) * 8:(x + 5) * 8] = 0
        ok_cv = cv2.QRCodeDetector().detectAndDecode(img)[0] == t
        assert ok_cv, 'OpenCV did not decode it'
    except ImportError: pass
    print(f'ok  v{v} mask {mk} opencv={ok_cv}  {t}')
apps = ['nixie', 'hell', 'sstv', 'ft8', 'bbit', 'franken-verter', 'sysmon', 'launch', 'parrot', 'cwdx']
for t in ['https://billytech.org/ham/icom/ic705/' + a for a in apps] + ['B-ICAT', 'x' * 76, 'Hello, IC-705!', 'a' * 17, 'b' * 32]:
    check(t)
print('all ok')
