#!/bin/sh
# Build the stub AMBE2RX modules (a2rx_stub.c: NO AMBE+2 code; a tone or silence) for the card, the way any AMBE2RX
# module is built with our SDK (docs/AMBE2_BYO_MODULE.md): apps/common/mod.ld, tools/mkmod_own.py, then the slot's
# check (tools/a2rx_modcheck.py). Out: build/A2STUB_T.MOD (tone), build/A2STUB_S.MOD (silence); copy one to the card
# as AMBE2RX.MOD for the emulator slot test. Never ship them: the release carries no AMBE2RX module.
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall -I../../common"
LF="-nostdlib -T ../../common/mod.ld -Wl,--emit-relocs -Wl,--pic-veneer -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -DA2RX_STUB_TONE=1 $LF a2rx_stub.c -lgcc -o build/a2stub_t.elf
$CC $CF -DA2RX_STUB_TONE=0 $LF a2rx_stub.c -lgcc -o build/a2stub_s.elf
python3 ../../../tools/mkmod_own.py build/a2stub_t.elf build/A2STUB_T.MOD --name A2STUB_T
python3 ../../../tools/mkmod_own.py build/a2stub_s.elf build/A2STUB_S.MOD --name A2STUB_S
python3 ../../../tools/a2rx_modcheck.py build/A2STUB_T.MOD build/A2STUB_S.MOD
