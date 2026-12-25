#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build FOX.APP (fox hunting: S-meter chart, marks, sweeps, crossings; receive only). Big stack (20 KB): the full screen (t2exec=1) and ABOUT;
# without t2exec it runs half screen. No --cap: FOX never tunes and never transmits.
# Arm GNU Toolchain 13.3.rel1 (never 12.2).
# Host tests: test/run_tests.sh.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "FOX: needs Arm GNU Toolchain 13.3.rel1"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Werror \
    -Wno-unused-function -DBICAT_OWN_API -DQR_STACK -I../common -I../../bicat/sdk -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF -c fox.c -o $B/fox.o
$CC $CF $LF $B/app_start.o $B/fox.o $B/gfx.o -lgcc -o $B/fox.elf
if $TC/arm-none-eabi-objdump -d $B/fox.elf | grep -qE "\s(sdiv|udiv|vfma|vfms)\s"; then echo "fox uses sdiv/udiv/vfma"; exit 1; fi
$TC/arm-none-eabi-size $B/fox.elf
python3 ../../tools/mkapp_own.py $B/fox.elf FOX.APP --name FOX --models 1 --stack 20480 --abi 3
