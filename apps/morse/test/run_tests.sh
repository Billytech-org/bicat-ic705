#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# MORSE.APP host tests: Koch order, Farnsworth timing, sidetone, lessons, copy score (morsetrain.h).
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/morse_tests.$$; mkdir -p $T
gcc -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-function -I../../common -o $T/t_morse t_morse.c -lm
gcc -O1 -Wall -o $T/t_msgs t_msgs.c
if $T/t_morse > $T/out 2>&1 && $T/t_msgs >> $T/out 2>&1; then tail -3 $T/out; rm -rf $T; echo "MORSE host tests: ALL PASS"; else cat $T/out; rm -rf $T; echo "MORSE host tests FAILED"; exit 1; fi
