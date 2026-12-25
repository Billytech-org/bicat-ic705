#!/bin/sh
# Build NIXIE.APP (B-ICAT app; text clock on ICAP). Needs the Arm GNU toolchain; app glue: apps/common/app_api.h, app_start.S, app.ld, tools/mkapp_own.py.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -DBICAT_OWN_API -I../common -I../../bicat/sdk"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
python3 gen_glyphs.py >/dev/null
[ -f NIXWORLD.BIC ] || python3 ../../tools/mkworld.py NIXWORLD.BIC >/dev/null   # the MAP face's world map (card file)
[ -f NIXTZ.BIN ] || python3 -I ../../tools/mktz.py NIXTZ.BIN >/dev/null          # the time-zone table (card file, v0.4)
$CC $CF -c ../common/app_start.S -o app_start.o
$CC $CF -Os -I../../bicat/gfx -c nixie.c -o nixie.o      # -Os since v0.3: UI and the log reader (the drawing is in nixie_draw.c, nixie_map.c)
$CC $CF -Os -I../../bicat/gfx -c ../../bicat/gfx/gfx_shared.c -o gfx.o
$CC $CF -c nixie_draw.c -o nixie_draw.o
$CC $CF -I../../bicat/gfx -c nixie_map.c -o nixie_map.o
$CC $CF -Os -I../../bicat/gfx -c nixie_ham.c -o nixie_ham.o   # the HAM face (v0.4): text and tubes, -Os
$CC $CF $LF app_start.o nixie.o nixie_draw.o nixie_map.o nixie_ham.o gfx.o -lgcc -o nixie.elf
python3 ../../tools/mkapp_own.py nixie.elf NIXIE.APP --name NIXIE --models 1 --stack 20480 --abi 3
