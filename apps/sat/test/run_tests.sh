#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# SAT.APP host tests: double math, SGP4 / SDP4 against Vallado et al. 2006's 666 published states, look angles and
# passes against skyfield (data/*.csv, gen_look_ref.py), the card file readers.
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/sat_tests.$$; mkdir -p $T
CF="-O2 -Wall -Wno-unused-function -ffp-contract=off"
run() { n=$1; k=$2; shift 2; if "$@" > $T/out 2>&1; then tail -$k $T/out; else cat $T/out; echo "$n FAILED"; rm -rf $T; exit 1; fi; }
gcc $CF -o $T/t_dmath t_dmath.c -lm && run t_dmath 1 $T/t_dmath
gcc $CF -o $T/t_sgp4 t_sgp4.c -lm && run t_sgp4 2 $T/t_sgp4 data a
gcc $CF -o $T/t_look t_look.c -lm && run t_look 3 $T/t_look data
gcc -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-function -o $T/t_satfile t_satfile.c -lm && run t_satfile 2 $T/t_satfile
gcc -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-function -o $T/t_wrap t_wrap.c && run t_wrap 1 $T/t_wrap
rm -rf $T
echo "SAT host tests: ALL PASS"
