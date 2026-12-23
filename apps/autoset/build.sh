#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build AUTOSET.APP: the QSO automation settings form of FT8, FT4, Q65, JT4 and JS8 (apps/common/autoseq.h keys,
# docs/AUTOSEQ.md). 20 KB stack so the 248 KB region stays free for B-ICAT's full screen (the form), as CWDXSET.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Wno-unused-function \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
# Line: the default build is the own-code (-PRJ) line. The original line's card build (tools/mkrelease.sh) passes
# --orig (or BICAT_LINE=orig): JS8 CQ forms 2-5 / 7 with their JS8Call-derived names (apps/common/js8_cqgpl.h,
# owner's decision 2026-12-10). The committed .APP is the original-line build (tools/mkcard.py copies it).
[ "${1:-}" = --orig ] && BICAT_LINE=orig
[ "${BICAT_LINE:-prj}" = orig ] && CF="$CF -DJS8_CQ_GPLTABLE"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF -c autoset.c -o $B/autoset.o
$CC $CF $LF $B/app_start.o $B/autoset.o $B/gfx.o -lgcc -o $B/autoset.elf
if $TC/arm-none-eabi-objdump -d $B/autoset.elf | grep -qE "\s(sdiv|udiv|vfma|vfms)\s"; then echo "autoset uses sdiv/udiv/vfma"; exit 1; fi
$TC/arm-none-eabi-size $B/autoset.elf
python3 ../../tools/mkapp_own.py $B/autoset.elf AUTOSET.APP --name AUTOSET --models 1 --stack 20480 --abi 3
