#!/bin/sh
# Host builds: cwbench (all engines present) and libcwfront.so (NN training features).
set -e
cd "$(dirname "$0")/.."
ENG=""; SRC="cwl_front.c"
for e in mf fit skim bayes nn cwdx; do
  [ -f eng_$e.c ] && { ENG="$ENG -DENG_$(echo $e | tr a-z A-Z)"; SRC="$SRC eng_$e.c"; }
done
[ -f eng_skim.c ] && SRC="$SRC skim/cwdec.c"
CF="-O2 -fno-math-errno -Wall -Wno-unused-function -DCWD_MAXCH=1 -DCWD_MAXVIT=1 -DCWL_TUNE"
gcc $CF $ENG -o host/cwbench host/cwbench.c $SRC -lm
[ -f eng_nn.c ] && gcc $CF -shared -fPIC -DCWL_NNFEAT_EXPORT -o host/libcwfront.so cwl_front.c eng_nn.c -lm || true
echo "cwbench:$ENG"
