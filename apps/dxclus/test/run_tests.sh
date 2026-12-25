#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# DXCLUS.APP host tests: t_dxspot (dxspot.h, ASan / UBSan; reads test/session.txt), t_propest (propest.h, the PROP
# page's estimate), then dx_server.py's self-test
# (the fake N0 cluster node the emulator check uses).   sh apps/dxclus/test/run_tests.sh   (exit 0 = all pass)
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/dxclus_test.$$; mkdir -p $T
trap 'rm -rf $T' EXIT
cc -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -o $T/t_dxspot t_dxspot.c
$T/t_dxspot | tail -3
cc -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -o $T/t_propest t_propest.c -lm
$T/t_propest | tail -1
python3 dx_server.py --selftest
