#!/usr/bin/env python3
"""derive.py - measure the JT65 / JT9 channel-symbol details from black-box encoder output (data only).

Runs the jt65code / jt9code programs of the Debian wsjtx 2.6.1 package (their printed channel symbols, never their
sources) for a list of messages and writes vectors.txt for the host tests (t_jt65msg.c). With --search it also redoes
the measurement written up in apps/common/rs63.h and jt65_msg.h: the inverse Gray code, the 7 x 9 de-interleaver,
the codeword layout and the RS field polynomial / first root found by checking the syndromes of every candidate.
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""
import re, subprocess, sys, math, os

MSGS = ["G3LTF DL9KR JO40", "G3LTE DL9KR JO40", "G3LTF DL9KR JO41", "CQ K1ABC FN42", "K1ABC W9XYZ EN37",
        "W9XYZ K1ABC -11", "K1ABC W9XYZ R-09", "W9XYZ K1ABC RRR", "K1ABC W9XYZ 73", "CQ N0ABC EM12",
        "N0ABC N0XYZ -21", "QRZ N0ABC DM79", "TNX BOB 73 GL"]

def run(prog, m):
    return subprocess.run([prog, m], capture_output=True, text=True, cwd='/tmp').stdout

def jt65(m):
    o = run('jt65code', m)
    p = list(map(int, re.search(r'6-bit symbols\s+([\d ]+)\n', o).group(1).split()))
    ch = list(map(int, ' '.join(o.split('channel symbols')[1].split('\n')[1:4]).split()))
    return p, ch

def jt9(m):
    o = run('jt9code', m)
    return list(map(int, ' '.join(o.split('Channel symbols')[1].split('\n')[1:]).split()))

def igray(g):
    n = 0
    while g:
        n ^= g; g >>= 1
    return n

def search(p, ch):
    b = [igray(x) for x in ch]
    cw = [0] * 63
    for i in range(7):
        for j in range(9):
            cw[j * 7 + i] = b[i * 9 + j]
    assert cw[51:] == p, 'layout'
    for poly in (0x43, 0x61, 0x67, 0x6d, 0x73, 0x5b):
        E = [0] * 126; L = [0] * 64; x = 1
        for i in range(63):
            E[i] = x; L[x] = i; x <<= 1
            if x & 64: x ^= poly
        for i in range(63, 126): E[i] = E[i - 63]
        mul = lambda a, c: 0 if a == 0 or c == 0 else E[L[a] + L[c]]
        for fcr in range(63):
            ok = True
            for i in range(51):
                r = E[(fcr + i) % 63]; acc = 0
                for k in range(62, -1, -1): acc = mul(acc, r) ^ cw[k]
                if acc: ok = False; break
            if ok: print('field poly 0x%02x, first root alpha^%d (prim 1), message at x^51..x^62' % (poly, fcr))

if __name__ == '__main__':
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'vectors.txt')
    with open(out, 'w') as f:
        f.write('# message | JT65 packed 12 | JT65 63 data symbols | JT9 85 tones (jt65code / jt9code, wsjtx 2.6.1)\n')
        for m in MSGS:
            p, ch = jt65(m); t9 = jt9(m)
            if '--search' in sys.argv and m == MSGS[0]: search(p, ch)
            f.write('%s|%s|%s|%s\n' % (m, ' '.join(map(str, p)), ' '.join(map(str, ch)), ' '.join(map(str, t9))))
    print('wrote', out)
