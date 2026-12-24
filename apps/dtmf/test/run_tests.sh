#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# DTMF.APP host tests: t_dtmf (detector, rules, actions, httpmsg, secret; with ASan / UBSan), then httpmsg.h against
# Python's http.server (webhook_server.py) over a real socket.   sh apps/dtmf/test/run_tests.sh   (exit 0 = all pass)
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/dtmf_test.$$; mkdir -p $T
trap 'kill $SRV 2>/dev/null; rm -rf $T' EXIT
cc -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -o $T/t_dtmf t_dtmf.c -lm
$T/t_dtmf | tail -3
cc -O2 -Wall -Wextra -Werror -o $T/t_http_live t_http_live.c
PORT=$((20000 + $$ % 20000))
python3 webhook_server.py $PORT $T/req.log & SRV=$!
i=0; while ! python3 -c "import socket; socket.create_connection(('127.0.0.1', $PORT), 1)" 2>/dev/null; do i=$((i+1)); [ $i -gt 50 ] && exit 1; sleep 0.1; done
r1=$($T/t_http_live $PORT POST /api/webhook/porch_on '{"state":"on"}')
r2=$($T/t_http_live $PORT GET /ping)
r3=$($T/t_http_live $PORT POST /missing)
python3 - "$T/req.log" "$r1" "$r2" "$r3" <<'PY'
import json, sys
rq = [json.loads(l) for l in open(sys.argv[1])]
ok = True
def check(c, what):
    global ok
    print(('ok    ' if c else 'FAIL  ') + what); ok &= bool(c)
check(sys.argv[2] == 'STATUS 200 OK' and sys.argv[3] == 'STATUS 200 OK' and sys.argv[4] == 'STATUS 404 Not Found', f'status lines: {sys.argv[2:]}')
check(len(rq) == 3, f'{len(rq)} requests arrived')
a = rq[0]
check(a['method'] == 'POST' and a['path'] == '/api/webhook/porch_on' and a['version'] == 'HTTP/1.1', 'POST request line')
check(a['body'] == '{"state":"on"}' and a['headers'].get('Content-Type') == 'application/json', 'JSON body + Content-Type')
check(a['headers'].get('Host', '').startswith('127.0.0.1:') and a['headers'].get('Connection') == 'close', 'Host with port, Connection: close')
check(a['headers'].get('User-Agent') == 'B-ICAT-DTMF/1.0', 'User-Agent')
check(rq[1]['method'] == 'GET' and rq[1]['path'] == '/ping' and 'Content-Length' not in rq[1]['headers'], 'GET without a body')
check(rq[2]['headers'].get('Content-Length') == '0' and rq[2]['body'] == '', 'POST without a body: Content-Length 0')
print('http live: ' + ('ALL PASS' if ok else 'FAILED')); sys.exit(0 if ok else 1)
PY
