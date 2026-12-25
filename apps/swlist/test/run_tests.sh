#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# SWLIST.APP host tests: tools/mkswlist.py turns test/sked-test.csv (made-up stations in EiBi's CSV form) into a
# SWLIST.BIN, then t_swl (swl.h, ASan / UBSan) reads it.   sh apps/swlist/test/run_tests.sh   (exit 0 = all pass)
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/swl_test.$$; mkdir -p $T
trap 'rm -rf $T' EXIT
python3 -I ../../../tools/mkswlist.py sked-test.csv $T/SWLIST.BIN --season TST
cc -O1 -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -o $T/t_swl t_swl.c
$T/t_swl $T/SWLIST.BIN | tail -3
