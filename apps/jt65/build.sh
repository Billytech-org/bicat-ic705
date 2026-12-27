#!/bin/sh
# Build JT65.APP and JT9.APP (B-ICAT JT65 / JT9 decoder apps, own code: apps/common/jt65_rx.h, jt65_msg.h, rs63.h,
# jt4_msg.h, fsk4_rx.h's capture store) from jt65.c. Header modes JT65 / JT9 (USB-D, one-minute periods): B-ICAT runs
# its decoder panel (digi.c) for them. 8 KB classic stack; the decoder heap (248 KB with t2exec=1) holds the capture.
# Toolchain: Arm GNU Toolchain 13.3.rel1. Host tests: test/run.sh.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "needs Arm GNU Toolchain 13.3.rel1 (found: $($CC --version | head -1))"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Wno-unused-function \
    -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o build/gfx.o
for M in JT65 JT9; do
    D=""; [ $M = JT9 ] && D="-DJT_JT9"
    $CC $CF $D -c jt65.c -o build/$M.o
    $CC $CF $LF build/app_start.o build/$M.o build/gfx.o -lgcc -o build/$M.elf
    if $TC/arm-none-eabi-nm build/$M.elf | grep -qE "_from_arm|_from_thumb|_veneer"; then
      echo "linker veneer in $M.elf (ARM/Thumb interworking by an absolute stub)"; exit 1; fi
    $TC/arm-none-eabi-size build/$M.elf
    python3 ../../tools/mkapp_own.py build/$M.elf $M.APP --name $M --models 1 --stack 8192 --abi 3 --mode $M
done
python3 ../../tools/mkapp_own.py check JT65.APP JT9.APP
