#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: bicat/make_image.py (our own: blob address, hook sites and their expected stock words); container,
# compression and rebuild by tools/bicatpatch (docs/rewrite/patcher/SPEC.md, BUILD.md, PIPELINE.md).
"""B-ICAT image build on our own patcher (TEST ONLY - never install from here). Drop-in for bicat/make_image.py.

usage: make_image_own.py OUTDIR [--fw E140|J140|E141|J141] [--dat 705E140.dat] [--blob bicat.bin] [--elf bicat.elf]
                         [--flash-template stock_flash.bin] [--no-bootkey]
Stock 705E140 (or 705J140, --fw J140; docs/J140.md) main image (decoded from the official .dat by bicatpatch) +
B-ICAT runtime blob at 0x2036a000 + hook patches -> OUTDIR/bicat_main.bin -> repacked
OUTDIR/705<FW>_bicat.TESTONLY.dat -> re-decode identity check -> emulator flash image (OUTDIR/ic705_bicat_flash.bin,
only if the stock flash template exists).
Relative paths are taken from the current folder, as with make_image.py (mkrelease.sh runs it from bicat/).
Defaults: --fw E140, --dat <work>/firmware/705<FW>.dat, --blob <repo>/bicat/runtime/bicat.bin (J140:
<repo>/bicat/runtime/J140/bicat.bin, built with FW=J140 bicat/runtime/build.sh) and --elf next to it,
--flash-template <tmp>/stock_flash.bin. Every Icom address comes from bicat/bind/fwaddr.py for the variant.
Patches (all on Icom's stock image): see HOOKS below; each checks the stock word it replaces.
Start-up clear (docs/incident/HARDENING.md): Icom's start-up walks a region table before the RTOS and any interrupt
(copy RW data, zero the ZI areas). The table cannot grow in place (code follows it at 0x2000533c), so it is moved
into the zero fill between Icom's image end and the blob (STARTUP_TABLE) with one more entry that zeroes B-ICAT's
.bss (__bss_start__..__bss_end__ from --elf) with Icom's own zero routine. The blob must also carry .bss as zeros
(checked against the ELF): .bss is zero twice. bicat/make_image.py (the older builder) has neither.
Boot key (DEFAULT ON since 2026-12-08, owner decision): the .dat carries the frozen B-ICAT boot-key bootstrap
(bicat/bootkey, docs/rewrite/bootkey/DESIGN.md) instead of Icom's: hold POWER ~2.5 s at a cold power-on to boot the
other firmware slot. The block is identical in every build (MD5 checked against bootkey.PATCHED_MD5), so Icom's
updater writes it once (first install) and skips it afterwards. --no-bootkey keeps Icom's bootstrap (tests only:
installing such a file on a radio that has the key writes Icom's block back and removes the key)."""
import argparse
import hashlib
import os
import struct
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'tools'))
import bicatpatch as bp            # noqa: E402
sys.path.insert(0, os.path.join(REPO, 'bicat', 'bind'))
import fwaddr                      # noqa: E402
from bicat_elf import Elf, bss_range   # noqa: E402
sys.path.insert(0, os.path.join(REPO, 'bicat', 'bootkey'))
import bootkey                     # noqa: E402

BASE = 0x20005000                  # load address of the main image
ENTRY = 0x2036a000                 # B-ICAT runtime blob (E140, J140, J141; E141 0x2036a200: set_fw, fwaddr 'entry')
CODE_GAP_END = 0x2037fc00          # the blob must end before this
STOCK_LEN = 0x364ddc               # E140; per variant: fwaddr.FIRMWARE[fw]['main_len'] (J140 0x364abc)
STOCK_MD5 = '62fbe39f29bcf0b3cc341b861912047d'
STOCK_END = BASE + STOCK_LEN       # 0x20369ddc: first byte after Icom's image (zero fill up to ENTRY); J140 0x20369abc

# Icom's start-up region walker (Thumb, 0x200052c8): for each 16-byte entry {src, dst, len, fn} from [TABLE_PTR]
# to [TABLE_END_PTR] it calls fn|1 (r0 = src, r1 = dst, r2 = len). Runs from the reset code before the RTOS starts,
# with IRQ and FIQ masked. fn 0x200052ec copies words, fn 0x200052fc zeroes words (len a multiple of 4, dst aligned).
TABLE_PTR, TABLE_END_PTR = 0x200052e4, 0x200052e8
ICOM_COPY, ICOM_ZERO = 0x200052ec, 0x200052fc
STOCK_TABLE = 0x2000530c


def stock_entries(fw='E140'):
    """Icom's three start-up entries; the variants differ in where the RW image and Icom's image end are
    (J140: 0x20367b78, 0x20369abc) and, in 1.41, in the RW length (0x1f44 -> 0x1f48, the ZI start moves with it;
    docs/F141.md). The ZI end and the uncached ZI are the same in all four."""
    f = fwaddr.FIRMWARE[fw]
    zi = 0x20380000 + f['rw_len']
    return [(f['rw_src'], 0x20380000, f['rw_len'], ICOM_COPY),        # RW data image -> 0x20380000
            (BASE + f['main_len'], zi, 0x20830e40 - zi, ICOM_ZERO),    # ZI to 0x20830e40 (incl. the Tier-0 carve)
            (0x2084c000, 0x2084c000, 0x001a7380, ICOM_ZERO)]            # uncached ZI to 0x209f3380


STOCK_ENTRIES = stock_entries('E140')
STARTUP_TABLE = 0x20369de0         # moved table: in the zero fill after Icom's image, before the blob (16-aligned);
                                   # the same address for J140 (its zero fill starts earlier, at 0x20369abc);
                                   # 1.41: right after Icom's image (startup_table(fw))


def startup_table(fw='E140'):
    """where the moved start-up table goes: 0x20369de0 in 1.40 (both variants, as released), else Icom's image end
    rounded up to 16 (E141 0x2036a1a0, J141 0x20369e60)"""
    if fw in ('E140', 'J140'):
        return 0x20369de0
    return (BASE + fwaddr.FIRMWARE[fw]['main_len'] + 15) & ~15


def set_fw(fw):
    """point the module's per-variant globals (ENTRY, STARTUP_TABLE, STOCK_ENTRIES, HOOKS) at variant fw; the tools
    that import this module (check_ram_rule, ramtest) call it once with their --fw"""
    global ENTRY, STARTUP_TABLE, STOCK_ENTRIES, HOOKS
    ENTRY = fwaddr.FIRMWARE[fw]['entry']
    STARTUP_TABLE = startup_table(fw)
    STOCK_ENTRIES = stock_entries(fw)
    HOOKS = hooks(fw)


def read_startup_table(img, base=BASE):
    """the region table exactly as Icom's walker will see it in a (stock or patched) main image: [(src, dst, len, fn)]"""
    w = lambda va: struct.unpack_from('<I', img, va - base)[0]
    t, e = w(TABLE_PTR), w(TABLE_END_PTR)
    assert base <= t < e <= base + len(img) and (e - t) % 16 == 0, 'start-up table pointers out of the image'
    return [struct.unpack_from('<IIII', img, t - base + 16 * k) for k in range((e - t) // 16)]


def startup_entries(bss, fw='E140'):
    """Icom's three entries + B-ICAT's .bss clear (Icom's zero routine)"""
    s, e = bss
    assert s % 4 == 0 and e % 4 == 0 and ENTRY <= s < e <= CODE_GAP_END, \
        f'.bss {s:#x}..{e:#x} must be word aligned inside the code gap (Icom\'s zero loop needs len % 4 == 0)'
    return stock_entries(fw) + [(0, s, e - s, ICOM_ZERO)]


def patch_startup_table(img, bss, fw='E140'):
    """write the extended table at STARTUP_TABLE and point the walker at it (both pointers checked against stock)"""
    assert read_startup_table(img) == stock_entries(fw), f'start-up table is not stock {fwaddr.FIRMWARE[fw]["name"]}'
    ents = startup_entries(bss, fw)
    end = STARTUP_TABLE + 16 * len(ents)
    assert BASE + fwaddr.FIRMWARE[fw]['main_len'] <= STARTUP_TABLE and end <= ENTRY, \
        'start-up table does not fit before the blob'
    o = STARTUP_TABLE - BASE
    assert img[o:o + 16 * len(ents)] == bytes(16 * len(ents)), 'start-up table area is not zero fill'
    for k, ent in enumerate(ents):
        struct.pack_into('<IIII', img, o + 16 * k, *ent)
    for va, new, old in ((TABLE_PTR, STARTUP_TABLE, STOCK_TABLE), (TABLE_END_PTR, end, STOCK_TABLE + 48)):
        cur = struct.unpack_from('<I', img, va - BASE)[0]
        assert cur == old, f'{va:#x}: found {cur:#x}, expected {old:#x} (not stock {fwaddr.FIRMWARE[fw]["name"]}?)'
        struct.pack_into('<I', img, va - BASE, new)
    assert read_startup_table(img) == ents


def check_blob_elf(blob, elf):
    """the blob must hold every ALLOC section of the ELF, .bss included as zeros (the 1c7955a rule, here again)"""
    top = max(a + sz for n, a, sz, nobits in elf.alloc_sections())
    assert ENTRY + len(blob) >= top, (f'bicat.bin ({len(blob)} B) ends at {ENTRY + len(blob):#x}, before the ELF\'s end '
                                      f'{top:#x}: .bss would not be in the image')
    s, e = bss_range(elf)
    assert blob[s - ENTRY:e - ENTRY] == bytes(e - s), '.bss bytes in bicat.bin are not zero'


def arm_bl(src, dst):
    return 0xEB000000 | (((dst - (src + 8)) >> 2) & 0xFFFFFF)


def arm_b(src, dst):
    return 0xEA000000 | (((dst - (src + 8)) >> 2) & 0xFFFFFF)


def hooks(fw='E140'):
    """(address, new word, expected stock word, what): the same sites, slots and words in every variant, with the
    variant's Icom addresses (bicat/bind/fwaddr.py; E140 values as bicat/make_image.py has them)"""
    A = fwaddr.table(fw)
    bl = lambda site, callee: (A[site], arm_bl(A[site], ENTRY + SLOT[site]), arm_bl(A[site], A[callee]))
    regional = [] if fw[0] != 'J' else [   # J140/J141 band plan (region.c): Icom's region function answers ctl.region
        (A['site_region'], arm_b(A['site_region'], ENTRY + 0x44), 0xe3a00000, 'J140 band plan: region function (mov r0,#0)'),
    ]
    return regional + [
        (*bl('site_audio', 'audio_callee'), 'audio: 36-sample RX block -> B-ICAT'),
        (A['site_malloc_end'], 0x207f0000, 0x20830a40, 'malloc pool end -> Tier-0 RAM carve'),
        (*bl('site_tx_audio', 'tx_wlan_audio'), 'M4 TX: WLAN TX-audio fetch'),
        (A['site_modsrc'], arm_bl(A['site_modsrc'], ENTRY + 0x14), 0xe7d00001, 'M4 TX: modulation-source lookup (ldrb r0,[r0,r1])'),
        (*bl('site_mic', 'mic_callee'), 'mic block'),
        (A['site_recstart'], arm_b(A['site_recstart'], ENTRY + 0x20), 0xe3a03001, 'QSO recorder start (mov r3,#1)'),
        (A['site_afgate'], arm_bl(A['site_afgate'], ENTRY + 0x18), 0xe5d652fc, 'AF gate (ldrb r5,[r6,#0x2fc])'),
        (*bl('site_touch', 'touch_read'), 'API 9: touch read'),
        (*bl('site_key', 'key_scan'), 'API 9: key scan'),
        (*bl('site_keyhold', 'key_hold'), 'API 9: key hold'),
        (*bl('site_civ_ng', 'civ_ng'), 'API 11: CI-V NG call'),
        (*bl('site_scope_conv', 'scope_conv'), 'API 33: scope sweep converter (auto level)'),
        (*bl('site_micscreen', 'voice_screen'), 'API 35: mic listen (Voice TX screen test in the routing)'),
        (A['vec_dabt'], ENTRY + 0x34, A['icom_dabt'], 'API 19: data abort vector literal'),
        (A['vec_pabt'], ENTRY + 0x38, A['icom_pabt'], 'API 19: prefetch abort vector literal'),
        (A['vec_und'], ENTRY + 0x3c, A['icom_und'], 'API 19: undefined instruction vector literal'),
        (A['vec_irq'], ENTRY + 0x40, A['icom_irq'], 'API 22: IRQ vector literal (CPU sampler)'),
    ]


SLOT = {'site_audio': 0x00, 'site_tx_audio': 0x10, 'site_mic': 0x1c, 'site_touch': 0x24, 'site_key': 0x28,
        'site_keyhold': 0x2c, 'site_civ_ng': 0x30, 'site_scope_conv': 0x48, 'site_micscreen': 0x4c}     # entry-block slots of the BL hooks (hook.S)
HOOKS = hooks('E140')              # (address, new word, expected stock word, what) for 705E140


def build_image(stock, blob, bss, fw='E140'):
    """Stock image + zero fill up to ENTRY + blob, the moved start-up table with B-ICAT's .bss entry (bss = (start,
    end)), then the hook words. Raises AssertionError on a non-stock site."""
    f = fwaddr.FIRMWARE[fw]
    set_fw(fw)
    assert len(stock) == f['main_len'], f'unexpected stock image size (not {f["name"]}?)'
    assert ENTRY + len(blob) <= CODE_GAP_END, 'B-ICAT blob too large for the code gap'
    img = bytearray(stock)
    img += bytes(ENTRY - BASE - len(img)) + blob
    patch_startup_table(img, bss, fw)
    for va, new, expect, what in hooks(fw):
        o = va - BASE
        cur = struct.unpack_from('<I', img, o)[0]
        assert cur == expect, '%#x (%s): found %#x, expected %#x (not stock %s?)' % (va, what, cur, expect, f['name'])
        struct.pack_into('<I', img, o, new)
    return bytes(img)


def main(argv=None):
    a = argparse.ArgumentParser(description='B-ICAT test image build on bicatpatch (drop-in for make_image.py)')
    a.add_argument('outdir')
    a.add_argument('--fw', default='E140', choices=fwaddr.VARIANTS, help='Icom firmware variant (docs/J140.md)')
    a.add_argument('--dat', default=None, help='official .dat (default: <work>/firmware/705<FW>.dat)')
    a.add_argument('--blob', default=None, help='default: bicat/runtime/bicat.bin, J140: bicat/runtime/J140/bicat.bin')
    a.add_argument('--elf', default=None, help='bicat.elf of the blob (default: next to --blob)')
    a.add_argument('--flash-template', default='<tmp>/stock_flash.bin')
    a.add_argument('--bootkey', dest='bootkey', action='store_true', default=True,
                   help='frozen boot-key bootstrap (the default; kept for old command lines)')
    a.add_argument('--no-bootkey', dest='bootkey', action='store_false', help='keep Icom\'s bootstrap (tests only)')
    g = a.parse_args(argv)
    F = fwaddr.FIRMWARE[g.fw]
    set_fw(g.fw)
    g.dat = g.dat or F['dat']
    g.blob = g.blob or os.path.join(REPO, 'bicat', 'runtime', *([] if g.fw == 'E140' else [g.fw]), 'bicat.bin')
    out = g.outdir
    os.makedirs(out, exist_ok=True)
    raw = open(g.dat, 'rb').read()
    cont = bp.open_container(raw)
    stock = bp.decode_main(cont)
    assert hashlib.md5(stock).hexdigest() == F['main_md5'], f'not the official {F["name"]} main image'
    blob = open(g.blob, 'rb').read()
    elf = Elf(g.elf or os.path.join(os.path.dirname(os.path.abspath(g.blob)), 'bicat.elf'))
    check_blob_elf(blob, elf)
    import re as _re                                                    # the blob must be built for this variant
    tag = _re.search(rb'Application runtime added to Icom firmware\n(705[EJ]14[01])\.', blob)
    assert tag and tag.group(1).decode() == F['name'], \
        f'{g.blob} was not built for {F["name"]} (FW={g.fw} bicat/runtime/build.sh)'
    img = build_image(stock, blob, bss_range(elf), g.fw)
    print('start-up table at %#x: %d entries, B-ICAT .bss %#x..%#x cleared by Icom\'s walker'
          % (STARTUP_TABLE, len(read_startup_table(img)), *bss_range(elf)))
    with open(os.path.join(out, 'bicat_main.bin'), 'wb') as f:
        f.write(img)
    import check_ram_rule                                               # the RAM rule on the image as built
    if check_ram_rule.main(['--fw', g.fw, '--elf', elf.path, '--blob', g.blob, '--image', os.path.join(out, 'bicat_main.bin')]):
        raise SystemExit('RAM rule failed on the built image')
    boot = bootkey.patch_bootstrap(cont.bootstrap) if g.bootkey else None
    if boot is not None and hashlib.md5(boot).hexdigest() != bootkey.PATCHED_MD5:      # frozen bytes, twice checked
        raise SystemExit('boot-key bootstrap is not the frozen block %s' % bootkey.PATCHED_MD5)
    res = bp.repack(raw, img, bootstrap=boot)
    new = res.output
    tdat = os.path.join(out, '%s_bicat.TESTONLY.dat' % F['name'])
    with open(tdat, 'wb') as f:
        f.write(new)
    print('repacked', len(new), 'md5', hashlib.md5(new).hexdigest())
    print('image', len(img), 'md5', hashlib.md5(img).hexdigest(), 'packed', res.report['out_packed_len'])
    # identity check: read the written file back and decode it with the container checks of SPEC 10.1
    back = bp.open_container(open(tdat, 'rb').read())
    assert bp.decode_main(back) == img, 're-decoded image differs!'
    print('re-decode check: identical')
    bmd5 = hashlib.md5(back.bootstrap).hexdigest()
    if g.bootkey:
        assert back.bootstrap == boot and bmd5 == bootkey.PATCHED_MD5, 'bootstrap in the .dat is not the boot-key block!'
        print('bootstrap: B-ICAT boot key (frozen), md5', bmd5)
    else:
        assert back.bootstrap == cont.bootstrap, 'bootstrap in the .dat is not Icom\'s!'
        print('bootstrap: Icom stock, md5', bmd5)
    if not os.path.exists(g.flash_template):
        print('no stock flash template locally; on the laptop: mkflash.py <clear body> <stock flash> <out> '
              '(clear body: python3 -m bicatpatch extract %s main.bin --body body.bin)' % tdat)
        return 0
    body = bytes(back.body)
    fl = bytearray(open(g.flash_template, 'rb').read())
    fl[0:0x600000] = body[0:0x600000]
    fl[0xC00000:0xC00000 + len(body) - 0x600000] = body[0x600000:]
    with open(os.path.join(out, 'ic705_bicat_flash.bin'), 'wb') as f:
        f.write(fl)
    print('flash ->', os.path.join(out, 'ic705_bicat_flash.bin'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
