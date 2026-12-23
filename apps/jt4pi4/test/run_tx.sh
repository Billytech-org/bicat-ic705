#!/bin/sh
# Score the own JT4 / PI4 encoders on the golden TX data (tests/golden/{jt4,pi4}/tx) and compare the TX audio.
#   apps/jt4pi4/test/run_tx.sh [OUT_DIR]
set -e
cd "$(dirname "$0")"
G=${GOLDEN:-tests/golden}
O=${1:-${TMPDIR:-/tmp}/digi4_tx}
mkdir -p "$O"
cc -O2 -Wall -Wno-unused-function -fno-math-errno -ffp-contract=off -o "$O/digi4tx" digi4tx.c
python3 - "$G" > "$O/jt4.in" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1] + '/jt4/tx/tx_expected.json'))
for m in d['messages']: print('M', m['msg'])
for b in d['beacon_text']: print('B %s|%s' % (b['call'], b['loc']))
EOF
echo "W $O/jt4.raw SR6LEG JO81|G|1000" >> "$O/jt4.in"
python3 - "$G" > "$O/pi4.in" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1] + '/pi4/tx/tx_expected.json'))
for m in d['messages']: print('M', m['msg'])
EOF
echo "W $O/pi4.raw OZ7IGY|OZ7IGY|JO55WM|800" >> "$O/pi4.in"
"$O/digi4tx" jt4 < "$O/jt4.in" > "$O/jt4_tx.json"
"$O/digi4tx" pi4 < "$O/pi4.in" > "$O/pi4_tx.json"
python3 "$G/check.py" jt4 --tx "$O/jt4_tx.json"
python3 "$G/check.py" pi4 --tx "$O/pi4_tx.json"
cc -O2 -Wall -Wno-unused-function -o "$O/t_pack_any" t_pack_any.c && "$O/t_pack_any" | tail -1
python3 - "$G" "$O" <<'EOF'
import sys, wave, struct
g, o = sys.argv[1], sys.argv[2]
for wav, raw in (('jt4/tx/SR6LEG_JO81_G_1000hz.wav', 'jt4.raw'), ('pi4/tx/OZ7IGY_minute.wav', 'pi4.raw')):
    w = wave.open(g + '/' + wav); a = struct.unpack('<%dh' % w.getnframes(), w.readframes(w.getnframes()))
    b = open(o + '/' + raw, 'rb').read(); b = struct.unpack('<%dh' % (len(b) // 2), b)
    m = max(abs(x - y) for x, y in zip(a, b))
    print('%-34s samples %d / %d, max difference %d LSB' % (wav, len(b), len(a), m), 'OK' if len(a) == len(b) and m <= 4 else 'DIFFERS')
EOF
