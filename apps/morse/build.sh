#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build MORSE.APP (Morse trainer: Koch, Farnsworth, copy score; speaker sidetone only). Big stack (20 KB): the full screen (t2exec=1) and ABOUT;
# MORSE needs the full screen (t2exec=1). No --cap and no transmit service: it never keys the radio.
# Arm GNU Toolchain 13.3.rel1 (never 12.2).
# Host tests: test/run_tests.sh.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
$CC --version | head -1 | grep -q "13.3.Rel1" || { echo "MORSE: needs Arm GNU Toolchain 13.3.rel1"; exit 1; }
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -fno-optimize-sibling-calls -Wall -Werror \
    -Wno-unused-function -DBICAT_OWN_API -DQR_STACK -I../common -I../../bicat/sdk -I../../bicat/gfx"
LF="-nostdlib -T ../common/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
B=build; mkdir -p $B
$CC $CF -c ../common/app_start.S -o $B/app_start.o
$CC $CF -c ../../bicat/gfx/gfx_shared.c -o $B/gfx.o
$CC $CF -c morse.c -o $B/morse.o
$CC $CF $LF $B/app_start.o $B/morse.o $B/gfx.o -lgcc -o $B/morse.elf
if $TC/arm-none-eabi-objdump -d $B/morse.elf | grep -qE "\s(sdiv|udiv|vfma|vfms)\s"; then echo "morse uses sdiv/udiv/vfma"; exit 1; fi
$TC/arm-none-eabi-size $B/morse.elf
python3 ../../tools/mkapp_own.py $B/morse.elf MORSE.APP --name MORSE --models 1 --stack 20480 --abi 3
# never transmits: the binary must not reach a transmit service (tx_begin / tx_audio_write / tx_end are at 96..104)
if grep -nE "icap_tx_|tx_begin|bicat_tx_" morse.c morsetrain.h | grep -v "^\S*: \*" | grep -q .; then echo "MORSE must not use a transmit service"; exit 1; fi
