#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""mkapp_own.py - pack a linked app ELF (apps/common/app.ld, -Wl,--emit-relocs) into a B-ICAT .APP file.

Sources (own): the checks and the layout of bicat/runtime/loader.c (load()), the extension read by
bicat/runtime/digi.c (bicat_digi_app_loaded), apps/common/app_api.h (struct icap_header), the ELF32 and ARM ELF
specifications (System V gABI ch. 4; ARM IHI 0044 "ELF for the Arm Architecture", relocation codes 4.6.1),
docs/rewrite/glue.md. Python standard library only.

File: 64-byte header [+ 32-byte extension] + image (linked at 0) + one u32 image offset per R_ARM_ABS32 word.
The loader adds the load address to each listed word, zeroes the bss, checks CRC-32 over image + offsets.

usage: mkapp_own.py app.elf OUT.APP --name NAME [--models 1] [--stack BYTES] [--abi 3] [--mode FT8] [--cap tune|dv]
       [--txmax S]   (API 35: the app's own TX limit, 1..600 s, header word rsv1; B-ICAT unkeys at the shorter of it and txmax)
       [--base ADDR --ovl OUT.OVL --ovl-run ADDR --ovl-max N --ovl-want SYMBOL]
Overlay mode (apps/beast/beast.ld, apps/beast/beastovl.h): the window is linked at --base (subtracted here) and the
.ovl section below it at --base - (APP_BASE - --ovl-run). Every R_ARM_ABS32 word in .ovl gets its run address here
(APP_BASE - --base added), the result is written to --ovl, its CRC-32 (with its word at offset 4 zero) goes to offset
4 and to the window's --ovl-want word. Refused: window code branching into .ovl, window words pointing into it, an
overlay bigger than --ovl-max, an .ovl not linked where --ovl-run puts it.
"""
import argparse
import struct
import sys
import zlib

MAGIC = 0x50414349                         # "ICAP"
HDR_SIZE, HDR_SIZE_EXT = 64, 96
WINDOW = 0x14000                           # 0x20831000 .. 0x20845000: classic 16 KB stack (loader.c APP_LIMIT)
WINDOW_BIG = 0x18000                       # .. 0x20849000 when the stack is carved from the heap (<= 64 KB)
STACK_CLASSIC, STACK_MAX = 0x4000, 0x10000
HEAP_SIZE = 0x18000                        # the 96 KB app heap at 0x207f8000 (loader.c HEAP_BASE)
RELOC_MAX = HEAP_SIZE - STACK_MAX          # the loader reads the relocation table to the heap's bottom, below any
                                           # big stack (loader.c RELOC_MAX; 2026-12-20, was the window's top)
CAPS = {'tune': 0x100, 'dv': 0x200}       # header flags bits 8..15, B-ICAT API 31 (bicat.h BICAT_CAP_*); dv: API 35
APP_BASE = 0x20831000                      # where the window runs (loader.c APP_BASE)
OVL_MAGIC = 0x4c564f4e                     # "NOVL": struct ovl_tab opens the overlay (apps/beast/beastovl.h)

SHF_ALLOC = 0x2
SHT_PROGBITS, SHT_SYMTAB, SHT_STRTAB, SHT_RELA, SHT_NOBITS, SHT_REL = 1, 2, 3, 4, 8, 9
R_ARM_ABS32, R_ARM_TARGET1 = 2, 38         # absolute words: the loader rebases them
# relative to the place or no-ops: correct wherever the image lands (IHI 0044 table 4-9 .. 4-12)
R_PCREL = {0: 'NONE', 1: 'PC24', 3: 'REL32', 4: 'LDR_PC_G0', 10: 'THM_CALL', 11: 'THM_PC8', 28: 'CALL',
           29: 'JUMP24', 30: 'THM_JUMP24', 40: 'V4BX', 42: 'PREL31', 45: 'MOVW_PREL_NC', 46: 'MOVT_PREL',
           49: 'THM_MOVW_PREL_NC', 50: 'THM_MOVT_PREL', 51: 'THM_JUMP19', 53: 'THM_ALU_PREL_11_0',
           54: 'THM_PC12', 102: 'THM_JUMP11', 103: 'THM_JUMP8'}
R_ABS_BAD = {5: 'ABS16', 6: 'ABS12', 8: 'ABS8', 43: 'MOVW_ABS_NC', 44: 'MOVT_ABS', 47: 'THM_MOVW_ABS_NC',
             48: 'THM_MOVT_ABS'}


def die(msg):
    sys.stderr.write('mkapp_own: ' + msg + '\n')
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
            name, typ, flags, addr, off, size, link, info, align, entsize = struct.unpack_from(
                '<IIIIIIIIII', b, shoff + i * shentsize)
            self.sh.append(dict(i=i, nameoff=name, type=typ, flags=flags, addr=addr, off=off, size=size,
                                link=link, info=info, entsize=entsize))
        strtab = self.sh[shstrndx]
        for s in self.sh:
            s['name'] = self.cstr(strtab['off'] + s['nameoff'])

    def cstr(self, off):
        return self.b[off:self.b.index(b'\0', off)].decode('latin-1')

    def data(self, s):
        return self.b[s['off']:s['off'] + s['size']]

    def symbols(self):
        out = []
        for s in self.sh:
            if s['type'] != SHT_SYMTAB:
                continue
            strs = self.sh[s['link']]['off']
            for k in range(s['size'] // 16):
                name, value, size, info, other, shndx = struct.unpack_from('<IIIBBH', self.b, s['off'] + k * 16)
                out.append((self.cstr(strs + name), value, shndx))
        return out


def pack(elf_path, out_path, name, models, stack, abi, mode, caps=0, base=0, ovl=None, ovl_run=0, ovl_max=0,
         ovl_want=None, txmax=0):
    if not 0 <= txmax <= 600:
        die('--txmax must be 1..600 s (0 = none)')
    e = Elf(elf_path)
    alloc = [s for s in e.sh if s['flags'] & SHF_ALLOC and s['size']]
    ovs = [s for s in alloc if s['name'] == '.ovl']
    alloc = [s for s in alloc if s['name'] != '.ovl']
    if ovs and not ovl:
        die('the ELF has an .ovl section: give --ovl FILE')
    if ovl and not ovs:
        die('--ovl: the ELF has no .ovl section')
    if not alloc:
        die('no loadable sections')
    load = [s for s in alloc if s['type'] != SHT_NOBITS]
    zero = [s for s in alloc if s['type'] == SHT_NOBITS]
    if min(s['addr'] for s in alloc) != base:
        die('the image must be linked at 0x%x (apps/common/app.ld; or --base)' % base)
    img_end = max(s['addr'] + s['size'] for s in load) - base
    load_size = (img_end + 3) & ~3
    for s in zero:
        if s['addr'] - base < img_end:
            die('bss section %s lies inside the image: it must come last' % s['name'])
    bss_end = max([load_size] + [s['addr'] - base + s['size'] for s in zero])
    bss_end = (bss_end + 3) & ~3
    bss_size = bss_end - load_size

    image = bytearray(load_size)
    for s in load:
        image[s['addr'] - base:s['addr'] - base + s['size']] = e.data(s)

    olo = ohi = 0
    oimg = bytearray()
    if ovl:
        olo = ovs[0]['addr']; ohi = olo + ovs[0]['size']; oimg = bytearray(e.data(ovs[0]))
        if olo != base - (APP_BASE - ovl_run):
            die('.ovl is linked at 0x%x, not at --base - (APP_BASE - --ovl-run) = 0x%x' % (
                olo, base - (APP_BASE - ovl_run)))
        if len(oimg) > ovl_max:
            die('%s: %d B do not fit the %d-byte overlay area (--ovl-max)' % (ovl, len(oimg), ovl_max))

    def in_ovl(v):
        return bool(ovl) and olo <= (v & ~1) < ohi

    syms = e.symbols()
    veneers = sorted({n for n, _, _ in syms if n.endswith(('_from_arm', '_from_thumb', '_veneer'))})
    if veneers:
        die('linker veneers %s: they carry absolute addresses the loader never rebases '
            '(make app_main ARM code, call Thumb code with BLX)' % ', '.join(veneers))

    def where(off):
        best = max(((v - base, n) for n, v, sh in syms if sh and base <= v <= base + off and n and not n.startswith('$')),
                   default=(0, '?'))
        return '%s+0x%x' % (best[1], off - best[0])

    # relocations: --emit-relocs keeps them in the executable; r_offset is then the link address of the word
    by_index = {s['i']: s for s in e.sh}
    offs = set()
    for r in e.sh:
        if r['type'] == SHT_RELA:
            die('RELA relocations in %s: not produced for ARM, not supported' % r['name'])
        if r['type'] != SHT_REL:
            continue
        tgt = by_index.get(r['info'])
        if not tgt or not tgt['flags'] & SHF_ALLOC or not tgt['size']:
            continue                                       # debug info, discarded sections
        data = e.data(r)
        for k in range(0, len(data), 8):
            r_offset, r_info = struct.unpack_from('<II', data, k)
            typ, symi = r_info & 0xff, r_info >> 8
            if ovl and tgt is ovs[0]:                      # the overlay: its words get their run address here
                if typ in R_PCREL:
                    continue
                if typ not in (R_ARM_ABS32, R_ARM_TARGET1):
                    die('relocation type %s at 0x%x in .ovl cannot be rebased' % (R_ABS_BAD.get(typ, str(typ)), r_offset))
                o = r_offset - olo
                v = struct.unpack_from('<I', oimg, o)[0]
                if not (in_ovl(v) or base <= v <= base + bss_end):
                    die('overlay word at 0x%x = 0x%x points outside the app' % (r_offset, v))
                struct.pack_into('<I', oimg, o, (v - base + APP_BASE) & 0xffffffff)
                continue
            off = r_offset - base
            if typ in R_PCREL:
                if ovl and symi and symi < len(syms) and in_ovl(syms[symi][1]):
                    die('window code at 0x%x (%s) branches into the overlay: call it through its table' % (
                        off, where(off)))
                continue
            if typ in (R_ARM_ABS32, R_ARM_TARGET1):
                if tgt['type'] == SHT_NOBITS:
                    die('absolute word in bss section %s' % tgt['name'])
                if off & 3 or off < 0 or off + 4 > load_size:
                    die('absolute word at 0x%x (%s) is not an aligned image word' % (off, where(off)))
                val = struct.unpack_from('<I', image, off)[0]
                if in_ovl(val):
                    die('absolute word at 0x%x (%s) = 0x%x points into the overlay' % (off, where(off), val))
                val -= base
                if val < 0 or val > bss_end:
                    die('absolute word at 0x%x (%s) = 0x%x points past the app (bss end 0x%x); '
                        'a constant address outside the image, e.g. &a[-N]' % (off, where(off), val + base, bss_end))
                struct.pack_into('<I', image, off, val)
                offs.add(off)
                continue
            die('relocation type %s at 0x%x (%s) cannot be rebased by the loader%s' % (
                R_ABS_BAD.get(typ, str(typ)), off, where(off),
                ' (build with -mword-relocations)' if typ in (43, 44, 47, 48) else ''))
    if ovl:                                                # build ID: CRC-32 of the final overlay, ID field zero
        if len(oimg) < 8 or struct.unpack_from('<I', oimg, 0)[0] != OVL_MAGIC:
            die('.ovl does not start with its table (magic NOVL): KEEP(*(.ovl.head)) first in the link script')
        struct.pack_into('<I', oimg, 4, 0)
        bid = zlib.crc32(bytes(oimg)) & 0xffffffff
        struct.pack_into('<I', oimg, 4, bid)
        hits = [v for n, v, sh in syms if sh and (n == ovl_want or n.startswith(ovl_want + '.'))]
        if len(hits) != 1:
            die('--ovl-want %s: %d symbols of that name' % (ovl_want, len(hits)))
        w = hits[0] - base
        if w & 3 or w < 0 or w + 4 > load_size:
            die('--ovl-want %s is not an initialised image word (give it a non-zero initialiser)' % ovl_want)
        struct.pack_into('<I', image, w, bid)
        with open(ovl, 'wb') as f:
            f.write(bytes(oimg))
    relocs = sorted(offs)
    rel_bytes = b''.join(struct.pack('<I', o) for o in relocs)

    entry = e.entry - base
    if entry < 0 or entry >= load_size:
        die('entry 0x%x is outside the image' % e.entry)
    if stack > STACK_MAX:
        die('stack %d is more than the loader gives (%d)' % (stack, STACK_MAX))
    window = WINDOW if stack <= STACK_CLASSIC else WINDOW_BIG
    if load_size + bss_size > window:
        die('%s: image %d + bss %d = %d does not fit the %d-byte app window' % (
            name, load_size, bss_size, load_size + bss_size, window))
    if len(rel_bytes) > RELOC_MAX:
        die('%s: relocation table %d B (%d relocations) is more than the loader\'s %d-byte heap scratch' % (
            name, len(rel_bytes), len(relocs), RELOC_MAX))

    nm = name.encode('ascii')
    if not 0 < len(nm) <= 15:
        die('--name must be 1..15 ASCII characters')
    ext = b''
    if mode is not None:
        m = mode.encode('ascii')
        if not 0 < len(m) <= 4:
            die('--mode must be 1..4 ASCII characters (digi.c reads the name only)')
        ext = m.ljust(32, b'\0')
    crc = zlib.crc32(bytes(image) + rel_bytes) & 0xffffffff
    hdr = struct.pack('<IHHIIIIIIII16sII', MAGIC, abi, HDR_SIZE_EXT if ext else HDR_SIZE, models, 0,
                      load_size, bss_size, entry, len(relocs), stack, crc, nm, caps, txmax)
    assert len(hdr) == HDR_SIZE
    with open(out_path, 'wb') as f:
        f.write(hdr + ext + bytes(image) + rel_bytes)
    print('%s: image %d + bss %d = %d of %d B, %d relocs, stack %d, crc %08x%s' % (
        out_path, load_size, bss_size, load_size + bss_size, window, len(relocs), stack, crc,
        ', %s %d of %d B, build %08x' % (ovl, len(oimg), ovl_max, bid) if ovl else ''))


def check(path):
    """Apply loader.c's checks to a finished .APP (host test); returns an error string or None."""
    b = open(path, 'rb').read()
    if len(b) < HDR_SIZE:
        return 'shorter than a header'
    (magic, abi, hsz, models, _, load_size, bss_size, entry, nrel, stack, crc, name, flags,
     rsv1) = struct.unpack_from('<IHHIIIIIIII16sII', b)
    if magic != MAGIC or hsz not in (HDR_SIZE, HDR_SIZE_EXT):
        return 'not an app header'
    if not models & 1:
        return 'not for the IC-705'
    if abi > 3:
        return 'needs ABI %d' % abi
    if flags & 1 or flags & 0x80000000:
        return 'split image or module'
    if stack > STACK_MAX:
        return 'stack too big'
    window = WINDOW if stack <= STACK_CLASSIC else WINDOW_BIG
    if load_size & 3 or entry >= load_size or load_size + bss_size > window:
        return 'does not fit the window'
    if 4 * nrel > RELOC_MAX:
        return 'relocation table %d B over the loader\'s %d-byte heap scratch' % (4 * nrel, RELOC_MAX)
    if len(b) != hsz + load_size + 4 * nrel:
        return 'file length %d != header + image + relocations %d' % (len(b), hsz + load_size + 4 * nrel)
    image, rel = b[hsz:hsz + load_size], b[hsz + load_size:]
    if zlib.crc32(image + rel) & 0xffffffff != crc:
        return 'CRC mismatch'
    for k in range(nrel):
        off = struct.unpack_from('<I', rel, 4 * k)[0]
        if off & 3 or off + 4 > load_size:
            return 'relocation %d outside the image' % k
        if struct.unpack_from('<I', image, off)[0] > load_size + bss_size:
            return 'relocation %d points past the app' % k
    caps = ''.join(' cap ' + k for k, v in sorted(CAPS.items()) if flags & v)
    if rsv1 >> 16 or (rsv1 & 0xffff) > 600:
        return 'header word 60 is not a TX limit (bits 0-15, <= 600 s)'
    caps += ' txmax %d s' % rsv1 if rsv1 else ''
    print('%s: ok  %s abi %d, image %d + bss %d, entry %d, %d relocs, stack %d, crc %08x%s' % (
        path, name.split(b'\0')[0].decode('ascii', 'replace'), abi, load_size, bss_size, entry, nrel, stack, crc, caps))
    return None


def main():
    if len(sys.argv) > 1 and sys.argv[1] == 'check':
        bad = [(p, e) for p in sys.argv[2:] for e in [check(p)] if e]
        for p, e in bad:
            sys.stderr.write('%s: %s\n' % (p, e))
        sys.exit(1 if bad else 0)
    ap = argparse.ArgumentParser(description='pack an app ELF into a B-ICAT .APP (or: mkapp_own.py check FILE...)')
    ap.add_argument('elf')
    ap.add_argument('out')
    ap.add_argument('--name', required=True, help='shown name, up to 15 characters')
    ap.add_argument('--models', type=lambda v: int(v, 0), default=1, help='model bits (1 = IC-705)')
    ap.add_argument('--stack', type=lambda v: int(v, 0), default=STACK_CLASSIC, help='stack bytes (<= 65536)')
    ap.add_argument('--abi', type=int, default=3, help='service table generation the app needs (<= 3)')
    ap.add_argument('--mode', help='decoder mode name (32-byte extension, read by B-ICAT digi.c)')
    ap.add_argument('--cap', action='append', default=[], choices=sorted(CAPS),
                    help='B-ICAT capability in the header flags (API 31): tune = may tune the main receiver; '
                         'dv = may hand D-STAR to the radio\'s DV mode (API 35, frnk_dv)')
    ap.add_argument('--txmax', type=int, default=0, help='API 35: the app\'s own transmit limit, s (1..600; 0 none)')
    hexint = lambda v: int(v, 0)
    ap.add_argument('--base', type=hexint, default=0, help='link address of the window (apps/beast/beast.ld APP_LINK)')
    ap.add_argument('--ovl', help='overlay output file (the .ovl section), e.g. NAV.OVL')
    ap.add_argument('--ovl-run', type=hexint, default=0, help='run address of the overlay area (OVL_RUN)')
    ap.add_argument('--ovl-max', type=hexint, default=0, help='size of the overlay area (OVL_MAX)')
    ap.add_argument('--ovl-want', default='ovl_want', help='window word that receives the overlay build ID')
    a = ap.parse_args()
    pack(a.elf, a.out, a.name, a.models, a.stack, a.abi, a.mode, sum(CAPS[c] for c in set(a.cap)),
         a.base, a.ovl, a.ovl_run, a.ovl_max, a.ovl_want, a.txmax)


if __name__ == '__main__':
    main()
