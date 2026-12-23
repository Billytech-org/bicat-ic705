#!/bin/sh
# Build FREEDV.APP (FreeDV 1600 transceiver) on the own modem and Codec 2 (apps/common/own_fdv1600.h, own_c2dec.h,
# own_c2enc.h) with our own app glue. Install as FREEDV.APP. Big stack so the full screen can open.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -Wno-unused-function \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -c freedv2.c -o build/freedv2.o
$CC $CF -Os -c ../../bicat/gfx/gfx_shared.c -o build/gfx.o
$CC $CF $LF build/app_start.o build/freedv2.o build/gfx.o -lgcc -o build/freedv2.elf
python3 ../../tools/mkapp_own.py build/freedv2.elf FREEDV.APP --name FREEDV --models 1 --stack 20480 --abi 3
$TC/arm-none-eabi-size build/freedv2.elf
