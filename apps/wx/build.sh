#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build WX.APP (weather over plain HTTP, G45). Big stack (20 KB) for the full screen; no tune right, no transmit.
# Arm GNU Toolchain 13.3.rel1 (never 12.2).
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "WX: needs Arm GNU Toolchain 13.3.rel1"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Werror \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx -I../nixie"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF -c wx.c -o $B/wx.o
$CC $CF -O2 -c ../nixie/nixie_map.c -o $B/nixie_map.o      # NIXIE's gray-line map, reused as is (MIT, same project)
$CC $CF $LF $B/app_start.o $B/wx.o $B/nixie_map.o $B/gfx.o -lgcc -o $B/wx.elf
if $TC/arm-none-eabi-objdump -d $B/wx.elf | grep -qE "\s(sdiv|udiv)\s"; then echo "wx uses sdiv/udiv"; exit 1; fi
$TC/arm-none-eabi-size $B/wx.elf
python3 ../../tools/mkapp_own.py $B/wx.elf WX.APP --name WX --models 1 --stack 20480 --abi 3
