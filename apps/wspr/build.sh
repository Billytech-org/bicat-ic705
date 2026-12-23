#!/bin/sh
# Build WSPR.APP (B-ICAT WSPR-2 receiver + beacon, own code). -Os: code + bss must fit the 96 KB window. Big stack (20 KB): the loader then gives the 96 KB carve
# heap (76 KB: the 64.8 KB period store + 10.7 KB candidate buffer) and keeps the region free for the full screen.
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -Wno-unused-function \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -c wspr.c -o build/wspr.o
$CC $CF -Os -c ../../bicat/gfx/gfx_shared.c -o build/gfx.o
$CC $CF $LF build/app_start.o build/wspr.o build/gfx.o -lgcc -o build/wspr.elf
python3 ../../tools/mkapp_own.py build/wspr.elf WSPR.APP --name WSPR --models 1 --stack 20480 --abi 3
$TC/arm-none-eabi-size build/wspr.elf
