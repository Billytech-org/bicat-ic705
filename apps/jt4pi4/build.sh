#!/bin/sh
# Build JT4.APP and PI4.APP (B-ICAT JT4 / PI4 decoder apps, own code: apps/common/fsk4_rx.h, fsk4_tx.h, jt4_msg.h,
# pi4_msg.h) from digi4.c. Header modes JT4 / PI4 (USB-D): B-ICAT runs its decoder panel (digi.c) for them. 8 KB
# classic stack: the loader gives the decoder heap (248 KB with t2exec=1, 112 KB in the full-screen view A).
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Wno-unused-function \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o build/gfx.o
for M in JT4 PI4; do
    D=""; [ $M = PI4 ] && D="-DDIGI4_PI4"
    $CC $CF $D -c digi4.c -o build/$M.o
    $CC $CF $LF build/app_start.o build/$M.o build/gfx.o -lgcc -o build/$M.elf
    $TC/arm-none-eabi-size build/$M.elf
    python3 ../../tools/mkapp_own.py build/$M.elf $M.APP --name $M --models 1 --stack 8192 --abi 3 --mode $M
done
python3 ../../tools/mkapp_own.py check JT4.APP PI4.APP
