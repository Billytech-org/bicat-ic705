#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build SWLIST.APP (shortwave broadcasts on air now, G56). Big stack (20 KB) for the full screen; the tune right
# (--cap tune: the owner's right for this app, 2026-12-25), never transmits.
# Arm GNU Toolchain 13.3.rel1 (never 12.2).
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "SWLIST: needs Arm GNU Toolchain 13.3.rel1"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Werror -Wno-unused-function \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF -c swlist.c -o $B/swlist.o
$CC $CF $LF $B/app_start.o $B/swlist.o $B/gfx.o -lgcc -o $B/swlist.elf
if $TC/arm-none-eabi-objdump -d $B/swlist.elf | grep -qE "\s(sdiv|udiv)\s"; then echo "swlist uses sdiv/udiv"; exit 1; fi
$TC/arm-none-eabi-size $B/swlist.elf
python3 ../../tools/mkapp_own.py $B/swlist.elf SWLIST.APP --name SWLIST --models 1 --stack 20480 --abi 3 --cap tune
