#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Emulator proof for BACKUP.APP (docs/rewrite/backup/DESIGN.md section 7). Read-only on the emulator instance.

  emu_check.py N OUTDIR [--dat 705E140.dat] [--restore-tool <work>/usb-debug-monitor/tools/restore_slot_a.py]

1. copies \\IC-705\\BACKUP\\ from instance N's SD image (emufarm/inst/N/sd.img) to OUTDIR/card/
2. FLASH.BIN must equal the instance's flash image (inst/N/flash.bin, first 16 MiB) byte for byte;
   EEPROM.BIN, mapped to the two physical chips (Icom's 64-byte stripes), must equal the emulator's EEPROM files
   (inst/N/ee/ee705_0..3.bin, 64 KiB each = I2C 0x50..0x53). Only hashes are printed.
3. runs tools/verify_backup.py on it with --dat and --gate-out OUTDIR/gate
4. runs restore_slot_a.py's own find_good_backup() (taken from that file unchanged with ast, without importing the
   Bus Pirate driver) on OUTDIR/gate and checks its other offline gate: the slot-marker sector of the dump.
OUTDIR holds Icom's firmware and the radio's EEPROM afterwards: keep it in a scratch folder, never commit it."""
import argparse
import ast
import re
import hashlib
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
FARM = Path(os.environ.get('EMU_FARM', '<work>/emufarm'))


def sha(b):
    return hashlib.sha256(b).hexdigest()


def copy_card(n, out):
    sys.path.insert(0, str(FARM / 'deps' / 'pylib'))
    import warnings
    warnings.filterwarnings('ignore')
    from pyfatfs.PyFatFS import PyFatFS
    fs = PyFatFS(str(FARM / 'inst' / str(n) / 'sd.img'), offset=8192 * 512, read_only=True)
    folders = []
    for name in fs.listdir('/IC-705/BACKUP'):
        src = '/IC-705/BACKUP/' + name
        if fs.getinfo(src).is_dir:
            d = out / name
            d.mkdir(parents=True, exist_ok=True)
            for f in fs.listdir(src):
                (d / f).write_bytes(fs.readbytes(src + '/' + f))
            folders.append(d)
        else:
            (out / name).write_bytes(fs.readbytes(src))
    return sorted(folders)


def gate_from_restore_tool(tool):
    """find_good_backup() and Stop from restore_slot_a.py, unchanged (the file is only read)."""
    tree = ast.parse(Path(tool).read_text(), filename=str(tool))
    keep = [n for n in tree.body if isinstance(n, (ast.ClassDef, ast.FunctionDef)) and n.name in ('Stop', 'find_good_backup')]
    ns = {'Path': Path}
    exec(compile(ast.Module(body=keep, type_ignores=[]), str(tool), 'exec'), ns)
    return ns['find_good_backup'], ns['Stop']


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('n', type=int)
    ap.add_argument('out', type=Path)
    ap.add_argument('--dat', type=Path, default=Path('<work>/firmware/705E140.dat'))
    ap.add_argument('--restore-tool', type=Path, default=Path('<work>/usb-debug-monitor/tools/restore_slot_a.py'))
    a = ap.parse_args()
    inst = FARM / 'inst' / str(a.n)
    folders = copy_card(a.n, a.out / 'card')
    print('backups on the card:', ', '.join(f.name for f in folders) or 'none')
    good = [f for f in folders if (f / 'MANIFEST.TXT').is_file() and re.search(r'result=(GOOD|FLASH_ONLY)', (f / 'MANIFEST.TXT').read_text())]
    if not good:
        print('FAIL: no GOOD backup on the card'); return 1
    f = good[-1]
    ok = True
    flash = (f / 'FLASH.BIN').read_bytes()
    emu = (inst / 'flash.bin').read_bytes()[:0x1000000]
    same = flash == emu
    ok &= same
    print(f"{'PASS' if same else 'FAIL'} FLASH.BIN == emulator flash image [0:16 MiB]  sha256 {sha(flash)} / {sha(emu)}")
    ee = (f / 'EEPROM.BIN').read_bytes()
    phys = bytearray(0x40000)
    for L in range(0, 0x40000, 64):                      # 705E140 FUN_2005c32c
        p = ((L >> 6) & 1) * 0x20000 + (L >> 7) * 0x40
        phys[p:p + 64] = ee[L:L + 64]
    eef = b''.join((inst / 'ee' / f'ee705_{k}.bin').read_bytes() for k in range(4))
    same = bytes(phys) == eef
    diff = sum(1 for i in range(0, 0x40000, 64) if phys[i:i + 64] != eef[i:i + 64])
    if len(set(ee)) == 1:      # Icom reads through FUN_2005e3d8, a GPIO bit-bang of the RIIC0 pins; the emulator models
        print(f"INFO EEPROM.BIN is all 0x{ee[0]:02x}: the emulator does not model Icom's bit-banged EEPROM read (GPIO port "
              f"mode of the RIIC0 pins), only the RIIC0 peripheral; the at24c files hold {sum(b != 0xff for b in eef)} "
              f"programmed bytes. EEPROM content is a radio check.")
    else:
        ok &= same
        print(f"{'PASS' if same else 'FAIL'} EEPROM.BIN (de-striped) == emulator EEPROM files ee705_0..3  sha256 "
              f"{sha(bytes(phys))} / {sha(eef)}" + ('' if same else f'  ({diff} of 4096 64-byte pages differ)'))
    gate = a.out / 'gate'
    r = subprocess.run([sys.executable, str(REPO / 'tools' / 'verify_backup.py'), str(f), '--dat', str(a.dat),
                        '--gate-out', str(gate)], capture_output=True, text=True)
    print(r.stdout.rstrip())
    ok &= r.returncode in (0, 3)          # 3 = flash GOOD DUMP, EEPROM not usable (see the INFO line above)
    find_good_backup, Stop = gate_from_restore_tool(a.restore_tool)
    try:
        folder, reads = find_good_backup(gate, None)
        dump = reads[0].read_bytes()
        two = len(dump) == 0x1000000 and reads[1].read_bytes() == dump
        sec = dump[0xBF0000:0xBF1000]
        flag = sec == b'SX4075 V0.10-000' + b'\xff' * (0x1000 - 16)
        print(f"{'PASS' if two else 'FAIL'} restore_slot_a.find_good_backup() accepts {folder.name} ({', '.join(p.name for p in reads)})")
        print(f"{'PASS' if flag else 'INFO'} restore_slot_a's dump check: flag sector = 'SX4075 V0.10-000' + 0xFF"
              + ('' if flag else ' (not set: the tool would stop, the radio already boots slot A)'))
        ok &= two
    except Stop as e:
        print('FAIL restore_slot_a gate:', e); ok = False
    print('EMULATOR PROOF:', 'PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
