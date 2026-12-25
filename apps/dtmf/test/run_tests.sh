#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# DTMF.APP host tests: t_dtmf (detector, rules, actions, httpmsg, secret; with ASan / UBSan), then httpmsg.h against
# Python's http.server (webhook_server.py) over a real socket. v1.1: t_mqtt (mqtt311.h byte by byte, the session against
# a scripted broker, the mqtt= lines) and mqtt311.h against fake_broker.py (every byte checked against MQTT 3.1.1).
#   sh apps/dtmf/test/run_tests.sh   (exit 0 = all pass)
set -e
cd "$(dirname "$0")"
T=${TMPDIR:-/tmp}/dtmf_test.$$; mkdir -p $T
trap 'kill $SRV $BRK 2>/dev/null || true; rm -rf $T' EXIT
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
# ---- MQTT 3.1.1 (v1.1)
cc -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -o $T/t_mqtt t_mqtt.c -lm
$T/t_mqtt | tail -3
cc -O2 -Wall -Wextra -Werror -o $T/t_mqtt_live t_mqtt_live.c
broker() {   # options; waits until it listens
  BP=$((PORT + 1 + ${2:-0})); python3 fake_broker.py $BP $T/mqtt.log $1 > $T/broker.out 2>&1 & BRK=$!
  i=0; while ! grep -q listening $T/broker.out 2>/dev/null; do i=$((i+1)); [ $i -gt 50 ] && exit 1; sleep 0.1; done
}
broker ""
m1=$($T/t_mqtt_live $BP home/porch/set OFF 0 radio s3cret)
m2=$($T/t_mqtt_live $BP home/porch/set '{"on":true}' 1 radio)
m3=$($T/t_mqtt_live $BP status/ping '' 0)
i=0; while [ $(wc -l < $T/mqtt.log) -lt 3 ] && [ $i -lt 50 ]; do i=$((i+1)); sleep 0.1; done   # the broker logs after the close
kill $BRK; wait $BRK 2>/dev/null || true
broker "--connack 5 --once" 1; m4=$($T/t_mqtt_live $BP home/x ON 0 radio wrong); wait $BRK 2>/dev/null || true   # --once: logged, then it ends
broker "--no-pingresp --once" 2; m5=$($T/t_mqtt_live $BP home/x ON 0); wait $BRK 2>/dev/null || true
# the broker's own checks catch broken bytes (a negative control: a hand-made bad client)
broker "--once" 3; python3 - $BP <<'PY'
import socket, sys
s = socket.create_connection(('127.0.0.1', int(sys.argv[1])))
# CONNECT: flags 0x11 (fixed header flags must be 0), level 3, reserved bit 0 set, password without user, id with '-'
body = b'\x00\x04MQTT\x03\x43\x00\x3c' + b'\x00\x05AB-CD' + b'\x00\x02pw'
s.sendall(bytes([0x11, len(body)]) + body); s.recv(4)
pub = b'\x00\x06home/#' + b'X'
s.sendall(bytes([0x38, len(pub)]) + pub)                      # DUP on QoS 0, wildcard topic
s.sendall(b'\xc1\x00'); s.recv(2); s.sendall(b'\xe0\x01\x00'); s.close()   # PINGREQ flags 1, DISCONNECT with a byte
PY
wait $BRK 2>/dev/null || true
python3 - $T/mqtt.log <<'PY'
import json, sys
bad = [json.loads(l) for l in open(sys.argv[1])][-1]['errors']
want = ['must be 0x10', 'protocol level 3', 'reserved connect flag', 'password flag without', 'DUP set', 'wildcard', 'PINGREQ 0xc1', 'DISCONNECT 0xe0 with 1']
miss = [w for w in want if not any(w in e for e in bad)]
print(('ok    ' if not miss else 'FAIL  ') + f'the fake broker catches broken bytes ({len(bad)} errors; missed {miss})'); sys.exit(1 if miss else 0)
PY
python3 - "$T/mqtt.log" "$m1" "$m2" "$m3" "$m4" "$m5" <<'PY'
import json, sys
L = [json.loads(l) for l in open(sys.argv[1])]
r = sys.argv[2:]
ok = True
def check(c, what):
    global ok
    print(('ok    ' if c else 'FAIL  ') + what); ok &= bool(c)
check(r[:3] == ['RESULT 0 0'] * 3, f'three publishes accepted: {r[:3]}')
check(r[3] == 'RESULT -11 5' and r[4] == 'RESULT -13 0', f'CONNACK 5 refused, no PINGRESP times out: {r[3:]}')
L = L[:5]
check(len(L) == 5, f'{len(L)} connections logged')
check(all(not c['errors'] for c in L), 'no byte against MQTT 3.1.1: ' + '; '.join(e for c in L for e in c['errors']))
check(all(not c['warnings'] for c in L), 'client id in the set every server takes: ' + '; '.join(w for c in L for w in c['warnings']))
a, b, c, d, e = L
check(a['connect'] == {'level': 4, 'flags': 0xc2, 'keepalive': 60, 'user_flag': 1, 'password_flag': 1, 'will': 0, 'clean': 1,
                       'client_id': 'BICATDTMFN0TEST', 'user': 'radio', 'password': 's3cret'}, f'CONNECT fields: {a["connect"]}')
check(a['packets'] == [1, 3, 12, 14] and a.get('disconnect') and a.get('eof'), 'CONNECT, PUBLISH, PINGREQ, DISCONNECT, then the client closes')
check(a['publish'] == [{'dup': 0, 'qos': 0, 'retain': 0, 'topic': 'home/porch/set', 'payload': 'OFF'}], f'PUBLISH: {a["publish"]}')
check(b['connect']['flags'] == 0x82 and 'password' not in b['connect'], 'user without a password: flags 0x82')
check(b['publish'][0]['retain'] == 1 and b['publish'][0]['payload'] == '{"on":true}', 'retain=1, JSON payload')
check(c['connect']['flags'] == 0x02 and c['publish'][0]['payload'] == '', 'no user: flags 0x02; an empty payload')
check(d.get('refused') == 5 and d['packets'] == [1] and not d['publish'], 'refused: nothing published after CONNACK 5')
check(e['packets'][:3] == [1, 3, 12] and not e.get('disconnect'), 'no PINGRESP: the client gives up (no DISCONNECT)')
print('mqtt live: ' + ('ALL PASS' if ok else 'FAILED')); sys.exit(0 if ok else 1)
PY
