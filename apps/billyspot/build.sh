#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build BILLYSPT.APP (BillySpot: DMR / YSF / P25 / NXDN / M17 hotspot and bridge over Wi-Fi). Big stack (20 KB) for the
# full view, SETUP and ABOUT; FRANKEN's receiver (41.8 KB) lives in the heap, allocated only when the RF side is used.
# --cap tune: it tunes the hotspot frequency for the bridge (design S6). Needs B-ICAT API 34 (UDP) at run time.
# Toolchain: Arm GNU Toolchain 13.3.rel1 (never gcc 12.2). Host tests: test/run_tests.py.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "BillySpot needs Arm GNU Toolchain 13.3.rel1 (found: $($CC --version | head -1))"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -Werror \
    -Wno-unused-function -Wno-missing-field-initializers -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
STACK=20480
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
# no AMBE+2 code in BillySpot (owner decision 2026-12-25): none of the private vocoder headers may be included
# (voxown_mod.h is only the module ABI; VOXOWN.MOD, the private module with AMBE+2, is never loaded)
if grep -nE '#include "vox_ambe2[^"]*\.h"|VOXOWN\.MOD' billyspot.c ../common/spot_core.h ../common/net_*.h ../common/spot_net.h; then
  echo "BillySpot must not include AMBE+2 code"; exit 1; fi
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -Os -mthumb -c billyspot.c -o build/billyspot.o      # -Os Thumb-2 (app_start stays ARM)
$CC $CF $LF build/app_start.o build/billyspot.o -lgcc -o build/BILLYSPT.elf
if $TC/arm-none-eabi-nm build/BILLYSPT.elf | grep -qE "_from_arm|_from_thumb|_veneer"; then
  echo "linker veneer in BILLYSPT.elf (ARM/Thumb interworking by an absolute stub): the app would jump to its link address"; exit 1; fi
# every key-up goes through txguard.h: no direct icap_tx_begin outside the guard's ops table
if grep -n "icap_tx_begin()" billyspot.c | grep -v "static int t_begin"; then echo "a transmit path outside txguard.h"; exit 1; fi
python3 ../../tools/mkapp_own.py build/BILLYSPT.elf BILLYSPT.APP --name BILLYSPT --models 1 --stack $STACK --abi 3 --cap tune
$TC/arm-none-eabi-size build/BILLYSPT.elf | tail -1
printf 'BILLYSPT.APP %d bytes\n' $(stat -c %s BILLYSPT.APP)
