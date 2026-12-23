#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Port B-ICAT's Icom addresses from one firmware variant to another, and check the table.

  fwport.py [--fw J140|E141|J141] [--e SOURCE.dat] [--dat TARGET.dat] [--check | --write] [-v]

The source is fwaddr.PORT_FROM[fw]: J140 and E141 come from E140, J141 from J140 (docs/J140.md, docs/F141.md).
Same-region ports (E141, J141) also port the 'reg' rows. For a 1.41 target the Icom RAM rows (fwaddr.RAM) are
ported too: Icom moved part of its RAM in 1.41, so every RAM literal of the source image is paired with the same
literal slot in the target (aligned by the anchors below); a RAM row takes the value its literals agree on, and a
'lit' row must hold the paired value.

Reads both official files (decoded with tools/bicatpatch; nothing is written but bicat/bind/fwaddr.py with --write),
and for every row of bicat/bind/fwaddr.py finds the address in the other image:

1. Hint: unique 16-byte sequences of the E image found once in the other image give the local shift (Icom's J build
   is the same code with blocks of other length, so the shift is piecewise constant: +0 .. +244 .. -228 .. -800).
2. Match: the bytes around the E address (-96 .. +160) are compared with the other image at every shift within
   +-0x800 of the hints, with what legitimately differs masked: ARM B/BL/BLX offsets (the low 24 bits), Thumb BL / B.W
   pairs, and words that point into the code (they move with it). Best score must be >= 97 % and lead the next
   candidate by 15 points.
3. Callers: a function must have as many BL/BLX calls and code-pointer literals in the other image as in E140.
4. Meaning, per kind: a BL site's target must be the ported callee; a patched site word must be the same instruction;
   a literal must hold the same value (Icom's RAM did not move); a vector literal, the abort loop "b ." and the
   address itself must be unchanged where the table says so; a 'ret' row is its site + 4.

--check (default): the J column in fwaddr.py must equal what this finds (exit 1 otherwise).
--write: put what this finds into the J column (only if every row passes).
The bind table, hook sites and the runtime's addresses are then generated per variant from fwaddr.py
(bicat/bind/gen_bind.py --fw, tools/make_image_own.py --fw). docs/J140.md has the method and the results."""
import argparse
import bisect
import os
import re
import struct
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'tools'))
sys.path.insert(0, os.path.join(REPO, 'bicat', 'bind'))
import bicatpatch as bp            # noqa: E402
import fwaddr                      # noqa: E402

BASE = 0x20005000
DATS = {v: f['dat'] for v, f in fwaddr.FIRMWARE.items()}
MAIN_MD5 = {v: f['main_md5'] for v, f in fwaddr.FIRMWARE.items()}
RAM_LO, RAM_HI = 0x20380000, 0x20a00000
BEFORE, AFTER = 96, 160
SEARCH = 0x800
MASK_RAM = False                   # 1.41 targets: Icom moved RAM, so RAM pointers in a window may legitimately differ
B_SELF = 0xeafffffe                # "b ."


def load(path, fw):
    import hashlib
    img = bp.decode_main(bp.open_container(open(path, 'rb').read()))
    assert hashlib.md5(img).hexdigest() == MAIN_MD5[fw], f'{path}: not the official {fw} main image'
    return img


def anchors(e, j, L=16):
    """[(e_off, delta)] from 16-byte sequences unique in j (2-aligned), looked up at 4-aligned e offsets"""
    idx, dup = {}, set()
    for o in range(0, len(j) - L, 2):
        k = j[o:o + L]
        if k in idx:
            dup.add(k)
        else:
            idx[k] = o
    for k in dup:
        idx.pop(k, None)
    out = []
    for o in range(0, len(e) - L, 4):
        k = e[o:o + L]
        if k in idx and k.count(k[0]) != L:
            out.append((o, idx[k] - o))
    return out


def mask_of(e, lo, hi):
    """per byte of e[lo:hi]: 1 = compare, 0 = may legitimately differ"""
    lo, hi = max(0, lo), min(len(e), hi)
    m = bytearray(b'\x01' * (hi - lo))
    end = BASE + len(e)
    for o in range((lo + 3) & ~3, hi - 3, 4):
        w = struct.unpack_from('<I', e, o)[0]
        if (w >> 25) & 7 == 5:                                   # ARM B / BL / BLX imm: offset moves
            m[o - lo:o - lo + 3] = b'\0\0\0'
        if BASE <= (w & ~1) < end or MASK_RAM and RAM_LO <= w < RAM_HI:   # code (or, 1.41, RAM) pointer: moves
            m[o - lo:o - lo + 4] = b'\0\0\0\0'
    for o in range((lo + 1) & ~1, hi - 3, 2):                    # Thumb BL / BLX / B.W pairs
        h1, h2 = struct.unpack_from('<HH', e, o)
        if (h1 & 0xf800) == 0xf000 and (h2 & 0xc000) == 0xc000 or (h1 & 0xf800) == 0xf000 and (h2 & 0xd000) == 0x9000:
            for k in range(4):
                if 0 <= o - lo + k < len(m):
                    m[o - lo + k] = 0
    return m


# Per-row, per-variant acceptance of a known call-count difference: (refs in the source, refs in the variant, reason).
# Only exactly that pair passes; anything else still fails.
REFS_OVERRIDE = {
    ('sl_send', 'J140'): (4, 3, 'E140 count includes a data-table word at 0x2032c5ac that decodes as a BL to sl_send; the 3 real callers and all 44 instructions of the body match'),
    ('sl_send', 'E141'): (4, 3, 'same data-table false positive in E140; 3 real callers and all 44 instructions of the body match'),
}


def score(e, j, a, d, m, before=BEFORE):
    lo = max(0, a - BASE - before)
    n = tot = 0
    for i, keep in enumerate(m):
        if keep:
            tot += 1
            p, q = lo + i, lo + i + d
            if 0 <= q < len(j) and e[p] == j[q]:
                n += 1
    return n / tot if tot else 0.0


def w32(img, va):
    return struct.unpack_from('<I', img, va - BASE)[0]


def bl_target(word, va):
    """ARM BL / B target, or None"""
    if (word >> 25) & 7 != 5 or (word >> 28) == 0xf:
        return None
    off = word & 0xffffff
    if off & 0x800000:
        off -= 0x1000000
    return va + 8 + 4 * off


def xrefs(img):
    """{target: number of ARM BL/BLX and Thumb BL/BLX calls + code-pointer literals} over the whole image"""
    from collections import Counter
    c = Counter()
    end = BASE + len(img)
    for o in range(0, len(img) - 3, 4):
        w = struct.unpack_from('<I', img, o)[0]
        va = BASE + o
        if (w >> 25) & 7 == 5 and (w >> 24) & 1 or (w >> 25) == 0x7d:      # BL (any cond) / BLX imm
            off = w & 0xffffff
            off -= 0x1000000 if off & 0x800000 else 0
            t = va + 8 + 4 * off + ((w >> 23) & 2 if (w >> 28) == 0xf else 0)
            c[t] += 1
        if BASE <= w < end:
            c[w & ~1] += 1
    for o in range(0, len(img) - 3, 2):
        h1, h2 = struct.unpack_from('<HH', img, o)
        if (h1 & 0xf800) == 0xf000 and (h2 & 0xc000) == 0xc000:
            s_ = (h1 >> 10) & 1
            j1, j2 = (h2 >> 13) & 1, (h2 >> 11) & 1
            i1, i2 = 1 - (j1 ^ s_), 1 - (j2 ^ s_)
            off = (s_ << 24) | (i1 << 23) | (i2 << 22) | ((h1 & 0x3ff) << 12) | ((h2 & 0x7ff) << 1)
            off -= 1 << 25 if s_ else 0
            t = BASE + o + 4 + off
            if not h2 & 0x1000:
                t &= ~3
            c[t] += 1
    return c


def ram_pairs(e, j, anc, keys):
    """{RAM value in e: Counter(value in j)} over every RAM literal of e, at the anchor-aligned slot in j"""
    from collections import Counter, defaultdict
    pairs = defaultdict(Counter)
    for o in range(0, len(e) - 3, 4):
        w = struct.unpack_from('<I', e, o)[0]
        if not RAM_LO <= w < RAM_HI:
            continue
        i = bisect.bisect_right(keys, o) - 1
        if i < 0 or not 0 <= o + anc[i][1] < len(j) - 3:
            continue
        w2 = struct.unpack_from('<I', j, o + anc[i][1])[0]
        if RAM_LO <= w2 < RAM_HI:
            pairs[w][w2] += 1
    return pairs


def find(e, j, anc, keys, a, align, before=BEFORE, after=AFTER):
    """(address in j, best score, next score, local shift agrees). Where the next candidate is close (Icom's FS
    wrappers are copies of one template, 0x58 bytes apart), the window grows to +-1 KiB and the result must also be
    the local shift of the anchors."""
    i = bisect.bisect_right(keys, a - BASE)
    hints = {anc[k][1] for k in (i - 2, i - 1, i, i + 1) if 0 <= k < len(anc)}
    m = mask_of(e, a - BASE - before, a - BASE + after)
    cands = set()
    for h in hints:
        cands.update(range(h - SEARCH, h + SEARCH + 1, align))
    best = sorted(((score(e, j, a, d, m, before), d) for d in cands if d % align == 0), reverse=True)
    (s1, d1), (s2, d2) = best[0], best[1] if len(best) > 1 else (0.0, None)
    if s1 - s2 < 0.15 and before < 1024:
        return find(e, j, anc, keys, a, align, 1024, 1024)
    return a + d1, s1, s2, d1 in hints


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--fw', default='J140')
    ap.add_argument('--e', default=None, help='source .dat (default: the PORT_FROM variant\'s official file)')
    ap.add_argument('--dat', default=None)
    g2 = ap.add_mutually_exclusive_group()
    g2.add_argument('--check', action='store_true')
    g2.add_argument('--write', action='store_true')
    ap.add_argument('-v', action='store_true')
    g = ap.parse_args(argv)
    if g.fw not in fwaddr.PORT_FROM:
        raise SystemExit(f'--fw {g.fw}: one of {", ".join(fwaddr.PORT_FROM)}')
    src = fwaddr.PORT_FROM[g.fw]
    same_region = fwaddr.FIRMWARE[src]['tag'] == fwaddr.FIRMWARE[g.fw]['tag']
    e = load(g.e or DATS[src], src)
    j = load(g.dat or DATS[g.fw], g.fw)
    anc = anchors(e, j)
    keys = [o for o, _ in anc]
    print(f'fwport: {src} {len(e)} B, {g.fw} {len(j)} B, {len(anc)} unique anchors')
    global MASK_RAM
    MASK_RAM = g.fw.endswith('141')
    xe, xj = xrefs(e), xrefs(j)
    rp = ram_pairs(e, j, anc, keys)
    moved = sum(1 for w, c in rp.items() if c.most_common(1)[0][0] != w)
    print(f'fwport: {len(rp)} Icom RAM addresses in literals, {moved} at another address in {g.fw}')

    def ram_to(w):
        """(value in the target, share of the literals that agree) for a RAM value of the source"""
        c = rp.get(w)
        if not c:
            return None, 0.0
        v, n = c.most_common(1)[0]
        return v, n / sum(c.values())
    found, bad = {}, []
    rows = [(n, k, fwaddr.addr(n, src), (fwaddr.addr(n, g.fw) if g.fw in ('E140', 'J140') or n in fwaddr.PORTED.get(g.fw, {}) else None), w)
            for n, k, *_r, w in fwaddr.ADDR]
    for name, kind, ea, ja_tab, what in rows:
        align = 2 if kind == 'fn' and w32(e, ea) & 0xffff in (0xe92d,) or (kind == 'fn' and (w32(e, ea) >> 28) != 0xe) else 4
        if kind == 'ret' or kind == 'reg' and not same_region:  # reg: differs by design across regions (tests/regionscope)
            continue
        if kind == 'vec':                                        # same address: the window holds the build ID
            ja, s1, s2, local = ea, 1.0, 0.0, True               # and region tag, which differ; checked below
        else:
            ja, s1, s2, local = find(e, j, anc, keys, ea, align)
        why = []
        if s1 < 0.97:
            why.append(f'best match {s1:.1%}')
        if s1 - s2 < 0.15 and not (s1 - s2 >= 0.02 and s1 >= 0.99 and local):
            why.append(f'not unique ({s1:.1%} vs {s2:.1%})')
        we, wj = w32(e, ea), w32(j, ja)
        if kind == 'site':
            te = bl_target(we, ea)
            if te is not None:
                callee = next((n for n, k, a2, *_ in rows if a2 == te and k == 'fn'), None)
                if callee is None:
                    why.append(f'E140 BL target {te:#x} is not a fn row')
                elif callee in found and bl_target(wj, ja) != found[callee]:
                    why.append(f'BL goes to {bl_target(wj, ja)}, ported {callee} is {found[callee]:#x}')
                elif callee not in found:
                    why.append(f'callee {callee} must come before the site in fwaddr.ADDR')
            elif wj != we:
                why.append(f'stock word {wj:#010x}, E140 has {we:#010x}')
        if kind == 'lit' and RAM_LO <= we < RAM_HI:              # RAM pointer: must hold the paired RAM value
            want, share = ram_to(we)
            if wj != want:
                why.append(f'literal {wj:#010x}, {src} has {we:#010x} (paired RAM value {want})')
        elif kind in ('lit', 'vec') and wj != we:
            why.append(f'literal {wj:#010x}, {src} has {we:#010x}')
        if kind in ('vec',) and ja != ea:
            why.append('vector literal moved')
        if kind == 'loop' and not (we == B_SELF and wj == B_SELF):
            why.append('not "b ." in both')
        if kind == 'fn':
            mm = mask_of(e, ea - BASE, ea - BASE + 32)
            if any(mm[i] and e[ea - BASE + i] != j[ja - BASE + i] for i in range(32)):
                why.append('first 32 bytes differ (unmasked)')
        if kind == 'fn' and xe[ea] != xj[ja] and REFS_OVERRIDE.get((name, g.fw), (None, None))[:2] != (xe[ea], xj[ja]):
            why.append(f'{xe[ea]} calls / pointers in {src}, {xj[ja]} in {g.fw}')
        found[name] = ja
        st = 'ok' if not why else 'FAIL ' + '; '.join(why)
        if why:
            bad.append(name)
        if g.v or why:
            xr = f'  refs {xe[ea]}/{xj[ja]}' if kind == 'fn' else ''
            print(f'  {name:20} {kind:4} {src} {ea:#x} -> {ja:#x} ({ja - ea:+d})  {s1:6.1%} next {s2:6.1%}{xr}  {st}')
    for name, kind, ea, ja_tab, what in rows:                   # ret rows: site + 4
        if kind == 'ret':
            site = next(n for n, k, a2, *_ in rows if k == 'site' and a2 == ea - 4)
            found[name] = found[site] + 4
    ram_found = {}
    if g.fw.endswith('141'):                                    # Icom RAM rows (fwaddr.RAM), paired literals
        for name, a, what in fwaddr.RAM:
            v, share = ram_to(a)
            ok = v is not None and share >= 0.9
            ram_found[name] = v
            if not ok:
                bad.append(name)
            if g.v or not ok:
                print(f'  {name:20} ram  {src} {a:#x} -> {v if v is None else hex(v)} ({share:.0%} of {sum(rp.get(a, {}).values())} literals)'
                      + ('' if ok else '  FAIL: no unanimous literal pairing'))
    n_reg = 0 if same_region else sum(1 for r in fwaddr.ADDR if r[1] == 'reg')
    n_ok = len(fwaddr.ADDR) - n_reg - len(bad)
    print(f'fwport: {n_ok} of {len(fwaddr.ADDR) - n_reg} addresses found and checked in {g.fw}'
          + (f' ({n_reg} regional rows not ported: tests/regionscope)' if n_reg else '')
          + ('' if not bad else f'; FAILED: {", ".join(bad)}'))
    diff = [n for n, k, ea, ja_tab, w in rows if (k != 'reg' or same_region) and ja_tab != found.get(n)]
    diff += [n for n, a, w in fwaddr.RAM if ram_found and fwaddr.RAM_141.get(g.fw, {}).get(n) != ram_found[n]]
    if g.write and g.fw != 'J140':
        if bad:
            print('fwport: not written (failures)')
            return 1
        path = os.path.join(REPO, 'bicat', 'bind', 'fwaddr.py')
        text = open(path).read()
        head, rest = text.split('PORTED = {\n', 1)
        body, tail = rest.split('}\nRAM_141 = {\n', 1)
        rbody, tail = tail.split('}\n# ---- end of generated part', 1)
        cur = {k: v for k, v in fwaddr.PORTED.items() if k != g.fw}
        cur[g.fw] = {n: found[n] for n, *_ in fwaddr.ADDR}
        rcur = {k: v for k, v in fwaddr.RAM_141.items() if k != g.fw}
        rcur[g.fw] = ram_found
        fmt = lambda d: ''.join(f"    '{v}': {{\n" + ''.join(f"        '{n}': {a:#010x},\n" for n, a in d[v].items()) + '    },\n'
                                for v in sorted(d))
        open(path, 'w').write(head + 'PORTED = {\n' + fmt(cur) + '}\nRAM_141 = {\n' + fmt(rcur) + '}\n# ---- end of generated part' + tail)
        print(f'fwport: wrote the {g.fw} columns (PORTED, RAM_141) of {path} ({len(diff)} changed)')
        return 0
    if g.write:
        if bad:
            print('fwport: not written (failures)')
            return 1
        path = os.path.join(REPO, 'bicat', 'bind', 'fwaddr.py')
        src = open(path).read()
        for n, k, ea, ja_tab, w in fwaddr.ADDR:
            if k == 'reg':
                continue
            pat = re.compile(r"(\('%s',\s+'%s',\s+0x%08x,\s*)(None|0x[0-9a-f]{8})(,\s*)" % (re.escape(n), k, ea))
            src, c = pat.subn(lambda mo: mo.group(1) + '%#010x' % found[n] + mo.group(3).replace(',       ', ', '), src)
            assert c == 1, n
        open(path, 'w').write(src)
        print(f'fwport: wrote the {g.fw} column of {path} ({len(diff)} changed)')
        return 0
    if diff:
        print(f'fwport: table differs from what was found: {", ".join(diff)}')
        return 1
    if bad:
        return 1
    print('fwport: table OK')
    return 0


if __name__ == '__main__':
    sys.exit(main())
