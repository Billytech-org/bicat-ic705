#!/bin/sh
# Build ACARS.APP (B-ICAT VHF ACARS receiver, full screen). Big stack so the full screen can open; header capability
# "tune" (B-ICAT API 31) so TUNE can step through the ACARS channels in AM.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
$CC $CF -c ../common/app_start.S -o app_start.o
$CC $CF -I../../bicat/gfx -c acars.c -o acars.o            # -Os; the decoder's inner loops are AC_HOT (-O2)
$CC $CF -I../../bicat/gfx -c ../../bicat/gfx/gfx_shared.c -o gfx.o
$CC $CF $LF app_start.o acars.o gfx.o -lgcc -o acars.elf
python3 ../../tools/mkapp_own.py acars.elf ACARS.APP --name ACARS --models 1 --stack 20480 --abi 3 --cap tune
$TC/arm-none-eabi-size acars.elf | tail -1
