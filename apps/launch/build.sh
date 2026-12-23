#!/bin/sh
# Build LAUNCH.APP (B-ICAT HOMEBREW launcher, API 12). Big stack (20 KB) so the 248 KB region stays free for the full screen.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
$CC $CF -c ../common/app_start.S -o app_start.o
$CC $CF -I../../bicat/gfx -c launch.c -o launch.o
$CC $CF -Os -I../../bicat/gfx -c ../../bicat/gfx/gfx_shared.c -o gfx.o
$CC $CF $LF app_start.o launch.o gfx.o -lgcc -o launch.elf
python3 ../../tools/mkapp_own.py launch.elf LAUNCH.APP --name LAUNCH --models 1 --stack 20480 --abi 3
