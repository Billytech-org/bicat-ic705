#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Card-full protection, host test (docs/CARD_FULL.md). Unicorn runs the real B-ICAT runtime (bicat.bin as built)
against a model of Icom's file system: the FS wrappers, fs_wait and Icom's free-space refresh FUN_20065240 are
answered in Python, everything between them is the runtime's own ARM / Thumb code (svc.c, sd.c, log.c, rec.c).

Model: FAT32-like card, 32 KiB clusters; a write that does not fit writes what fits and fails (as a real FS);
Icom's free-space copy (0x203802fc / 0x20380300) is only updated when the runtime calls FUN_20065240.

Checks: a nearly full card refuses app writes with ICAP_E_FULL before the free space drops into the reserve; the
half-written file is emptied at close; new files and log appends are refused (logs do not fall back to the Apps
folder); an existing file may still be truncated (BACKUP's way to give space back); the notice opens once; writing
resumes when space returns; space taken behind the runtime's back (Icom writing) is caught; a recording that hits
the reserve is emptied; with the SDF binding missing nothing is guarded (as before).

usage: test_cardfull.py [--fw E140|J140|E141|J141] [--elf bicat/runtime/bicat.elf] [--blob bicat/runtime/bicat.bin]
       (exit 0 pass, 1 fail, 2 setup). --fw: the Icom addresses the runtime was built for (docs/J140.md); default
       --elf / --blob: bicat/runtime/ (E140), bicat/runtime/J140/ (J140)."""
import argparse
import os
import re
import subprocess
import sys

try:
    from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
    from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP,
                                   UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_CPSR)
except ImportError:
    print('test_cardfull: Unicorn missing (pip install --user unicorn)')
    sys.exit(2)

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
TC = os.environ.get('ARM_TC', '<work>/tools/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi/bin')
RAM_LO, RAM_SIZE = 0x20000000, 0xa00000
ENTRY = 0x2036a000
SENTINEL = 0x20004000
STACK = 0x20003f00
STR = 0x20004800                    # strings / out-params handed to the runtime
SD_MOUNTED = 0x204e7e8c
ICOM_FREE, ICOM_TOTAL, ICOM_LIT = 0x203802fc, 0x20380300, 0x20064b28      # ICOM_LIT: per --fw (set_fw)
ICAP_E_FULL, SD_E_FULL = -13, -4
CL = 64                             # blocks per cluster (32 KiB)
MB = 2048                           # blocks per MiB
# Icom functions the runtime binds (gen_bind.py)
FS_OPEN, FS_READ, FS_SEEK, FS_CLOSE, FS_WAIT = 0x201f2948, 0x201f29f8, 0x201f2aa8, 0x201f29a0, 0x200641d4
FS_WRITE, FS_MKDIR, SD_SPACE, OS_DELAY = 0x201f2a50, 0x201f2450, 0x20065240, 0x202d45b0    # E140; set_fw()
FW = 'E140'


def set_fw(fw):
    """the variant's addresses (bicat/bind/fwaddr.py)"""
    global FW, ENTRY, ICOM_LIT, FS_OPEN, FS_READ, FS_SEEK, FS_CLOSE, FS_WAIT, FS_WRITE, FS_MKDIR, SD_SPACE, OS_DELAY
    sys.path.insert(0, os.path.join(REPO, 'bicat', 'bind'))
    import fwaddr
    A = fwaddr.table(fw)
    FW = fw
    ENTRY = fwaddr.FIRMWARE[fw]['entry']                                        # E141 0x2036a200
    ICOM_LIT = A['lit_fs_ctx']
    FS_OPEN, FS_READ, FS_SEEK, FS_CLOSE, FS_WAIT = (A['sd_file_open'], A['sd_file_read'], A['sd_file_seek'],
                                                   A['sd_file_close'], A['fs_wait'])
    FS_WRITE, FS_MKDIR, SD_SPACE, OS_DELAY = A['sd_file_write'], A['sd_mkdir'], A['sd_space'], A['osDelay']
# bicat_ctl offsets (bicat_ctl.h)
O_SAMPLES, O_BIND_OK, O_LOGS_DIR, O_BI_SCREEN = 0x10, 0x44, 0x340, 0x370
O_SD = dict(free=0x3dc, total=0x3e0, used=0x3e4, reserve=0x3e8, ref_ms=0x3ec, full=0x3f0, refused=0x3f4, refreshes=0x3f8)


def syms(elf):
    """symbol -> address; Thumb functions keep bit 0 (readelf), so a call starts in the right state"""
    out = subprocess.run([f'{TC}/arm-none-eabi-readelf', '-sW', elf], capture_output=True, text=True, check=True).stdout
    return {p[7]: int(p[1], 16) for p in (l.split() for l in out.splitlines()) if len(p) == 8 and p[0][:-1].isdigit()}


def groups():
    h = open(os.path.join(REPO, 'bicat', 'bind', FW, 'bind_table_idx.h')).read()
    return {m.group(1): 1 << int(m.group(2)) for m in re.finditer(r'#define BIND_G_(\w+) \(1u << (\d+)\)', h)}


class Card:
    """Icom's FS as the runtime sees it: files by path, clusters, a free-space copy refreshed only on request"""
    def __init__(self, total_mb, free_mb):
        self.total = total_mb * MB
        self.files = {'C:\\IC-705\\FILLER.BIN': (self.total - free_mb * MB) * 512}
        self.handles, self.next_fh, self.reqs, self.rq = {}, 1, {}, 0
        self.refreshes = 0

    def used_blocks(self):
        return sum(-(-s // (CL * 512)) * CL for s in self.files.values())

    def free(self):
        return self.total - self.used_blocks()

    def req(self, result):
        self.rq += 1
        self.reqs[self.rq] = result
        return self.rq


class Rig:
    def __init__(self, elf, blob, sdf=True):
        self.s = syms(elf)
        u = self.u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        u.mem_map(RAM_LO, RAM_SIZE)
        u.mem_write(ENTRY, open(blob, 'rb').read())
        self.ctl = self.s['bicat_ctl']
        g = groups()
        ok = g['TASK'] | g['SD'] | g['SDW'] | (g['SDF'] if sdf else 0)
        self.w32(self.ctl + O_BIND_OK, ok)
        self.w32(SD_MOUNTED, 1)
        self.w32(ICOM_LIT, 0x203802bc)
        self.ms = 100000
        self.card = None
        u.hook_add(UC_HOOK_CODE, self.icom, begin=0x20005000, end=ENTRY - 1)

    # ---- memory helpers
    def w32(self, a, v):
        self.u.mem_write(a, (v & 0xffffffff).to_bytes(4, 'little'))

    def r32(self, a):
        return int.from_bytes(self.u.mem_read(a, 4), 'little')

    def cstr(self, a):
        b = bytes(self.u.mem_read(a, 64))
        return b[:b.index(0)].decode()

    def sd(self, k):
        return self.r32(self.ctl + O_SD[k])

    def tick(self, ms):
        self.ms += ms
        self.w32(self.ctl + O_SAMPLES, self.ms * 48)

    # ---- Icom's side, answered in Python
    def icom(self, u, a, n, ud):
        R = lambda i: u.reg_read(UC_ARM_REG_R0 + i)
        c, ret = self.card, None
        if a == FS_OPEN:
            path, mode, pfh = self.cstr(R(0)), R(1), R(2)
            if mode == 0:
                res = 0 if path in c.files else -5
            else:
                if path not in c.files or mode == 0x8601:
                    c.files[path] = 0                                     # create / truncate
                res = 0
            if res == 0:
                fh = c.next_fh; c.next_fh += 1; c.handles[fh] = path; self.w32(pfh, fh)
            ret = c.req(res)
        elif a == FS_SEEK:
            fh, pos = R(0), R(3)
            self.w32(pos, c.files[c.handles[fh]]); ret = c.req(0)
        elif a == FS_WRITE:
            fh, ln, pdone = R(0), R(2), R(3)
            path = c.handles[fh]; size = c.files[path]
            alloc = -(-size // (CL * 512)) * CL * 512                     # bytes in clusters already owned
            room = alloc - size + c.free() * 512
            k = min(ln, room)
            c.files[path] = size + k
            self.w32(pdone, k)
            ret = c.req(0 if k == ln else -28)                            # partial write + error, as a full FAT
        elif a == FS_CLOSE:
            c.handles.pop(R(0), None); ret = c.req(0)
        elif a == FS_MKDIR:
            ret = c.req(0)
        elif a == FS_WAIT:
            ret = c.reqs.pop(R(0), -1)
        elif a == SD_SPACE:
            c.refreshes += 1
            self.w32(ICOM_FREE, c.free()); self.w32(ICOM_TOTAL, c.total); ret = 0
        elif a == OS_DELAY:
            ret = 0
        else:
            raise RuntimeError(f'runtime called unmodelled Icom code {a:#x}')
        u.reg_write(UC_ARM_REG_R0, ret & 0xffffffff)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    # ---- calling the runtime
    def call(self, fn, *args):
        u = self.u
        regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
        u.reg_write(UC_ARM_REG_CPSR, 0x1f)                               # SYS mode first: SP / LR are banked
        for i, v in enumerate(args):
            u.reg_write(regs[i], v & 0xffffffff)
        u.reg_write(UC_ARM_REG_SP, STACK)
        u.reg_write(UC_ARM_REG_LR, SENTINEL)
        u.emu_start(fn, SENTINEL, count=5_000_000)
        r = u.reg_read(UC_ARM_REG_R0)
        return r - (1 << 32) if r & 0x80000000 else r

    def svc(self, off):
        return self.r32(self.s['bicat_svc_table'] + off)

    def put(self, s, at=0):
        self.u.mem_write(STR + at, s.encode() + b'\0')
        return STR + at

    def f_open(self, name, mode):
        return self.call(self.svc(28), self.put(name), mode)

    def f_write(self, fd, n):
        return self.call(self.svc(36), fd, STR + 0x1000, n)

    def f_close(self, fd):
        return self.call(self.svc(40), fd)


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--fw', default='E140', choices=('E140', 'J140', 'E141', 'J141'))
    ap.add_argument('--elf', default=None)
    ap.add_argument('--blob', default=None)
    a = ap.parse_args(argv)
    set_fw(a.fw)
    rt = os.path.join(REPO, 'bicat', 'runtime', *([] if a.fw == 'E140' else [a.fw]))
    a.elf = a.elf or os.path.join(rt, 'bicat.elf')
    a.blob = a.blob or os.path.join(rt, 'bicat.bin')
    if not (os.path.exists(a.elf) and os.path.exists(a.blob)):
        print('test_cardfull: build the runtime first (bicat/runtime/build.sh)'); return 2
    bad = []

    def check(cond, what):
        print(('ok    ' if cond else 'FAIL  ') + what)
        if not cond:
            bad.append(what)

    APPS = 'C:\\IC-705\\Apps\\'
    # 1. nearly full card: 128 MiB, reserve 4 MiB (1 % = 1.3 MiB), 5 MiB free -> about 1 MiB for B-ICAT
    r = Rig(a.elf, a.blob)
    r.card = c = Card(128, 5)
    fd = r.f_open('PIC.BMP', 1)
    check(fd == 0, f'new file opens with 5 MiB free (fd {fd})')
    check(r.sd('reserve') == 4 * MB, f'reserve = max(4 MiB, 1 %) = {r.sd("reserve") / MB:.2f} MiB')
    wrote, res = 0, 0
    for _ in range(100):
        r.tick(20)
        res = r.f_write(fd, 32768)
        if res != 32768:
            break
        wrote += res
        if c.free() < 4 * MB:
            break
    check(res == ICAP_E_FULL, f'write refused with ICAP_E_FULL after {wrote // 1024} KiB (got {res})')
    check(c.free() >= 4 * MB, f'card never went into the reserve: {c.free() / MB:.2f} MiB free')
    check(c.files[APPS + 'PIC.BMP'] == wrote, 'nothing of the refused write reached the file')
    check(r.sd('full') == 1 and r.r32(r.ctl + O_BI_SCREEN) == 6, 'paused, the one-time notice opened (pop-up 6)')
    r.f_close(fd)
    check(c.files[APPS + 'PIC.BMP'] == 0, 'half-written file emptied at close')
    check(c.free() >= 5 * MB - CL, f'its space came back: {c.free() / MB:.2f} MiB free')

    # 2. while paused: new files and log appends refused, no fallback to Apps; existing files may be truncated
    r.w32(r.ctl + O_BI_SCREEN, 0)
    c.files['C:\\IC-705\\FILLER.BIN'] += 3 * 1024 * 1024 + 900 * 1024     # Icom fills the card behind our back
    r.tick(11000)
    fd = r.f_open('NEW.TXT', 1)
    check(fd == ICAP_E_FULL and APPS + 'NEW.TXT' not in c.files, f'new file refused, not created ({fd})')
    fd = r.f_open('LOGS\\HEARD.CSV', 1 | 0x40)
    check(fd == ICAP_E_FULL and APPS + 'LOGS\\HEARD.CSV' not in c.files, f'append refused, not created ({fd})')
    fhp = STR + 0x200
    lr = r.call(r.s['bicat_logs_append'], r.put('260101.TXT', 0x100), fhp, fhp + 4)
    check(lr == SD_E_FULL, f'daily log append refused with SD_E_FULL ({lr})')
    check(r.r32(r.ctl + O_LOGS_DIR) != 2 and not any(p.startswith(APPS + 'L2') for p in c.files),
          'log did not fall back to the Apps folder')
    check(r.r32(r.ctl + O_BI_SCREEN) == 0, 'notice not shown again in the same full spell')
    fd = r.f_open('PIC.BMP', 1)
    check(fd >= 0, f'an existing file can still be opened with truncate ({fd})')
    r.f_close(fd)
    check(c.free() < 4 * MB, f'(card below the reserve now: {c.free() / MB:.2f} MiB free)')
    c.files[APPS + 'BICAT.CFG'] = 700
    fd = r.f_open('BICAT.CFG', 1)
    res = r.f_write(fd, 700)
    r.f_close(fd)
    check(res == 700 and c.files[APPS + 'BICAT.CFG'] == 700, f'settings save rewrites its old size while full ({res})')
    c.files[APPS + 'NIXIE.CFG'] = 100
    fd = r.f_open('NIXIE.CFG', 1)
    res = r.f_write(fd, 40000)
    r.f_close(fd)
    check(res == ICAP_E_FULL and c.files[APPS + 'NIXIE.CFG'] == 0, f'a rewrite larger than the old clusters is refused ({res})')
    # an ICAP decoder while full: capture file and decode log rewritten at the same time (credit is per handle)
    c.files[APPS + 'FT8CAPA.PCM'] = 360000; c.files[APPS + 'FT8DEC.TXT'] = 3000
    fa = r.f_open('FT8CAPA.PCM', 1)
    fb = r.f_open('FT8DEC.TXT', 1)
    rb = r.f_write(fb, 3000); r.f_close(fb)
    ra = [r.f_write(fa, 36000) for _ in range(10)]; r.f_close(fa)
    check(rb == 3000 and ra == [36000] * 10 and c.files[APPS + 'FT8CAPA.PCM'] == 360000,
          f'two files rewritten in their own space while full (log {rb}, capture {ra.count(36000)}/10 chunks)')
    check(c.free() < 4 * MB, f'(still below the reserve: {c.free() / MB:.2f} MiB free, no fuller than before)')

    # 3. space returns: writing resumes by itself
    del c.files['C:\\IC-705\\FILLER.BIN']
    r.tick(1500)
    fd = r.f_open('LOGS\\HEARD.CSV', 1 | 0x40)
    check(fd >= 0, f'space freed: append works again ({fd})')
    res = r.f_write(fd, 100)
    check(res == 100 and r.sd('full') == 0, 'writing resumed, pause cleared')
    r.f_close(fd)
    check(c.files[APPS + 'LOGS\\HEARD.CSV'] == 100, 'appended record kept')

    # 4. space taken behind the runtime's back (Icom writing) between refreshes: the FS error is reported as full
    r = Rig(a.elf, a.blob)
    r.card = c = Card(128, 40)
    fd = r.f_open('REC.RAW', 1)
    r.f_write(fd, 4096)
    c.files['C:\\IC-705\\FILLER.BIN'] += 40 * 1024 * 1024 - 64 * 1024      # Icom's recorder fills the card
    r.tick(100)
    res = r.f_write(fd, 128 * 1024)
    check(res == ICAP_E_FULL, f'stale estimate: the FS error after a fresh look is ICAP_E_FULL ({res})')
    r.f_close(fd)
    check(c.files[APPS + 'REC.RAW'] == 0, 'that half-written file emptied too')

    # 5. recording service (rec.c): the B-ICAT task's flush hits the reserve, the recording is emptied
    r = Rig(a.elf, a.blob)
    r.card = c = Card(128, 4)
    ro = r.call(r.s['rt_rec_open'], r.put('VOICE.RAW'))
    check(ro == ICAP_E_FULL and APPS + 'VOICE.RAW' not in c.files, f'no recording with only the reserve free ({ro})')
    r.card = c = Card(128, 5)
    r.tick(20000)
    ro = r.call(r.s['rt_rec_open'], r.put('VOICE.RAW'))
    check(ro == 0, f'recording opens with 5 MiB free ({ro})')
    refused = False
    for i in range(600):
        r.call(r.s['rt_rec_write'], STR + 0x1000, 4096)
        r.tick(50)
        r.call(r.s['bicat_rec_task'], r.ctl)
        if r.sd('full'):
            refused = True
            break
    check(refused and c.files[APPS + 'VOICE.RAW'] == 0, 'recording stopped at the reserve and emptied')
    check(c.free() >= 4 * MB - CL, f'reserve kept: {c.free() / MB:.2f} MiB free')

    # 6. another firmware (SDF binding missing): unguarded, exactly as before (writes until the FS fails)
    r = Rig(a.elf, a.blob, sdf=False)
    r.card = c = Card(128, 1)
    fd = r.f_open('PIC.BMP', 1)
    res = r.f_write(fd, 64 * 1024)
    check(res == 64 * 1024 and c.refreshes == 0, 'no SDF binding: no refresh, writes not guarded')

    print('RESULT:', 'PASS' if not bad else f'FAIL ({len(bad)})')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
