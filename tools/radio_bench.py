#!/usr/bin/env python3
"""Bench test runner for the IC-705 with B-ICAT: the checks of docs/RADIO_TODO.md that the radio can prove over its
USB CI-V port, plus a guided checklist for the rest. The same tests run on the emulator first (--emu 1).

  py radio_bench.py --port COM5                       real radio (Windows, pyserial), receive-only tests
  py radio_bench.py --port COM5 --tx                  + transmit tests (asks for YES: dummy load, minimum power)
  py radio_bench.py --port COM5 --checklist           + the manual items of RADIO_TODO.md, asked one by one
  py radio_bench.py --port COM5 --micprobe [--tx]     guided MICPROBE.APP run (docs/MIC_PATH.md 8; --tx: stages 4-6)
  python3 radio_bench.py --emu 1 [--tx --yes-emulator] [--crashtest]     emulator instance 1 (tools/emu2.py)
Options: --apps A,B,...  --dwell 20 (s per app)  --soak 0 (minutes FT8 + CWDX, 0 = off)  --shots (screenshots)
         --out DIR (default bench/<date>_<target>)  --baud 115200
Report: DIR/report.md + report.json (+ screenshots). Nothing is written to the radio's memory, the CI-V service
command 1A D0 is never sent, and TX happens only with --tx and a typed YES (PTT off and power restored at the end).
Uses B-ICAT's own CI-V commands (docs: bicat/runtime/civ.c): 12 23 start / stop app, 12 24 running app, 12 2e
memory read (control block 0x2036a080, found through the pointer at 0x2036a004; statistics 0x20830800), 12 2f status, 12 30 SYSMON log.
SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project"""
import argparse, datetime, json, os, re, struct, sys, time

HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
ENTRY, STATS = 0x2036a004, 0x20830800                # entry block: +4 = pointer to B-ICAT's control block
FORBIDDEN = (bytes([0x1A, 0xD0]),)                       # Icom's service block: never

# ------------------------------------------------------------------ transports: civ(body) -> reply body or None
class SerialLink:
    name = 'radio'
    max_read = 32                                        # bytes per 12 2e read
    def __init__(self, port, baud):
        from bicat_remote import Radio
        self.r = Radio(port, baud, 0xA4, 0xE0); self.port = port
    def civ(self, body):
        return self.r.cmd(list(body))
    def shot(self, path, log):
        import bicat_dev
        bicat_dev.screenshot(bicat_dev.Link(sim=self), path, log=log)

class EmuLink:
    name = 'emulator'
    max_read = 24                                        # the emulated USB endpoint returns 64 bytes per read
    def __init__(self, inst):
        os.environ['EMU_INST'] = str(inst)
        import emu2
        self.e = emu2; self.inst = inst
    def civ(self, body):
        h = bytes(body).hex()
        pat = f'out 1 fefea4e0{h}fd'
        cnt = lambda: int(self.e.sh(f"grep -ac '{pat}' {self.e.E2}/live.log").strip() or 0)
        before = cnt()
        self.e.send(f'out 1 fefea4e0{h}fd;wait 1;in 2', wait=0)
        m = None
        for _ in range(120):                       # the reply ("in 2") is logged ~1 s after the command: wait for it
            time.sleep(1)
            if cnt() <= before: continue
            out = self.e.sh(f"grep -a -A1 '{pat}' {self.e.E2}/live.log | tail -1")
            m = re.search(r'in 2 len \d+: ([0-9a-f]+)', out)
            if m: break
        if not m: return None
        b = bytes.fromhex(m.group(1))
        i = b.rfind(b'\xfe\xfe\xe0\xa4')
        return b[i + 4:-1] if i >= 0 and b.endswith(b'\xfd') else None
    def shot(self, path, log):
        self.e.send('wait 1', shot=path, wait=5); log(f'saved {path}')

# ------------------------------------------------------------------ task names: the radio's own table (bicat_tasks.h)
def _load_task_names():
    for p in (os.path.join(HERE, '..', 'bicat', 'sdk', 'bicat_tasks.h'), os.path.join(HERE, 'bicat_tasks.h')):
        if os.path.exists(p):
            body = open(p, encoding='utf-8').read().split('bicat_task_names_e140[BICAT_TASK_NAMES_N] = {', 1)[1].split('};', 1)[0]
            body = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
            return [None if t.strip() == '0' else t.strip().strip('"') for t in body.split(',') if t.strip()]
    return []
TASK_NAMES = _load_task_names()
def task_name(i, idle, bicat, app):
    if i == idle: return 'idle'
    if bicat and i == bicat: return 'B-ICAT'
    if app and i == app: return 'app'
    return (TASK_NAMES[i] if i < len(TASK_NAMES) else None) or f't{i}'

# ------------------------------------------------------------------ helpers
class Bench:
    def __init__(self, link, out, log):
        self.l, self.out, self.log, self.results = link, out, log, []
        self.ctl_base = None
    def civ(self, *body):
        b = bytes(body)
        if any(b.startswith(f) for f in FORBIDDEN): raise SystemExit('refused: Icom service command')
        return self.l.civ(b)
    def read(self, addr, n):
        out = bytearray()
        while n > 0:
            k = min(self.l.max_read, n)
            nib = [(addr >> (4 * (7 - i))) & 15 for i in range(8)]
            rep = self.civ(0x12, 0x2E, *nib, k)
            if not rep or rep[:2] != b'\x12\x2e' or len(rep) != 2 + 2 * k: raise IOError(f'memory read refused at {addr:#x}')
            d = rep[2:]; out += bytes((d[2 * i] << 4) | d[2 * i + 1] for i in range(k)); addr += k; n -= k
        return bytes(out)
    def u32(self, addr): return struct.unpack('<I', self.read(addr, 4))[0]
    def base(self):
        if self.ctl_base is None:
            for e in (ENTRY - 4, ENTRY - 4 + 0x200):     # entry block 0x2036a000; E141 0x2036a200 (docs/F141.md)
                if self.read(e + 8, 4) == b'BCAT':
                    b = self.u32(e + 4)
                    if not e <= b < 0x20380000: raise IOError(f'no B-ICAT control block pointer ({b:#x})')
                    self.ctl_base = b
                    break
            else:
                raise IOError('no B-ICAT entry block (BCAT) at 0x2036a000 or 0x2036a200')
        return self.ctl_base
    def ctl(self):
        CTL = self.base()
        st = self.u32(CTL + 0x174); f = self.read(CTL + 0x2fc, 16).split(b'\0')[0].decode(errors='replace')
        return dict(app_state=st, app_file=f, overruns=self.u32(CTL + 0x1c), app_faults=self.u32(CTL + 0x398),
                    fault_kind=self.u32(CTL + 0x388), fault_pc=self.u32(CTL + 0x38c))
    def stats(self):
        b = self.read(STATS, 0xcc)
        magic, ver, size, seq, up, cpu_n, ctx, idle, app, bic = struct.unpack_from('<10I', b, 0)
        cpu = struct.unpack_from('<32H', b, 0x28)
        f = struct.unpack_from('<I12s5I4I8I4I', b, 0x68)
        names = dict(app_state=f[0], app_file=f[1].split(b'\0')[0].decode(errors='replace'), rx_overruns=f[7],
                     rx_overruns_s=f[8], tx_under_s=f[9], spk_under_s=f[10], sd_errors=f[18], freq_hz=f[19], mode=f[20],
                     smeter=f[21], tx=f[22])
        busy = 100 - (cpu[idle] * 100 // cpu_n if cpu_n else 0)
        top = sorted(((c, i) for i, c in enumerate(cpu) if i != idle and c), reverse=True)[:4]
        tops = ' '.join(f'{task_name(i, idle, bic, app)}:{c * 100 // max(cpu_n, 1)}%' for c, i in top)
        return dict(magic=magic == 0x41545342, version=ver, uptime_s=up, busy=busy, idle_id=idle, bicat_id=bic, app_id=app,
                    busiest=tops, **names)
    def running(self):
        r = self.civ(0x12, 0x24); return r[2:].decode(errors='replace') if r and r[:2] == b'\x12\x24' else None
    def start(self, name):
        r = self.civ(0x12, 0x23, *name.encode()); return bool(r) and r[:3] == b'\x12\x23\x01'
    def stop(self): self.civ(0x12, 0x23)
    def wait_state(self, want, timeout):
        t0 = time.time()
        while time.time() - t0 < timeout:
            c = self.ctl()
            if c['app_state'] in want: return c
            time.sleep(1)
        return self.ctl()
    def result(self, name, status, **details):
        self.results.append(dict(test=name, status=status, **details))
        self.log(f'[{status:4}] {name}  ' + '  '.join(f'{k}={v}' for k, v in details.items()))
    def shot(self, tag):
        p = os.path.join(self.out, f'{tag}.png')
        try: self.l.shot(p, lambda m: None); return os.path.basename(p)
        except Exception as e: self.log(f'   (screenshot failed: {e})'); return None

# ------------------------------------------------------------------ tests
def t_identity(B):
    rid = B.civ(0x19, 0x00); st = B.civ(0x12, 0x2F); fr = B.civ(0x03)
    ok_id = bool(rid) and rid[:1] == b'\x19' and rid[-1:] == b'\xa4'
    api = st[2] if st and st[:2] == b'\x12\x2f' and len(st) >= 3 else None
    freq = None
    if fr and fr[:1] == b'\x03' and len(fr) >= 6:
        d = fr[1:6]; freq = sum(((x >> 4) * 10 + (x & 15)) * 100 ** i for i, x in enumerate(d))
    B.result('identity: CI-V answers, B-ICAT runs', 'PASS' if ok_id and api else 'FAIL',
             radio_id=rid.hex() if rid else None, bicat_api=api, freq_hz=freq, running_app=B.running())

def t_stats(B):
    s = B.stats(); c = B.ctl()
    ok = s['magic']
    B.result('statistics block (API 22)', 'PASS' if ok else 'FAIL', version=s['version'], uptime_s=s['uptime_s'],
             cpu_busy=f"{s['busy']}%", busiest=s['busiest'], rx_overruns_total=s['rx_overruns'], sd_errors=s['sd_errors'],
             app_faults_so_far=c['app_faults'])

def t_sysmon_log(B):
    r1 = B.civ(0x12, 0x30, 0, 10); r0 = B.civ(0x12, 0x30, 0, 0)          # seconds as two 7-bit bytes; reply echoes
    ok = r1 == b'\x12\x30\x00\x0a' and r0 == b'\x12\x30\x00\x00'
    B.result('SYSMON.CSV logging on / off over CI-V (API 23)', 'PASS' if ok else 'FAIL', on=r1.hex() if r1 else None,
             off=r0.hex() if r0 else None)

def t_apps(B, apps, dwell, shots):
    for a in apps:
        B.stop(); B.wait_state((0, 3, 4), 15)
        c0 = B.ctl()
        if not B.start(a):
            B.result(f'app {a}', 'SKIP', reason='start refused (not on the card?)'); continue
        c = B.wait_state((2, 3, 4), 30)
        if c['app_state'] == 4 and c['app_faults'] == c0['app_faults']:
            B.result(f'app {a}', 'WARN', reason='did not load: not on the card, or not a loadable app'); continue
        if c['app_state'] != 2:
            B.result(f'app {a}', 'FAIL', reason=f"did not run (state {c['app_state']})", faults=c['app_faults'] - c0['app_faults']); continue
        time.sleep(3); s0 = B.stats(); time.sleep(max(1, dwell - 3)); s1 = B.stats(); c1 = B.ctl()
        pic = B.shot(f'app_{a.split(".")[0].lower()}') if shots else None
        B.stop(); c2 = B.wait_state((0, 3, 4), 20)
        faults = c2['app_faults'] - c0['app_faults']; ovr = s1['rx_overruns'] - s0['rx_overruns']
        status = 'FAIL' if faults or c1['app_state'] != 2 else 'WARN' if ovr or c2['app_state'] == 5 else 'PASS'
        B.result(f'app {a}', status, ran_s=dwell, rx_overruns=ovr, cpu_busy=f"{s1['busy']}%", busiest=s1['busiest'],
                 faults=faults, stopped_state=c2['app_state'], screenshot=pic)

def t_crash(B):
    for a, kind in (('CRASHD.APP', 'data abort'), ('CRASHP.APP', 'prefetch abort'), ('CRASHU.APP', 'undefined'), ('HANG.APP', 'hang')):
        B.stop(); B.wait_state((0, 3, 4), 15); c0 = B.ctl()
        if not B.start(a): B.result(f'crash isolation {a}', 'SKIP', reason='not on the card (bench card only)'); continue
        if kind == 'hang':
            B.wait_state((2,), 20); time.sleep(5); B.stop(); c = B.wait_state((0, 3, 4), 15)
            alive = B.civ(0x03) is not None
            B.result(f'crash isolation {a}', 'PASS' if c['app_state'] != 2 and alive else 'FAIL', state=c['app_state'], radio_answers=alive)
            continue
        c = B.wait_state((3, 4), 30); alive = B.civ(0x03) is not None
        got = c['app_faults'] - c0['app_faults']
        B.result(f'crash isolation {a}', 'PASS' if got == 1 and alive else 'FAIL', expected=kind, faults=got,
                 fault_pc=hex(c['fault_pc']), radio_answers=alive)

def t_soak(B, minutes):
    for a in ('FT8.APP', 'CWDX.APP'):
        B.stop(); B.wait_state((0, 3, 4), 15)
        if not B.start(a): B.result(f'soak {a}', 'SKIP', reason='not on the card'); continue
        B.wait_state((2,), 30); time.sleep(5); s0 = B.stats(); t_end = time.time() + minutes * 60; worst = 0
        while time.time() < t_end:
            time.sleep(10); s = B.stats(); worst = max(worst, s['rx_overruns_s'])
        s1 = B.stats(); B.stop(); ovr = s1['rx_overruns'] - s0['rx_overruns']
        B.result(f'soak {a} {minutes} min (16 KB RX ring)', 'PASS' if ovr == 0 else 'FAIL', rx_overruns=ovr, worst_per_s=worst)

GATE = {0: 'ok', 1: 'bind', 2: 'not armed (BICAT.CFG tx=1)', 3: 'mode (USB-D / FM-D)', 4: 'DATA MOD (set WLAN in the menu)',
        5: 'Icom refused', 6: 'tx_set', 7: 'time limit', 8: 'stalled', 9: 'not keyed', 10: 'PTT released', 11: 'tail too long',
        12: 'unkeyed by another client', 13: 'another source transmits', 14: 'left keyed for another requester'}
def t_tx(B, confirmed):
    if not confirmed:
        B.result('transmit tests', 'SKIP', reason='not confirmed'); return
    CTL = B.base(); rd = lambda o: B.u32(CTL + o)
    pw = B.civ(0x14, 0x0A); old_pw = list(pw[2:4]) if pw and pw[:2] == b'\x14\x0a' and len(pw) >= 4 else None
    md = B.civ(0x04); old_md = list(md[1:3]) if md and md[:1] == b'\x04' and len(md) >= 3 else None
    try:
        B.civ(0x14, 0x0A, 0x00, 0x00)                                   # RF power to minimum
        B.civ(0x26, 0x00, 0x01, 0x01, 0x01)                             # USB-D, filter 1 (TXTEST needs a data mode)
        B.stop(); B.wait_state((0, 3, 4), 15)
        n0, armed = rd(0x1c4), rd(0x1ac)
        if not B.start('TXTEST.APP'): B.result('TX: TXTEST bursts', 'SKIP', reason='TXTEST.APP not on the card'); return
        B.wait_state((2,), 30); t0 = time.time()
        while time.time() - t0 < 40 and B.ctl()['app_state'] == 2: time.sleep(2)   # three 1 s bursts, then it ends
        time.sleep(3)
        n, gate, keyed, under, rate = rd(0x1c4) - n0, rd(0x1bc), rd(0x1c0), rd(0x1cc), rd(0x1b0) or 48000
        B.stop()
        # tx_under counts input samples the TX path needed while its ring was empty (tx.c) - including the short tail
        # after tx_end while B-ICAT drains and unkeys. Up to 50 ms of that is the tail; more is a real dropout.
        under_ms = under * 1000 // rate
        ok = n >= 3 and not keyed and under_ms <= 50
        st = 'PASS' if ok else 'SKIP' if n == 0 and gate in (2, 3, 4) else 'FAIL'
        B.result('TX: TXTEST bursts (8 / 24 / 48 kHz)', st, transmissions=n, last_gate=GATE.get(gate, gate), armed=bool(armed),
                 unkeyed_after=not keyed, last_burst_underrun_ms=f'{under_ms} (unkey tail allowance 50)')
    finally:
        B.civ(0x1C, 0x00, 0x00)                                         # PTT off, always
        if old_pw: B.civ(0x14, 0x0A, *old_pw)
        if old_md: B.civ(0x06, *old_md)

def t_regionscope(B):
    """API 33 (docs/rewrite/regionscope/DESIGN.md): what the emulator cannot show. Read-only (12 2e)."""
    opt = B.read(0x203804c0, 6)                          # c0 RX count, c1 region, c2..c4 Icom's option bits
    c2, c3, c4 = opt[2], opt[3], opt[4]
    B.result('option word (region bits, expanded TX, auto-repeater bit c3.6)', 'NOTE' if opt else 'FAIL',
             bytes_c0_c5=opt.hex(), region=opt[1], auto_repeater_bit=(c3 >> 6) & 1, tx_variant_c3_bit0=c3 & 1,
             c2_bit7=c2 >> 7, c4_bit6=(c4 >> 6) & 1)
    ctl = B.base(); x = B.read(ctl + 0x400, 12)
    region, rst, sal, sev = x[2], x[3], x[4], x[5]
    floor, n1 = struct.unpack_from('<hI', x, 6)
    tx = B.read(0x203dac4c, 0x74); pairs = []
    for i in range(14):
        a, b = struct.unpack_from('<II', tx, 8 * i)
        if a == 0xffffffff: break
        pairs.append(f'{a / 1e6:g}-{b / 1e6:g}')
    B.result('band plan (J140 region=)', 'NOTE', region=region, region_st=hex(rst), tx_list=' '.join(pairs))
    time.sleep(10); n2 = B.u32(ctl + 0x408)
    raw = B.read(0x20498f04, 238 * 4); lv = []
    for k in range(238):
        w = struct.unpack_from('<I', raw, 4 * k)[0]; lv += [(w >> 8) & 0x1ff, (w >> 17) & 0x1ff]
    lv = sorted(lv[:475])
    B.result('scope auto level: sweep rate and raw level range (open the scope first)',
             'PASS' if sal and n2 > n1 else 'WARN', scope_al=sal, last_event=sev, floor_raw=floor,
             sweeps_per_s=round((n2 - n1) / 10.0, 1), raw_min=lv[0], raw_p20=lv[95], raw_median=lv[237], raw_max=lv[-1])

def t_net(B):
    """Network service (bicat/runtime/net.c, 2026-12-20): ctl +0x40c..+0x427 (bicat_ctl.h). Read-only (12 2e). Run it after
    an APRS-IS attempt: net_last is the raw SimpleLink code of the last failure (FIRMWARE_API.md 3.7.1: -114, -11, -2018,
    -2017 ...). On a runtime without net.c these words are not the counters."""
    x = B.read(B.base() + 0x40c, 0x1c)
    bind, opens, fails, rx, tx, last = struct.unpack_from('<5Ii', x, 0)
    B.result('NET: network service (bind group, counters, last SimpleLink code)', 'PASS' if bind & 1 else 'WARN',
             net_bind=hex(bind), net_opens=opens, net_fails=fails, net_tx=tx, net_rx=rx, net_last=last,
             net_sd=f'{x[0x18]},{x[0x19]}')

# MICPROBE (docs/MIC_PATH.md 8): the bench drives MICPROBE.APP's stages over CI-V 12 20 (typed '1'..'6', 't' = TX tone,
# 'q' = quit) and records Icom's own routing state and DSP command word 0 next to it, read over 12 2e. Word 0 bit 2 set
# = the IF-DSP has the microphone input OFF (emulator, docs/MIC_PATH.md 3c). MICPROBE.CSV on the card has the levels.
ST, DSPW = 0x203e1b30, 0x204987c0
MP_STAGES = (
    ('1 RX, USB (not -D), DATA off', 'Mode USB, data off. Stay silent 5 s, then talk 5 s.', False),
    ('2 RX, Icom Voice TX screen open', 'MENU > VOICE (the T1-T8 list). Talk for 5 s. Do NOT record.', False),
    ('3 RX, VOX on + VOICE DELAY not OFF', 'Set VOX ON, VOX GAIN low, VOICE DELAY Short (SET > Function). USB, data off. '
     'Talk softly for 5 s, below the VOX trip if you can. Then VOX OFF again.', False),
    ('4 PTT TX, USB, DATA OFF MOD = MIC', 'DUMMY LOAD. Mode USB. Hold PTT and talk for 5 s, then release.', True),
    ('5 app TX, USB-D, DATA MOD = WLAN', 'DATA MOD = WLAN in the menu. The bench presses TX (1 kHz tone, 20 s). Talk meanwhile.', True),
    ('6 app TX + WLAN mic (RS-MS3A / wfview)', 'Connect the WLAN remote app, unmute its mic. The bench presses TX; '
     'talk into the phone / PC.', True),
)
def mp_state(B):
    w = B.read(DSPW, 4) + B.read(DSPW + 0x58, 4); w0, w58 = struct.unpack('<II', w)
    r = B.read(ST + 0x324, 0x4a)
    return dict(w0=f'{w0:08x}', w58=f'{w58:08x}', mic_on=not (w0 & 4), mask=f'{r[0x330 - 0x324]:02x}',
                gain324=r[0], cpu36d=r[0x36d - 0x324], usb32b=r[0x32b - 0x324], rslot=B.read(0x20380875, 1)[0],
                screen=f'{B.read(0x203e84c9, 1)[0]:02x}')
def t_micprobe(B, tx_ok, auto):
    if not auto and not sys.stdin.isatty(): B.log('(--micprobe needs an interactive terminal: skipped)'); return
    pw = B.civ(0x14, 0x0A); old_pw = list(pw[2:4]) if pw and pw[:2] == b'\x14\x0a' and len(pw) >= 4 else None
    md = B.civ(0x04); old_md = list(md[1:3]) if md and md[:1] == b'\x04' and len(md) >= 3 else None
    try:
        B.stop(); B.wait_state((0, 3, 4), 15)
        if not B.start('MICPROBE.APP'): B.result('MICPROBE', 'SKIP', reason='MICPROBE.APP not on the card'); return
        B.wait_state((2,), 30); time.sleep(2)
        for i, (name, how, tx) in enumerate(MP_STAGES):
            if tx and not tx_ok:
                B.result(f'MICPROBE {name}', 'SKIP', reason='transmit stages need --tx and YES'); continue
            if tx: B.civ(0x14, 0x0A, 0x00, 0x00)                         # RF power to minimum for every TX stage
            if i >= 4: B.civ(0x26, 0x00, 0x01, 0x01, 0x01)               # USB-D (B-ICAT TX needs a data mode)
            else: B.civ(0x26, 0x00, 0x01, 0x00, 0x01)                    # USB, data off
            B.civ(0x12, 0x20, ord('1') + i)
            if auto: time.sleep(2)
            else:
                print(f'\n[MICPROBE stage {name}]\n  {how}')
                if input('  Enter when set up (s = skip): ').strip().lower() == 's':
                    B.result(f'MICPROBE {name}', 'SKIP', reason='owner'); continue
            if i >= 4: B.civ(0x12, 0x20, ord('t'))
            snaps = []
            for k in range(5 if not auto else 2):
                time.sleep(2 if not auto else 1)
                try: snaps.append(mp_state(B))
                except IOError as e: B.log(f'   read failed: {e}')
            if not snaps: B.result(f'MICPROBE {name}', 'FAIL', reason='no state read'); continue
            on = sum(1 for x in snaps if x['mic_on'])
            note = '' if auto else input('  What did MICPROBE show (B / RING meter moved with your voice?): ').strip()
            last = snaps[-1]
            B.result(f'MICPROBE {name}', 'NOTE', mic_on_in_dsp=f'{on}/{len(snaps)}', w0=last['w0'], w58=last['w58'],
                     mask=last['mask'], rslot=last['rslot'], screen=last['screen'], gain=last['gain324'],
                     cpu_lvl=last['cpu36d'], note=note)
            if i >= 4: time.sleep(1 if auto else 2)
        B.civ(0x12, 0x20, ord('q'))
        B.log('MICPROBE done: copy MICPROBE.CSV from the SD card into the bench folder (docs/MIC_PATH.md 8).')
    finally:
        B.civ(0x1C, 0x00, 0x00)                                         # PTT off, always
        if old_pw: B.civ(0x14, 0x0A, *old_pw)
        if old_md: B.civ(0x06, *old_md)

def checklist(B, path):
    if not sys.stdin.isatty(): B.log('(checklist needs an interactive terminal: skipped)'); return
    sec = None
    for line in open(path, encoding='utf-8'):
        if line.startswith('## '): sec = line[3:].strip(); continue
        m = re.match(r'- \[ \] (.*)', line.strip())
        if not m: continue
        text = re.sub(r'\*\*', '', m.group(1))[:160]
        print(f'\n[{sec}]\n  {text}'); a = input('  done? y = pass, n = fail, s = skip, q = stop, or a note: ').strip()
        if a.lower() == 'q': break
        st = {'y': 'PASS', 'n': 'FAIL', 's': 'SKIP', '': 'SKIP'}.get(a.lower(), 'NOTE')
        B.results.append(dict(test=f'[manual] {sec}: {text[:80]}', status=st, note=a if st == 'NOTE' else ''))

def report(B, args, target):
    md = [f'# IC-705 bench run {datetime.datetime.now():%Y-%m-%d %H:%M}', '', f'Target: **{target}**  ', f'Options: `{" ".join(sys.argv[1:])}`', '',
          '| Test | Result | Details |', '|---|---|---|']
    for r in B.results:
        d = ', '.join(f'{k}: {v}' for k, v in r.items() if k not in ('test', 'status', 'screenshot') and v not in (None, ''))
        if r.get('screenshot'): d += f' ![]({r["screenshot"]})'
        md.append(f"| {r['test']} | **{r['status']}** | {d} |")
    cnt = {s: sum(1 for r in B.results if r['status'] == s) for s in ('PASS', 'WARN', 'FAIL', 'SKIP', 'NOTE')}
    md += ['', ' '.join(f'{k} {v}' for k, v in cnt.items() if v)]
    open(os.path.join(B.out, 'report.md'), 'w').write('\n'.join(md) + '\n')
    json.dump(dict(target=target, args=vars(args), results=B.results), open(os.path.join(B.out, 'report.json'), 'w'), indent=1)
    B.log(f"\n{' '.join(f'{k} {v}' for k, v in cnt.items() if v)}  ->  {os.path.join(B.out, 'report.md')}")

DEFAULT_APPS = ('NIXIE.APP,SYSMON.APP,AUDMON.APP,FT8.APP,FT4.APP,JS8.APP,Q65.APP,JT4.APP,PI4.APP,WSPR.APP,BBIT.APP,CWDX.APP,'
                'HELL.APP,SSTV.APP,NAVTEX.APP,WEFAX.APP,POCSAG.APP,FREEDV.APP,FRANKEN.APP')

def main():
    a = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    g = a.add_mutually_exclusive_group(required=True)
    g.add_argument('--port'); g.add_argument('--emu', type=int)
    a.add_argument('--baud', type=int, default=115200); a.add_argument('--apps', default=DEFAULT_APPS)
    a.add_argument('--dwell', type=int, default=20); a.add_argument('--soak', type=float, default=0)
    a.add_argument('--tx', action='store_true'); a.add_argument('--yes-emulator', action='store_true')
    a.add_argument('--crashtest', action='store_true'); a.add_argument('--checklist', action='store_true')
    a.add_argument('--shots', action='store_true'); a.add_argument('--out')
    a.add_argument('--micprobe', action='store_true')
    args = a.parse_args()
    link = SerialLink(args.port, args.baud) if args.port else EmuLink(args.emu)
    target = f'radio {args.port}' if args.port else f'emulator instance {args.emu}'
    out = args.out or os.path.join(os.getcwd(), 'bench', f'{datetime.datetime.now():%Y-%m-%d_%H%M}_{"radio" if args.port else "emu%d" % args.emu}')
    os.makedirs(out, exist_ok=True)
    logf = open(os.path.join(out, 'run.log'), 'a')
    def log(m): print(m, flush=True); logf.write(m + '\n'); logf.flush()
    B = Bench(link, out, log); log(f'bench run: {target} -> {out}')
    try:
        t_identity(B); t_stats(B); t_sysmon_log(B)
        if (B.civ(0x12, 0x2F) or b'\0\0\0')[2:3] >= b'\x21': t_regionscope(B)      # API 33 and later
        t_net(B)                                                                    # network counters (net_last)
        t_apps(B, [x.strip() for x in args.apps.split(',') if x.strip()], args.dwell, args.shots or bool(args.emu))
        if args.crashtest: t_crash(B)
        if args.soak: t_soak(B, args.soak)
        if args.tx:
            if args.emu and args.yes_emulator: ok = True
            elif args.port:
                print('\nTRANSMIT TESTS: a dummy load on the antenna socket, power will be set to minimum.')
                ok = input('Type YES to transmit, anything else to skip: ').strip() == 'YES'
            else: ok = False
            t_tx(B, ok)
        if args.micprobe:
            ok = bool(args.tx and ((args.emu and args.yes_emulator) or (args.port and
                 input('\nMICPROBE transmit stages: dummy load, minimum power. Type YES: ').strip() == 'YES')))
            t_micprobe(B, ok, bool(args.emu))
        if args.checklist:
            todo = next((p for p in (os.path.join(HERE, 'RADIO_TODO.md'), os.path.join(HERE, '..', 'docs', 'RADIO_TODO.md')) if os.path.exists(p)), None)
            if todo: checklist(B, todo)
            else: log('(RADIO_TODO.md not found next to the script: checklist skipped)')
    except KeyboardInterrupt:
        log('interrupted')
    finally:
        try: B.stop()
        except Exception: pass
        if args.tx:
            try: B.civ(0x1C, 0x00, 0x00)
            except Exception: pass
        report(B, args, target)

if __name__ == '__main__':
    main()
