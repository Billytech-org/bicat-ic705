#!/bin/sh
# Build FT4.APP (B-ICAT FT4 app on the own FT8 / FT4 core, apps/common/ftx_*.h). Big stack (20 KB): the loader then
# gives the 96 KB carve heap (76 KB after the stack: the slot's baseband 62 KB + the candidate channel 12 KB) and keeps
# the module region free for the full screen.
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk -I. -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
rm -rf build; mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -c ft4.c -o build/ft4.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o build/gfx.o
$CC $CF $LF build/*.o -lgcc -o build/ft4.elf
$TC/arm-none-eabi-size build/ft4.elf
python3 ../../tools/mkapp_own.py build/ft4.elf FT4.APP --name FT4 --models 1 --stack 20480 --abi 3
