#!/bin/sh
# Run the receiver host test over every golden entry (parallel), then score with check.py.
#   sh run_rx.sh OUTDIR [filter-regex]
set -e
HERE=$(cd "$(dirname "$0")" && pwd); OUT=${1:-/tmp/franken_rx}; FILT=${2:-.}
G=<work>/usb-debug-monitor/tests/golden
mkdir -p "$OUT"
gcc -O2 -w -o "$OUT/dv_host" "$HERE/dv_host.c" -lm
python3 -c "
import json,sys,re
G=json.load(open('$G/franken/expected.json'))
for e in G['files']:
    if re.search(sys.argv[1], e['id']): print(e['id'], '$G/franken/'+e['file'])
" "$FILT" > "$OUT/list.txt"
rm -f "$OUT"/part_*.jsonl
split -n l/12 -d "$OUT/list.txt" "$OUT/chunk_"
for c in "$OUT"/chunk_*; do (xargs "$OUT/dv_host" < "$c" > "$OUT/part_$(basename $c).jsonl") & done; wait
cat "$OUT"/part_*.jsonl > "$OUT/cand.jsonl"; rm -f "$OUT"/chunk_* "$OUT"/part_*
