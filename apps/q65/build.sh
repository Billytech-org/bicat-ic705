#!/bin/sh
# Build Q65.APP (B-ICAT Q65 app on the own Q65 codec / receiver, apps/common/q65_codec.h + q65_rx.h, and the own 77-bit
# packer apps/common/ftx_pack.h). Big stack (20 KB): the loader then gives the 96 KB carve heap (76 KB after the stack:
# the period's baseband, up to 58 KB, its block scales and the FFT twiddles).
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="$Q65_CF -mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
rm -rf build; mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -c q65.c -o build/q65.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o build/gfx.o
$CC $CF $LF build/*.o -lgcc -o build/q65.elf
$TC/arm-none-eabi-size build/q65.elf
python3 ../../tools/mkapp_own.py build/q65.elf Q65.APP --name Q65 --models 1 --stack 20480 --abi 3
