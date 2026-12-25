#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# FOX.APP host tests: the reading ring, SWEEP bearings, distances, bearing crossings (foxcalc.h).
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/fox_tests.$$; mkdir -p $T
gcc -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-function -o $T/t_foxcalc t_foxcalc.c -lm
gcc -O1 -Wall -o $T/t_msgs t_msgs.c
if $T/t_foxcalc > $T/out 2>&1 && $T/t_msgs >> $T/out 2>&1; then tail -3 $T/out; rm -rf $T; echo "FOX host tests: ALL PASS"; else cat $T/out; rm -rf $T; echo "FOX host tests FAILED"; exit 1; fi
