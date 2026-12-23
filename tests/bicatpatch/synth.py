# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: own test generator (SHA-256 = FIPS 180-4, Python hashlib); mirrored in tools/bicatpatch/go/bicatpatch_test.go.
"""Deterministic synthetic images for encoder parity tests (no firmware): random stretches, runs, overlapping
copies from far and near, and 4-letter-alphabet stretches (long candidate chains, > 256 same-key positions)."""
import hashlib


class Stream:
    def __init__(self, seed):
        self.seed, self.ctr, self.buf, self.pos = seed.encode(), 0, b'', 0

    def byte(self):
        if self.pos >= len(self.buf):
            self.buf = hashlib.sha256(self.seed + self.ctr.to_bytes(4, 'big')).digest()
            self.ctr += 1
            self.pos = 0
        b = self.buf[self.pos]
        self.pos += 1
        return b


def synth(seed, n):
    r = Stream(seed)
    d = bytearray()
    while len(d) < n:
        t = r.byte() % 4
        ln = r.byte() + 1
        if t == 0:
            d += bytes(r.byte() for _ in range(ln))
        elif t == 1:
            d += bytes([r.byte()]) * (ln * 3)
        elif t == 2 and d:
            off = ((r.byte() << 8) | r.byte()) % len(d)
            for k in range(ln):
                d.append(d[off + k])
        else:
            d += bytes(r.byte() % 4 for _ in range(ln))
    return bytes(d[:n])


SIZES = (0, 1, 2, 3, 4, 17, 18, 19, 21, 100, 5000, 70000, 300000)
