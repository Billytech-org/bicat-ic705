#!/bin/sh
# Score the own JT4 / PI4 receiver on the golden data (tests/golden/{jt4,pi4}; WAVs only in the main checkout).
#   apps/jt4pi4/test/run_rx.sh [OUT_DIR] [BITS] [HEAP_BYTES]
set -e
cd "$(dirname "$0")"
G=${GOLDEN:-tests/golden}
O=${1:-${TMPDIR:-/tmp}/digi4_rx}
mkdir -p "$O"
cc -O2 -Wall -Wno-unused-function -fno-math-errno -ffp-contract=off -o "$O/digi4rx" digi4rx.c
for m in jt4 pi4; do
  python3 -c "import json;[print(e['file'], e.get('sub', 0)) for e in json.load(open('$G/$m/expected.json'))['files']]" |
    "$O/digi4rx" $m "$G/$m" ${2:-4} ${3:-253952} > "$O/${m}_rx.json"
  python3 "$G/check.py" $m "$O/${m}_rx.json" || true
done
