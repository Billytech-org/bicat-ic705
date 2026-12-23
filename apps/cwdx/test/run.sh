#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# CWDX core host tests: spot finder cases, then the golden scorecard (tests/golden/cwdx, check.py) when the golden
# WAVs are on disk (they stay out of git: GOLDEN=<dir with inputs/> or the main checkout's tests/golden/cwdx).
# Last line: the result (tools/mkrelease.sh prints it).
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/cwdx_test.$$; mkdir -p $T
gcc -O2 -fno-math-errno -Wall -Wno-unused-function -o $T/t_spot t_spot.c && $T/t_spot
gcc -O2 -fno-math-errno -Wall -Wno-unused-function -o $T/t_golden t_golden.c
R=$(cd ../../.. && pwd)
G=${GOLDEN:-$R/tests/golden/cwdx}
if [ -f $G/inputs/snr_m09.wav ]; then
  (cd $G && $T/t_golden $T/cand.json inputs/*.wav)
  python3 $R/tests/golden/check.py cwdx $T/cand.json | tail -22
else echo "golden WAVs not found (GOLDEN=...): scorecard skipped"; fi
rm -rf $T
