#!/usr/bin/env python3
"""SSTV 0.5 on the emulator farm (docs/EMU_FARM.md), the sstv24 checks:
  emu_sstv24.py N STEP [args]      run from anywhere; uses the main checkout's tools/emu_local.py
Steps:
  start                 USB-D on 14.230 MHz, start SSTV.APP, screenshot
  shot NAME             screenshot to OUT/NAME.png
  pictures              IMAGE through the card pictures (JPEG 4000x3000, JPEG 4:2:2 + RST, BMP 32-bit, progressive): screenshots
  rx WAV [SECONDS]      play WAV into the receive audio and wait until it has played; screenshots
  save                  RX page: SAVE format cycles once (JPEG -> BMP -> JPEG+BMP -> JPEG); screenshot
  lists                 screenshots of the TX mode list (MODE) and the RX list (RX), BACK from each
  manual MODEIDX        RX page, touch a mode: a picture in that mode from now; screenshot
  exit                  EXIT button: the app ends; screenshot and log tail
  card [PREFIX]         copy SRX*.JPG / SRX*.BMP / SSTV.CFG / the daily log from the card to OUT
  tx MODEIDX IMGTAPS GUEST_S [--partial]   pick mode (by sstv_rx.h index) and picture (IMAGE taps from the current
                        one; after a received picture the first tap only returns to the own pictures; taps while a
                        big picture loads count once), SEND, wait for the end of the transmission in B-ICAT's control
                        block (tx_count, tx_keyed; or STOP after GUEST_S guest seconds with --partial) and print its
                        length, underruns and gate code; GUEST_SPEED = guest s per wall s (default 0.05): time-outs
  rec FILE | rec none   record the TX audio (right channel)
OUT = $SSTV_OUT or <work>/captures/sstv24 (screenshots: N0CALL test settings only)."""
import sys, os, subprocess, time, re
EMU = '<work>/usb-debug-monitor/tools/emu_local.py'
OUT = os.environ.get('SSTV_OUT', '<work>/captures/sstv24')
MODE_ORDER = [0, 1, 9, 10, 2, 3, 11, 12, 4, 13, 14, 5, 15, 24, 25, 26, 16, 6, 7, 17, 8, 18, 19, 20, 21, 22, 23, 27]
BTN = {'IMAGE': 64, 'MODE': 96, 'TEXT': 128, 'RX': 160, 'SEND': 192, 'EXIT': 224}   # screen y (panel line 20 + app y)

def emu(*a, check=True):
    r = subprocess.run([sys.executable, EMU] + [str(x) for x in a], capture_output=True, text=True)
    if check and r.returncode: print(r.stdout, r.stderr); raise SystemExit(f'emu_local {a[0]} failed')
    return r.stdout
def tap(n, x, y, w=3): emu('cmd', n, f'touch {x} {y};wait 4;untouch;wait {w}')   # a long touch: 'tap' (0.6 s) is missed when the guest is slow
def btn(n, name, w=3): tap(n, 367, BTN[name], w)
def shot(n, name): os.makedirs(OUT, exist_ok=True); emu('screenshot', n, f'{OUT}/{name}.png'); print('shot', name)
def grid(n, mode):                                  # a cell of the mode lists
    i = MODE_ORDER.index(mode); tap(n, 61 + (i % 4) * 119, 20 + 28 + (i // 4) * 32 + 14)
def logtail(n, k=12): return emu('log', n, '--lines', k)
def ctl(n, off):                                   # a word of B-ICAT's control block (bicat/runtime/bicat_ctl.h)
    base = int(emu('peek', n, '0x2036a004').split()[0], 16)
    return int(emu('peek', n, hex(base + off)).split()[0], 16)
TX_KEYED, TX_COUNT, TX_BLOCKS, TX_UNDER, TX_GATE = 0x1c0, 0x1c4, 0x1c8, 0x1cc, 0x1bc
def wait_tx(n, c0, timeout):
    """the end of this app's transmission from the control block: tx_count above c0, then tx_keyed 0. (The daily
    log is no use for this: the card's directory entry shows new lines many minutes late while the app runs.)"""
    t0 = time.time()
    while ctl(n, TX_COUNT) <= c0:
        if time.time() - t0 > 300: return 'not keyed (gate %d)' % ctl(n, TX_GATE)
        time.sleep(5)
    while ctl(n, TX_KEYED):
        if time.time() - t0 > timeout: return 'TIMEOUT'
        time.sleep(15)
    return 'TX off after %.1f s, %d underrun blocks, gate %d' % (ctl(n, TX_BLOCKS) * 0.00075, ctl(n, TX_UNDER), ctl(n, TX_GATE))

def main():
    n, step, a = sys.argv[1], sys.argv[2], sys.argv[3:]
    if step == 'start':
        emu('cmd', n, '{FREQ:14230000};{CIV:26 00 01 01};poke 0x203eaac9 03;wait 2')   # USB-D, DATA MOD = WLAN (tour.txt 07_sstv_sending)
        print(emu('launch', n, 'SSTV')); emu('cmd', n, 'wait 20'); shot(n, '01_start')
    elif step == 'shot': shot(n, a[0])
    elif step == 'pictures':
        for k in range(int(a[0]) if a else 9):
            btn(n, 'IMAGE', 40); shot(n, f'02_image_{k}')
        print(logtail(n, 20))
    elif step == 'rx':
        emu('audio', n, a[0], '--source', 'af', '--wait'); emu('cmd', n, f'wait {a[1] if len(a) > 1 else 30}')
        shot(n, '10_rx_' + os.path.basename(a[0]).split('.')[0]); print(logtail(n, 20))
    elif step == 'save':
        btn(n, 'RX', 5); shot(n, '11_rx_page'); tap(n, 320, 30, 5); shot(n, '12_rx_save'); tap(n, 436, 30, 8)
    elif step == 'manual':                         # RX page, then a mode: a picture from now
        btn(n, 'RX', 5); grid(n, int(a[0])); emu('cmd', n, 'wait 5'); shot(n, f'13_rx_manual_{a[0]}')
    elif step == 'lists':                          # the two mode lists (TX: MODE, RX: start a mode now + SAVE), BACK
        btn(n, 'MODE', 8); shot(n, '14_tx_modes'); tap(n, 436, 30, 8)
        btn(n, 'RX', 8); shot(n, '15_rx_modes'); tap(n, 436, 30, 8); shot(n, '16_back')
    elif step == 'exit':                           # EXIT: the app ends (B-ICAT logs the stop), screenshot of what is left
        btn(n, 'EXIT', 20); shot(n, '30_exit'); print(logtail(n, 6))
    elif step == 'card':
        sys.path.insert(0, os.path.dirname(EMU)); import emu_local
        fs = emu_local.card_files(int(n)); d = f'{OUT}/card'; os.makedirs(d, exist_ok=True)
        for f in sorted(fs.listdir('/IC-705/Apps')):
            if re.fullmatch(r'SRX\d{3}\.(JPG|BMP)|SSTV\.CFG', f):
                open(f'{d}/{f}', 'wb').write(fs.readbytes(f'/IC-705/Apps/{f}')); print('card', f, os.path.getsize(f'{d}/{f}'))
        for f in sorted(fs.listdir('/IC-705/Apps/LOGS'))[-2:]:
            open(f'{d}/{f}', 'wb').write(fs.readbytes(f'/IC-705/Apps/LOGS/{f}'))
        fs.close()
    elif step == 'rec': emu('rec', n, a[0])
    elif step == 'tx':
        mode, taps, guest = int(a[0]), int(a[1]), float(a[2]); partial = '--partial' in a
        btn(n, 'MODE', 5); grid(n, mode); emu('cmd', n, 'wait 5')
        for _ in range(taps): btn(n, 'IMAGE', 25)
        c0 = ctl(n, TX_COUNT); btn(n, 'SEND', 5)
        speed = float(os.environ.get('GUEST_SPEED', '0.05'))      # guest seconds per wall second (0.05-0.16 on the farm)
        if partial:
            emu('cmd', n, f'wait {int(guest / speed)}'); shot(n, f'20_tx_{mode}'); btn(n, 'SEND', 10)   # STOP
            print(wait_tx(n, c0, 600))
        else:
            r = wait_tx(n, c0, guest / speed + 300); emu('cmd', n, 'wait 10'); shot(n, f'20_tx_{mode}'); print(r)
    else: print(__doc__)

main()
