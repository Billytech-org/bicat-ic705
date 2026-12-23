#!/bin/sh
# Build JS8.APP (B-ICAT JS8 app on the own JS8 core, apps/common/js8_*.h). Big stack (20 KB): the loader then gives
# the 96 KB carve heap (76 KB after the stack: the Normal slot's baseband 71 KB + scales 2.2 KB) and keeps the module
# region free for the full screen.
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
# Line: the default build is the own-code (-PRJ) line. The original line's card build (tools/mkrelease.sh) passes
# --orig (or BICAT_LINE=orig): JS8 CQ forms 2-5 / 7 with their JS8Call-derived names (apps/common/js8_cqgpl.h,
# owner's decision 2026-12-10). The committed .APP is the original-line build (tools/mkcard.py copies it).
[ "${1:-}" = --orig ] && BICAT_LINE=orig
[ "${BICAT_LINE:-prj}" = orig ] && CF="$CF -DJS8_CQ_GPLTABLE"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
rm -rf build; mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -c js8.c -o build/js8.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o build/gfx.o
$CC $CF $LF build/*.o -lgcc -o build/js8.elf
$TC/arm-none-eabi-size build/js8.elf
python3 ../../tools/mkapp_own.py build/js8.elf JS8.APP --name JS8 --models 1 --stack 20480 --abi 3
