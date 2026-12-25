#!/usr/bin/env python3
"""Generate the per-firmware binding headers of the B-ICAT runtime (docs/J140.md):

  bind_table.h      every Icom function B-ICAT binds to, with an FNV-1a hash of its first HASH_LEN bytes in the stock
                    image. At boot B-ICAT re-hashes RAM; a mismatch disables the feature (probe says absent) instead of
                    calling into the wrong code.
  bind_table_idx.h  entry indices and group bits
  icom_addr.h       every Icom address of bicat/bind/fwaddr.py as ICOM_<NAME> (hook.S and the C code use these),
                    the variant (ICOM_FW_<FW>, ICOM_FW_JAPAN for J140/J141, BICAT_ENTRY, ICOM_FW_NAME, ICOM_FW_BUILD, BICAT_FW_FLAGS)

Usage: gen_bind.py [--fw E140|J140] STOCK_main.application.bin [bind_table.h bind_table_idx.h [icom_addr.h]]
Addresses come from bicat/bind/fwaddr.py (E140: the project's own analysis; J140: tools/fwport.py); the stock image
must be the official main image of that variant (MD5 checked)."""
import os, sys, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fwaddr
BASE, HASH_LEN = 0x20005000, 32   # main.application.bin loads at 0x20005000 (main.elf)
# name, feature group (bit in bicat_bind_ok), kind ('fn' auto-detects ARM/Thumb, 'data' = bytes only); the
# address of each name per variant is in fwaddr.py (E140 / J140 columns)
BIND = [
    ('rt_tsk_create',     'TASK', 'fn'),   # RTX kernel: task create (called via svc 0, r12)
    ('osThreadCreate',    'TASK', 'fn'),   # CMSIS wrapper (reference: proves the svc 0 / r12 path)
    ('sd_space',          'SDF', 'fn'),  # Icom's free-space refresh (r0 = 0: drive "sd2a"): FS request 0x17 (drive
                                                     # list), free / total 512-byte blocks -> 0x203802fc / 0x20380300 (card-full
                                                     # protection, docs/CARD_FULL.md). Took the slot of svcThreadCreate (a
                                                     # reference-only TASK entry, never called) because the table is full.
    ('osDelay',           'TASK', 'fn'),
    ('osThreadTerminate', 'TASK', 'fn'),
    ('osThreadGetId',     'TASK', 'fn'),
    ('audio_callee',      'AUDIO', 'fn'),  # Icom's original callee behind our RX audio hook (site_audio)
    ('sd_dir_open',       'SD', 'fn'),
    ('sd_dir_read',       'SD', 'fn'),
    ('sd_dir_close',      'SD', 'fn'),
    ('sd_file_open',      'SD', 'fn'),
    ('sd_file_read',      'SD', 'fn'),
    ('sd_file_seek',      'SD', 'fn'),
    ('sd_file_close',     'SD', 'fn'),
    ('fs_wait',           'SD', 'fn'),
    ('screen_goto',       'DECODE', 'fn'),
    ('decode_text_clear', 'DECODE', 'fn'),
    ('decode_text_append', 'DECODE', 'fn'),
    ('tx_set',            'TX', 'fn'),
    ('tx_permitted',      'TX', 'fn'),
    ('sd_file_write',     'SDW', 'fn'),  # FS request 0x12 (fh, buf, len, &written), as read (0x11)
    ('sd_mkdir',          'SDW', 'fn'),  # FS request 1: make a folder (path, 0, ctx36), as Icom's folder set-up FUN_200664b8
    ('icom_rec_stop',     'REC', 'fn'),  # QSO recorder stop (r0 = 0 main), as the menu's <<REC Stop>> does
    ('icom_rec_active',   'REC', 'fn'),  # 1 while a QSO recording runs (r0 = 0)
    ('civ_ng',            'CIV', 'fn'),  # CI-V: NG reply for unknown commands (our hook: site_civ_ng)
    ('civ_hdr',           'CIV', 'fn'),  # reply header (buf, cmd, 0xff) -> write pointer (HellMon)
    ('civ_fd',            'CIV', 'fn'),  # append FD
    ('civ_ready',         'CIV', 'fn'),  # reply ready (send)
    ('civ_set_freq',      'TUNE', 'fn'), # CI-V 05's set-frequency (rx, nbytes, flag, 2); BCD from the frame
    ('icom_activity',     'WAKE', 'fn'), # user activity: wake the screen saver (0x20380721), reset the idle timer
    ('ee_req_serve',      'EE', 'fn'),   # API 29: main task serves the EEPROM request block 0x20399f78 (backup.c)
    ('batt_10mv',         'PWR', 'fn'),  # API 29: battery voltage, 10 mV units (0 without battery)
]   # at most 32 entries: ctl.bind_bad is one bit per entry
GROUPS = ['TASK', 'AUDIO', 'SD', 'DECODE', 'TX', 'SDW', 'REC', 'CIV', 'TUNE', 'WAKE', 'EE', 'PWR', 'SDF']
# NET group: its own table (the 32-entry BIND table is full; ctl.bind_bad has one bit per entry). bind.c verifies it
# into ctl.net_bind: bit 0 = every entry matched, bits 8-14 = entries that did not.
BIND_NET = ['sl_socket', 'sl_close', 'sl_connect', 'sl_send', 'sl_recv', 'sl_setsockopt', 'sl_dns']
assert len(BIND_NET) <= 7, 'ctl.net_bind: entry bad bits are 8-14'
# NETSRV group (API 34, runtime release RA): bind, listen, accept, sendto, recvfrom. Its own table, so a variant where
# one of them does not verify keeps the TCP client: ctl.net_bind bit 1 = every entry matched, bits 16-20 = entries
# that did not.
BIND_NETSRV = ['sl_bind', 'sl_listen', 'sl_accept', 'sl_sendto', 'sl_recvfrom']
assert len(BIND_NETSRV) <= 5, 'ctl.net_bind: NETSRV bad bits are 16-20'
# RB group (API 35, runtime release RB, docs/RUNTIME_RB.md): Icom's VOX predicate (mic listen refuses while VOX could
# trip on the operator's voice) and the RF POWER band class (the txpwr= ceiling reads Icom's own setting). Own table, so
# a variant where one does not verify keeps everything else: ctl.rb_bind bit 0 = every entry matched, bits 8-9 = the
# entries that did not.
BIND_RB = ['vox_on', 'rf_band']
assert len(BIND_RB) <= 2, 'ctl.rb_bind: bad bits are 8-9'

def fnv(b):
    h = 0x811c9dc5
    for x in b: h = ((h ^ x) * 0x01000193) & 0xffffffff
    return h

def is_thumb(b):
    # ARM push{..lr} = e92d4xxx (bytes xx xx 2d e9) / stmdb; Thumb push = bxxx with b5 high byte, push.w = 2d e9 ..
    w = struct.unpack_from('<I', b)[0]; h0 = b[0] | b[1] << 8
    if (w & 0xffff0000) == 0xe92d0000 or (w >> 28) == 0xe: return False
    if (h0 & 0xff00) in (0xb500, 0xb400) or h0 == 0xe92d or (h0 >> 11) in (0x1d, 0x1e, 0x1f): return True
    return (h0 >> 11) not in (0x1c,)   # default: Thumb (most of Icom's RTX/GUI code is Thumb-2)

argv = sys.argv[1:]
FW = 'E140'
if argv[:1] == ['--fw']:
    FW = argv[1]; argv = argv[2:]
F = fwaddr.FIRMWARE[FW]
A = fwaddr.table(FW)
img = open(argv[0], 'rb').read()
fwaddr.check_image(img, FW)
assert len(BIND) <= 32, 'ctl.bind_bad has one bit per entry'
out = [f'/* Generated by gen_bind.py from the stock {F["name"]} main image. Do not edit. */',
       '#ifndef BICAT_BIND_TABLE_H', '#define BICAT_BIND_TABLE_H',
       f'#define BIND_HASH_LEN {HASH_LEN}']
for i, g in enumerate(GROUPS): out.append(f'#define BIND_G_{g} (1u << {i})')
out.append('enum {')
for n, *_ in BIND: out.append(f'    BIND_{n.upper()},')
out += ['    BIND_COUNT', '};', 'static const struct bind_entry bind_table[BIND_COUNT] = {']
for n, g, k in BIND:
    a = A[n]
    b = img[a - BASE:a - BASE + HASH_LEN]
    t = is_thumb(b) if k == 'fn' else False
    out.append(f'    {{ "{n}", 0x{a | t:08x}u, BIND_G_{g}, 0x{fnv(b):08x}u }},   /* {"Thumb" if t else "ARM"}: {b[:8].hex()} */')
out += ['};']
NET_OK = all(A.get(n) for n in BIND_NET)   # a variant whose port left a NET row out gets BIND_NET_COUNT 0 (net_bind stays 0)
out += [f'#define BIND_NET_COUNT {len(BIND_NET) if NET_OK else 0}',
        f'static const struct bind_entry bind_net_table[{"BIND_NET_COUNT" if NET_OK else 1}] = {{']
if not NET_OK: out.append('    { "none", 0, 0, 0 },')
for n in (BIND_NET if NET_OK else []):
    a = A[n]
    b = img[a - BASE:a - BASE + HASH_LEN]
    t = is_thumb(b)
    out.append(f'    {{ "{n}", 0x{a | t:08x}u, 0, 0x{fnv(b):08x}u }},   /* {"Thumb" if t else "ARM"}: {b[:8].hex()} */')
out += ['};']
SRV_OK = NET_OK and all(A.get(n) for n in BIND_NETSRV)   # NETSRV needs the NET group (sockets, close, sockopt) too
out += [f'#define BIND_NETSRV_COUNT {len(BIND_NETSRV) if SRV_OK else 0}',
        f'static const struct bind_entry bind_netsrv_table[{"BIND_NETSRV_COUNT" if SRV_OK else 1}] = {{']
if not SRV_OK: out.append('    { "none", 0, 0, 0 },')
for n in (BIND_NETSRV if SRV_OK else []):
    a = A[n]
    b = img[a - BASE:a - BASE + HASH_LEN]
    t = is_thumb(b)
    out.append(f'    {{ "{n}", 0x{a | t:08x}u, 0, 0x{fnv(b):08x}u }},   /* {"Thumb" if t else "ARM"}: {b[:8].hex()} */')
RB_OK = all(A.get(n) for n in BIND_RB)
out += ['};', f'#define BIND_RB_COUNT {len(BIND_RB) if RB_OK else 0}',
        f'static const struct bind_entry bind_rb_table[{"BIND_RB_COUNT" if RB_OK else 1}] = {{']
if not RB_OK: out.append('    { "none", 0, 0, 0 },')
for n in (BIND_RB if RB_OK else []):
    a = A[n]
    b = img[a - BASE:a - BASE + HASH_LEN]
    t = is_thumb(b)
    out.append(f'    {{ "{n}", 0x{a | t:08x}u, 0, 0x{fnv(b):08x}u }},   /* {"Thumb" if t else "ARM"}: {b[:8].hex()} */')
out += ['};', '#endif']
idx = [f'/* Generated by gen_bind.py ({F["name"]}): entry indices and group bits. */', '#ifndef BICAT_BIND_IDX_H',
       '#define BICAT_BIND_IDX_H']
idx += [f'#define BIND_G_{g} (1u << {i})' for i, g in enumerate(GROUPS)]
idx += [f'#define BIND_IDX_{n.upper()} {i}' for i, (n, *_) in enumerate(BIND)]
idx += [f'#define BIND_NET_IDX_{n.upper()} {i}' for i, n in enumerate(BIND_NET)]
idx += [f'#define BIND_NETSRV_IDX_{n.upper()} {i}' for i, n in enumerate(BIND_NETSRV)]
idx += [f'#define BIND_RB_IDX_{n.upper()} {i}' for i, n in enumerate(BIND_RB)] + ['#endif']
# icom_addr.h: plain hex (no u suffix) so that hook.S can use the same names
ad = [f'/* Generated by gen_bind.py from bicat/bind/fwaddr.py: Icom addresses in {F["name"]} ({F["region"]}). Do not edit. */',
      '#ifndef BICAT_ICOM_ADDR_H', '#define BICAT_ICOM_ADDR_H',
      f'#define ICOM_FW_{FW} 1', f'#define ICOM_FW_NAME "{F["name"]}"', f'#define ICOM_FW_BUILD {F["fw_build"]:#x}',
      f'#define BICAT_FW_FLAGS {F["fw_flags"]}',
      f'#define BICAT_ENTRY {F["entry"]:#x}' + '                 /* runtime link address (bicat.ld from build.sh) */']
if FW[0] == 'J':                    # J140 and J141: the Japanese band plan (region.c, cfg.c, task.c, builtin.c)
    ad.append('#define ICOM_FW_JAPAN 1')
for n, kind, e, j, what in fwaddr.ADDR:
    if A[n] is None: continue          # NET / NETSRV row of a variant without it (BIND_NET(SRV)_COUNT 0)
    ad.append(f'#define ICOM_{n.upper():22} {A[n]:#010x}   /* {kind:4} {what} */'.replace('*/ */', '*/'))
# Icom RAM the runtime touches that moved in 1.41 (fwaddr.RAM; same in E140 and J140)
for n, _, what in fwaddr.RAM:
    ad.append(f'#define ICOM_RAM_{n.upper():18} {fwaddr.ram(n, FW):#010x}' + (f'   /* {what} */' if what else ''))
ad.append('#endif')
if len(argv) > 2:
    open(argv[1], 'w').write('\n'.join(out) + '\n'); open(argv[2], 'w').write('\n'.join(idx) + '\n')
    if len(argv) > 3: open(argv[3], 'w').write('\n'.join(ad) + '\n')
else:
    print('\n'.join(out + ad))
