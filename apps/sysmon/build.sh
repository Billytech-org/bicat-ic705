#!/bin/sh
# Build SYSMON.APP (ICAP app). Needs the Arm GNU toolchain; app glue: apps/common/app_api.h, app_start.S, app.ld, tools/mkapp_own.py.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
$CC $CF -c ../common/app_start.S -o app_start.o
$CC $CF -I../../bicat/gfx -c sysmon.c -o sysmon.o
$CC $CF -I../../bicat/gfx -c sysmon_full.c -o sysmon_full.o
$CC $CF -Os -I../../bicat/gfx -c ../../bicat/gfx/gfx_shared.c -o gfx.o
$CC $CF $LF app_start.o sysmon.o sysmon_full.o gfx.o -lgcc -o sysmon.elf
python3 ../../tools/mkapp_own.py sysmon.elf SYSMON.APP --name SYSMON --models 1 --stack 20480 --abi 3
