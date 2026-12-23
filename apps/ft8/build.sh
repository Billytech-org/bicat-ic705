#!/bin/sh
# Build FT8.APP (B-ICAT FT8 decoder app on the own FT8 / FT4 core, apps/common/ftx_*.h). ICAP's 16 KB stack: the loader
# then gives the decoder heap (248 KB with t2exec=1, 112 KB in the full-screen view A). Mode FT8 (USB-D) in the header:
# B-ICAT runs its decoder panel (digi.c) for it.
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -c ft8.c -o build/ft8.o
$CC $CF -mthumb -ffunction-sections -c ../../bicat/gfx/gfx_shared.c -o build/gfx.o   # ABOUT screen only (cold, Thumb-2)
$CC $CF $LF build/app_start.o build/ft8.o build/gfx.o -Wl,--gc-sections -lgcc -o build/ft8.elf
$TC/arm-none-eabi-size build/ft8.elf
python3 ../../tools/mkapp_own.py build/ft8.elf FT8.APP --name FT8 --models 1 --stack 8192 --abi 3 --mode FT8
