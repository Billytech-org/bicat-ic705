#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Dirty-RAM unit test for the B-ICAT runtime (docs/incident/HARDENING.md). A few seconds, host only, Unicorn.

For each RAM fill (0xA5, three random seeds, and a "warm restart" fill: random with a stale ready word and
bicat_tx_active = 1 planted), on the patched main image as the loader leaves it in RAM:
  1. start-up: Icom's own region walker (Thumb 0x200052c8, the table its pointers name) runs on the dirty RAM;
     then every byte of B-ICAT's .bss must be 0 and .data / the control block must equal the image;
  2. hooks before init: every hook slot is entered as Icom would enter it (registers, CPU mode, return address);
     each must touch no B-ICAT state except reading the ready word, and must end in Icom's original code (callee,
     replaced instruction or handler) with Icom's registers intact;
  3. init: the RX audio slot runs bicat_runtime_init(); the ready word must be written exactly once, as the LAST
     store to B-ICAT state, with BICAT_READY_MAGIC, and the whole B-ICAT state afterwards must equal the state the
     same init leaves on all-zero RAM (so every word is zero or initialised).

usage: ramtest.py [--fw E140|J140|E141|J141] [--elf bicat.elf] [--blob bicat.bin] [--stock main.application.bin]
                  [--builder own|old] [--image bicat_main.bin] [--seeds 1,2,3] [-v]
  --fw: the Icom firmware variant the runtime was built for (docs/J140.md): its hook continuations and start-up table
  --builder own: image made in memory by tools/make_image_own.py (start-up table entry), default
  --builder old: stock + blob + hooks only, as bicat/make_image.py and every release before 2026-12-06
  --image: a main image built elsewhere (e.g. decoded from a release .dat); nothing is written to disk
Exit 0 = pass, 1 = fail, 2 = setup problem (missing Unicorn, files)."""
import argparse
import os
import random
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, 'tools'))
try:
    from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
    from unicorn.unicorn_const import UC_MEM_WRITE
    from unicorn.arm_const import *                                     # noqa: F401,F403
except ImportError:
    print('ramtest: Unicorn missing (pip install --user unicorn; ~/.local is lost on a container rebuild)')
    sys.exit(2)
from bicat_elf import Elf                                               # noqa: E402
import make_image_own as mi                                             # noqa: E402

RAM_LO, RAM_SIZE = 0x20000000, 0xa00000
SENTINEL = 0x20004000           # "return to Icom" address: loader area, unused once the main image runs
SCRATCH = 0x20004800            # buffers handed to the hooks (loader area)
STACK = 0x20003f00
MAGIC = None                    # from bicat_ready.h
WALK_START, WALK_STOP = 0x200052c8, 0x200052e0      # Icom: table loop .. "blx __rt_entry"

# slot, name, CPU mode, Icom's continuation (fwaddr name or 'ret'), kind; addresses per --fw (bicat/bind/fwaddr.py)
HOOK_ROWS = [
    (0x10, 'tx fetch',    0x1f, 'tx_wlan_audio', 'bl'),
    (0x14, 'modsrc',      0x1f, 'ret',           'modsrc'),
    (0x18, 'AF gate',     0x1f, 'ret',           'afgate'),
    (0x1c, 'mic block',   0x13, 'mic_callee',    'bl'),      # 250 us tick: SVC
    (0x20, 'rec start',   0x1f, 'recstart_ret',  'recstart'),
    (0x24, 'touch',       0x1f, 'touch_read',    'bl'),
    (0x28, 'key',         0x1f, 'key_scan',      'bl'),
    (0x2c, 'key hold',    0x1f, 'key_hold',      'bl'),
    (0x30, 'CI-V NG',     0x1f, 'civ_ng',        'bl'),
    (0x34, 'data abort',  0x17, 'icom_dabt',     'fault'),
    (0x38, 'pref. abort', 0x17, 'icom_pabt',     'fault'),
    (0x3c, 'undefined',   0x1b, 'icom_und',      'fault'),
    (0x40, 'IRQ',         0x12, 'icom_irq',      'irq'),
]
HOOK_ROWS.append((0x48, 'scope conv', 0x1f, 'scope_conv', 'bl'))   # API 33: DSP comms handler (task)
HOOK_ROWS.append((0x4c, 'mic screen', 0x1f, 'voice_screen', 'bl'))  # API 35: routing's Voice TX screen test (task)
HOOK_ROWS_J140 = [                                          # J140 / J141 only (make_image_own.hooks)
    (0x44, 'region',      0x1f, 'ret',           'region'),  # b from Icom's region function: r0 = 0 before init
]
FW = 'E140'
HOOKS = None                     # HOOK_ROWS with the variant's addresses (main)
AUDIO_CALLEE = None


def magic_from_header():
    h = open(os.path.join(REPO, 'bicat', 'runtime', 'bicat_ready.h')).read()
    import re
    ver = int(re.search(r'BICAT_RT_VERSION\s+(\d+)', h).group(1))
    base = int(re.search(r'BICAT_READY_MAGIC\s+\(0x([0-9A-Fa-f]+)', h).group(1), 16)
    return base | ver


def check_hook_table():
    """the slot offsets above must be the ones make_image_own.py patches in"""
    slots = set()
    for va, new, old, what in mi.hooks(FW):
        if new >> 24 in (0xeb, 0xea):
            off = ((new & 0xffffff) ^ 0x800000) - 0x800000
            slots.add(va + 8 + 4 * off - mi.ENTRY)
        elif mi.ENTRY <= new < mi.ENTRY + 0x100:
            slots.add(new - mi.ENTRY)
    mine = {s for s, *_ in HOOKS} | {0x00}
    assert slots == mine, f'hook slots differ from make_image_own.hooks({FW}): {sorted(slots ^ mine)}'


class Rig:
    def __init__(self, image, state_ranges, ready_addr):
        self.image, self.state, self.ready = image, state_ranges, ready_addr

    def boot(self, fill):
        u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        u.mem_map(RAM_LO, RAM_SIZE)
        u.mem_write(RAM_LO, fill)
        u.mem_write(mi.BASE, self.image)                     # what Icom's loader decompresses
        u.reg_write(UC_ARM_REG_CPSR, 0xdf)                   # SYS, IRQ/FIQ masked (Icom's reset code)
        u.reg_write(UC_ARM_REG_SP, 0x20830b40)
        u.emu_start(WALK_START | 1, WALK_STOP, count=50_000_000)
        assert u.reg_read(UC_ARM_REG_PC) == WALK_STOP, 'Icom start-up walker did not finish'
        self.u = u
        return u

    def in_state(self, a, n):
        return any(lo < a + n and a < hi for lo, hi in self.state)

    def call(self, addr, cpsr, regs, stop, limit=200000):
        """run from addr until PC == stop (or SENTINEL / leaves B-ICAT for Icom code); returns (pc, accesses)"""
        u, acc = self.u, []
        u.reg_write(UC_ARM_REG_CPSR, cpsr)
        for r, v in regs.items():
            u.reg_write(r, v)

        def mem(uc, kind, a, n, v, ud):
            if self.in_state(a, n):
                acc.append(('W' if kind == UC_MEM_WRITE else 'R', a, n, v))
        stops = {SENTINEL} | ({stop} if isinstance(stop, int) else set())

        def code(uc, a, n, ud):
            if a in stops or not (mi.ENTRY <= a < mi.CODE_GAP_END):
                uc.emu_stop()
        h1 = u.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, mem)
        h2 = u.hook_add(UC_HOOK_CODE, code)
        try:
            u.emu_start(addr, 0xffffffff, count=limit)
        except UcError as e:                                 # on the radio: an abort -> Icom's "b ." (black screen)
            acc.append(('FAULT', u.reg_read(UC_ARM_REG_PC), 0, str(e)))
        finally:
            u.hook_del(h1); u.hook_del(h2)
        return u.reg_read(UC_ARM_REG_PC), acc

    def state_bytes(self):
        return b''.join(bytes(self.u.mem_read(lo, hi - lo)) for lo, hi in self.state)


def fills(seeds, ready, txa):
    out = [('0xA5', bytes([0xa5]) * RAM_SIZE)]
    for s in seeds:
        out.append((f'random seed {s}', random.Random(s).randbytes(RAM_SIZE)))
    w = bytearray(random.Random(99).randbytes(RAM_SIZE))                  # warm restart: stale "ready" + TX on
    for a, v in ((ready, MAGIC), (txa, 1)):
        if a:
            struct.pack_into('<I', w, a - RAM_LO, v)
    out.append(('warm restart (stale ready, tx_active=1)', bytes(w)))
    return out


def main(argv=None):
    global MAGIC
    a = argparse.ArgumentParser(description='B-ICAT dirty-RAM unit test')
    rt = os.path.join(REPO, 'bicat', 'runtime')
    a.add_argument('--elf', default=os.path.join(rt, 'bicat.elf'))
    a.add_argument('--blob', default=None)
    a.add_argument('--fw', default='E140', choices=('E140', 'J140', 'E141', 'J141'))
    a.add_argument('--stock', default=None, help='stock main image of --fw (default: STOCK_MAIN, build/<FW>/)')
    a.add_argument('--builder', choices=('own', 'old'), default='own')
    a.add_argument('--image', default=None)
    a.add_argument('--seeds', default='1,2,3')
    a.add_argument('-v', action='store_true')
    g = a.parse_args(argv)
    global FW, HOOKS, AUDIO_CALLEE
    FW = g.fw
    mi.set_fw(FW)                                            # ENTRY etc. of the variant (E141: 0x2036a200)
    A = mi.fwaddr.table(FW)
    rows = HOOK_ROWS + (HOOK_ROWS_J140 if FW[0] == 'J' else [])
    HOOKS = [(slot, name, mode, cont if cont == 'ret' else A[cont], kind) for slot, name, mode, cont, kind in rows]
    AUDIO_CALLEE = A['audio_callee']
    if not g.stock:
        g.stock = os.environ.get('STOCK_MAIN') or next(
            (p for p in (os.path.join(REPO, 'build', FW, 'main.application.bin'),
                         f'<work>/usb-debug-monitor/build/{FW}/main.application.bin') if os.path.exists(p)),
            os.path.join(REPO, 'build', FW, 'main.application.bin'))
    MAGIC = magic_from_header()
    check_hook_table()
    try:
        elf = Elf(g.elf)
        blob = open(g.blob or os.path.join(os.path.dirname(os.path.abspath(g.elf)), 'bicat.bin'), 'rb').read()
        if g.image:
            image = open(g.image, 'rb').read()
            how = f'image {os.path.basename(g.image)}'
        else:
            stock = open(g.stock, 'rb').read()
            if g.builder == 'own':
                image = mi.build_image(stock, blob, elf.sym.get('__bss_start__') and
                                       (elf.sym['__bss_start__'], elf.sym['__bss_end__']) or (0, 0), FW)
            else:
                img = bytearray(stock) + bytes(mi.ENTRY - mi.BASE - len(stock)) + blob
                for va, new, old, what in mi.hooks(FW):
                    struct.pack_into('<I', img, va - mi.BASE, new)
                image = bytes(img)
            how = f'{g.builder} builder'
    except (OSError, ValueError, AssertionError) as e:
        print('ramtest: setup:', e); return 2
    bss = elf.section('.bss'); data = elf.section('.data')
    ctl = elf.sym.get('bicat_ctl')
    ctl_size = next((sz for n, v, sz, t in elf.symbols if n == 'bicat_ctl'), 0)
    state = [(ctl, ctl + ctl_size), (data[1], data[1] + data[2]), (bss[1], bss[1] + bss[2])]
    ready = elf.sym.get('bicat_ready')
    txa = elf.sym.get('bicat_tx_active')
    names = sorted((v, n, sz) for n, v, sz, t in elf.symbols if t == 1 and bss[1] <= v < bss[1] + bss[2])
    print(f'ramtest: {FW} {os.path.basename(g.elf)} ({len(blob)} B blob, {how}); .bss {bss[1]:#x}+{bss[2]}, '
          f'ready word {ready and hex(ready)}, magic {MAGIC:#x}; start-up table: '
          f'{len(mi.read_startup_table(image))} entries')
    rig = Rig(image, state, ready)
    fails = []

    def fail(msg):
        fails.append(msg); print('   FAIL', msg)

    # reference: init on all-zero RAM
    ref = None
    if ready:
        rig.boot(bytes(RAM_SIZE))
        rig.call(mi.ENTRY, 0xdf, {UC_ARM_REG_R0: 0, UC_ARM_REG_R1: SCRATCH, UC_ARM_REG_LR: SENTINEL,
                                  UC_ARM_REG_SP: STACK}, AUDIO_CALLEE)
        ref = rig.state_bytes()

    for label, fill in fills([int(s) for s in g.seeds.split(',') if s], ready, txa):
        print(f' == {label}')
        u = rig.boot(fill)
        # 1. after Icom's start-up
        b = bytes(u.mem_read(bss[1], bss[2]))
        nz = [i for i in range(0, len(b), 4) if b[i:i + 4] != b'\0\0\0\0']
        if nz:
            hit = [n for v, n, sz in names if any(v <= bss[1] + i < v + max(sz, 4) for i in nz)]
            fail(f'start-up: {len(nz)} of {len(b) // 4} .bss words not zero (e.g. {", ".join(hit[:8])})')
        else:
            print(f'   start-up: .bss all zero ({len(b)} B)')
        for lo, hi in state[:2]:
            if bytes(u.mem_read(lo, hi - lo)) != image[lo - mi.BASE:hi - mi.BASE]:
                fail(f'start-up: {lo:#x}..{hi:#x} differs from the image')
        # 2. every hook before init
        bad_hooks = 0
        for slot, name, mode, cont, kind in HOOKS:
            u.mem_write(SCRATCH, bytes(range(256)) * 4)
            regs = {UC_ARM_REG_R0: SCRATCH, UC_ARM_REG_R1: 3, UC_ARM_REG_R2: 0x11, UC_ARM_REG_R3: 0x22,
                    UC_ARM_REG_R4: 0x44, UC_ARM_REG_R6: SCRATCH, UC_ARM_REG_R12: 0x1212, UC_ARM_REG_LR: SENTINEL}
            spsr = 0x6000001f                                              # interrupted task code, Z+C set
            if kind in ('fault', 'irq'):
                regs[UC_ARM_REG_LR] = 0x20100004
            before = dict(regs)
            u.reg_write(UC_ARM_REG_CPSR, 0xc0 | mode)
            u.reg_write(UC_ARM_REG_SP, STACK)
            if kind in ('fault', 'irq'):
                u.reg_write(UC_ARM_REG_SPSR, spsr)
            pc, acc = rig.call(mi.ENTRY + slot, 0xc0 | mode | 0x20000000, regs,     # C set: must survive where kept
                               cont if isinstance(cont, int) else None)
            other = [x for x in acc if not (x[0] == 'R' and x[1] == ready) and x[0] != 'FAULT']
            why = [f'CPU FAULT at {x[1]:#x} ({x[3]}): on the radio Icom\'s abort handler stops the CPU'
                   for x in acc if x[0] == 'FAULT']
            if other:
                why.append('touched B-ICAT state before init: ' + ', '.join(f'{k} {a:#x}' for k, a, n, v in other[:4]))
            want = SENTINEL if cont == 'ret' else cont
            if pc != want:
                why.append(f'ended at {pc:#x}, expected Icom {want:#x}')
            r = lambda x: u.reg_read(x)
            if kind == 'bl' and any(r(x) != before[x] for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                                                                 UC_ARM_REG_R3, UC_ARM_REG_LR)):
                why.append('argument registers / lr changed')
            if kind == 'modsrc' and r(UC_ARM_REG_R0) != (SCRATCH + 3) & 0xff:
                why.append(f'r0 = {r(UC_ARM_REG_R0):#x}, Icom\'s ldrb gives {(SCRATCH + 3) & 0xff:#x}')
            if kind == 'afgate' and (r(UC_ARM_REG_R5) != (SCRATCH + 0x2fc) & 0xff or not r(UC_ARM_REG_CPSR) & 0x20000000):
                why.append('r5 / flags not as Icom\'s ldrb leaves them')
            if kind == 'region' and (r(UC_ARM_REG_R0) != 0 or not r(UC_ARM_REG_CPSR) & 0x20000000 or
                                     any(r(x) != before[x] for x in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                                                                     UC_ARM_REG_R12, UC_ARM_REG_LR))
                                     or r(UC_ARM_REG_SP) != STACK):
                why.append('region: r0 not 0 (Japan) or r1-r3 / ip / lr / sp / flags not kept')
            if kind == 'recstart' and r(UC_ARM_REG_R3) != 1:
                why.append(f'r3 = {r(UC_ARM_REG_R3)}, Icom sets 1')
            if kind in ('fault', 'irq') and (any(r(x) != before[x] for x in before if x != UC_ARM_REG_R12 or kind == 'fault')
                                             or not r(UC_ARM_REG_CPSR) & 0x20000000):
                why.append('registers / flags not restored for Icom\'s handler')
            if why:
                bad_hooks += 1
                fail(f'hook {name} (slot {slot:#x}): ' + '; '.join(why))
            elif g.v:
                print(f'   hook {name}: Icom path only ({len(acc)} ready read)')
        if not bad_hooks:
            print(f'   hooks before init: all {len(HOOKS)} took Icom\'s path, only the ready word read')
        # 3. init
        if not ready:
            fail('no bicat_ready symbol: the runtime has no ready word / init')
            continue
        pc, acc = rig.call(mi.ENTRY, 0xdf, {UC_ARM_REG_R0: 0, UC_ARM_REG_R1: SCRATCH, UC_ARM_REG_LR: SENTINEL,
                                            UC_ARM_REG_SP: STACK}, AUDIO_CALLEE)
        if any(x[0] == 'FAULT' for x in acc):
            fail(f'init: CPU fault {[x for x in acc if x[0] == "FAULT"][0]}')
        w = [x for x in acc if x[0] == 'W']
        rw = [x for x in w if x[1] == ready]
        if pc != AUDIO_CALLEE:
            fail(f'init: audio slot ended at {pc:#x}, expected Icom {AUDIO_CALLEE:#x}')
        if [x[3] for x in rw] != [0, MAGIC] or not w or w[-1][1] != ready:
            fail(f'init: ready word stores {[hex(x[3]) for x in rw]}, last store {w[-1][1]:#x}' if w else 'init: no stores')
        else:
            print(f'   init: {len(w)} stores to B-ICAT state, ready word written last ({MAGIC:#x})')
        if rig.state_bytes() != ref:
            fail('init: B-ICAT state after init differs from the all-zero reference (uninitialised words left)')
        else:
            print('   init: B-ICAT state equals the all-zero-RAM reference')
    print('RAMTEST ' + ('FAILED (%d)' % len(fails) if fails else 'OK'))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
