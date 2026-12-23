#!/bin/sh
# Bit-compatibility of the transmitter: the nine modes of SSTV 0.4 (sstv_rx.h index 0-8) must send exactly the same
# samples as before sstv24 for a 320 x 256 picture. Builds compat_dump.c twice, against SSTV 0.4's sstv_tx.h / sstv_rx.h
# (git, commit BASE) and against the current ones, and compares the raw outputs byte for byte.
#   compat.sh [BASE]   (default bf30d94, main before sstv24)
set -e
cd "$(dirname "$0")"
BASE=${1:-bf30d94}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/old"
git show "$BASE:apps/common/sstv_tx.h" > "$T/old/sstv_tx.h"; git show "$BASE:apps/common/sstv_rx.h" > "$T/old/sstv_rx.h"
gcc -O2 -I"$T/old" -o "$T/dump_old" compat_dump.c -lm
gcc -O2 -I../../common -o "$T/dump_new" compat_dump.c -lm
fail=0
for m in 0 1 2 3 4 5 6 7 8; do
    "$T/dump_old" $m "$T/a.raw"; "$T/dump_new" $m "$T/b.raw"
    if cmp -s "$T/a.raw" "$T/b.raw"; then echo "mode $m: identical ($(wc -c < "$T/a.raw") bytes, sha256 $(sha256sum < "$T/a.raw" | cut -c1-16))"
    else echo "mode $m: DIFFERENT"; fail=1; fi
done
exit $fail
