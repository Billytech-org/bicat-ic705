#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# CONTEST.APP host tests: t_contest (ctlog.h + cabrillo.h + kvstr.h on an in-memory card, ASan / UBSan), then the
# exported Cabrillo and ADIF files through the second reader cab_check.py.   sh apps/contest/test/run_tests.sh
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/contest_test.$$; mkdir -p $T/LOGS
trap 'rm -rf $T' EXIT
cc -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -o $T/t_contest t_contest.c
$T/t_contest $T/LOGS | tail -3
python3 cab_check.py $T/LOGS
