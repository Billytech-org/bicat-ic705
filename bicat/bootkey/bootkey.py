#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: bicat/bootkey/bootkey.S (our code); docs/rewrite/bootkey/DESIGN.md (hook sites, evidence);
# docs/rewrite/patcher/SPEC.md 5.2 / 8.4 / 10.3 (bootstrap layout, bootstrap section, tag rule).
"""B-ICAT boot key: the frozen patch to Icom's 64 KiB bootstrap block (705E140 stock loader).

The patch is our own instructions and the offsets they go to; the only Icom-derived values are the two stock words
that are checked before they are replaced, and MD5s. The patched block must be byte-identical in every B-ICAT release
built with --bootkey, so Icom's updater writes it once and then always finds it equal (docs/FIRMWARE_UPDATE_EMU.md).
Any change here or in bootkey.S changes PATCHED_MD5 and is refused until the frozen values are updated on purpose.

  bootkey.py build [--out DIR]          assemble bootkey.S with the pinned toolchain; refuse unless == CODE_HEX
  bootkey.py check OFFICIAL.dat         patch the official bootstrap in memory; print the MD5s (refuse on mismatch)
  bootkey.py bootstrap OFFICIAL.dat OUT write the patched 64 KiB block (Icom bytes: local build folders only)
  bootkey.py dat OFFICIAL.dat OUT.dat   "factory + boot key": the official file with only the bootstrap replaced
                                        (Icom's own packed stream kept, so a slot holding factory 1.40 compares
                                        equal: the way back to factory that keeps the key; Icom bytes, never commit)

Library: patch_bootstrap(stock_bootstrap) -> bytes;  from_dat(dat_bytes) -> bytes."""
import hashlib
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLCHAIN = os.environ.get('ARM_TC', '<work>/tools/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi/bin')

BOOT_LEN = 0x10000
FLASH_BASE = 0x18000000              # the bootstrap block is flash 0x000000, XIP 0x18000000
CODE_OFF = 0x8000                    # bootkey.S is linked at 0x18008000 (free 0xFF flash in the stock block)
CODE_END_MAX = 0xF000                # keep clear of the end of the block

# Our 560 bytes (bootkey.S assembled with Arm GNU Toolchain 13.3.Rel1, bootkey.ld). Frozen: see the docstring.
CODE_HEX = (
    'f04f2de9ec319fe533ff2fe10040a0e1e4119fe50000d1e5800010e35800001ad8119fe5b000d1e18008b0e15400001a'
    'cc119fe50000d1e5000050e35000001ac0519fe502ac85e203bc85e2b8119fe5b060d1e1800086e3b000c1e1010aa0e3'
    '010050e2fdffff1ab002dae1800010e34100001a1c7f19ee3c8f19ee2800c7e3010080e31c0f09ee0201a0e33c0f09ee'
    '6ff07ff51d9f19eeb002dae1800010e33100001a1d0f19ee090040e05c119fe5010050e1f7ffff3a000054e350019f05'
    '50019f15310000eb000050e348919f050300000a44919fe5000054e30140a0030040a013b802d5e1b812dbe103002de9'
    '0810c1e3b812cbe11d2f19ee0230a0e1b802d5e1080020e2b802c5e1b002dae1800010e30900001a1d0f19ee021040e0'
    'fcc09fe50c0051e10400002a031040e0090051e1f4ffff3a0030a0e1efffffea0300bde8080000e2b8c2d5e108c0cce3'
    '00c08ce1b8c2c5e1081001e2b8c2dbe108c0cce301c08ce1b8c2cbe1020118e30201a0035c0f090e1c7f09ee88109fe5'
    'b060c1e10400a0e1f04fbde894f09fe5001090e5042090e5010a51e31300003a84309fe5030051e11000008a010a52e3'
    '0e00003a020552e30c00008a083080e2013083e0203043e2ffc0a0e32020a0e30110d3e401c00ce0012052e2fbffff1a'
    'ff005ce30100000a0100a0e31eff2fe10000a0e31eff2fe1b44500200400fefc0818fffc204f00200030fefc2070fefc'
    '00ca9a3b000001180000601800c2eb0b005a62020020bcbe08460020f8ff5e00')
CODE_MD5 = '14fd20caa3598ca4e7f1a22c14bffec8'

# (bootstrap offset, our word, the stock word it replaces, what). Both sites are in the loader the bootstrap copies
# to 0x20004000 (copy length 0x9bc, unchanged).
HOOKS = [
    (0x4604, 0xE59FF1EC, 0xEBFFFFEA,
     'slot choice: "bl 0x200045b4" (marker compare) -> "ldr pc, [pc, #0x1ec]" (jump via 0x200047f8)'),
    (0x47F8, FLASH_BASE + CODE_OFF, 0x00000000,
     'zero pad after the tag text at 0x200047e8 (not referenced by the loader) -> bootkey entry 0x18008000'),
]

STOCK_MD5 = '9f97d0004c205a5d5bb247578098e153'       # 705E140 bootstrap block (SPEC 12 in_bootstrap_md5)
PATCHED_MD5 = '6057284ea9d7959f78a21f358e1a6db5'     # the frozen boot-key block (emulator-tested, DESIGN.md)


class BootkeyError(Exception):
    pass


def code():
    c = bytes.fromhex(CODE_HEX)
    if hashlib.md5(c).hexdigest() != CODE_MD5:
        raise BootkeyError('CODE_HEX does not match CODE_MD5')
    return c


def patch_bootstrap(stock):
    """Stock 705E140 bootstrap block -> the B-ICAT boot-key block. Refuses anything but the stock block."""
    stock = bytes(stock)
    if len(stock) != BOOT_LEN:
        raise BootkeyError('bootstrap is %d bytes, expected 0x%x' % (len(stock), BOOT_LEN))
    md5 = hashlib.md5(stock).hexdigest()
    if PATCHED_MD5 is not None and md5 == PATCHED_MD5:
        return stock                                  # already patched (idempotent)
    if md5 != STOCK_MD5:
        raise BootkeyError('bootstrap MD5 %s is not the stock 705E140 block (%s)' % (md5, STOCK_MD5))
    c = code()
    if CODE_OFF + len(c) > CODE_END_MAX:
        raise BootkeyError('bootkey code too large')
    b = bytearray(stock)
    if b[CODE_OFF:CODE_OFF + len(c)] != b'\xff' * len(c):
        raise BootkeyError('code area 0x%x.. is not free (0xFF)' % CODE_OFF)
    for off, new, old, what in HOOKS:
        cur = struct.unpack_from('<I', b, off)[0]
        if cur != old:
            raise BootkeyError('0x%x (%s): found %#x, expected stock %#x' % (off, what, cur, old))
        struct.pack_into('<I', b, off, new)
    b[CODE_OFF:CODE_OFF + len(c)] = c
    out = bytes(b)
    got = hashlib.md5(out).hexdigest()
    if PATCHED_MD5 is not None and got != PATCHED_MD5:
        raise BootkeyError('patched bootstrap MD5 %s, frozen value %s: the boot key changed' % (got, PATCHED_MD5))
    return out


def from_dat(dat):
    """Patched bootstrap block for an official 705E140 .dat (bytes), via tools/bicatpatch."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), 'tools'))
    import bicatpatch as bp
    return patch_bootstrap(bp.open_container(bytes(dat)).bootstrap)


def factory_dat(dat):
    """The official .dat with the boot-key bootstrap and everything else unchanged (same packed stream, header,
    trailer); new MD5 digest. Returns (bytes, body)."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), 'tools'))
    import bicatpatch as bp
    from bicatpatch import container as C
    cont = bp.open_container(bytes(dat))
    boot = patch_bootstrap(cont.bootstrap)
    out, body, _ = C.rebuild(cont, boot, cont.stream, cont.image_len)
    back = bp.open_container(out)
    if bytes(back.body[C.BOOT_LEN:]) != bytes(cont.body[C.BOOT_LEN:]) or back.bootstrap != boot:
        raise BootkeyError('factory + boot key rebuild is not the official body with the new bootstrap')
    return out, body


def assemble(outdir):
    """Assemble bootkey.S; returns the code bytes. Writes bootkey.o / .elf / .bin to outdir."""
    tc = lambda t: os.path.join(TOOLCHAIN, 'arm-none-eabi-' + t)
    o, elf, bn = (os.path.join(outdir, 'bootkey' + e) for e in ('.o', '.elf', '.bin'))
    subprocess.run([tc('as'), '-mcpu=cortex-a9', '-o', o, os.path.join(HERE, 'bootkey.S')], check=True)
    subprocess.run([tc('ld'), '-T', os.path.join(HERE, 'bootkey.ld'), '-o', elf, o], check=True)
    subprocess.run([tc('objcopy'), '-O', 'binary', elf, bn], check=True)
    with open(bn, 'rb') as f:
        return f.read()


def main(argv=None):
    a = sys.argv[1:] if argv is None else argv
    if not a or a[0] not in ('build', 'check', 'bootstrap', 'dat'):
        print(__doc__)
        return 2
    if a[0] == 'build':
        out = a[a.index('--out') + 1] if '--out' in a else None
        with tempfile.TemporaryDirectory(prefix='bootkey_') as t:
            c = assemble(out or t)
        md5 = hashlib.md5(c).hexdigest()
        print('bootkey.S -> %d bytes, MD5 %s' % (len(c), md5))
        if c.hex() != CODE_HEX:
            print('REFUSED: assembled code differs from the frozen CODE_HEX (boot key would change)')
            return 1
        print('identical to the frozen CODE_HEX')
        return 0
    with open(a[1], 'rb') as f:
        dat = f.read()
    try:
        boot = from_dat(dat)
    except BootkeyError as e:
        print('REFUSED: %s' % e)
        return 1
    print('stock bootstrap  %s' % STOCK_MD5)
    print('patched bootstrap %s  (%d bytes of code at 0x%x, %d hook words)'
          % (hashlib.md5(boot).hexdigest(), len(code()), CODE_OFF, len(HOOKS)))
    if a[0] == 'bootstrap':
        with open(a[2], 'wb') as f:
            f.write(boot)
        print('->', a[2])
    if a[0] == 'dat':
        out, _ = factory_dat(dat)
        with open(a[2], 'wb') as f:
            f.write(out)
        print('factory + boot key .dat -> %s  %d bytes  MD5 %s (body after 0x10000 identical to the official file)'
              % (a[2], len(out), hashlib.md5(out).hexdigest()))
    return 0


if __name__ == '__main__':
    sys.exit(main())
