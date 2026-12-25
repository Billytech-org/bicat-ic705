#!/bin/sh
# Score the own WSPR receiver and encoder on the golden data (tests/golden/wspr; WAVs only in the main checkout).
#   apps/wspr/test/run_golden.sh [OUT_DIR]
set -e
cd "$(dirname "$0")"
G=${GOLDEN:-tests/golden}
O=${1:-${TMPDIR:-/tmp}/wspr_golden}
mkdir -p "$O"
CF="-O2 -Wall -Wno-unused-function -fno-math-errno -ffp-contract=off"
cc $CF -o "$O/t_marschat" t_marschat.c -lm && "$O/t_marschat"   # MarsChat (marschat.h) and the receiver hook
cc $CF -o "$O/wsprhost" wsprhost.c
cc $CF -o "$O/wsprtx" wsprtx.c
FILES=$(python3 -c "import json;print(' '.join(e['file'] for e in json.load(open('$G/wspr/expected.json'))['files']))")
"$O/wsprhost" "$G/wspr" $FILES > "$O/wspr_rx.json"
python3 -c "import json;[print(m['msg']) for m in json.load(open('$G/wspr/tx/tx_expected.json'))['messages']]" | "$O/wsprtx" > "$O/wspr_tx.json"
python3 "$G/check.py" wspr "$O/wspr_rx.json" || true
python3 "$G/check.py" wspr --tx "$O/wspr_tx.json"
