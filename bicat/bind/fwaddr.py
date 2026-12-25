# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Every address in Icom's main image that B-ICAT uses, per firmware variant (docs/J140.md).

One row per address: name, kind, 705E140 address, 705J140 address, what it is. The E140 column is the one the
project was built on (docs/BICAT.md, docs/incident/HARDENING.md); the J140 column was found by tools/fwport.py
(byte-pattern match of the E140 code around each address, PC-relative branches and code pointers masked) and is
re-checked by `tools/fwport.py --check` against both official images. Icom's RAM (0x20380000 up) is the same in
both variants (same start-up table: RW data 0x1f44 B at 0x20380000, the same ZI ranges; 9,780 RAM literals in each
image, the same values except one in the regional band-limit code) and is not listed here.

kind:  fn    function entry (bind table, hook continuation, B-ICAT calls it)
       site  instruction B-ICAT's image patches (make_image_own.py HOOKS); 'expect' = how the stock word is checked
       ret   instruction an assembly hook returns to
       lit   literal-pool word (B-ICAT reads it, or patches it)
       data  read-only table in the image
       vec   exception-vector literal (identical in both variants)
       loop  address a test watches for (Icom's abort loop)
       reg   regional code / table that differs between the variants by design (J140 band plans, region.c); not
             ported by fwport.py (it skips them): both columns found by our own disassembly
             (docs/rewrite/regionscope/DESIGN.md) and checked by tests/regionscope
Names of `fn` rows that are also bind-table entries match bicat/bind/gen_bind.py.

Icom 1.41 (2026-12-04; docs/F141.md): E141 is ported from E140 and J141 from J140 by tools/fwport.py --fw E141 / J141
(same region, so the 'reg' rows are ported too). Their columns live in PORTED below (written by fwport.py --write).
1.41 moved part of Icom's RAM: the RW data grew by 4 bytes (0x1f44 -> 0x1f48) and the variables in
0x2038073d..0x2038ff19 moved, almost all by +4 (found by pairing every RAM literal of the 1.40 image with the
same literal slot in the 1.41 image; the same moves in E and J). RAM rows below name the Icom RAM addresses the
runtime's C code uses; their 1.41 values are checked by fwport.py the same way. Icom's 1.41 image is also longer
(E141 ends at 0x2036a1a0), so the runtime's entry block moves per variant: FIRMWARE[fw]['entry'].
"""

VARIANTS = ('E140', 'J140', 'E141', 'J141')
PORT_FROM = {'J140': 'E140', 'E141': 'E140', 'J141': 'J140'}   # tools/fwport.py: which column each variant is ported from

# Facts of each official file (docs/J140.md). Icom's files are never in git: <work>/firmware/.
FIRMWARE = {
    'E140': dict(dat='<work>/firmware/705E140.dat', dat_md5='2c9c1d7f3fc80ef173e01d841cd1248a',
                 main_md5='62fbe39f29bcf0b3cc341b861912047d', main_len=0x364ddc, rw_src=0x20367e98,
                 tag=b'-E00', name='705E140', region='US/EU', fw_build=0x705E140, fw_flags=0),
    'J140': dict(dat='<work>/firmware/705J140.dat', dat_md5='b605171288db4a74e0992a8f2afcb1c3',
                 main_md5='c8202dfae07bca21b2d28f6015346863', main_len=0x364abc, rw_src=0x20367b78,
                 tag=b'-J00', name='705J140', region='Japan', fw_build=0x705A140, fw_flags=0x100),
    'E141': dict(dat='<work>/firmware/705E141.dat', dat_md5='642ea98f39d280e3c921c85694407039',
                 main_md5='f0936fc57a856cbb8666df8fe388c873', main_len=0x3651a0, rw_src=0x20368258,
                 tag=b'-E00', name='705E141', region='US/EU', fw_build=0x705E141, fw_flags=0x200),
    'J141': dict(dat='<work>/firmware/705J141.dat', dat_md5='ed3093d8ac3239e442031782efe4ca7b',
                 main_md5='d9cf7dd3ecdc9b31ba5171e78dca6c86', main_len=0x364e60, rw_src=0x20367f18,
                 tag=b'-J00', name='705J141', region='Japan', fw_build=0x705A141, fw_flags=0x300),
}
# Per variant: Icom's RW data length (start-up table entry 1) and where the runtime's entry block goes (16-aligned
# start-up table right after Icom's image, then the blob, 512-aligned so the control block stays at entry + 0x80).
for _f, _rw, _e in (('E140', 0x1f44, 0x2036a000), ('J140', 0x1f44, 0x2036a000), ('E141', 0x1f48, 0x2036a200),
                    ('J141', 0x1f48, 0x2036a000)):
    FIRMWARE[_f].update(rw_len=_rw, entry=_e)
CODE_GAP_END = 0x2037fc00          # every variant: the blob ends before this (1 KB below Icom's RAM at 0x20380000)
# fw_flags: bit 8 (0x100) = Japan variant, bit 9 (0x200) = Icom 1.41 base (BICAT_CAPF_FW_JP / BICAT_CAPF_FW_141)
# tag: Icom's region tag at 0x2000505c in the main image. fw_build: ICAP svc->fw_build ('J' is not a hex digit:
# A). fw_flags: bicat_probe(BICAT_F_RUNTIME).flags (BICAT_CAPF_FW_JP = 0x100, bicat/sdk/bicat.h).
TAG_AT = 0x2000505c


def check_image(img, fw):
    """raise ValueError unless img is the official decoded main image of fw"""
    import hashlib
    f = FIRMWARE.get(fw) or _bad(fw)
    if hashlib.md5(img).hexdigest() != f['main_md5']:
        t = img[TAG_AT - 0x20005000:TAG_AT - 0x20005000 + 4]
        raise ValueError(f'not the official {f["name"]} main image (region tag {t!r}, {len(img)} bytes)')

# name, kind, E140, J140, what
ADDR = [
    # ---- bind table (gen_bind.py BIND, same order there) ----
    ('rt_tsk_create',      'fn',  0x202d5a1c, 0x202d593c, 'RTX kernel: task create (svc 0, r12)'),
    ('osThreadCreate',     'fn',  0x202d49a0, 0x202d48c0, 'CMSIS-RTOS thread create'),
    ('sd_space',           'fn',  0x20065240, 0x20065330, 'free-space refresh (FS request 0x17)'),
    ('osDelay',            'fn',  0x202d45b0, 0x202d44d0, 'CMSIS-RTOS delay'),
    ('osThreadTerminate',  'fn',  0x202d4a68, 0x202d4988, 'CMSIS-RTOS thread terminate'),
    ('osThreadGetId',      'fn',  0x202d4a04, 0x202d4924, 'CMSIS-RTOS current thread'),
    ('audio_callee',       'fn',  0x2010fb38, 0x2010fa54, 'RX audio: Icom\'s callee behind the 36-sample hook'),
    ('sd_dir_open',        'fn',  0x201f2608, 0x201f2524, 'FS: open folder'),
    ('sd_dir_read',        'fn',  0x201f2738, 0x201f2654, 'FS: read folder entry'),
    ('sd_dir_close',       'fn',  0x201f2660, 0x201f257c, 'FS: close folder'),
    ('sd_file_open',       'fn',  0x201f2948, 0x201f2864, 'FS: open file'),
    ('sd_file_read',       'fn',  0x201f29f8, 0x201f2914, 'FS: read'),
    ('sd_file_seek',       'fn',  0x201f2aa8, 0x201f29c4, 'FS: seek'),
    ('sd_file_close',      'fn',  0x201f29a0, 0x201f28bc, 'FS: close'),
    ('fs_wait',            'fn',  0x200641d4, 0x200642c4, 'FS: wait for the request'),
    ('screen_goto',        'fn',  0x2008014c, 0x200801e4, 'GUI: go to a screen'),
    ('decode_text_clear',  'fn',  0x2003cd04, 0x2003cdf4, 'decode text area: clear'),
    ('decode_text_append', 'fn',  0x2003e018, 0x2003e108, 'decode text area: append'),
    ('tx_set',             'fn',  0x2007f448, 0x2007f4e0, 'TX request'),
    ('tx_permitted',       'fn',  0x201093d8, 0x201092f4, 'TX permitted on this frequency (Icom\'s band limits)'),
    ('sd_file_write',      'fn',  0x201f2a50, 0x201f296c, 'FS: write (request 0x12)'),
    ('sd_mkdir',           'fn',  0x201f2450, 0x201f236c, 'FS: make folder (request 1)'),
    ('icom_rec_stop',      'fn',  0x200bc8e8, 0x200bc804, 'QSO recorder stop'),
    ('icom_rec_active',    'fn',  0x200bcb88, 0x200bcaa4, 'QSO recorder running'),
    ('civ_ng',             'fn',  0x2001afec, 0x2001b0e0, 'CI-V NG reply (also the CI-V hook\'s callee)'),
    ('civ_hdr',            'fn',  0x2001afa8, 0x2001b09c, 'CI-V reply header'),
    ('civ_fd',             'fn',  0x2001afbc, 0x2001b0b0, 'CI-V reply: append FD'),
    ('civ_ready',          'fn',  0x2001af80, 0x2001b074, 'CI-V reply ready'),
    ('civ_set_freq',       'fn',  0x2001d4e4, 0x2001d5d8, 'CI-V 05 set frequency'),
    ('icom_activity',      'fn',  0x20090558, 0x200905f0, 'user activity: wake the screen saver'),
    ('ee_req_serve',       'fn',  0x2005e8cc, 0x2005e9bc, 'main task: serve the EEPROM request block'),
    ('batt_10mv',          'fn',  0x2000c330, 0x2000c424, 'battery voltage, 10 mV'),
    # ---- hook callees that are not bind entries (hook.S, make_image_own.py HOOKS) ----
    ('tx_wlan_audio',      'fn',  0x201f5a00, 0x201f591c, 'TX: WLAN TX-audio fetch (36 samples)'),
    ('mic_callee',         'fn',  0x200ff8b8, 0x200ff7d4, 'microphone block callee'),
    ('touch_read',         'fn',  0x20108634, 0x20108550, 'touch: calibrated position'),
    ('key_scan',           'fn',  0x2007ef78, 0x2007f010, 'key scan'),
    ('key_hold',           'fn',  0x2007ee08, 0x2007eea0, 'key hold'),
    # ---- NET bind group: TI SimpleLink host driver (bicat/research/FIRMWARE_API.md 3.7; gen_bind.py BIND_NET) ----
    ('sl_socket',          'fn',  0x20256da4, 0x20256cc0, 'SimpleLink sl_Socket(domain, type, proto)'),
    ('sl_close',           'fn',  0x20256df0, 0x20256d0c, 'SimpleLink sl_Close(sd)'),
    ('sl_connect',         'fn',  0x2025713c, 0x20257058, 'SimpleLink sl_Connect(sd, addr, len)'),
    ('sl_send',            'fn',  0x2025742c, 0x20257348, 'SimpleLink sl_Send(sd, buf, len, flags)'),
    ('sl_recv',            'fn',  0x20257800, 0x2025771c, 'SimpleLink sl_Recv(sd, buf, len, flags)'),
    ('sl_setsockopt',      'fn',  0x20257874, 0x20257790, 'SimpleLink sl_SetSockOpt(sd, level, opt, val, len)'),
    ('sl_dns',             'fn',  0x20255d54, 0x20255c70, 'SimpleLink sl_NetAppDnsGetHostByName(name, len, ip, family)'),
    # ---- NETSRV bind group (API 34, runtime release RA): server and datagram calls (research/feat8/sl_socket_scan.py on
    #      work/feat8: silo 0x1000, the opcode each packs; argument use read from the E140 code, docs/RUNTIME_RA.md) ----
    ('sl_bind',            'fn',  0x20256ec8, 0x20256de4, 'SimpleLink sl_Bind(sd, addr, len) (op 0x9404; checks AF_INET)'),
    ('sl_listen',          'fn',  0x202574dc, 0x202573f8, 'SimpleLink sl_Listen(sd, backlog) (op 0x9405)'),
    ('sl_accept',          'fn',  0x20257520, 0x2025743c, 'SimpleLink sl_Accept(sd, addr, *len) (op 0x9403; *len 16)'),
    ('sl_sendto',          'fn',  0x20256f50, 0x20256e6c, 'SimpleLink sl_SendTo(sd, buf, len, flags, to, tolen) (op 0x940d)'),
    ('sl_recvfrom',        'fn',  0x2025702c, 0x20256f48, 'SimpleLink sl_RecvFrom(sd, buf, len, flags, from, *fromlen) (op 0x940b)'),
    # ---- hook sites (make_image_own.py HOOKS) ----
    ('site_audio',         'site', 0x2010ff8c, 0x2010fea8, 'bl audio_callee: 36-sample RX block'),
    ('site_malloc_end',    'lit',  0x202d3b44, 0x202d3a64, 'malloc pool end literal (0x20830a40)'),
    ('site_tx_audio',      'site', 0x2010026c, 0x20100188, 'bl tx_wlan_audio'),
    ('site_modsrc',        'site', 0x20060c38, 0x20060d28, 'ldrb r0,[r0,r1]: modulation-source lookup'),
    ('site_mic',           'site', 0x200ffe18, 0x200ffd34, 'bl mic_callee'),
    ('site_recstart',      'site', 0x200bca80, 0x200bc99c, 'mov r3,#1: QSO recorder start'),
    ('recstart_ret',       'ret',  0x200bca84, 0x200bc9a0, 'after site_recstart'),
    ('site_afgate',        'site', 0x2011b624, 0x2011b540, 'ldrb r5,[r6,#0x2fc]: AF gate'),
    ('site_touch',         'site', 0x201086f8, 0x20108614, 'bl touch_read'),
    ('site_key',           'site', 0x2007f0cc, 0x2007f164, 'bl key_scan'),
    ('site_keyhold',       'site', 0x2007f0e0, 0x2007f178, 'bl key_hold'),
    ('site_civ_ng',        'site', 0x2001b6ec, 0x2001b7e0, 'bl civ_ng: unknown CI-V command'),
    # ---- exception vectors: same addresses in both (0x20005000-0x20008268 is the same code in both images; only
    #      branch offsets, code pointers, a 16-byte build ID at 0x20005040 and the region tag "-E00"/"-J00" differ) ----
    ('vec_und',            'vec',  0x20005024, 0x20005024, 'undefined-instruction vector literal'),
    ('vec_pabt',           'vec',  0x2000502c, 0x2000502c, 'prefetch-abort vector literal'),
    ('vec_dabt',           'vec',  0x20005030, 0x20005030, 'data-abort vector literal'),
    ('vec_irq',            'vec',  0x20005038, 0x20005038, 'IRQ vector literal'),
    ('icom_und',           'fn',   0x200050dc, 0x200050dc, 'Icom\'s undefined-instruction handler'),
    ('icom_pabt',          'fn',   0x20005150, 0x20005150, 'Icom\'s prefetch-abort handler'),
    ('icom_dabt',          'fn',   0x20005188, 0x20005188, 'Icom\'s data-abort handler'),
    ('icom_irq',           'fn',   0x200051c8, 0x200051c8, 'Icom\'s IRQ handler'),
    ('abort_loop',         'loop', 0x20125798, 0x201256b4, 'Icom\'s abort handlers end in "b ." here (gate)'),
    # ---- read by the runtime's C code ----
    ('lit_civ_frame',      'lit',  0x2001da80, 0x2001db74, 'literal -> CI-V frame buffer 0x203892da (freq.c)'),
    ('lit_civ_flag',       'lit',  0x200228d8, 0x200229cc, 'literal -> CI-V 05 flag byte 0x203ebc2e (freq.c)'),
    ('civ_cmd_table',      'data', 0x202daa00, 0x202da920, 'CI-V command table, 8 bytes per command (freq.c)'),
    ('civ_handler_recs',   'data', 0x202dab48, 0x202daa68, 'CI-V handler records, 16 bytes each (freq.c)'),
    ('lit_disp',           'lit',  0x2007f6c4, 0x2007f75c, 'literal -> display-state struct (overlay.c)'),
    ('scope_span_table',   'data', 0x202da9d4, 0x202da8f4, 'scope span table 2.5k..500k (digi.c)'),
    ('lit_fs_ctx',         'lit',  0x20064b28, 0x20064c18, 'literal -> FS context 0x203802bc (sd.c)'),
    # ---- scope auto-level (scopeal.c, API 33; docs/rewrite/regionscope/DESIGN.md part B) ----
    ('scope_conv',         'fn',   0x201203b4, 0x201202d0, 'sweep converter: 475 raw levels + REF/5-80 -> 0..160 bytes'),
    ('site_scope_conv',    'site', 0x201204a8, 0x201203c4, 'bl scope_conv (its only call, DSP comms handler)'),
    # ---- band plans (region.c, J140 only; docs/rewrite/regionscope/DESIGN.md) ----
    # ---- runtime release RB (API 35, docs/RUNTIME_RB.md): mic listen, the transmit power ceiling ----
    ('voice_screen',       'fn',   0x200f125c, 0x200f1178, 'screen id is a Voice TX screen (0x98 / 0xd7): routing turns the mic on in RX'),
    ('site_micscreen',     'site', 0x20060f10, 0x20061000, 'bl voice_screen in the routing\'s RX branch (FUN_20060b84; docs/MIC_PATH.md 7.1)'),
    ('vox_on',             'fn',   0x2002f0ac, 0x2002f19c, 'VOX on and the VFO not in data mode (routing, VOX trip)'),
    ('rf_band',            'fn',   0x201041b0, 0x201040cc, 'RF POWER band class of a band index (CI-V 14 0A read handler)'),
    ('site_region',        'reg',  0x20098408, 0x200984a0, 'region function entry; J140: "mov r0,#0" (Japan only)'),
    ('band_build',         'reg',  0x20098c10, 0x20098b50, 'builds the RX / TX range lists 0x203dabd8 / 0x203dac4c'),
    ('tx_ptr_tab',         'reg',  0x20300908, 0x20300844, 'TX range list pointer per region (J140: 1..4 empty)'),
    ('rpt_tab_jp',         'reg',  0x202d7c2a, 0x202d7b4a, 'auto-repeater factory table, region 0 (120 B)'),
    ('rpt_tab_other',      'reg',  0x202d7bb2, 0x202d7ad2, 'auto-repeater factory table, other regions (120 B)'),
    ('dup_ofs_tab',        'reg',  0x20300c10, 0x20300aec, 'default duplex offsets per region, 3 x u32 each'),
]

INDEX = {r[0]: r for r in ADDR}

# Icom RAM the runtime's C code uses (name, E140/J140 address, what). 1.40: the same in E and J. 1.41: RAM_141.
RAM = [
    ('tx_reasons',  0x203809ac, 'TX arbiter: every reason to transmit (tx.c)'),
    ('spk_upd0',    0x20380b91, 'DSP update flags 0..3 (spk.c)'),
    ('spk_upd1',    0x20380b92, ''),
    ('spk_upd2',    0x20380b93, ''),
    ('spk_upd3',    0x20380b94, ''),
    ('gps_flags',   0x203813d1, 'GPS flags: bit 2 position valid, bit 3 UTC valid (gps.c)'),
    ('rtx_run',     0x20381e90, 'RTX os_tsk.run: running TCB (crash.c, stats.c)'),
    ('rpt_ram',     0x203870c8, 'auto-repeater table in RAM, 120 B (region.c)'),
    ('pwr_state',   0x2038715c, 'Icom power state (backup.c)'),
    ('civ_work',    0x203892d8, 'CI-V frame work buffer: [1] command, [2] sub-command (civ.c, freq.c)'),
    ('civ_frame',   0x203892da, 'CI-V frame data part (freq.c; literal lit_civ_frame)'),
    ('civ_reply',   0x20389358, 'CI-V reply buffer (civ.c)'),
]
RAM_INDEX = {r[0]: r for r in RAM}

# ---- generated by tools/fwport.py --write (do not edit by hand) ----
PORTED = {
    'E141': {
        'rt_tsk_create': 0x202d5c54,
        'osThreadCreate': 0x202d4bd8,
        'sd_space': 0x20065240,
        'osDelay': 0x202d47e8,
        'osThreadTerminate': 0x202d4ca0,
        'osThreadGetId': 0x202d4c3c,
        'audio_callee': 0x2010fb78,
        'sd_dir_open': 0x201f2840,
        'sd_dir_read': 0x201f2970,
        'sd_dir_close': 0x201f2898,
        'sd_file_open': 0x201f2b80,
        'sd_file_read': 0x201f2c30,
        'sd_file_seek': 0x201f2ce0,
        'sd_file_close': 0x201f2bd8,
        'fs_wait': 0x200641d4,
        'screen_goto': 0x20080174,
        'decode_text_clear': 0x2003cd04,
        'decode_text_append': 0x2003e018,
        'tx_set': 0x2007f470,
        'tx_permitted': 0x20109418,
        'sd_file_write': 0x201f2c88,
        'sd_mkdir': 0x201f2688,
        'icom_rec_stop': 0x200bc920,
        'icom_rec_active': 0x200bcbc0,
        'civ_ng': 0x2001afec,
        'civ_hdr': 0x2001afa8,
        'civ_fd': 0x2001afbc,
        'civ_ready': 0x2001af80,
        'civ_set_freq': 0x2001d4e4,
        'icom_activity': 0x20090590,
        'ee_req_serve': 0x2005e8cc,
        'batt_10mv': 0x2000c330,
        'tx_wlan_audio': 0x201f5c38,
        'mic_callee': 0x200ff8f8,
        'touch_read': 0x20108674,
        'key_scan': 0x2007efa0,
        'key_hold': 0x2007ee30,
        'sl_socket': 0x20256fd8,
        'sl_close': 0x20257024,
        'sl_connect': 0x20257370,
        'sl_send': 0x20257660,
        'sl_recv': 0x20257a34,
        'sl_setsockopt': 0x20257aa8,
        'sl_dns': 0x20255f88,
        'sl_bind': 0x202570fc,
        'sl_listen': 0x20257710,
        'sl_accept': 0x20257754,
        'sl_sendto': 0x20257184,
        'sl_recvfrom': 0x20257260,
        'site_audio': 0x2010ffcc,
        'site_malloc_end': 0x202d3d7c,
        'site_tx_audio': 0x201002ac,
        'site_modsrc': 0x20060c38,
        'site_mic': 0x200ffe58,
        'site_recstart': 0x200bcab8,
        'recstart_ret': 0x200bcabc,
        'site_afgate': 0x2011b664,
        'site_touch': 0x20108738,
        'site_key': 0x2007f0f4,
        'site_keyhold': 0x2007f108,
        'site_civ_ng': 0x2001b6ec,
        'vec_und': 0x20005024,
        'vec_pabt': 0x2000502c,
        'vec_dabt': 0x20005030,
        'vec_irq': 0x20005038,
        'icom_und': 0x200050dc,
        'icom_pabt': 0x20005150,
        'icom_dabt': 0x20005188,
        'icom_irq': 0x200051c8,
        'abort_loop': 0x201257d8,
        'lit_civ_frame': 0x2001da80,
        'lit_civ_flag': 0x200228d8,
        'civ_cmd_table': 0x202dac38,
        'civ_handler_recs': 0x202dad80,
        'lit_disp': 0x2007f6ec,
        'scope_span_table': 0x202dac0c,
        'lit_fs_ctx': 0x20064b28,
        'scope_conv': 0x201203f4,
        'site_scope_conv': 0x201204e8,
        'voice_screen': 0x200f1280,
        'site_micscreen': 0x20060f10,
        'vox_on': 0x2002f0ac,
        'rf_band': 0x201041f0,
        'site_region': 0x20098440,
        'band_build': 0x20098c48,
        'tx_ptr_tab': 0x20300b40,
        'rpt_tab_jp': 0x202d7e62,
        'rpt_tab_other': 0x202d7dea,
        'dup_ofs_tab': 0x20300e48,
    },
    'J141': {
        'rt_tsk_create': 0x202d5b6c,
        'osThreadCreate': 0x202d4af0,
        'sd_space': 0x20065330,
        'osDelay': 0x202d4700,
        'osThreadTerminate': 0x202d4bb8,
        'osThreadGetId': 0x202d4b54,
        'audio_callee': 0x2010fa94,
        'sd_dir_open': 0x201f275c,
        'sd_dir_read': 0x201f288c,
        'sd_dir_close': 0x201f27b4,
        'sd_file_open': 0x201f2a9c,
        'sd_file_read': 0x201f2b4c,
        'sd_file_seek': 0x201f2bfc,
        'sd_file_close': 0x201f2af4,
        'fs_wait': 0x200642c4,
        'screen_goto': 0x2008020c,
        'decode_text_clear': 0x2003cdf4,
        'decode_text_append': 0x2003e108,
        'tx_set': 0x2007f508,
        'tx_permitted': 0x20109334,
        'sd_file_write': 0x201f2ba4,
        'sd_mkdir': 0x201f25a4,
        'icom_rec_stop': 0x200bc83c,
        'icom_rec_active': 0x200bcadc,
        'civ_ng': 0x2001b0e0,
        'civ_hdr': 0x2001b09c,
        'civ_fd': 0x2001b0b0,
        'civ_ready': 0x2001b074,
        'civ_set_freq': 0x2001d5d8,
        'icom_activity': 0x20090628,
        'ee_req_serve': 0x2005e9bc,
        'batt_10mv': 0x2000c424,
        'tx_wlan_audio': 0x201f5b54,
        'mic_callee': 0x200ff814,
        'touch_read': 0x20108590,
        'key_scan': 0x2007f038,
        'key_hold': 0x2007eec8,
        'sl_socket': 0x20256ef4,
        'sl_close': 0x20256f40,
        'sl_connect': 0x2025728c,
        'sl_send': 0x2025757c,
        'sl_recv': 0x20257950,
        'sl_setsockopt': 0x202579c4,
        'sl_dns': 0x20255ea4,
        'sl_bind': 0x20257018,
        'sl_listen': 0x2025762c,
        'sl_accept': 0x20257670,
        'sl_sendto': 0x202570a0,
        'sl_recvfrom': 0x2025717c,
        'site_audio': 0x2010fee8,
        'site_malloc_end': 0x202d3c94,
        'site_tx_audio': 0x201001c8,
        'site_modsrc': 0x20060d28,
        'site_mic': 0x200ffd74,
        'site_recstart': 0x200bc9d4,
        'recstart_ret': 0x200bc9d8,
        'site_afgate': 0x2011b580,
        'site_touch': 0x20108654,
        'site_key': 0x2007f18c,
        'site_keyhold': 0x2007f1a0,
        'site_civ_ng': 0x2001b7e0,
        'vec_und': 0x20005024,
        'vec_pabt': 0x2000502c,
        'vec_dabt': 0x20005030,
        'vec_irq': 0x20005038,
        'icom_und': 0x200050dc,
        'icom_pabt': 0x20005150,
        'icom_dabt': 0x20005188,
        'icom_irq': 0x200051c8,
        'abort_loop': 0x201256f4,
        'lit_civ_frame': 0x2001db74,
        'lit_civ_flag': 0x200229cc,
        'civ_cmd_table': 0x202dab50,
        'civ_handler_recs': 0x202dac98,
        'lit_disp': 0x2007f784,
        'scope_span_table': 0x202dab24,
        'lit_fs_ctx': 0x20064c18,
        'scope_conv': 0x20120310,
        'site_scope_conv': 0x20120404,
        'voice_screen': 0x200f119c,
        'site_micscreen': 0x20061000,
        'vox_on': 0x2002f19c,
        'rf_band': 0x2010410c,
        'site_region': 0x200984d8,
        'band_build': 0x20098b88,
        'tx_ptr_tab': 0x20300a74,
        'rpt_tab_jp': 0x202d7d7a,
        'rpt_tab_other': 0x202d7d02,
        'dup_ofs_tab': 0x20300d1c,
    },
}
RAM_141 = {
    'E141': {
        'tx_reasons': 0x203809b0,
        'spk_upd0': 0x20380b95,
        'spk_upd1': 0x20380b96,
        'spk_upd2': 0x20380b97,
        'spk_upd3': 0x20380b98,
        'gps_flags': 0x203813d5,
        'rtx_run': 0x20381e94,
        'rpt_ram': 0x203870cc,
        'pwr_state': 0x20387160,
        'civ_work': 0x203892dc,
        'civ_frame': 0x203892de,
        'civ_reply': 0x2038935c,
    },
    'J141': {
        'tx_reasons': 0x203809b0,
        'spk_upd0': 0x20380b95,
        'spk_upd1': 0x20380b96,
        'spk_upd2': 0x20380b97,
        'spk_upd3': 0x20380b98,
        'gps_flags': 0x203813d5,
        'rtx_run': 0x20381e94,
        'rpt_ram': 0x203870cc,
        'pwr_state': 0x20387160,
        'civ_work': 0x203892dc,
        'civ_frame': 0x203892de,
        'civ_reply': 0x2038935c,
    },
}
# ---- end of generated part ----


# rows of the NET bind group (gen_bind.py BIND_NET); the only rows addr() may return None for
NET_ROWS = ('sl_socket', 'sl_close', 'sl_connect', 'sl_send', 'sl_recv', 'sl_setsockopt', 'sl_dns')
# rows of the NETSRV bind group (API 34; gen_bind.py BIND_NETSRV): a variant without them keeps the TCP client
NETSRV_ROWS = ('sl_bind', 'sl_listen', 'sl_accept', 'sl_sendto', 'sl_recvfrom')


def addr(name, fw='E140'):
    """address of `name` in variant fw"""
    r = INDEX[name]
    if fw == 'E140':
        return r[2]
    if fw == 'J140':
        return r[3]                             # None: a NETSRV row not ported (yet)
    if fw in PORTED:
        if name in NET_ROWS + NETSRV_ROWS:      # NET / NETSRV group: a variant whose port left a row out has no NET (gen_bind: BIND_NET_COUNT 0)
            return PORTED[fw].get(name)
        return PORTED[fw][name]                 # every other row: a missing address fails loudly
    return _bad(fw)


def ram(name, fw='E140'):
    """Icom RAM address `name` in variant fw"""
    a = RAM_INDEX[name][1]
    if fw in ('E140', 'J140'):
        return a
    if fw in RAM_141:
        return RAM_141[fw][name]
    return _bad(fw)


def table(fw='E140'):
    """{name: address} for one variant"""
    return {r[0]: addr(r[0], fw) for r in ADDR}


def _bad(fw):
    raise ValueError(f'unknown firmware variant {fw!r} (known: {", ".join(VARIANTS)})')
