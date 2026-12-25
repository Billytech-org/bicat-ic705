#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build SCOUT.APP (band watch, receive only; half panel under Icom's screen). Classic 12 KB stack: with BICAT.CFG
# t2exec=1 the loader gives the 248 KB heap (two FT8 period buffers). --cap tune: SCOUT sets the receiver's frequency
# and USB-D / FM-D / AM (or keeps the mode). Own code Thumb-2 (window room), the FT8 core ARM, as SCOPE3D.
# Arm GNU Toolchain 13.3.rel1 (never 12.2). Host tests: test/run_tests.sh.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
case "$($CC -dumpversion)" in 13.3*) ;; *) echo "SCOUT: needs Arm GNU Toolchain 13.3.rel1"; exit 1;; esac
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Werror \
    -Wno-unused-function -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -c scout.c -o $B/scout.o
$CC $CF -mthumb -ffunction-sections -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF $LF $B/app_start.o $B/scout.o $B/gfx.o -Wl,--gc-sections -lgcc -o $B/scout.elf
if $TC/arm-none-eabi-objdump -d $B/scout.elf | grep -qE "\s(sdiv|udiv|vfma|vfms)\s"; then echo "scout uses sdiv/udiv/vfma"; exit 1; fi
python3 ../../tools/mkapp_own.py $B/scout.elf SCOUT.APP --name SCOUT --models 1 --stack 12288 --abi 3 --cap tune
$TC/arm-none-eabi-size -A $B/scout.elf | awk '/^\.text|^\.rodata|^\.data|^\.bss/{s[$1]=$2} END{t=s[".text"]+s[".rodata"]+s[".data"]+s[".bss"]; printf "SCOUT.APP  text %6d  rodata %6d  data %5d  bss %6d  (image+bss %d of 81920, %d left)\n", s[".text"], s[".rodata"], s[".data"], s[".bss"], t, 81920-t; if (t > 81920) exit 1}'
