#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build POTA.APP (Parks on the Air log). Big stack (20 KB): the full screen with the 96 KB carve heap (76 KB
# after the stack; the day's list of 600 contacts uses about 50 KB of it). Arm GNU Toolchain 13.3.rel1 (never 12.2).
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "POTA: needs Arm GNU Toolchain 13.3.rel1"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Werror \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF -c pota.c -o $B/pota.o
$CC $CF $LF $B/app_start.o $B/pota.o $B/gfx.o -lgcc -o $B/pota.elf
if $TC/arm-none-eabi-objdump -d $B/pota.elf | grep -qE "\s(sdiv|udiv)\s"; then echo "pota uses sdiv/udiv"; exit 1; fi
$TC/arm-none-eabi-size $B/pota.elf
python3 ../../tools/mkapp_own.py $B/pota.elf POTA.APP --name POTA --models 1 --stack 20480 --abi 3
