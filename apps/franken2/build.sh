#!/bin/sh
# Build FRANKEN2.APP (FRANKEN-Verter on our own DV stack, apps/common/dv_*.h) with our own app glue.
# Install on the card as FRANKEN.APP to replace v0.22 (FRNK mode starts FRANKEN.APP; only that name may hand D-STAR to DV).
# -Os + Thumb-2 (app_main ARM): code + bss must fit the 96 KB window (20 KB stack = carved stack, 96 KB window).
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-DQR_STACK -mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -Wno-unused-function \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -mthumb -c franken2.c -o build/franken2.o   # Thumb-2: 12.7 KB less code; app_main stays ARM
$CC $CF $LF build/app_start.o build/franken2.o -lgcc -o build/franken2.elf
python3 ../../tools/mkapp_own.py build/franken2.elf FRANKEN2.APP --name FRANKEN --models 1 --stack 20480 --abi 3
$TC/arm-none-eabi-size build/franken2.elf
