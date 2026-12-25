#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# WX.APP host tests: t_wx (json_min.h, httpbody.h, wxcore.h, ftpget.h, wwvtxt.h; ASan / UBSan), the stand-in
# servers' self-test (tools/wx_fakeom.py, which the emulator check uses; loopback only), then t_wxnet: wxnet.h's
# http_get / ftp_get over POSIX sockets against those servers.   sh apps/wx/test/run_tests.sh
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/wx_test.$$; mkdir -p $T
trap 'rm -rf $T' EXIT
cc -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -o $T/t_wx t_wx.c
$T/t_wx | tail -3
python3 ../../../tools/wx_fakeom.py --selftest
# every request WX builds passes the fake server's checks (rounded position, members, units)
$T/t_wx --url | python3 -c "import sys; sys.path.insert(0, '../../../tools'); import wx_fakeom as w
bad = [l for l in sys.stdin.read().split() if w.check(l, {'user-agent': 'B-ICAT-WX/1.0', 'connection': 'close'})]
print('wx requests vs wx_fakeom.check:', 'FAIL ' + str(bad) if bad else 'PASS'); sys.exit(1 if bad else 0)"
# the real download code (wxnet.h) over POSIX sockets against the stand-in servers on free loopback ports
cc -O1 -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -o $T/t_wxnet t_wxnet.c
P1=$(python3 -c "import socket; s=socket.socket(); s.bind(('127.0.0.1',0)); print(s.getsockname()[1])")
P2=$(python3 -c "import socket; s=socket.socket(); s.bind(('127.0.0.1',0)); print(s.getsockname()[1])")
python3 ../../../tools/wx_fakeom.py --port $P1 --ftp $P2 --log $T/fake.log > $T/fake.out 2>&1 &
FK=$!; trap 'kill $FK 2>/dev/null; rm -rf $T' EXIT
sleep 1
$T/t_wxnet $P1 $P2
grep -c "^.* FAIL" $T/fake.log && { echo "the fake server refused a request:"; grep FAIL $T/fake.log; exit 1; } || true
