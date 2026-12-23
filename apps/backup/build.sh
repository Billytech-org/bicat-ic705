#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build BACKUP.APP (B-ICAT radio backup to the SD card, own code; needs B-ICAT API 29 raw_read). Big stack so the
# full screen can open (t2exec=1); without it the app runs in the 480 x 120 panel. Host test: test/test_sha256.py.
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
$CC $CF -c ../common/app_start.S -o app_start.o
$CC $CF -c backup.c -o backup.o
$CC $CF $LF app_start.o backup.o -lgcc -o backup.elf
python3 ../../tools/mkapp_own.py backup.elf BACKUP.APP --name BACKUP --models 1 --stack 20480 --abi 3
$TC/arm-none-eabi-size backup.elf
rm -f app_start.o backup.o backup.elf
