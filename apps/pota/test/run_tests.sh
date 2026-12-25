#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# POTA.APP host tests: t_pota (potalog.h + adifrd.h on an in-memory card, ASan / UBSan), then the exported files
# through the second reader adif_check.py.   sh apps/pota/test/run_tests.sh   (exit 0 = all pass)
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/pota_test.$$; mkdir -p $T/LOGS/sota
trap 'rm -rf $T' EXIT
cc -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -o $T/t_pota t_pota.c
$T/t_pota $T/LOGS | tail -4
python3 adif_check.py $T/LOGS
python3 adif_check.py $T/LOGS/sota
