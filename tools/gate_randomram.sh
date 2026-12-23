#!/bin/bash
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Random-RAM release gate (docs/incident/HARDENING.md and the incident analysis it follows, sections 3 and 6).
#
#   tools/gate_randomram.sh RELEASE_DIR | UPDATE.dat | FLASH.bin  [--inst N] [--card DIR|none] [--seeds "1 2 3"]
#                           [--no-ff] [--standby S] [--app NAME] [--keep] [--fw E140|J140|E141|J141] [--mainwait S]
#
# Boots the firmware on an emulator farm instance the way the owner's radio met it, once per RAM fill (random seeds,
# default 1 2 3, plus one all-0xFF run):
#   - B-ICAT in slot B with the slot marker set (as Icom's updater leaves the radio), factory 1.40 in slot A, and the
#     file's bootstrap block (the frozen boot key by default since 2026-12-08, or Icom's) in block 0; the key is not
#     held, so the boot-key loader takes the normal path;
#   - RAM filled at reset with the pattern (QEMU generic loader at 0x20000000, before the bootstrap runs);
#   - DC applied, the radio in standby (about 150 s while the USB link is set up, then --standby more seconds,
#     default 60), then powered on by CI-V 18 01, as the owner's POWER press would.
# A run passes only if the main screen comes up, B-ICAT's task runs, SYSMON and one more app (--app, default
# NAVTEX) start (app_state 2, the right file), and there are zero faults: no app fault or forced stop in B-ICAT's
# control block, and the CPU never sits in Icom's abort loop (0x20125798). Exit 0 = all runs passed, 1 = a run
# failed, 2 = setup error. About 10 minutes per run.
#
# Firmware variant (docs/J140.md, docs/F141.md): from the runtime's ABOUT text in the .dat (705E140 / 705J140 / 705E141 /
# 705J141; else the .dat's region + 140), --fw for a flash input (default E140). It selects Icom's abort loop address and the stock emulator flash (build/<FW>/ic705_<FW>_flash.bin: factory
# firmware of that variant in slot A). Both variants boot with the farm's usual settings EEPROM (base/ee705_bicat);
# J140 runs on qemu-machine/qemu-system-arm-subJ, whose sub-CPU model reports "1.20-J00" (EMU_QEMU overrides).
# Inputs: a release folder (FIRMWARE/*.dat + SDCARD/), an update .dat, or a 64 MiB emulator flash (slot B marked:
# used as is; otherwise slot A's content is moved to slot B over the factory flash). Work files go to
# <work>/emufarm/gate/ (firmware-derived: outside the repo, never committed); --keep keeps the flash and
# RAM files. Instance: --inst, else $GATE_INST, else the lowest free one. The instance is stopped at the end.
#
# Emulator note: the farm's power key does not wake the radio from standby (the incident analysis, difference 7),
# and its USB stops answering after a few minutes of standby. So the gate pulses the key at reset as the farm's normal
# boot does (the radio stays in standby, power state 4, IRQs and ticks running on the dirty RAM), sets the USB CDC
# link up at once WITHOUT CI-V 18 01, waits, and then powers on with 18 01 over that link (verified on emu17:
# state 4 -> FB -> state 2).
set -u
REPO=$(cd "$(dirname "$0")/.." && pwd)
exec python3 - "$REPO" "$@" <<'PY'
import glob, hashlib, os, random, re, shutil, sys, time
REPO = sys.argv[1]; argv = sys.argv[2:]
sys.path.insert(0, os.path.join(REPO, 'tools'))
sys.path.insert(0, os.path.join(REPO, 'bicat', 'bind'))
import emu_local as e, emu2, fwaddr

def opt(name, default=None, flag=False):
    if name not in argv: return default
    i = argv.index(name)
    if flag: del argv[i]; return True
    v = argv[i + 1]; del argv[i:i + 2]; return v

inst = opt('--inst', os.environ.get('GATE_INST')); card = opt('--card'); seeds = opt('--seeds', '1 2 3').split()
no_ff = opt('--no-ff', False, True); standby = int(opt('--standby', 60)); app2 = opt('--app', 'NAVTEX')
keep = opt('--keep', False, True); fw = opt('--fw'); mainwait = opt('--mainwait')
mainwait = opt('--main-timeout', mainwait)        # older name of --mainwait (2026-12-08, work/bootkeyon)
if len(argv) != 1: print('usage: gate_randomram.sh RELEASE_DIR|UPDATE.dat|FLASH.bin [options] (see the script header)'); sys.exit(2)
src = os.path.abspath(argv[0])
MARK = b'SX4075 V0.10-000'
ABORT_LOOP = 0x20125798                   # Icom's data/prefetch-abort handler ends in "b ." here (E140; per variant below)
CTL_PTR = 0x2036a004                      # B-ICAT entry block: pointer to the control block
FLASH_LEN = 0x4000000
# USB device set-up as emu_local's 'enum' does it, minus its CI-V 18 01 (that would power the radio on at once)
USB_UP = ('attach;wait 1;reset;wait 1;setup 80 06 0100 0000 0040;in 0;status;setup 00 05 0007 0000 0000;'
          'setup 80 06 0200 0000 00ff;in 0;in 0;in 0;status;setup 00 09 0001 0000 0000;ctlwait 30;'
          'setup 21 20 0000 0000 0007;out 0 00c20100000008;status;ctlwait 20;setup 21 22 0003 0000 0000;ctlwait 20;'
          'setup 21 20 0000 0002 0007;out 0 00c20100000008;status;ctlwait 20;setup 21 22 0003 0002 0000;ctlwait 20')
work = f'<work>/emufarm/gate/{os.path.basename(src.rstrip("/"))}-{time.strftime("%Y%m%d-%H%M%S")}'
os.makedirs(work, exist_ok=True)
log = open(f'{work}/gate.log', 'w')
def say(*a):
    s = ' '.join(str(x) for x in a); print(s, flush=True); log.write(s + '\n'); log.flush()

# ---------------------------------------------------------------- flash: slot B + marker
def flash_from_body(body):
    stock = next((p for p in (os.environ.get('GATE_STOCK_FLASH'), f'{REPO}/build/{fw}/ic705_{fw}_flash.bin',  # a worktree
                              f'<work>/usb-debug-monitor/build/{fw}/ic705_{fw}_flash.bin') if p and os.path.exists(p)), None)
    if not stock: say(f'stock emulator flash ic705_{fw}_flash.bin not found (GATE_STOCK_FLASH)'); sys.exit(2)
    fl = bytearray(open(stock, 'rb').read())                         # factory 1.40: slot A, marker erased
    assert len(fl) == FLASH_LEN and fl[0xbf0000:0xc00000] == b'\xff' * 0x10000, 'stock emulator flash not as expected'
    boot = bytes(body[:0x10000]); bmd5 = hashlib.md5(boot).hexdigest()
    sys.path.insert(0, os.path.join(REPO, 'bicat', 'bootkey'))
    import bootkey
    if bmd5 not in (bootkey.PATCHED_MD5, bootkey.STOCK_MD5):
        say(f'update file carries an unknown bootstrap (md5 {bmd5}): neither Icom\'s nor the frozen boot key'); sys.exit(2)
    say('bootstrap: ' + ('B-ICAT boot key (frozen), md5 ' if bmd5 == bootkey.PATCHED_MD5 else 'Icom stock, md5 ') + bmd5)
    fl[0:0x10000] = boot                                             # what Icom's updater writes first if it differs,
    fl[0x600000:0xbf0000] = body[0x10000:0x600000]                   # then slot B ...
    fl[0xc00000:0xc00000 + len(body) - 0x600000] = body[0x600000:]   # ... the resource region ...
    fl[0xbf0000:0xbf0010] = MARK                                     # ... and last the marker (boot slot B)
    return fl

dat = None; card_dir = 'none'
if os.path.isdir(src):
    d = sorted(glob.glob(f'{src}/FIRMWARE/*.dat'))
    if not d: say('no FIRMWARE/*.dat in', src); sys.exit(2)
    dat = d[0]
    if os.path.isdir(f'{src}/SDCARD/IC-705'): card_dir = f'{src}/SDCARD'
elif src.endswith('.dat'): dat = src
if card is not None: card_dir = card
if dat:
    import bicatpatch as bp
    cont = bp.open_container(open(dat, 'rb').read())
    if fw and fw[0] != cont.region: say(f'--fw {fw}, but {os.path.basename(dat)} is a {cont.region} file'); sys.exit(2)
    if not fw:                                    # 1.40 or 1.41: the runtime's ABOUT text names the variant it was built for
        m = re.search(rb'Application runtime added to Icom firmware\n(705[EJ]14[01])\.', bytes(bp.decode_main(cont)))
        fw = m.group(1)[3:].decode() if m else cont.region + '140'
fw = fw or 'E140'
if fw not in fwaddr.VARIANTS: say(f'--fw {fw}: one of {", ".join(fwaddr.VARIANTS)}'); sys.exit(2)
ABORT_LOOP = fwaddr.addr('abort_loop', fw)
ENTRY = fwaddr.FIRMWARE[fw]['entry']; CTL_PTR = ENTRY + 4       # E141: 0x2036a200 / 0x2036a204 (docs/F141.md)
# seconds from power-on to the main screen: J140 powers up much slower in the farm (about 20 min after 18 01 on a
# loaded host, 2026-12-08; E140 5-10 min), so its default is longer (docs/J140.md)
mainwait = int(mainwait or (2400 if fw[0] == 'J' else 900))
if fw[0] == 'J' and not os.environ.get('EMU_QEMU'):                  # the farm's sub-CPU model answers "1.20-E00";
    e.QEMU = f'{e.FARM}/qemu-machine/qemu-system-arm-subJ'           # J140 wants its own (docs/J140.md, emulator)
    if not os.path.exists(e.QEMU): say(f'{e.QEMU} missing (docs/J140.md)'); sys.exit(2)
if dat:
    body = bytes(cont.body)
    fl = flash_from_body(body); what = f'{os.path.basename(dat)} (md5 {hashlib.md5(open(dat, "rb").read()).hexdigest()[:10]})'
else:
    fl = bytearray(open(src, 'rb').read())
    if len(fl) != FLASH_LEN: say(src, 'is neither a release folder, a .dat nor a 64 MiB flash'); sys.exit(2)
    if fl[0xbf0000:0xbf0010] != MARK:                                # mkflash layout (slot A): move it to slot B
        body = bytes(fl[0:0x600000]) + bytes(fl[0xc00000:])
        fl = flash_from_body(body)
    what = os.path.basename(src)
fpath = f'{work}/flash_slotB.bin'; open(fpath, 'wb').write(fl)
if card_dir == 'none' or not os.path.isdir(f'{card_dir}/IC-705/Apps'):
    say('no SD card with IC-705/Apps (the app checks need SYSMON and', app2 + '): use a release folder or --card'); sys.exit(2)
apps = sorted(f[:-4] for f in os.listdir(f'{card_dir}/IC-705/Apps') if f.upper().endswith('.APP'))
if 'SYSMON' not in apps: say('SYSMON.APP is not on the card'); sys.exit(2)
if app2 not in apps:                                                  # e.g. --profile minimal: any other app
    other = [a for a in apps if a not in ('SYSMON', 'LAUNCH')]
    if not other: say('no second app on the card'); sys.exit(2)
    app2 = other[0]

# ---------------------------------------------------------------- one run
if inst is None:
    inst = next((k for k in range(1, e.MAXINST + 1) if not e.running(k)), None)
    if inst is None: say('no free emulator instance'); sys.exit(2)
n = int(inst)

def words(a, cnt=1):
    echo = f'hmp xp /{cnt}xw 0x{a:x}:'                              # usbhost echoes the command, then the dump
    out = e.sync(n, echo[:-1])
    out = out[out.index(echo) + len(echo):] if echo in out else ''
    return [int(x, 16) for x in re.findall(r'0x([0-9a-f]{8})', out)][:cnt]

def pcs(k=8):
    out = e.sync(n, f'pcs {k} 0.15')
    return [(int(p, 16), int(c, 16)) for p, c in re.findall(r'pc=([0-9a-f]{8}) lr=\S+ psr=([0-9a-f]{8}) x\d+', out)]

def frozen():
    s = pcs()
    return bool(s) and all(p == ABORT_LOOP for p, c in s)

def ctl_read():
    c = words(CTL_PTR)[0]
    if not ENTRY <= c < 0x2037fc00: return None
    v = words(c, 0x3a0 // 4 + 1)
    w = lambda off: v[off // 4]
    name = b''.join(x.to_bytes(4, 'little') for x in v[0x2fc // 4:0x2fc // 4 + 4]).split(b'\0')[0].decode('ascii', 'replace')
    return dict(blocks=w(0xc), task=w(0x54), app_state=w(0x174), app_file=name, faults=w(0x398), kills=w(0x39c))

def start_app(name):
    e.sync(n, emu2.expand(f'key 10;wait 3;{{STOP}};wait 2;key 10;wait 2;{{APP:{name}.APP}};wait 10'), timeout=300)
    t0 = time.time()
    while time.time() - t0 < 120:
        c = ctl_read()
        if c and c['app_state'] == 2 and c['app_file'].upper().startswith(name.upper()): return c
        if frozen(): return None
        time.sleep(10)
    return ctl_read()

def run(label, ram):
    rpath = f'{work}/ram_{label}.bin'; open(rpath, 'wb').write(ram)
    say(f'== {label}  {time.strftime("%H:%M:%S")}')
    e.down(n) if e.running(n) else None
    os.environ['QEMU_EXTRA'] = f'-device loader,file={rpath},addr=0x20000000,force-raw=on'
    e.BOOT1 = (f'pin 3.9=1;wait 2;pin 3.9=0;wait 8;usbwait 180;{USB_UP};hmp xp /1xb 0x2038040a;wait {standby};'
               'hmp xp /1xb 0x2038040a;civ P1 fefea4e01801fd;wait 5;civ P2 fefea4e01801fd;listen 864000')
    e.up(n, flash=fpath, card=card_dir, owner='gate_randomram', wait=False)
    os.environ.pop('QEMU_EXTRA', None)
    d = e.D(n); t0 = time.time(); errs = []
    # standby: the CPU runs Icom's standby code (IRQs, ticks) on the dirty RAM; the farm then powers on
    while time.time() - t0 < standby + 600:
        time.sleep(10)
        if not e.running(n): errs.append('emulator stopped'); break
        L = open(f'{d}/live.log', errors='replace').read()
        if re.search(r'CIV P\d \S*fbfd', L): break                      # 18 01 acknowledged: powering on
        if 'CIV P2 ' in L:
            errs.append('no answer to CI-V 18 01 (power-on) over USB' + (': CPU in Icom\'s abort loop' if frozen() else '')); break
    else: errs.append('power-on not reached')
    st = re.findall(r'2038040a: (0x[0-9a-f]+)', open(f'{d}/live.log', errors='replace').read())
    if st: say(f'   power state in standby: {", ".join(st)} (4 = standby)')
    say(f'   standby {standby} s + power-on: {"ok" if not errs else errs[-1]} ({time.time() - t0:.0f} s)')
    if not errs:                                                      # main screen, twice in a row
        seen, t1 = 0, time.time()
        while time.time() - t1 < mainwait:
            time.sleep(15)
            if frozen(): errs.append(f'FROZEN: every PC sample in Icom\'s abort loop {ABORT_LOOP:#x} (black screen)'); break
            try: px = e.screen_pixels(n)
            except SystemExit as ex:                                  # the farm's command file was late (loaded
                if not e.running(n): raise                            # host): not a verdict; the mainwait limit and
                say(f'   farm: {ex} (screen check retried)'); px = 0  # the abort-loop check still decide
            seen = seen + 1 if px > e.MAIN_PIXELS else 0
            if seen >= 2: break
        else: errs.append(f'no main screen within {mainwait} s')
        if not errs:
            e.sync(n, e.BOOT2); time.sleep(5)
            say(f'   main screen after {time.time() - t0:.0f} s'); e.screenshot(n, f'{work}/{label}_1_main.png')
    if not errs:
        c = ctl_read()
        if not c: errs.append('B-ICAT control block not found')
        elif not c['task']: errs.append(f'B-ICAT task not running ({c})')
    for name in (() if errs else ('SYSMON', app2)):
        c = start_app(name)
        e.screenshot(n, f'{work}/{label}_2_{name.lower()}.png')
        if not c or c['app_state'] != 2 or not c['app_file'].upper().startswith(name.upper()):
            errs.append(f'{name} did not start ({c})' + (' - FROZEN' if frozen() else '')); break
        say(f'   {name} running ({c["app_file"]})')
    if not errs:
        time.sleep(20)
        c = ctl_read(); s = pcs(10)
        if c['faults'] or c['kills']: errs.append(f'app faults {c["faults"]}, forced stops {c["kills"]}')
        if any(p == ABORT_LOOP for p, _ in s): errs.append('CPU seen in Icom\'s abort loop')
        if not errs: say(f'   zero faults (ctl: blocks {c["blocks"]}, task {c["task"]}, app faults 0, forced stops 0)')
    if errs:
        try: e.screenshot(n, f'{work}/{label}_fail.png')
        except SystemExit: pass
    e.down(n)
    if not keep: os.remove(rpath)
    say(f'   {label}: ' + ('PASS' if not errs else 'FAIL: ' + '; '.join(errs)))
    return not errs

say(f'random-RAM gate: {what} ({fw}) on emu{n}, card {card_dir}, slot B + marker, standby {standby} s, apps SYSMON + {app2}')
say(f'work folder {work}')
runs = [(f'seed{s}', random.Random(int(s)).randbytes(0xa00000)) for s in seeds]
if not no_ff: runs.append(('ff', b'\xff' * 0xa00000))
res = []
try:
    for label, ram in runs: res.append((label, run(label, ram)))
finally:
    if e.running(n): e.down(n)
    if not keep and os.path.exists(fpath): os.remove(fpath)
ok = len(res) == len(runs) and all(r for _, r in res)
say('RANDOM-RAM GATE ' + ('PASSED' if ok else 'FAILED') + ': ' + ', '.join(f'{l} {"pass" if r else "FAIL"}' for l, r in res))
sys.exit(0 if ok else 1)
PY
