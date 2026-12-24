#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build SCOPE3D.APP (3D audio band scope with FT8 / FT4 call labels, half screen under Icom's scope). Classic 12 KB
# stack: with BICAT.CFG t2exec=1 the loader gives the 248 KB heap (sweeps, FFT, decoder, period buffers). No --mode:
# SCOPE3D draws its own panel (no runtime decoder panel). App glue: apps/common/app_api.h, app_start.S, app.ld,
# tools/mkapp_own.py. Host tests: test/run.sh.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
case "$($CC -dumpversion)" in 13.3*) ;; *) echo "SCOPE3D: needs Arm GNU Toolchain 13.3.rel1 ($CC is $($CC -dumpversion))"; exit 1;; esac
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall \
    -Wno-unused-function -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -c scope3d.c -o $B/scope3d.o
$CC $CF -mthumb -ffunction-sections -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF $LF $B/app_start.o $B/scope3d.o $B/gfx.o -Wl,--gc-sections -lgcc -o $B/scope3d.elf
# the IC-705's A9 has no hardware divide and no fused multiply-add: refuse a binary that uses them
if $TC/arm-none-eabi-objdump -d $B/scope3d.elf | grep -qE "\s(sdiv|udiv|vfma|vfms)\s"; then echo "scope3d uses sdiv/udiv/vfma"; exit 1; fi
python3 ../../tools/mkapp_own.py $B/scope3d.elf SCOPE3D.APP --name SCOPE3D --models 1 --stack 12288 --abi 3 >/dev/null
$TC/arm-none-eabi-size -A $B/scope3d.elf | awk '/^\.text|^\.rodata|^\.data|^\.bss/{s[$1]=$2} END{t=s[".text"]+s[".rodata"]+s[".data"]+s[".bss"]; printf "SCOPE3D.APP  text %6d  rodata %6d  data %5d  bss %6d  (image+bss %d of 81920, %d left)\n", s[".text"], s[".rodata"], s[".data"], s[".bss"], t, 81920-t}'
ls -l SCOPE3D.APP | awk '{printf "SCOPE3D.APP  file %d bytes\n", $5}'
