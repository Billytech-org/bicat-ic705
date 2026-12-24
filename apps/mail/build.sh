#!/bin/sh
# Build MAIL.APP (packet BBS mailbox + Winlink over telnet, full screen). SPDX-License-Identifier: LicenseRef-BICAT-Proprietary
# 20 KB stack at the heap top (a big-stack app: 96 KB window, heap = 96 KB carve - stack); full screen: t2exec=1.
# BillyBEAST's AFSK receiver and modulator (apps/beast/afsk1200.h, aprs_tx.h) are included as they are.
# Toolchain: Arm GNU Toolchain 13.3.rel1 (never gcc 12.2). Host tests: test/run.sh.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "MAIL needs Arm GNU Toolchain 13.3.rel1 (found: $($CC --version | head -1))"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall \
    -Wno-unused-function -Wno-misleading-indentation -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
STACK=20480
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o
$CC $CF -Os -mthumb -c mail.c -o build/mail.o            # -Os Thumb-2, as BEAST: the window holds image + bss
$CC $CF $LF build/app_start.o build/mail.o -lgcc -o build/MAIL.elf
if $TC/arm-none-eabi-nm build/MAIL.elf | grep -qE "_from_arm|_from_thumb|_veneer"; then
  echo "linker veneer in MAIL.elf (ARM/Thumb interworking by an absolute stub): the app would jump to its link address"; exit 1; fi
python3 ../../tools/mkapp_own.py build/MAIL.elf MAIL.APP --name MAIL --models 1 --stack $STACK --abi 3
$TC/arm-none-eabi-size build/MAIL.elf | tail -1
printf 'MAIL.APP %d bytes\n' $(stat -c %s MAIL.APP)
