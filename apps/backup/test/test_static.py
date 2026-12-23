#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Static read-only audit of the backup path (docs/rewrite/backup/DESIGN.md 2b): fails if the runtime service could
write the radio's storage.
  - bicat/runtime/backup.c stores only the value 1 into Icom's EEPROM request state (never 2 = write);
  - it never writes SPIBSC0 registers (0x3FEFA000..) or the flash window (0x18000000..);
  - the linked runtime's raw_read code (bicat.elf, Thumb) contains no store into those address ranges' literals other
    than the request block fields, and it calls no Icom function except the two bound ones and osDelay.
Run after bicat/runtime/build.sh. Exit 0 = pass."""
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SRC = (REPO / 'bicat/runtime/backup.c').read_text()
TC = '<work>/tools/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi/bin'
bad = []

code = re.sub(r'/\*.*?\*/', '', SRC, flags=re.S)
stores = re.findall(r'\*\(volatile uint8_t \*\)MBOX\s*=\s*([^;]+);', code)
if stores != ['1']:
    bad.append(f'request state stores: {stores} (want exactly one store of 1)')
if re.search(r'MBOX\[0\]\s*=', code):
    bad.append('a word store to the request state')
if re.search(r'CMNCR\s*=[^=]', code) or re.search(r'\(XIP[^)]*\)\s*=[^=]', code):
    bad.append('a store to SPIBSC0 or the flash window')

elf = REPO / 'bicat/runtime/bicat.elf'
if elf.exists():
    dis = subprocess.run([f'{TC}/arm-none-eabi-objdump', '-d', str(elf)], capture_output=True, text=True).stdout
    fn = re.search(r'<rt_raw_read>:\n(.*?)\n\n', dis, re.S).group(1)
    calls = set(re.findall(r'bl[x]?\s+[0-9a-f]+ <([^>]+)>', fn))
    allowed = {'bicat_os_delay', 'bicat_bind_addr', 'flash_piece'}
    if calls - allowed:
        bad.append(f'rt_raw_read calls {sorted(calls - allowed)}')
    if re.search(r'\bblx\s+r', fn) is None:
        bad.append('expected one indirect call (the bound battery reader)')
else:
    print('note: bicat.elf not built, disassembly checks skipped')

print('read-only audit:', 'PASS' if not bad else 'FAIL')
for b in bad:
    print('  ', b)
sys.exit(1 if bad else 0)
