#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# SCOPE3D host tests: t_s3d.c (FFT, projection, floating horizon, labels, the decode path on the FT8 test WAV), then
# every rendered frame against its golden PNG (test/golden; --update writes them anew after a deliberate change).
#   apps/scope3d/test/run.sh [--update] [WAV]
set -e
cd "$(dirname "$0")"
UPD=0; [ "$1" = "--update" ] && { UPD=1; shift; }
WAV=${1:-<work>/emufarm/stim/public/ft8_n0.wav}
mkdir -p build/out
gcc -O2 -fno-math-errno -Wall -Wno-unused-function -I. -I../../common -I../../../bicat/gfx -o build/t_s3d t_s3d.c ../../../bicat/gfx/gfx.c -lm
./build/t_s3d "$WAV" build/out
python3 golden.py build/out golden $UPD
