#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build HOTSPOT.APP (M17 reflector listener over Wi-Fi; never transmits on RF). Big stack (20 KB) so the full view,
# SETUP and ABOUT can open; it starts half screen and runs without t2exec. Needs B-ICAT API 34 (UDP) at run time.
# Toolchain: Arm GNU Toolchain 13.3.rel1 (never gcc 12.2). Host tests: test/run_tests.py.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "HOTSPOT needs Arm GNU Toolchain 13.3.rel1 (found: $($CC --version | head -1))"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -Werror \
    -Wno-unused-function -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
STACK=20480
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -Os -mthumb -c hotspot.c -o build/hotspot.o      # -Os Thumb-2 (app_start stays ARM)
$CC $CF $LF build/app_start.o build/hotspot.o -lgcc -o build/HOTSPOT.elf
if $TC/arm-none-eabi-nm build/HOTSPOT.elf | grep -qE "_from_arm|_from_thumb|_veneer"; then
  echo "linker veneer in HOTSPOT.elf (ARM/Thumb interworking by an absolute stub): the app would jump to its link address"; exit 1; fi
# listen only, no RF: no transmit call anywhere in the app's own sources (the ICAP wrappers are inline, so check the text)
if grep -nE "icap_tx_|tx_begin\(|tx_audio_write|bicat_tx_|bicat_ptt|net_listen|net_accept\(" hotspot.c hs_core.h ../common/m17ip.h ../common/m17rx.h | grep -v "^hotspot.c:.*BICAT_HAS(net_accept)"; then
  echo "HOTSPOT must not reference the transmitter"; exit 1; fi
python3 ../../tools/mkapp_own.py build/HOTSPOT.elf HOTSPOT.APP --name HOTSPOT --models 1 --stack $STACK --abi 3
$TC/arm-none-eabi-size build/HOTSPOT.elf | tail -1
printf 'HOTSPOT.APP %d bytes\n' $(stat -c %s HOTSPOT.APP)
