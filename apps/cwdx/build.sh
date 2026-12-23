#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build CWDX.APP (multi-signal CW decoder, B-ICAT panel + scope tags) and CWDXSET.APP (its settings form).
# CWDX: decoder core cwdx_core.h + the CW-lab engines NN / FIT / MF (apps/cwlab, own) on the selected signal.
# Stack 12 KB: apps with a stack <= 16 KB get the large heap (BICAT.CFG t2exec=1) for decoder + engine + CWNN.BIN.
# CWDXSET: 20 KB stack so the 248 KB region stays free for B-ICAT's full screen (the form).
# App glue: our own (apps/common/app_api.h via -DBICAT_OWN_API, app_start.S, app.ld, tools/mkapp_own.py).
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall \
    -Wno-unused-function -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx -I../cwlab"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -Os -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF -c ../cwlab/app/mem.c -o $B/mem.o
$CC $CF -Os -c cwdx.c -o $B/cwdx.o
$CC $CF -Os -c ../cwlab/cwl_front.c -o $B/cwl_front.o
$CC $CF -DCWL_NN_BLOB -c ../cwlab/eng_nn.c -o $B/eng_nn.o
$CC $CF -c ../cwlab/eng_fit.c -o $B/eng_fit.o
$CC $CF -c ../cwlab/eng_mf.c -o $B/eng_mf.o
$CC $CF $LF $B/app_start.o $B/cwdx.o $B/cwl_front.o $B/eng_nn.o $B/eng_fit.o $B/eng_mf.o $B/gfx.o $B/mem.o -lgcc -o $B/cwdx.elf
python3 ../../tools/mkapp_own.py $B/cwdx.elf CWDX.APP --name CWDX --models 1 --stack 12288 --abi 3 >/dev/null
$CC $CF -Os -c cwdxset.c -o $B/cwdxset.o
$CC $CF $LF $B/app_start.o $B/cwdxset.o $B/gfx.o $B/mem.o -lgcc -o $B/cwdxset.elf
python3 ../../tools/mkapp_own.py $B/cwdxset.elf CWDXSET.APP --name CWDXSET --models 1 --stack 20480 --abi 3 >/dev/null
# the IC-705's A9 has no hardware divide and no fused multiply-add: refuse a binary that uses them
for e in cwdx cwdxset; do
  if $TC/arm-none-eabi-objdump -d $B/$e.elf | grep -qE "\s(sdiv|udiv|vfma|vfms)\s"; then echo "$e uses sdiv/udiv/vfma"; exit 1; fi
done
for a in CWDX CWDXSET; do
  e=$B/$(echo $a | tr A-Z a-z).elf
  $TC/arm-none-eabi-size -A $e | awk -v a=$a '/^\.text|^\.rodata|^\.data|^\.bss/{s[$1]=$2} END{printf "%-12s text %6d  rodata %6d  data %5d  bss %6d  (image+bss %d)\n", a".APP", s[".text"], s[".rodata"], s[".data"], s[".bss"], s[".text"]+s[".rodata"]+s[".data"]+s[".bss"]}'
done
ls -l CWDX.APP CWDXSET.APP | awk '{printf "%-12s %6d bytes\n", $9, $5}'
