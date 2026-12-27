#!/bin/sh
# Host tests of the JT65 / JT9 apps' own code (apps/common/rs63.h, jt65_msg.h, jt65_rx.h):
#   1. t_jt65msg: packing, RS(63,12), interleaver, Gray code, JT9 symbols against vectors.txt (derive.py); RS decoder
#   2. decode-rate sweeps with the own modulator in white noise (dB in 2500 Hz), noise-only and strong-signal false-decode runs
#   3. (if the Debian wsjtx programs are installed) interop.py: own TX -> WSJT-X jt9, WSJT-X jt65sim -> own RX
#   apps/jt65/test/run.sh [OUT_DIR] [N per point]     (QUICK=1: fewer points)
set -e
cd "$(dirname "$0")"
O=${1:-${TMPDIR:-/tmp}/jt65_test}; N=${2:-40}
mkdir -p "$O"
cc -O2 -Wall -Wno-unused-function -o "$O/t_jt65msg" t_jt65msg.c
"$O/t_jt65msg"
cc -O2 -Wall -Wno-unused-function -fno-math-errno -o "$O/jt65sim_rx" jt65sim_rx.c -lm
if [ -n "$QUICK" ]; then
  "$O/jt65sim_rx" sweep jt65 0 -24 -22 2 10 | tee "$O/sweep_quick.json"
  "$O/jt65sim_rx" sweep jt9 0 -25 -23 2 10 | tee -a "$O/sweep_quick.json"
  python3 -c "
import json,sys
for l in open('$O/sweep_quick.json'):
    d=json.loads(l)
    for p in d['points']:
        if p['snr'] >= -23 and p['ok'] < p['n'] * 0.9: sys.exit('weak: %s %s' % (d['mode'], p))
        if p['false']: sys.exit('false decode: %s %s' % (d['mode'], p))
print('sweeps: ok')"
else
  for m in "jt65 0" "jt65 1" "jt65 2"; do "$O/jt65sim_rx" sweep $m -27 -22 1 $N; done | tee "$O/sweep_jt65.json"
  for m in "jt9 0" "jt9 1"; do "$O/jt65sim_rx" sweep $m -29 -24 1 $N; done | tee "$O/sweep_jt9.json"
fi
# strong signals (alone, beside weak ones, with a carrier inside the tones): nothing false, nothing missed (4 jobs)
S=${STRONG:-10}
printf '%s\n' "0 -5 1 $S 1" "0 -5 1 $S 2" "0 -5 1 $S 5" "0 -12 1 $S 1" "0 -12 1 $S 2" "0 -18 1 $S 1" "0 5 1 $S 7" "0 -5 3 $S 4 -18" \
  "0 0 3 $S 8 -20" "0 -18 4 $S 5" "1 -5 1 $S 3" "2 -5 1 $S 3" "0 -15 1 $S 9 -15 -10" | xargs -P4 -I{} sh -c '"$0" multi jt65 {} | tail -1' "$O/jt65sim_rx" | tee "$O/strong.json"
python3 -c "
import json,sys
L=[json.loads(l) for l in open('$O/strong.json')]; bad=[d for d in L if d['false'] or ('carrier' not in d and (d['ok'] < d['minutes'] or d['ok_weak'] < d['of_weak']))]
if len(L) != 13 or bad: sys.exit('strong signals: %d of 13 runs, bad: %s' % (len(L), bad))
print('strong signals: ok')"
"$O/jt65sim_rx" noise jt65 0 ${NOISE:-30} | tail -1
"$O/jt65sim_rx" noise jt9 0 ${NOISE:-30} | tail -1
if command -v jt9 >/dev/null && command -v jt65sim >/dev/null && command -v ffmpeg >/dev/null; then
  SNRS="${SNRS:--24 -22}" NFILES=${NFILES:-5} python3 interop.py "$O"
else
  echo "interop: skipped (no wsjtx programs)"
fi
