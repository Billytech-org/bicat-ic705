#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Tiny ELF32 little-endian reader for the B-ICAT tools (no pyelftools: ~/.local does not survive a container
rebuild). Sections and symbols only - what make_image_own.py, check_ram_rule.py and tests/ramtest need.

    e = Elf('bicat/runtime/bicat.elf'); e.sym['__bss_end__']; e.sections ('.bss', addr, size, type, flags) ...
"""
import struct

SHT_NOBITS = 8
SHF_WRITE, SHF_ALLOC, SHF_EXEC = 1, 2, 4


class Elf:
    def __init__(self, path):
        self.path = path
        b = open(path, 'rb').read()
        if b[:4] != b'\x7fELF' or b[4] != 1 or b[5] != 1:
            raise ValueError(f'{path}: not a 32-bit little-endian ELF')
        shoff, = struct.unpack_from('<I', b, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from('<HHH', b, 0x2e)
        raw = [struct.unpack_from('<IIIIIIIIII', b, shoff + i * shentsize) for i in range(shnum)]
        names = raw[shstrndx]

        def cstr(off):
            return b[off:b.index(b'\0', off)].decode()
        self.sections = []                      # (name, addr, size, type, flags, offset)
        for name, typ, flags, addr, off, size, link, info, align, entsize in raw:
            self.sections.append((cstr(names[4] + name), addr, size, typ, flags, off))
        self.sym = {}                           # name -> value (first definition wins)
        self.symbols = []                       # (name, value, size, type) for every defined symbol
        for i, (name, typ, flags, addr, off, size, link, info, align, entsize) in enumerate(raw):
            if typ != 2:                        # SHT_SYMTAB
                continue
            stroff = raw[link][4]
            for k in range(size // 16):
                st_name, value, ssize, sinfo, other, shndx = struct.unpack_from('<IIIBBH', b, off + k * 16)
                if not st_name or shndx == 0:
                    continue
                n = cstr(stroff + st_name)
                self.symbols.append((n, value, ssize, sinfo & 15))
                self.sym.setdefault(n, value)
        self._b = b

    def section(self, name):
        for s in self.sections:
            if s[0] == name:
                return s
        return None

    def alloc_sections(self):
        """every section that occupies memory at run time: (name, addr, size, is_nobits)"""
        return [(n, a, sz, t == SHT_NOBITS) for n, a, sz, t, f, o in self.sections if f & SHF_ALLOC and sz]

    def bytes_at(self, name):
        n, a, sz, t, f, o = self.section(name)
        return b'' if t == SHT_NOBITS else self._b[o:o + sz]


def bss_range(elf):
    """(__bss_start__, __bss_end__) of a B-ICAT runtime ELF; ValueError if the linker script does not define them"""
    s, e = elf.sym.get('__bss_start__'), elf.sym.get('__bss_end__')
    if s is None or e is None:
        raise ValueError('bicat.elf has no __bss_start__/__bss_end__ (bicat.ld older than 1c7955a?)')
    return s, e
