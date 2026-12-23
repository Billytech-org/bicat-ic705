#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""B-ICAT RAM rule, checked at link time (bicat/runtime/build.sh; docs/incident/HARDENING.md).

Rule: every RAM address the runtime uses must be DEFINED before the first hook can run, i.e. lie in
  - the loaded image (Icom's image, the zero fill, bicat.bin as written: text + data + .bss as zeros), or
  - a range Icom's start-up region table copies or zeroes (read from the table the walker will see), or
  - an ALLOW entry below: Icom-owned or self-initialised areas with a documented reason.
Checked: (1) every ALLOC section of bicat.elf (so every own variable), (2) every absolute RAM address in the code:
literal-pool loads and movw/movt pairs (objdump), and words in .data. The black-screen bug (1c7955a^: .bss not in
the blob, nothing clears it) fails check (1).

Second rule (2026-12-07, HARDENING.md section 7): defined is not enough, the RAM must also be OURS. Icom's reset code
puts the CPU's exception-mode stacks at the top of its zero-initialised RAM (read from the reset code of the image on
every run: UND / ABT / FIQ+IRQ / SYS, 0x20830a40-0x20830e40 in E140); that range is zeroed, so the first rule cannot
see a buffer there (the decoder lines of digi.c sat on it until 2026-12-07). Checked:
  (3) no own section, ALLOW entry, FIXED buffer or code address inside Icom's exception stacks;
  (4) every FIXED buffer (B-ICAT's #define'd RAM, not linked) lies inside one area B-ICAT owns (AREAS: the Tier-0
      carve, the tail after Icom's zero fill, the app window, tier 2) and overlaps no other buffer that can be in use
      at the same time; any other place is Icom-owned RAM;
  (5) every code address inside those areas falls in (or at the end of) a FIXED buffer: a new fixed buffer must be
      declared in FIXED (and docs/MEMORY_MOVES.md) before it builds.

usage: check_ram_rule.py [--fw E140|J140|E141|J141] [--elf bicat.elf] [--blob bicat.bin]
                         [--stock main.application.bin | --image bicat_main.bin] [--table builder|stock] [-v]
  --fw: Icom firmware variant (docs/J140.md): its hook sites, start-up table and bind table; the stock image must be
        that variant's (default build/<FW>/main.application.bin of this repo, or the main checkout's)
  --table builder (default): Icom's stock table plus the .bss entry tools/make_image_own.py adds
  --table stock: Icom's table only (the image as bicat/make_image.py and every release before 2026-12-06 built it)
  --image: read the table and the image extent from a built main image (the strongest form)
Exit 0 = rule holds, 1 = violation (printed), 2 = usage / input error."""
import argparse
import os
import re
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from bicat_elf import Elf, bss_range                                     # noqa: E402
import importlib.util                                                    # noqa: E402

RAM_LO, RAM_HI = 0x20000000, 0x20a00000
TC = os.environ.get('ARM_TC', '<work>/tools/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi/bin')


def load_mi():
    """tools/make_image_own.py's constants and table code (imported by path: it needs no bicatpatch for this)"""
    spec = importlib.util.spec_from_file_location('mio', os.path.join(HERE, 'make_image_own.py'))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


# Icom-owned or self-initialised RAM that is neither image nor cleared by Icom's start-up. Each needs a reason.
ALLOW = [
    (0x20000000, 0x20000001, 'bound', 'lower RAM bound of the CI-V DEV read/write check (civ.c); never dereferenced as state'),
    (0x20831000, 0x20849000, 'app window', 'app image + bss + ICAP stack area: loader.c reads the image from the card '
                                           'and zeroes the bss before the app runs (SIZE_AND_STORAGE.md section 1)'),
    (0x20830e40, 0x20830f30, 'sd paths', 'Tier-0 carve after the decoder lines, past the end of Icom\'s zero fill: 5 x 48 B '
                                         'paths of files opened with truncate (bicat/runtime/sd.h SD_PATHS). svc.c / rec.c write a '
                                         'slot when the file opens and read it only for that handle (card full: empty the file)'),
    (0x2084a400, 0x2084a800, 'Icom MMU', "Icom's second-level page table of the 0x208xxxxx megabyte, built by Icom's MMU "
                                         'set-up in the reset code; mod.c changes entries only for t2exec=1 (task)'),
]


# B-ICAT's fixed-address RAM buffers (#define'd in the runtime, not linked). (lo, hi, name, where, mode): mode 'all'
# buffers are always in use; 'normal' and 'hfA' (BICAT.CFG hfview=A decoders) never at the same time. Keep in step
# with bicat_ctl.h (carve map) and docs/MEMORY_MOVES.md; check (5) fails on an address here that is not declared.
FIXED = [
    (0x207f0000, 0x207f4000, 'RX ring', 'audio.c RING_BASE, 8192 samples', 'normal'),
    (0x207f0000, 0x207f2000, 'RX ring (hfview=A)', 'audio.c, 4096 samples', 'hfA'),
    (0x207f2000, 0x207f4000, 'TX ring (hfview=A)', 'tx.c', 'hfA'),
    (0x207f4000, 0x207f8000, 'TX ring', 'tx.c', 'normal'),
    (0x207f4000, 0x20810000, 'decoder heap (hfview=A)', 'loader.c heap_base', 'hfA'),
    (0x207f8000, 0x20810000, 'app heap', 'svc.c / loader.c HEAP_BASE, 96 KB', 'normal'),
    (0x20810000, 0x2082c200, 'overlay', 'overlay.c OV_BUF / builtin.c BUF, 480 x 120 x 2', 'all'),
    (0x2082c200, 0x2082c400, 'decoder lines', 'digi.c lines, 8 x 64 (2026-12-07; was 0x20830a40)', 'all'),
    (0x2082c400, 0x2082e400, 'speaker ring', 'spk.c, 4096 samples', 'all'),
    (0x2082e400, 0x2082e8c4, 'console', 'bicat_ctl.h bicat_con, 20 x 61', 'all'),
    (0x2082e900, 0x2082f100, 'log decode ring', 'bicat_ctl.h BICAT_LOG_DR', 'all'),
    (0x2082f100, 0x2082f200, 'log TX ring', 'bicat_ctl.h BICAT_LOG_TR', 'all'),
    (0x2082f200, 0x2082f400, 'SYSMON.CSV line', 'stats.c lbuf', 'all'),
    (0x2082f400, 0x20830400, 'task stack', 'task.c TASK_STACK, 4 KB', 'all'),
    (0x20830400, 0x208307b0, 'cursor save table', 'cursor.c P, 118 x 8', 'all'),
    (0x20830800, 0x20830a40, 'statistics block', 'stats.c, <= 576 B (static assert)', 'all'),
    (0x20830e40, 0x20830f30, 'sd paths', 'sd.h SD_PATHS, 5 x 48', 'all'),
    (0x20831000, 0x20849000, 'app window', 'loader.c', 'all'),
    (0x20870000, 0x208ae000, 'tier-2 region', 'mod.c T2_BASE..T2_END: modules, full screen (screen.c), t2 heap', 'all'),
]
# FIXED buffers whose END address the code names (a loop limit). Any other address at a buffer's end and inside no
# buffer is the start of something undeclared (check 5).
END_REFS = {'console', 'app window', 'tier-2 region'}
MODE_NAME = {0x11: 'FIQ', 0x12: 'IRQ', 0x13: 'SVC', 0x17: 'ABT', 0x1b: 'UND', 0x1f: 'SYS'}
POOL_END_LIT = 0x202d3b44           # Icom's malloc pool end literal (make_image_own.HOOKS moves it to the carve start);
                                    # E140 here, set per --fw in main() (fwaddr site_malloc_end; J140 0x202d3a64)
FW = 'E140'
APP_WINDOW, TIER2 = (0x20831000, 0x20849000), (0x20870000, 0x208ae000)


def icom_mode_stacks(img, mi):
    """Icom's exception-mode stacks, read from the reset code of a (stock or built) main image. The reset handler
    (vector 0) sets SP per mode with ldr r0,=top / msr CPSR_c,#mode / mov sp,r0 / sub r0,r0,#size, up to its first
    bl. Returns [(lo, hi, 'UND'), ...], highest first; the lowest (SYS, the start-up stack of the walker) reaches down to
    Icom's old malloc pool end, where the Tier-0 carve stops."""
    w = lambda va: struct.unpack_from('<I', img, va - mi.BASE)[0]
    ror = lambda v, r: ((v >> r) | (v << (32 - r))) & 0xffffffff if r else v
    imm = lambda x: ror(x & 0xff, 2 * ((x >> 8) & 0xf))
    pc, r0, mode, tops = w(mi.BASE), None, None, {}
    assert w(mi.BASE) == 0xe59ff018, 'vector 0 is not ldr pc,[pc,#24]'
    pc = w(mi.BASE + 0x20)
    for _ in range(64):
        x = w(pc)
        if x & 0xfffff000 == 0xe59f0000:
            r0 = w(pc + 8 + (x & 0xfff))
        elif x & 0xfffff000 == 0xe2400000 and r0 is not None:
            r0 -= imm(x)
        elif x & 0xfffff000 == 0xe321f000:
            mode = imm(x) & 0x1f
        elif x == 0xe1a0d000:
            assert r0 is not None and mode in MODE_NAME, f'mov sp at {pc:#x}: unknown value or mode'
            tops[mode] = r0
        elif x >> 24 == 0xeb:
            break
        pc += 4
    assert {0x11, 0x12, 0x17, 0x1b, 0x1f} <= set(tops), f'reset code sets SP only for {sorted(MODE_NAME[m] for m in tops)}'
    pool_old = [old for va, new, old, what in mi.HOOKS if va == POOL_END_LIT]
    assert pool_old, 'make_image_own.HOOKS has no malloc pool end entry'
    by_top = {}
    for m, t in tops.items():
        by_top.setdefault(t, []).append(MODE_NAME[m])
    ts = sorted(by_top, reverse=True)
    out = []
    for i, t in enumerate(ts):
        lo = ts[i + 1] if i + 1 < len(ts) else pool_old[0]
        assert lo < t, f'stack top {t:#x} not above {lo:#x}'
        out.append((lo, t, '/'.join(sorted(by_top[t]))))
    return out


def own_areas(stacks, table, mi):
    """the RAM B-ICAT owns: [(lo, hi, name)]. Everything else is Icom's."""
    carve = [(new, old) for va, new, old, what in mi.HOOKS if va == POOL_END_LIT][0]
    zi_end = stacks[0][1]                                     # UND top = end of Icom's zero fill
    assert any(fn == mi.ICOM_ZERO and d + n == zi_end for s_, d, n, fn in table), \
        f'the highest exception stack top {zi_end:#x} is not the end of an Icom zero-fill entry'
    assert carve[1] == stacks[-1][0], 'the carve end is not the bottom of the exception stacks'
    return [(carve[0], carve[1], 'Tier-0 carve (Icom malloc pool, cut)'),
            (zi_end, APP_WINDOW[0], "tail after Icom's zero fill"),
            (APP_WINDOW[0], APP_WINDOW[1], 'app window'),
            (TIER2[0], TIER2[1], 'tier 2 (Icom ZI, no Icom code references)')]


def bind_addrs(repo):
    """Icom function addresses B-ICAT binds to (bicat/bind/<FW>/bind_table.h); hashed by bicat_bind_verify before use"""
    p = os.path.join(repo, 'bicat', 'bind', FW, 'bind_table.h')
    if not os.path.exists(p):
        return set()
    return {int(x, 16) for x in re.findall(r'0x([0-9a-fA-F]{8})u?\s*,\s*(?:BIND_G_|0\s*,)', open(p).read())}


def code_constants(elf_path, elf):
    """absolute 32-bit values the code materialises: literal-pool loads (ARM + Thumb) and movw/movt pairs.
    Returns {value: [site, ...]}"""
    out = subprocess.run([f'{TC}/arm-none-eabi-objdump', '-d', elf_path], capture_output=True, text=True, check=True).stdout
    txt = elf.section('.text')
    tdata, taddr = elf.bytes_at('.text'), txt[1]
    consts, movw = {}, {}
    for ln in out.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\s+(?:[0-9a-f]{4,8} ?){1,2}\s+(\S+)\s+(.*)', ln)
        if not m:
            continue
        site, op, args = int(m.group(1), 16), m.group(2), m.group(3)
        if op.startswith('ldr') and '[pc' in args:
            lm = re.search(r'@ \(?([0-9a-f]{8})', args)
            if lm:
                la = int(lm.group(1), 16)
                if taddr <= la < taddr + len(tdata) - 3:
                    v = struct.unpack_from('<I', tdata, la - taddr)[0]
                    consts.setdefault(v, []).append(site)
        elif op.startswith('movw'):
            mm = re.match(r'(\w+), #(\d+)', args)
            if mm:
                movw[mm.group(1)] = int(mm.group(2))
        elif op.startswith('movt'):
            mm = re.match(r'(\w+), #(\d+)', args)
            if mm and mm.group(1) in movw:
                v = int(mm.group(2)) << 16 | movw.pop(mm.group(1))
                consts.setdefault(v, []).append(site)
    for name in ('.data',):                                 # pointers stored in initialised data
        s = elf.section(name)
        if s and s[2]:
            d = elf.bytes_at(name)
            for o in range(0, len(d) - 3, 4):
                consts.setdefault(struct.unpack_from('<I', d, o)[0], []).append(s[1] + o)
    return {v: s for v, s in consts.items() if RAM_LO <= v < RAM_HI}


def main(argv=None):
    a = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    rt = os.path.join(os.path.dirname(HERE), 'bicat', 'runtime')
    a.add_argument('--elf', default=os.path.join(rt, 'bicat.elf'))
    a.add_argument('--blob', default=None, help='default: bicat.bin next to --elf')
    a.add_argument('--fw', default='E140', choices=('E140', 'J140', 'E141', 'J141'))
    a.add_argument('--stock', default=None)
    a.add_argument('--image', default=None)
    a.add_argument('--table', choices=('builder', 'stock'), default='builder')
    a.add_argument('-v', action='store_true')
    g = a.parse_args(argv)
    global FW, POOL_END_LIT
    mi = load_mi()                                   # a private instance: its HOOKS are set to the variant's
    FW = g.fw
    mi.set_fw(FW)                                    # ENTRY, start-up table, HOOKS of the variant
    POOL_END_LIT = mi.fwaddr.addr('site_malloc_end', FW)
    if not g.stock:
        g.stock = os.environ.get('STOCK_MAIN') or next(
            (p for p in (os.path.join(os.path.dirname(HERE), 'build', FW, 'main.application.bin'),
                         f'<work>/usb-debug-monitor/build/{FW}/main.application.bin') if os.path.exists(p)),
            f'<work>/usb-debug-monitor/build/{FW}/main.application.bin')
    try:
        elf = Elf(g.elf)
        blob = open(g.blob or os.path.join(os.path.dirname(os.path.abspath(g.elf)), 'bicat.bin'), 'rb').read()
    except (OSError, ValueError) as e:
        print('check_ram_rule:', e); return 2

    # ---- the RAM that is defined before the first hook: image extent + start-up table
    if g.image:
        img = open(g.image, 'rb').read()
        table = mi.read_startup_table(img)
        image_end = mi.BASE + len(img)
        src = f'image {os.path.basename(g.image)}'
    else:
        stock = open(g.stock, 'rb').read()
        try:
            mi.fwaddr.check_image(stock, FW)
        except ValueError as e:
            print('check_ram_rule: --stock:', e); return 2
        table = mi.read_startup_table(stock)
        if g.table == 'builder':
            try:
                table = mi.startup_entries(bss_range(elf), FW)
            except (ValueError, AssertionError) as e:
                print('RAM RULE FAILED: make_image_own.py cannot add the .bss entry:', e); return 1
        image_end = mi.ENTRY + len(blob)
        src = f'stock table{" + make_image_own .bss entry" if g.table == "builder" else " only"}'
    reset_img = img if g.image else stock
    try:
        stacks = icom_mode_stacks(reset_img, mi)
        areas = own_areas(stacks, mi.read_startup_table(reset_img), mi)
    except AssertionError as e:
        print('RAM RULE FAILED: cannot read Icom\'s exception stacks / B-ICAT areas from the image:', e); return 1
    defined = [(mi.BASE, image_end, 'image', 'loaded by Icom\'s loader (Icom image, zero fill, bicat.bin)')]
    for s_, d, n, fn in table:
        kind = {mi.ICOM_COPY: 'copied', mi.ICOM_ZERO: 'zeroed'}.get(fn, f'fn {fn:#x}')
        defined.append((d, d + n, kind, f'Icom start-up table entry ({kind})'))
    ranges = defined + ALLOW

    ends = {v for n, v, sz, t in elf.symbols if n.startswith('__') and n.endswith('_end__')}

    def where(addr, size=1):
        if size == 1 and (addr in ends or addr in {hi for lo, hi, k, w in ALLOW}):
            return 'end bound'                      # __bss_end__, an ALLOW range's end: one past the last byte (a limit)
        for lo, hi, kind, why in ranges:
            if lo <= addr and addr + size <= hi:
                return kind
        return None

    print(f'RAM rule: {os.path.basename(g.elf)}, blob {len(blob)} B (image to {image_end:#x}), {src}')
    for lo, hi, kind, why in defined:
        print(f'  defined {lo:#010x}-{hi:#010x}  {kind}')
    print('  Icom exception stacks (reset code): ' + ', '.join(f'{n} {lo:#010x}-{hi:#010x}' for lo, hi, n in stacks))
    bad = []
    ov = lambda a0, a1, b0, b1: a0 < b1 and b0 < a1

    def in_stack(lo, hi):
        return [n for s0, s1, n in stacks if ov(lo, hi, s0, s1)]
    # (1) own sections: every byte the runtime owns
    for name, addr, size, nobits in elf.alloc_sections():
        if not (RAM_LO <= addr < RAM_HI):
            continue
        if where(addr, size) is None:
            objs = sorted((v, n) for n, v, sz, t in elf.symbols if addr <= v < addr + size and t in (0, 1) and not n.startswith('$'))
            objs = [n for v, n in objs if where(v) is None]
            objs.sort(key=lambda n: not n.startswith('bicat_'))         # the global B-ICAT state first
            bad.append(f'section {name} {addr:#x}..{addr + size:#x} ({size} B{", NOBITS" if nobits else ""}) is neither '
                       f'image nor cleared at start-up; {len(objs)} objects there, e.g. {", ".join(objs[:14])}')
        if in_stack(addr, addr + size):
            bad.append(f'section {name} {addr:#x}..{addr + size:#x} overlaps Icom\'s {"/".join(in_stack(addr, addr + size))} stack')
    # (3)/(4) ALLOW entries and FIXED buffers: never on Icom's stacks; FIXED only in B-ICAT's areas, no clashes
    for lo, hi, kind, why in ALLOW:
        if in_stack(lo, hi):
            bad.append(f'ALLOW {kind} {lo:#x}..{hi:#x} overlaps Icom\'s {"/".join(in_stack(lo, hi))} exception stack')
    for i, (lo, hi, name, src_, mode) in enumerate(FIXED):
        if in_stack(lo, hi):
            bad.append(f'fixed buffer {name} {lo:#x}..{hi:#x} ({src_}) overlaps Icom\'s {"/".join(in_stack(lo, hi))} '
                       f'exception stack')
        elif not any(a0 <= lo and hi <= a1 for a0, a1, an in areas):
            bad.append(f'fixed buffer {name} {lo:#x}..{hi:#x} ({src_}) is not inside one B-ICAT area: Icom-owned RAM')
        for lo2, hi2, name2, src2, mode2 in FIXED[i + 1:]:
            if ov(lo, hi, lo2, hi2) and ('all' in (mode, mode2) or mode == mode2):
                bad.append(f'fixed buffers {name} {lo:#x}..{hi:#x} and {name2} {lo2:#x}..{hi2:#x} overlap ({mode} / {mode2})')
    # (2) absolute RAM addresses in the code
    binds = bind_addrs(os.path.dirname(HERE))
    tally = {}
    for v, sites in sorted(code_constants(g.elf, elf).items()):
        st = in_stack(v, v + 1)
        if st:
            bad.append(f'address {v:#010x} used at {", ".join(hex(s) for s in sites[:4])} lies in Icom\'s {"/".join(st)} '
                       f'exception stack ' + ', '.join(f'{a:#x}..{b:#x}' for a, b, n in stacks if n in st))
        elif any(a0 <= v < a1 for a0, a1, an in areas) and not any(lo <= v < hi or (v == hi and n in END_REFS) for lo, hi, n, *_ in FIXED):
            an = [an for a0, a1, an in areas if a0 <= v < a1][0]
            bad.append(f'address {v:#010x} used at {", ".join(hex(s) for s in sites[:4])} is in the {an} but in no FIXED '
                       f'buffer: declare it in tools/check_ram_rule.py FIXED (and docs/MEMORY_MOVES.md)')
        k = where(v)
        if v in binds or (v | 1) in binds or (v & ~1) in binds:
            k = (k or '') + '+bind'
        if k is None:
            bad.append(f'address {v:#010x} used at {", ".join(hex(s) for s in sites[:4])} is neither image, start-up '
                       f'table nor ALLOW')
        tally[k] = tally.get(k, 0) + 1
        if g.v:
            print(f'  {v:#010x}  {k or "VIOLATION":12} {len(sites)} site(s)')
    print('  code addresses: ' + ', '.join(f'{k or "VIOLATION"} {n}' for k, n in sorted(tally.items(), key=lambda x: str(x[0]))))
    if bad:
        print('RAM RULE FAILED:')
        for b in bad:
            print('  -', b)
        return 1
    print('RAM rule OK')
    return 0


if __name__ == '__main__':
    sys.exit(main())
