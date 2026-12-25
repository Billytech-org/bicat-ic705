#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# CWDX core host tests: spot finder cases, the call assistant (cwcall.h, scp.h, pileup.h and their score on
# callset.py's call set, call_score.py), the noise-character check of CWDX and B-BIT 2's CW receiver (cw_cer.py,
# 2026-12-23; needs numpy), then the golden scorecard (tests/golden/cwdx, check.py) when the golden WAVs are on disk
# (they stay out of git: GOLDEN=<dir with inputs/> or the main checkout's tests/golden/cwdx).
# Last line: the result (tools/mkrelease.sh prints it).
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/cwdx_test.$$; mkdir -p $T
gcc -O2 -fno-math-errno -Wall -Wno-unused-function -o $T/t_spot t_spot.c && $T/t_spot
# the call assistant, the call list and the pile-up tracker (2026-12-25, docs/research/CWKEY_PRO_COMPARISON.md)
C=../../common/test; CF="-O1 -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined"
gcc $CF -I../../common -o $T/t_cwcall $C/t_cwcall.c && $T/t_cwcall
gcc $CF -o $T/t_scp $C/t_scp.c && $T/t_scp $T | tail -1
gcc $CF -o $T/t_pileup $C/t_pileup.c && $T/t_pileup
gcc $CF -o $T/t_cwmacro $C/t_cwmacro.c && $T/t_cwmacro      # macros + contest Enter flow for cw_send (runtime RD)
python3 call_score.py --check > $T/call.txt || { cat $T/call.txt; exit 1; }
grep -E "^(pile-up tracker|printed +all|CQ spots +all|CQ sure\+list all|sure\+list +all|call_score: (PASS|FAIL))" $T/call.txt
python3 cw_cer.py --check > $T/cer.txt || { cat $T/cer.txt; exit 1; }
tail -1 $T/cer.txt
gcc -O2 -fno-math-errno -Wall -Wno-unused-function -o $T/t_golden t_golden.c
R=$(cd ../../.. && pwd)
G=${GOLDEN:-$R/tests/golden/cwdx}
if [ -f $G/inputs/snr_m09.wav ]; then
  (cd $G && $T/t_golden $T/cand.json inputs/*.wav)
  python3 $R/tests/golden/check.py cwdx $T/cand.json | tail -22
else echo "golden WAVs not found (GOLDEN=...): scorecard skipped"; fi
rm -rf $T
