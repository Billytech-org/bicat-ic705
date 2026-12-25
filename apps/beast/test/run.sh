#!/bin/sh
# BillyBEAST host tests: CRC repair, parser golden corpus, (if the WA8LMF CD is here) decoder counts + parser vs Dire Wolf.
cd "$(dirname "$0")" && set -e
gcc -O2 -w -o t_fix t_fix.c -lm && ./t_fix
gcc -O2 -Wall -Wno-unused-function -Wno-misleading-indentation -o beast_decode beast_decode.c
gcc -O2 -Wall -Wno-unused-function -o beast_atest beast_atest.c -lm
gcc -O2 -Wall -Wno-unused-function -Wno-misleading-indentation -o "${TMPDIR:-/tmp}/t_igate" t_igate.c && "${TMPDIR:-/tmp}/t_igate"
gcc -O2 -Wall -Wno-unused-function -Wno-misleading-indentation -o "${TMPDIR:-/tmp}/t_aprsis" t_aprsis.c && "${TMPDIR:-/tmp}/t_aprsis"
gcc -O2 -Wall -o "${TMPDIR:-/tmp}/t_cfgsize" t_cfgsize.c && "${TMPDIR:-/tmp}/t_cfgsize"
gcc -O2 -Wall -Wno-unused-function -o "${TMPDIR:-/tmp}/t_cfgsave" t_cfgsave.c && "${TMPDIR:-/tmp}/t_cfgsave"
python3 t_ui.py | tail -1                                     # the UI restyle kit (beastui.h) vs tools/mkui.py
./beast_decode -d ../BEASTDEV.TXT < corpus_hex.txt > /tmp/beast_corpus.out
if diff -u corpus.expected /tmp/beast_corpus.out; then echo "parser corpus: OK ($(grep -c '^[0-9]' corpus.expected) packets)"; else echo "parser corpus: CHANGED"; exit 1; fi
CD="${BEAST_TNC_CD:-<work>/recordings/tnc_test}"   # the WA8LMF CD (optional)
if [ -f "$CD/12k_Track_2.wav" ]; then
  for t in 1 2; do ./beast_atest -q -r 0 "$CD/12k_Track_$t.wav" | cut -d' ' -f1-3; done
  n=$(./beast_atest -q -r 0 "$CD/12k_Track_2.wav" | cut -d' ' -f1); [ "$n" -ge 995 ] || { echo "decoder regression: track 2 = $n"; exit 1; }
fi
echo "ALL BEAST TESTS OK"
