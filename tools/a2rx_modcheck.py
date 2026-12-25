#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""a2rx_modcheck.py - check a built AMBE2RX module file on the PC before it goes on the card: the module loader's
checks (tools/mkmod_own.py check = what bicat/runtime/mod.c answers) and then FRANKEN-Verter's check of the export
table (apps/common/a2rx_abi.h a2rx_check), read from the file with the relocations applied as mod.c applies them.

    tools/a2rx_modcheck.py FILE.MOD [...]        exit 0 when every file would load and pass; one line per problem

Checks of the export table (at the header's entry offset): magic "A2RX", ABI 1, table size 60, flags = receive only,
reserved words 0, the four entries and the id pointing inside the image (entries into the code, the id at a NUL-ended
printable string of 1-31 characters), and state_size fitting the region left after image + bss (mod.c hands out the
memory after the bss from the next 64-byte line). Docs: docs/AMBE2_BYO_MODULE.md. Python standard library only."""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkmod_own as M                           # noqa: E402  (the module loader's checks, the region)

A2RX_MAGIC, A2RX_ABI, A2RX_SIZE, A2RX_F_RXONLY = 0x58523241, 1, 60, 1
# struct a2rx_exports on the card (32-bit pointers): 6 words, id, init, reset, fec72, decode49, reserved[4]
LAYOUT = '<6I5I4I'
CHECKS = {1: 'magic', 2: 'ABI', 3: 'size', 4: 'flags (must be receive only, A2RX_F_RXONLY, nothing else)',
          5: 'state does not fit the region', 6: 'an entry is missing or outside the code', 7: 'id', 8: 'reserved not 0'}


def table(path):
    """-> (fields, image, header values) with ABS32 relocations applied as at base 0 (pointers = image offsets)"""
    b = open(path, 'rb').read()
    (_, _, _, _, _, img, bss, entry, nrel, _, _, _, _, _) = struct.unpack_from('<IHHIIIIIIII16sII', b)
    image = bytearray(b[M.HDR_SIZE:M.HDR_SIZE + img])
    rels = [struct.unpack_from('<I', b, M.HDR_SIZE + img + 4 * k)[0] for k in range(nrel)]
    absw = {r & M.OFF_MASK for r in rels if r >> 30 == M.T_ABS32}
    if entry + A2RX_SIZE > img:
        return None, image, (img, bss, entry, absw)
    return struct.unpack_from(LAYOUT, image, entry), image, (img, bss, entry, absw)


def check(path):
    probs = M.check(path)
    if probs:
        return ['module loader: ' + p for p in probs]
    f, image, (img, bss, entry, absw) = table(path)
    if f is None:
        return ['export table runs past the image (entry 0x%x, image %d)' % (entry, img)]
    magic, abi, size, state, flags, version, idp, init, reset, fec72, dec49 = f[:11]
    res = f[11:]
    out = []
    if magic != A2RX_MAGIC: out.append('check 1, %s: 0x%08x (want "A2RX" = 0x%08x)' % (CHECKS[1], magic, A2RX_MAGIC))
    if abi != A2RX_ABI: out.append('check 2, %s: %d (want %d)' % (CHECKS[2], abi, A2RX_ABI))
    if size != A2RX_SIZE: out.append('check 3, %s: %d (want %d)' % (CHECKS[3], size, A2RX_SIZE))
    if flags != A2RX_F_RXONLY: out.append('check 4, %s: 0x%x' % (CHECKS[4], flags))
    free = M.T2_END - ((M.T2_BASE + img + bss + 63) & ~63)
    if state + 512 > free: out.append('check 5, %s: state_size %d + 512 (FRANKEN\'s audio frame) > %d B free after image + bss' % (CHECKS[5], state, free))
    for nm, p, w in (('init', init, 7), ('reset', reset, 8), ('fec72', fec72, 9), ('decode49', dec49, 10)):
        if (p & ~1) >= img or entry + 4 * w not in absw:          # a null entry has no relocation
            out.append('check 6, %s: %s = 0x%x (not a relocated pointer into the image)' % (CHECKS[6], nm, p))
    if idp >= img or entry + 24 not in absw:
        out.append('check 7, %s: pointer 0x%x not into the image' % (CHECKS[7], idp))
    else:
        s = bytes(image[idp:idp + 32]); n = 0
        while n < len(s) and 32 <= s[n] < 127: n += 1
        if not 1 <= n <= 31 or n >= len(s) or s[n] != 0:
            out.append('check 7, %s: not a NUL-ended printable string of 1-31 characters' % CHECKS[7])
        else:
            print('%s: id "%s", version %d.%d, state %d of %d B free' % (path, s[:n].decode(), version >> 16, version & 0xffff, state, free))
    if any(res): out.append('check 8, %s: %s' % (CHECKS[8], list(res)))
    return out


def main(argv):
    if not argv:
        print(__doc__); return 2
    bad = 0
    for p in argv:
        probs = check(p)
        for x in probs:
            print('%s: FAIL %s' % (p, x))
        if not probs:
            print('%s: AMBE2RX export table ok' % p)
        bad |= bool(probs)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
