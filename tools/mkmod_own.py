#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""mkmod_own.py - pack a linked module ELF (apps/common/mod.ld, -Wl,--emit-relocs) into a B-ICAT .MOD file.

Sources (own): bicat/runtime/mod.c (x_mod_load: header checks, region, typed relocations, CRC, bss, exports),
bicat/runtime/loader.c (bicat_crc32), apps/common/app_api.h (struct icap_header), docs/SIZE_AND_STORAGE.md 4b,
LESSONS_LEARNED.md 2026-11-25 (linker veneers are not relocated), the ELF32 and ARM ELF specifications (System V
gABI ch. 4; ARM IHI 0044 "ELF for the Arm Architecture", relocation codes and MOVW/MOVT encodings),
docs/rewrite/mkmod.md. Python standard library only.

File: 64-byte header (flags bit 31 = code module) + image (linked at 0) + one u32 per relocation, ascending:
    bits 0..29  image offset
    bits 30..31 type: 0 = ABS32 word (word += base), 1 = Thumb MOVT (imm16 += base >> 16),
                      2 = ARM MOVT (imm16 += base >> 16); MOVW needs nothing (the base is 64 KB-aligned)
mod.c loads the image at 0x20870000, applies the list, zeroes the bss, checks CRC-32 over image + list and returns
image + entry_off as the module's export table.

usage: mkmod_own.py module.elf OUT.MOD --name NAME
       mkmod_own.py check FILE.MOD...
"""
import argparse
import struct
import sys
import zlib

MAGIC = 0x50414349                         # "ICAP" (app_api.h ICAP_MAGIC)
HDR_SIZE = 64                              # mod.c: exactly 64, no extension
MODF_TYPED = 0x80000000                    # mod.c MODF_TYPED: flags bit 31, the app loader refuses it
T2_BASE, T2_END = 0x20870000, 0x208ae000   # mod.c: the module region
REGION = T2_END - T2_BASE                  # 0x3e000 = 248 KB
OFF_MASK = 0x3fffffff
T_ABS32, T_THM_MOVT, T_ARM_MOVT = 0, 1, 2

SHF_ALLOC = 0x2
SHT_SYMTAB, SHT_RELA, SHT_NOBITS, SHT_REL = 2, 4, 8, 9
SHN_UNDEF, SHN_ABS = 0, 0xfff1
# ARM IHI 0044, relocation codes
R_ARM_ABS32, R_ARM_TARGET1 = 2, 38
R_ARM_MOVW_ABS_NC, R_ARM_MOVT_ABS = 43, 44
R_ARM_THM_MOVW_ABS_NC, R_ARM_THM_MOVT_ABS = 47, 48
# place-relative (or no-op): right wherever the image lands, as long as the target moves with it
R_PCREL = {0: 'NONE', 1: 'PC24', 3: 'REL32', 4: 'LDR_PC_G0', 10: 'THM_CALL', 11: 'THM_PC8', 28: 'CALL',
           29: 'JUMP24', 30: 'THM_JUMP24', 40: 'V4BX', 42: 'PREL31', 45: 'MOVW_PREL_NC', 46: 'MOVT_PREL',
           49: 'THM_MOVW_PREL_NC', 50: 'THM_MOVT_PREL', 51: 'THM_JUMP19', 53: 'THM_ALU_PREL_11_0',
           54: 'THM_PC12', 102: 'THM_JUMP11', 103: 'THM_JUMP8'}
R_ABS_BAD = {5: 'ABS16', 6: 'ABS12', 8: 'ABS8'}

# mod_load's answers (app_api.h ICAP_E_*), for `check`
E_ARG, E_IO = 'ICAP_E_ARG (-1)', 'ICAP_E_IO (-3)'


def die(msg):
    sys.stderr.write('mkmod_own: ' + msg + '\n')
    sys.exit(1)


class Elf:
    """The few parts of an ELF32 little-endian ARM executable the packer needs."""

    def __init__(self, path):
        self.b = b = open(path, 'rb').read()
        if b[:4] != b'\x7fELF' or b[4] != 1 or b[5] != 1:
            die(path + ': not a 32-bit little-endian ELF file')
        (self.type, machine, _, self.entry, _, shoff, _, _, _, _, shentsize, shnum,
         shstrndx) = struct.unpack_from('<HHIIIIIHHHHHH', b, 16)
        if machine != 40:
            die(path + ': not an ARM ELF file')
        if self.type != 2:
            die(path + ': not a linked executable (ET_EXEC)')
        self.sh = []
        for i in range(shnum):
            name, typ, flags, addr, off, size, link, info, _, entsize = struct.unpack_from(
                '<IIIIIIIIII', b, shoff + i * shentsize)
            self.sh.append(dict(i=i, nameoff=name, type=typ, flags=flags, addr=addr, off=off, size=size,
                                link=link, info=info, entsize=entsize))
        strtab = self.sh[shstrndx]
        for s in self.sh:
            s['name'] = self.cstr(strtab['off'] + s['nameoff'])
        self.syms = self._symbols()

    def cstr(self, off):
        return self.b[off:self.b.index(b'\0', off)].decode('latin-1')

    def data(self, s):
        return self.b[s['off']:s['off'] + s['size']]

    def _symbols(self):
        """per symbol table section index: list of (name, value, shndx), in table order"""
        out = {}
        for s in self.sh:
            if s['type'] != SHT_SYMTAB:
                continue
            strs = self.sh[s['link']]['off']
            tab = []
            for k in range(s['size'] // 16):
                name, value, _, _, _, shndx = struct.unpack_from('<IIIBBH', self.b, s['off'] + k * 16)
                tab.append((self.cstr(strs + name), value, shndx))
            out[s['i']] = tab
        return out

    def all_symbols(self):
        return [x for tab in self.syms.values() for x in tab]


# ---- instruction fields (ARM ARM: MOVW/MOVT encodings T3/T1 and A2/A1) -------------------------------------------

def thm_is_movt(h0, h1):
    return (h0 & 0xfbf0) == 0xf2c0 and not (h1 & 0x8000)


def thm_is_movw(h0, h1):
    return (h0 & 0xfbf0) == 0xf240 and not (h1 & 0x8000)


def arm_is_movt(w):
    return (w & 0x0ff00000) == 0x03400000


def arm_is_movw(w):
    return (w & 0x0ff00000) == 0x03000000


def thm_imm16(h0, h1):
    return (h0 & 0xf) << 12 | ((h0 >> 10) & 1) << 11 | ((h1 >> 12) & 7) << 8 | (h1 & 0xff)


def arm_imm16(w):
    return ((w >> 4) & 0xf000) | (w & 0xfff)


# ---- veneers ------------------------------------------------------------------------------------------------------

# Absolute veneer forms carry the target address in a literal that --emit-relocs does not list
# (LESSONS_LEARNED 2026-11-25): ARM "ldr pc, [pc, #-4]; .word addr", Thumb-2 "ldr.w pc, [pc, #0]; .word addr",
# Thumb-1 "bx pc; nop; ldr pc, [pc, #-4]". The position-independent forms (-Wl,--pic-veneer) compute the target
# from pc and are fine anywhere.
def veneer_is_absolute(img, addr):
    a = addr & ~1
    w = lambda o: struct.unpack_from('<I', img, a + o)[0] if a + o + 4 <= len(img) else None
    h = lambda o: struct.unpack_from('<H', img, a + o)[0] if a + o + 2 <= len(img) else None
    if w(0) == 0xe51ff004:                          # ARM ldr pc, [pc, #-4]
        return True
    if h(0) == 0xf8df and h(2) is not None and (h(2) & 0xf000) == 0xf000:   # Thumb-2 ldr.w pc, [pc, #imm]
        return True
    if h(0) == 0x4778 and w(4) == 0xe51ff004:       # Thumb bx pc; nop; ARM ldr pc, [pc, #-4]
        return True
    return False


# ---- pack ---------------------------------------------------------------------------------------------------------

def pack(elf_path, out_path, name, models, abi, stack):
    e = Elf(elf_path)
    alloc = [s for s in e.sh if s['flags'] & SHF_ALLOC and s['size']]
    if not alloc:
        die('no loadable sections')
    load = [s for s in alloc if s['type'] != SHT_NOBITS]
    zero = [s for s in alloc if s['type'] == SHT_NOBITS]
    if min(s['addr'] for s in alloc) != 0:
        die('the image must be linked at 0 (use apps/common/mod.ld)')
    img_end = max(s['addr'] + s['size'] for s in load)
    load_size = (img_end + 3) & ~3
    for s in zero:
        if s['addr'] < img_end:
            die('bss section %s lies inside the image: it must come last' % s['name'])
    bss_end = max([load_size] + [s['addr'] + s['size'] for s in zero])
    bss_end = (bss_end + 3) & ~3
    bss_size = bss_end - load_size

    image = bytearray(load_size)
    for s in load:
        image[s['addr']:s['addr'] + s['size']] = e.data(s)

    syms = e.all_symbols()

    def where(off):
        best = max(((v & ~1, n) for n, v, sh in syms if sh and sh < 0xff00 and (v & ~1) <= off and n
                    and not n.startswith('$')), default=(0, '?'))
        return '%s+0x%x' % (best[1], off - best[0])

    for n, v, sh in syms:
        if n.endswith(('_from_arm', '_from_thumb', '_veneer')) and sh and sh < 0xff00 and v < load_size:
            if veneer_is_absolute(image, v):
                die('absolute linker veneer %s at 0x%x: its target address is never rebased '
                    '(link with -Wl,--pic-veneer)' % (n, v & ~1))

    # relocations: --emit-relocs keeps them in the executable; r_offset is the link address of the place
    by_index = {s['i']: s for s in e.sh}
    entries = {}
    for r in e.sh:
        if r['type'] == SHT_RELA:
            die('RELA relocations in %s: not produced for ARM, not supported' % r['name'])
        if r['type'] != SHT_REL:
            continue
        tgt = by_index.get(r['info'])
        if not tgt or not tgt['flags'] & SHF_ALLOC or not tgt['size']:
            continue                                       # debug info, discarded sections
        symtab = e.syms.get(r['link'], [])
        data = e.data(r)
        for k in range(0, len(data), 8):
            off, info = struct.unpack_from('<II', data, k)
            typ, si = info & 0xff, info >> 8
            sname, sval, sndx = symtab[si] if si < len(symtab) else ('?', 0, 1)
            fixed = si and sndx in (SHN_ABS, SHN_UNDEF)    # target does not move with the module
            place = '0x%x (%s)' % (off, where(off))
            if tgt['type'] == SHT_NOBITS:
                die('relocation in bss section %s at %s' % (tgt['name'], place))
            if typ in R_PCREL:
                if fixed and typ:
                    die('%s at %s refers to %s symbol %s: a place-relative reference to a fixed address breaks '
                        'when the module moves' % (R_PCREL[typ], place, 'an absolute' if sndx else 'an undefined',
                                                   sname))
                continue
            if fixed:
                if sndx == SHN_UNDEF:
                    die('relocation to undefined symbol %s at %s' % (sname, place))
                continue                                   # absolute symbol: the linked value is final
            if typ in (R_ARM_ABS32, R_ARM_TARGET1):
                if off & 3 or off + 4 > load_size:
                    die('absolute word at %s is not an aligned image word' % place)
                # unlike loader.c, mod.c does not test the word's value: S + A past the module (an addend, &a[N])
                # is rebased just as correctly by word += base
                kind = T_ABS32
            elif typ in (R_ARM_THM_MOVW_ABS_NC, R_ARM_THM_MOVT_ABS):
                if off & 1 or off + 4 > load_size:
                    die('Thumb MOVW/MOVT at %s is not inside the image' % place)
                h0, h1 = struct.unpack_from('<HH', image, off)
                if typ == R_ARM_THM_MOVW_ABS_NC:
                    if not thm_is_movw(h0, h1):
                        die('THM_MOVW_ABS_NC at %s is not a MOVW instruction' % place)
                    continue                               # low half of a 64 KB-aligned base is 0
                if not thm_is_movt(h0, h1):
                    die('THM_MOVT_ABS at %s is not a MOVT instruction' % place)
                kind = T_THM_MOVT
            elif typ in (R_ARM_MOVW_ABS_NC, R_ARM_MOVT_ABS):
                if off & 3 or off + 4 > load_size:
                    die('ARM MOVW/MOVT at %s is not an aligned image word' % place)
                w = struct.unpack_from('<I', image, off)[0]
                if typ == R_ARM_MOVW_ABS_NC:
                    if not arm_is_movw(w):
                        die('MOVW_ABS_NC at %s is not a MOVW instruction' % place)
                    continue
                if not arm_is_movt(w):
                    die('MOVT_ABS at %s is not a MOVT instruction' % place)
                kind = T_ARM_MOVT
            else:
                die('relocation type %s at %s cannot be rebased by mod.c' % (R_ABS_BAD.get(typ, str(typ)), place))
            if off > OFF_MASK:
                die('offset 0x%x does not fit 30 bits' % off)
            if entries.get(off, kind) != kind:
                die('two different relocations at %s' % place)
            entries[off] = kind
    rel_words = sorted(off | kind << 30 for off, kind in entries.items())   # ascending u32: by type, then offset
    rel_bytes = b''.join(struct.pack('<I', w) for w in rel_words)

    if e.entry >= load_size:
        die('entry (export table) 0x%x is outside the image' % e.entry)
    if bss_end > REGION or load_size + len(rel_bytes) > REGION:
        die('%s: image %d + bss %d (relocations %d) does not fit the %d-byte module region' % (
            name, load_size, bss_size, len(rel_bytes), REGION))
    nm = name.encode('ascii')
    if not 0 < len(nm) <= 15:
        die('--name must be 1..15 ASCII characters')

    crc = zlib.crc32(bytes(image) + rel_bytes) & 0xffffffff
    hdr = struct.pack('<IHHIIIIIIII16sII', MAGIC, abi, HDR_SIZE, models, 0, load_size, bss_size, e.entry,
                      len(rel_words), stack, crc, nm, MODF_TYPED, 0)
    assert len(hdr) == HDR_SIZE
    with open(out_path, 'wb') as f:
        f.write(hdr + bytes(image) + rel_bytes)
    n = [sum(1 for w in rel_words if w >> 30 == t) for t in (0, 1, 2)]
    print('%s: image %d + bss %d = %d of %d B, exports at 0x%x, relocs %d (abs32 %d, thumb movt %d, arm movt %d), '
          'crc %08x' % (out_path, load_size, bss_size, bss_end, REGION, e.entry, len(rel_words), n[0], n[1], n[2],
                        crc))


# ---- check --------------------------------------------------------------------------------------------------------

def check(path):
    """mod.c's checks on a finished .MOD (what x_mod_load would answer), then sanity checks mod.c does not make.
    Returns a list of problems (empty = loads)."""
    b = open(path, 'rb').read()
    if len(b) < HDR_SIZE:
        return [E_IO + ': shorter than a header']
    (magic, abi, hsz, models, _, img, bss, entry, nrel, stack, crc, name, flags,
     _) = struct.unpack_from('<IHHIIIIIIII16sII', b)
    if magic != MAGIC or hsz != HDR_SIZE or not flags & MODF_TYPED:
        return [E_ARG + ': not a module header (magic, header size 64, flags bit 31)']
    rel, bss_end = nrel * 4, img + bss
    if img & 3 or entry >= img or bss_end > REGION or img + rel > REGION:
        return [E_ARG + ': image %d / entry %d / bss end %d / image + relocations %d vs region %d' % (
            img, entry, bss_end, img + rel, REGION)]
    if len(b) < HDR_SIZE + img + rel:
        return [E_IO + ': file ends early (%d < %d)' % (len(b), HDR_SIZE + img + rel)]
    image, rels = b[HDR_SIZE:HDR_SIZE + img], b[HDR_SIZE + img:HDR_SIZE + img + rel]
    if zlib.crc32(image + rels) & 0xffffffff != crc:
        return [E_IO + ': CRC mismatch']
    bad, warn = [], []
    for k in range(nrel):
        r = struct.unpack_from('<I', rels, 4 * k)[0]
        off, t = r & OFF_MASK, r >> 30
        if off + 4 > img:
            return [E_ARG + ': relocation %d at 0x%x outside the image' % (k, off)]
        if t == 3:
            return [E_ARG + ': relocation %d has type 3' % k]
        # not checked by mod.c: would load, but the code would be wrong
        if t == T_ABS32:
            if off & 3:
                bad.append('ABS32 %d at 0x%x is not word-aligned' % (k, off))
            elif struct.unpack_from('<I', image, off)[0] > bss_end:
                warn.append('ABS32 %d at 0x%x = 0x%x lies past the module (fine if it is S + addend)' % (
                    k, off, struct.unpack_from('<I', image, off)[0]))
        elif t == T_THM_MOVT:
            h0, h1 = struct.unpack_from('<HH', image, off)
            if off & 1 or not thm_is_movt(h0, h1):
                bad.append('Thumb MOVT %d at 0x%x is not a MOVT.W instruction' % (k, off))
            elif thm_imm16(h0, h1) > bss_end >> 16:
                warn.append('Thumb MOVT %d at 0x%x: high half 0x%x past the module' % (k, off, thm_imm16(h0, h1)))
        else:
            w = struct.unpack_from('<I', image, off)[0]
            if off & 3 or not arm_is_movt(w):
                bad.append('ARM MOVT %d at 0x%x is not a MOVT instruction' % (k, off))
            elif arm_imm16(w) > bss_end >> 16:
                warn.append('ARM MOVT %d at 0x%x: high half 0x%x past the module' % (k, off, arm_imm16(w)))
        if k and r <= struct.unpack_from('<I', rels, 4 * k - 4)[0]:
            warn.append('relocation words not ascending / duplicate at %d (mod.c does not mind)' % k)
    if len(b) != HDR_SIZE + img + rel:
        warn.append('%d bytes after the relocation table (not read)' % (len(b) - HDR_SIZE - img - rel))
    for w in warn[:5]:
        sys.stderr.write('%s: warning: %s\n' % (path, w))
    if bad:
        return bad[:10]
    n = [sum(1 for k in range(nrel) if struct.unpack_from('<I', rels, 4 * k)[0] >> 30 == t) for t in (0, 1, 2)]
    print('%s: ok  %s, image %d + bss %d = %d of %d B, exports at 0x%x, relocs %d (abs32 %d, thumb movt %d, '
          'arm movt %d), crc %08x, free after it %d B' % (
              path, name.split(b'\0')[0].decode('ascii', 'replace'), img, bss, bss_end, REGION, entry, nrel,
              n[0], n[1], n[2], crc, T2_END - ((T2_BASE + bss_end + 63) & ~63)))
    return []


def main():
    if len(sys.argv) > 1 and sys.argv[1] == 'check':
        if len(sys.argv) < 3:
            die('usage: mkmod_own.py check FILE.MOD...')
        failed = 0
        for p in sys.argv[2:]:
            for msg in check(p):
                sys.stderr.write('%s: %s\n' % (p, msg))
                failed = 1
        sys.exit(failed)
    ap = argparse.ArgumentParser(description='pack a module ELF into a B-ICAT .MOD (or: mkmod_own.py check FILE...)')
    ap.add_argument('elf')
    ap.add_argument('out')
    ap.add_argument('--name', required=True, help='module name, up to 15 characters (shown as ctl.mod_name)')
    # header fields mod.c does not read; written as the .APP header would carry them
    ap.add_argument('--models', type=lambda v: int(v, 0), default=1, help='model bits (not read by mod.c)')
    ap.add_argument('--abi', type=int, default=3, help='ABI field (not read by mod.c)')
    ap.add_argument('--stack', type=lambda v: int(v, 0), default=0, help='stack field (not read by mod.c)')
    a = ap.parse_args()
    pack(a.elf, a.out, a.name, a.models, a.abi, a.stack)


if __name__ == '__main__':
    main()
