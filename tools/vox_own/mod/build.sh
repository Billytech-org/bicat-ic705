#!/bin/sh
# Build the own vocoder modules: VOXIMBE.MOD (IMBE only, publishable) and VOXOWN.MOD (IMBE + AMBE+2: PRIVATE,
# US 8,359,197 - bench only, never in a release). Arm GNU toolchain; apps/common/mod.ld + tools/mkmod_own.py (main's own packer).
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -ffp-contract=off \
    -Wall -Wno-unused-function -I../../../apps/common"
LF="-nostdlib -T ../../../apps/common/mod.ld -Wl,--emit-relocs -Wl,--pic-veneer -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -DVOXOWN_AMBE2=0 $LF voxown_mod.c -lgcc -o build/voximbe.elf
python3 ../../../tools/mkmod_own.py build/voximbe.elf build/VOXIMBE.MOD --name VOXIMBE
if [ -f ../../../apps/common/vox_ambe2_enc.h ]; then   # PRIVATE AMBE+2 build (bench only); absent from public trees
  $CC $CF -DVOXOWN_AMBE2=1 $LF voxown_mod.c -lgcc -o build/voxown.elf
  python3 ../../../tools/mkmod_own.py build/voxown.elf build/VOXOWN.MOD --name VOXOWN
  python3 ../../../tools/mkmod_own.py check build/VOXIMBE.MOD build/VOXOWN.MOD
  $TC/arm-none-eabi-size build/voximbe.elf build/voxown.elf
else
  python3 ../../../tools/mkmod_own.py check build/VOXIMBE.MOD
  $TC/arm-none-eabi-size build/voximbe.elf
  echo "VOXOWN.MOD skipped: no AMBE+2 sources in this tree (public build)"
fi
