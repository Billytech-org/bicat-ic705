#!/usr/bin/env python3
"""emu_smoke.py - ACARS.APP smoke test on an emulator farm instance, booted on random RAM.

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
  EMU_MAX=10 python3 apps/acars/test/emu_smoke.py FLASH.bin CARD_DIR WAV OUT_DIR [--inst 25] [--seed 2] [--gps LAT,LON]

Boot as tools/gate_randomram.sh does (RAM filled from a seed at reset, standby on the dirty RAM, USB up, CI-V 18 01),
with the GPS model at --gps. Then: radio on 145.000 FM, start ACARS.APP (it must tune itself to 131.550 AM: the
API 31 tune capability), play WAV (tests/golden-style frames from mkacars.py emu) into the receive audio, walk every
screen (list, DETAIL, FLIGHTS, RADAR, HALF, ABOUT, TUNE), read ACARS.TXT and the daily log from the card, check
B-ICAT's control block (app faults, forced stops, the running app's capability bits) and that the CPU never sat in
Icom's abort loop. Screenshots and a report go to OUT_DIR. The instance is stopped at the end (always).
Exit 0 = pass.
"""
import json, os, random, re, sys, time
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
sys.path.insert(0, os.path.join(REPO, 'tools'))
import emu_local as e, emu2

a = sys.argv[1:]
def opt(k, d):
    if k in a:
        i = a.index(k); v = a[i + 1]; del a[i:i + 2]; return v
    return d
n = int(opt('--inst', 25)); seed = int(opt('--seed', 2)); gps = opt('--gps', '35.04,-89.98')
flash, card, wav, out = [os.path.abspath(x) for x in a[:4]]
os.makedirs(out, exist_ok=True)
e.EMU_MAX = int(os.environ.get('EMU_MAX', 10))
REP = open(f'{out}/report.txt', 'w')
def say(*x):
    s = ' '.join(str(v) for v in x); print(s, flush=True); REP.write(s + '\n'); REP.flush()

ABORT_LOOP, CTL_PTR, STATS = 0x20125798, 0x2036a004, 0x20830800
USB_UP = ('attach;wait 1;reset;wait 1;setup 80 06 0100 0000 0040;in 0;status;setup 00 05 0007 0000 0000;'
          'setup 80 06 0200 0000 00ff;in 0;in 0;in 0;status;setup 00 09 0001 0000 0000;ctlwait 30;'
          'setup 21 20 0000 0000 0007;out 0 00c20100000008;status;ctlwait 20;setup 21 22 0003 0000 0000;ctlwait 20;'
          'setup 21 20 0000 0002 0007;out 0 00c20100000008;status;ctlwait 20;setup 21 22 0003 0002 0000;ctlwait 20')

def words(addr, cnt=1):
    echo = f'hmp xp /{cnt}xw 0x{addr:x}:'
    o = e.sync(n, echo[:-1]); o = o[o.index(echo) + len(echo):] if echo in o else ''
    return [int(x, 16) for x in re.findall(r'0x([0-9a-f]{8})', o)][:cnt]
def pcs(k=10):
    o = e.sync(n, f'pcs {k} 0.15')
    return [int(p, 16) for p in re.findall(r'pc=([0-9a-f]{8})', o)]
def ctl():
    c = words(CTL_PTR)[0]
    v = words(c, 0x400 // 4)
    w = lambda off: v[off // 4]
    name = b''.join(x.to_bytes(4, 'little') for x in v[0x2fc // 4:0x2fc // 4 + 4]).split(b'\0')[0].decode('ascii', 'replace')
    return dict(app_state=w(0x174), app_file=name, faults=w(0x398), kills=w(0x39c), caps=w(0x3fc))
def radio():                                     # B-ICAT statistics block: freq_hz (+188), mode (+192), gps
    v = words(STATS, 64)
    return dict(freq=v[188 // 4], mode=v[192 // 4], fix=v[212 // 4], lat=v[204 // 4], lon=v[208 // 4], overruns=v[140 // 4])
def shot(name):
    e.screenshot(n, f'{out}/{name}.png'); say('  shot', name)
def full_screen():                               # our title bar colour (0x20, 0x28, 0x30) at panel line 30
    from PIL import Image
    e.screenshot(n, f'{out}/_probe.png'); px = Image.open(f'{out}/_probe.png').convert('RGB').getpixel((360, 24))
    os.remove(f'{out}/_probe.png'); return abs(px[0] - 0x20) < 12 and abs(px[1] - 0x28) < 12 and abs(px[2] - 0x30) < 12
def tap(x, y, w=15):                              # the guest runs slowly under farm load
    e.sync(n, f'tap {x} {y}'); time.sleep(w)

fails = []; c = {}
ram = f'{out}/ram_seed{seed}.bin'
open(ram, 'wb').write(random.Random(seed).randbytes(0xa00000))
try:
    if e.running(n): raise SystemExit(f'instance {n} is running: not mine to use')
    os.environ['QEMU_EXTRA'] = f'-device loader,file={ram},addr=0x20000000,force-raw=on'
    e.BOOT1 = (f'pin 3.9=1;wait 2;pin 3.9=0;wait 8;usbwait 180;{USB_UP};wait 30;'
               'civ P1 fefea4e01801fd;wait 5;civ P2 fefea4e01801fd;listen 864000')
    t0 = time.time()
    e.up(n, flash=flash, card=card, gps=gps, owner='acars-smoke (random RAM)', wait=False)
    os.environ.pop('QEMU_EXTRA', None)
    while time.time() - t0 < 900:                                     # usbhost runs the boot batch first (standby,
        time.sleep(10)                                                # USB up, CI-V 18 01): no commands until then
        if not e.running(n): raise SystemExit('emulator stopped')
        L = open(f'{e.D(n)}/live.log', errors='replace').read()
        if re.search(r'CIV P\d \S*fbfd', L): break
        if 'CIV P2 ' in L: raise SystemExit('no answer to CI-V 18 01 (power-on)')
    else: raise SystemExit('power-on not reached in 900 s')
    say(f'power-on acknowledged after {time.time() - t0:.0f} s')
    seen = 0; frozen_n = 0
    while time.time() - t0 < 2400:                                    # the farm can be slow under load
        time.sleep(15)
        if not e.running(n): raise SystemExit('emulator stopped')
        seen = seen + 1 if e.screen_pixels(n) > e.MAIN_PIXELS else 0
        if seen >= 2: break
        k_probe = locals().get('k_probe', 0) + 1
        if time.time() - t0 > 400 and k_probe % 4 == 0:               # after power-on, once a minute: never in Icom's abort loop
            s = pcs(8); frozen_n = frozen_n + 1 if s and all(p == ABORT_LOOP for p in s) else 0
            if frozen_n >= 3: shot('00_frozen'); raise SystemExit("FROZEN: every PC sample in Icom's abort loop")
    else: shot('00_no_main'); raise SystemExit('no main screen within 2400 s (CPU not in the abort loop)')
    e.sync(n, e.BOOT2); time.sleep(5)
    say(f'random RAM seed {seed}: main screen after {time.time() - t0:.0f} s, GPS model {gps}')
    shot('00_main')
    # radio away from airband, then start ACARS: it should tune itself (capability flag)
    e.sync(n, emu2.expand('key 10;wait 3;{STOP};wait 2;{FREQ:145000000};{CIV:26 00 05 00 01};wait 5'), timeout=300)
    for _ in range(30):                                               # the statistics block is refreshed by B-ICAT's task
        r0 = radio()
        if r0['freq']: break
        time.sleep(10)
    say(f'before: {r0["freq"]} Hz mode 0x{r0["mode"]:02x}')
    for attempt in range(3):                                          # under farm load CI-V 12 23 can take minutes
        e.sync(n, emu2.expand('key 10;wait 2;{APP:ACARS.APP};wait 15'), timeout=600)
        for _ in range(24):
            c = ctl()
            if c['app_state'] == 2 and c['app_file'].upper().startswith('ACARS'): break
            time.sleep(10)
        if c['app_state'] == 2 and c['app_file'].upper().startswith('ACARS'): break
        say(f'start attempt {attempt + 1}: {c}')
    say(f'app: {c}')
    if not (c['app_state'] == 2 and c['app_file'].upper().startswith('ACARS')): fails.append('ACARS.APP did not start')
    if not c['caps'] & 0x100: fails.append('capability bits of the running app lack tune')
    time.sleep(20)
    r1 = radio(); say(f'after start: {r1["freq"]} Hz mode 0x{r1["mode"]:02x} (AM = 0x6_), GPS fix {r1["fix"]} {r1["lat"]} {r1["lon"]}')
    if r1['freq'] != 131550000 or (r1['mode'] >> 4) != 6: fails.append(f'app did not tune 131.550 AM ({r1})')
    shot('01_start_tuned')
    # the signal
    e.audio(n, wav, loop=True)
    t1 = time.time()
    while time.time() - t1 < 1500:
        st = e.audio_status(n)
        m = re.search(r'playing ([\d.]+)/([\d.]+)', st)
        if m and float(m.group(1)) > float(m.group(2)) - 1.0: break
        if 'done' in st: break
        time.sleep(20)
    say(f'audio: {e.audio_status(n)} after {time.time() - t1:.0f} s; receive-ring overruns so far {radio()["overruns"]} (at start {r1["overruns"]})')
    time.sleep(30)
    shot('02_messages')
    tap(240, 20 + 22 + 8 + 17 * 2)                                    # third row -> DETAIL
    shot('03_detail')
    tap(48, 258)                                                      # BACK
    tap(144, 258); shot('04_flights')                                 # VIEW -> FLIGHTS
    tap(144, 258); shot('05_radar')                                   # VIEW -> RADAR
    tap(144, 258)                                                     # VIEW -> MESSAGES
    tap(414, 30, 25); shot('06_half')                                 # HALF (the panel shows once Icom is quiet)
    for k in range(3):                                                # touch the panel -> full screen; a touch while
        tap(240, 200, 15)                                             # Icom draws there goes to Icom: try again
        if full_screen(): break
    shot('07_full_again')
    if not full_screen(): fails.append('HALF -> full screen by a panel touch did not work')
    tap(466, 30); shot('08_about')                                    # ABOUT
    tap(240, 150, 15)
    tap(48, 258, 25)                                                  # TUNE -> next channel
    r2 = radio(); say(f'after TUNE: {r2["freq"]} Hz mode 0x{r2["mode"]:02x}')
    if r2['freq'] != 131725000: fails.append(f'TUNE did not step to 131.725 ({r2["freq"]})')
    shot('09_tune')
    e.audio(n, 'none')
    c = ctl(); s = pcs(10)
    say(f'ctl: {c}')
    if c['faults'] or c['kills']: fails.append(f'app faults {c["faults"]}, forced stops {c["kills"]}')
    if any(p == ABORT_LOOP for p in s): fails.append("CPU seen in Icom's abort loop")
    e.sync(n, 'key 10'); time.sleep(10)                               # EXIT key: the app ends
    c = ctl(); say(f'after EXIT: app_state {c["app_state"]} file {c["app_file"]}')
    shot('10_exit')
    time.sleep(10)                                                    # B-ICAT flushes its log every 2 s
except SystemExit as x:                                              # boot or harness failure: report it
    fails.append(str(x)); say('ABORTED:', x)
finally:
    try:
        if e.running(n): e.down(n)
    except SystemExit:
        pass
if any(f.startswith(('no main screen', 'FROZEN', 'emulator stopped', 'instance')) for f in fails):
    say('SMOKE FAIL: ' + '; '.join(fails)); os.remove(ram); sys.exit(1)
# the card after the run (read with the instance down)
import subprocess
def card_file(name):
    r = subprocess.run([sys.executable, os.path.join(REPO, 'tools/emu_local.py'), 'log', str(n), '--file', name], capture_output=True, text=True)
    return r.stdout
acars = card_file('ACARS.TXT'); open(f'{out}/ACARS.TXT', 'w').write(acars)
logs = subprocess.run([sys.executable, os.path.join(REPO, 'tools/emu_local.py'), 'log', str(n), '--lines', '400'],
                                                 capture_output=True, text=True).stdout
open(f'{out}/log.txt', 'w').write(logs)
blocks = len(re.findall(r'^\d\d:\d\d:\d\d \d+\.\d{3} MODE', acars, re.M))
daily = len(re.findall(r'ACARS \d+\.\d{3} ', logs))
say(f'ACARS.TXT blocks: {blocks}; daily-log ACARS lines: {daily}')
truth = [json.loads(l) for l in open(wav[:-4] + '.truth.jsonl')]
got = set(re.findall(r' REG (\S+) ', acars))
want = set(t['addr'] or '-' for t in truth)
say(f'addresses decoded {len(got & want)} of {len(want)}: missing {sorted(want - got)}')
if blocks < len(truth): fails.append(f'only {blocks} blocks in ACARS.TXT (WAV has {len(truth)})')
if want - got: fails.append(f'not decoded: {sorted(want - got)}')
if daily == 0: fails.append('no ACARS line in the daily log')
say('SMOKE ' + ('PASS' if not fails else 'FAIL: ' + '; '.join(fails)))
os.remove(ram)
sys.exit(0 if not fails else 1)
