#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build NAVTEX.APP (B-ICAT NAVTEX / SITOR-B receiver, own code: navtex.c + ../common/navtex_rx.h). Big stack so the
# full screen can open. Host test: test/run_golden.py, test/stress.py.
set -e
cd "$(dirname "$0")"

TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
$CC $CF -c ../common/app_start.S -o app_start.o
$CC $CF -I../../bicat/gfx -c navtex.c -o navtex.o
$CC $CF -Os -I../../bicat/gfx -c ../../bicat/gfx/gfx_shared.c -o gfx.o
$CC $CF $LF app_start.o navtex.o gfx.o -lgcc -o navtex.elf
python3 ../../tools/mkapp_own.py navtex.elf NAVTEX.APP --name NAVTEX --models 1 --stack 20480 --abi 3
$TC/arm-none-eabi-size navtex.elf
rm -f app_start.o navtex.o gfx.o navtex.elf
