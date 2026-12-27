#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Build B-ICAT for the IC-705 from this tree.
#   sh build.sh apps                                      every app and module of the card (no Icom file needed)
#   FW=E140 FW_DAT=/path/705E140.dat sh build.sh runtime   the runtime for one firmware (reads YOUR copy of Icom's file)
#   FW=E140 FW_DAT=/path/705E140.dat REL=PRJ-YYYYMMDD sh build.sh patch   the patch file the site's patcher applies
# Toolchain: Arm GNU Toolchain 13.3.rel1 on PATH, or ARM_TC=<its bin folder>.
set -e
cd "$(dirname "$0")"
if [ -z "${ARM_TC:-}" ]; then
  command -v arm-none-eabi-gcc >/dev/null || { echo "arm-none-eabi-gcc not found: install the Arm GNU Toolchain or set ARM_TC"; exit 1; }
  ARM_TC=$(dirname "$(command -v arm-none-eabi-gcc)")
fi
export ARM_TC
# The release files are built with Arm GNU Toolchain 13.3.rel1 (arm-none-eabi-gcc 13.3.1). Debian / Ubuntu's
# arm-none-eabi-gcc 12.2 makes FT8.APP too big for its 81920-byte app window: stop on it, note any other version.
v=$("$ARM_TC/arm-none-eabi-gcc" -dumpversion 2>/dev/null) || { echo "$ARM_TC/arm-none-eabi-gcc does not run: set ARM_TC to the bin folder of Arm GNU Toolchain 13.3.rel1"; exit 1; }
case "$v" in
  13.3*) ;;
  12.2*) echo "arm-none-eabi-gcc $v ($ARM_TC) builds FT8.APP too big for its app window: stop."
         echo "Use the release toolchain, Arm GNU Toolchain 13.3.rel1 (developer.arm.com, Arm GNU Toolchain downloads),"
         echo "and set ARM_TC=<its bin folder>."; exit 1 ;;
  *) echo "note: arm-none-eabi-gcc $v is not the release toolchain (Arm GNU Toolchain 13.3.rel1): the files may differ"
     echo "      from the release, and an app may not fit its window." ;;
esac
APPS="launch backup sysmon nixie scope3d dtmf pota contest dxclus wx swlist mail hotspot billyspot sat fox scout morse ft8 ft4 wspr q65 jt4pi4 jt65 js8 bbit2 cwdx hell sstv wefax navtex pocsag acars freedv2 autoset franken2 beast"
mkdir -p build
one() {   # one build script, its log in build/
  log=build/$(echo "$1" | tr '/' '_').log
  if sh "$1" > "$log" 2>&1; then echo "ok   $1"; else tail -20 "$log"; echo "FAIL $1 (log: $log)"; exit 1; fi
}
case "${1:-apps}" in
  apps)
    for a in $APPS; do one apps/$a/build.sh; done
    one tools/vox_own/mod/build.sh
    # No AMBE code in a build. FRANKEN2.APP may only name its bring-your-own slot (docs/AMBE2_BYO_MODULE.md: the
    # module file name and the "no decoder module" message); no release carries a module for it.
    if strings -a tools/vox_own/mod/build/VOXIMBE.MOD | grep -qi ambe \
       || strings -a apps/franken2/FRANKEN2.APP tools/vox_own/mod/build/VOXIMBE.MOD | grep -qiE 'vambe_|mbelib|mbe_[a-z]' \
       || strings -a apps/franken2/FRANKEN2.APP | grep -i ambe \
          | grep -v -e 'AMBE2RX\.MOD' -e '^AMBE+2 voice: no decoder module (bring your own)$' | grep -q .; then
      echo "AMBE in a build: stop"; exit 1; fi
    ls -l apps/*/*.APP tools/vox_own/mod/build/VOXIMBE.MOD ;;
  runtime)
    : "${FW:?set FW=E140, J140, E141 or J141}"
    : "${FW_DAT:?set FW_DAT to your own copy of the Icom file 705$FW.dat}"
    FW=$FW FW_DAT=$FW_DAT BICAT_LINE=prj sh bicat/runtime/build.sh ;;
  patch)
    : "${REL:?set REL=PRJ-YYYYMMDD (the release name)}"
    sh "$0" runtime
    (cd bicat && python3 ../tools/make_image_own.py build/${FW}_bicat --fw "$FW" --dat "$FW_DAT")
    mkdir -p build/patches
    python3 tools/mkpatch_own.py "$REL" --fw "$FW" --dat "$FW_DAT" --image bicat/build/${FW}_bicat/bicat_main.bin --out build/patches
    ls -l build/patches ;;
  *) echo "usage: sh build.sh [apps|runtime|patch]"; exit 1 ;;
esac
