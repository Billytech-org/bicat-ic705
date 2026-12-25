#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# SCOUT.APP host tests: SCOUT.TXT lines, the hop schedule, FT8 senders and locators, distances (scout.h).
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/scout_tests.$$; mkdir -p $T
gcc -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-function -o $T/t_scout t_scout.c -lm
if $T/t_scout > $T/out 2>&1; then tail -2 $T/out; rm -rf $T; echo "SCOUT host tests: ALL PASS"; else cat $T/out; rm -rf $T; echo "SCOUT host tests FAILED"; exit 1; fi
