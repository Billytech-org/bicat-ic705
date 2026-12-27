#!/bin/sh
# Build BEAST.APP (BillyBEAST APRS Decoder, full screen) and NAV.OVL (route planner + place search + the UI restyle,
# beastovl.h / beastui.h). 26,672 B stack at the heap top; NAV.OVL runs from the stack area's unused bottom (1.3 x the deepest
# measured stack stays above it: beast.c _Static_assert). Heap = struct db + NAV's route edges. Also BEASTDEV.TXT, BFONT.PAK,
# BFONTL.PAK and BFONT.TXT (tools/mkui.py: fonts + icons of the restyle, card files).
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin -fno-math-errno \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -Wall \
    -Wno-unused-function -Wno-misleading-indentation -DBICAT_OWN_API -I../common -I../../bicat/sdk -I../../bicat/gfx"
STACK=26672; OVL_MAX=18944                                       # 26,672 B stack at the heap top (2026-12-25: NAV.OVL holds the restyle too); a stack <= 16 KB is not taken
                                                                 # from the heap: loader.c); NAV.OVL in its unused bottom
APP_BASE=0x20831000; APP_LINK=0x100000; OVL_RUN=$((0x207f8000 + 0x18000 - STACK + 256))   # 0x208098d0: above RTX's check words
OVL_LINK=$((APP_LINK - (APP_BASE - OVL_RUN)))                    # beast.ld: the window -> overlay distance of run time
CF="$CF -DBEAST_STACK=$STACK -DOVL_RUN=$(printf '0x%xu' $OVL_RUN) -DOVL_MAX=${OVL_MAX}u"
LF="-nostdlib -T beast.ld -Wl,--defsym=APP_LINK=$APP_LINK -Wl,--defsym=OVL_LINK=$OVL_LINK -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build
$CC $CF -c ../common/app_start.S -o build/app_start.o   # own glue (apps/common, docs/rewrite/glue.md)
$CC $CF -Os -mthumb -c beast.c -o build/beast.o   # -Os Thumb-2: the 96 KB app window (image + bss); ARM -Os was 101 KB with NAV
# gfx: B-ICAT's own copy through API 26 (gfx_shared.h); no gfx.o in BEAST
$CC $CF $LF build/app_start.o build/beast.o -lgcc -o build/BEAST.elf
if $TC/arm-none-eabi-nm build/BEAST.elf | grep -qE "_from_arm|_from_thumb|_veneer"; then   # absolute veneers are not relocated
  echo "linker veneer in BEAST.elf (ARM/Thumb interworking by an absolute stub): the app would jump to its link address"; exit 1; fi
python3 ../../tools/mkapp_own.py build/BEAST.elf BEAST.APP --name BEAST --models 1 --stack $STACK --abi 3 --cap tune \
  --base $APP_LINK --ovl NAV.OVL --ovl-run $(printf '0x%x' $OVL_RUN) --ovl-max $OVL_MAX --ovl-want ovl_want   # B-ICAT API 31: tune
$TC/arm-none-eabi-size build/BEAST.elf | tail -1
printf 'BEAST.APP %d bytes\n' $(stat -c %s BEAST.APP)
printf 'NAV.OVL %d bytes (area %d at 0x%x)\n' $(stat -c %s NAV.OVL) $OVL_MAX $OVL_RUN
# APRS map symbols (tools/mksym.py): our own set from the art masters, the aprs.fi set (OH7LZB) from its upstream PNGs
ART=${SYMART:-../../art/masters/aprs_symbols}
[ -d "$ART" ] && python3 tools/mksym.py billy "$ART" SYMBILLY.PAK 2>/dev/null
AF=${APRSFI:-build/aprsfi}
if [ ! -f "$AF/aprs-symbols-24-2@2x.png" ]; then AF=build/aprsfi; mkdir -p $AF
  for f in 24-0 24-1 24-2 24-0@2x 24-1@2x 24-2@2x; do [ -s $AF/aprs-symbols-$f.png ] || curl -sSfL -o $AF/aprs-symbols-$f.png https://raw.githubusercontent.com/hessu/aprs-symbols/master/png/aprs-symbols-$f.png; done
  [ -s $AF/COPYRIGHT.md ] || curl -sSfL -o $AF/COPYRIGHT.md https://raw.githubusercontent.com/hessu/aprs-symbols/master/COPYRIGHT.md; fi
python3 tools/mksym.py aprsfi "$AF" SYMAPRS.PAK 2>/dev/null
{ printf 'aprs.fi APRS symbol set by Heikki Hannikainen OH7LZB - https://github.com/hessu/aprs-symbols\r\n'
  printf 'Free for APRS applications; please point to the source. Sources and licences of each symbol follow.\r\n\r\n'
  sed 's/$/\r/' "$AF/COPYRIGHT.md"; } > SYMAPRS.TXT
# the restyle's fonts and icons (tools/mkui.py, Atkinson Hyperlegible OFL 1.1 + own icons): BFONT.PAK, BFONTL.PAK, BFONT.TXT
python3 tools/mkui.py pack BFONT.PAK >/dev/null && python3 tools/mkui.py pack --large BFONTL.PAK >/dev/null
printf 'BFONT.PAK %d bytes, BFONTL.PAK %d bytes (UI area 12032)\n' $(stat -c %s BFONT.PAK) $(stat -c %s BFONTL.PAK)
