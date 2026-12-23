#!/bin/sh
# Build BBIT2.APP (B-BIT 2: own-code PSK / QPSK / RTTY / CW terminal). Big stack (20 KB) so the 248 KB region stays
# free for the full screen. Same toolchain and packaging as the other B-ICAT apps (apps/hell/build.sh).
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
$CC $CF -c ../common/app_start.S -o app_start.o
$CC $CF -Os -I../../bicat/gfx -c bbit2.c -o bbit2.o
$CC $CF -Os -I../../bicat/gfx -c ../../bicat/gfx/gfx_shared.c -o gfx.o
$CC $CF $LF app_start.o bbit2.o gfx.o -lgcc -o bbit2.elf
python3 ../../tools/mkapp_own.py bbit2.elf BBIT2.APP --name BBIT2 --models 1 --stack 20480 --abi 3 --cap tune
$TC/arm-none-eabi-size bbit2.elf
