#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Assemble the boot key (bootkey.S -> bootkey.bin at 0x18008000) and refuse unless it is byte-identical to the frozen
# CODE_HEX in bootkey.py. With an official 705E140.dat, also check the patched bootstrap MD5 (PATCHED_MD5).
#   bicat/bootkey/build.sh [OUTDIR] [705E140.dat]      (ARM_TC overrides the toolchain folder)
set -e
cd "$(dirname "$0")"
OUT=${1:-build}
DAT=${2:?give your own copy of the Icom file 705E140.dat}
mkdir -p "$OUT"
python3 bootkey.py build --out "$OUT"
${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}/arm-none-eabi-objdump -d "$OUT/bootkey.elf" > "$OUT/bootkey.lst"
if [ -f "$DAT" ]; then python3 bootkey.py check "$DAT"; fi
