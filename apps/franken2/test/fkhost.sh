#!/bin/sh
# Build and run fkhost.c: FRANKEN2 on the PC against a fake B-ICAT (see the file's head).  sh fkhost.sh [WORKDIR]
# The card files the app reads are made here from the repo's own tools: FRNKCC.BIN (tools/mkfrankcc.py), NXDNID.BIN
# (tools/mkdmrid.py over the synthetic nxdn_fixture.csv: N0 / DL0 / G0 calls in forms no licensing office issues),
# and the reference answers of mkfrankcc.py for the C country lookup (cc_expect.txt).
set -e
HERE=$(cd "$(dirname "$0")" && pwd); W=${1:-/tmp/fkhost}; mkdir -p "$W"
T=$HERE/../../../tools
python3 "$T/mkfrankcc.py" "$W/FRNKCC.BIN" > /dev/null
python3 "$T/mkdmrid.py" "$HERE/nxdn_fixture.csv" "$W/NXDNID.BIN" > /dev/null
python3 - "$T" "$W/cc_expect.txt" <<'PY'
import random, string, sys
sys.path.insert(0, sys.argv[1]); import mkfrankcc as M
calls = ['N0CALL', 'DL0CALL', 'EA8/DL0CALL', 'N0CALL/4', 'DL/N0CALL', 'N0CALL/VE3', 'G0CALL', 'G/N0CALL', 'K0CALL',
         'VE3CALL', 'VK2CALL', '3DA0CALL', '3DN0CALL', '3D20XX', 'SSA0XX', 'SSN0XX', 'KP4CALL', 'VP9CALL', 'PJ2CALL', 'N0CALL/MM',
         'N0CALL/AM', 'N0CALL/P', 'N0CALL/QRP', '2E0CALL', '4U1CALL', 'BX0CALL', 'HV0CALL', 'E40CALL', 'N0CALL-ND', 'N0CALL M',
         'n0call', '1234567', '', '/', 'Q0CALL', 'DL0NXDN', 'G0NXDN']
random.seed(20261224)
for i in range(3000):
    calls.append(''.join(random.choice(string.ascii_uppercase + string.digits + '/ -') for _ in range(random.randint(1, 11))))
with open(sys.argv[2], 'w') as f:
    for c in calls: f.write(f'C\t{c}\t{M.of_call(c) or "-"}\n')
    for i in [0, 1, 99999, 100000, 202000, 311234, 999999, 1000000, 1999999, 2020001, 3112345, 3150793, 2626001, 4140001,
              4130001, 9999999, 10000000, 16776415] + random.sample(range(0, 1 << 24), 3000):
        f.write(f'I\t{i}\t{M.of_id(i) or "-"}\n')
PY
gcc -O1 -w -DBICAT_OWN_API '-D_Static_assert(a,b)=' -I"$HERE/../../common" -I"$HERE/../../../bicat/sdk" -I"$HERE/../../../bicat/gfx" \
    -o "$W/fkhost" "$HERE/fkhost.c" -lm
"$W/fkhost" "$W"
