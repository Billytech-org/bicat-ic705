#!/bin/sh
# Build and run fkhost.c: FRANKEN2 on the PC against a fake B-ICAT (see the file's head).  sh fkhost.sh [WORKDIR]
set -e
HERE=$(cd "$(dirname "$0")" && pwd); W=${1:-/tmp/fkhost}; mkdir -p "$W"
gcc -O1 -w -DBICAT_OWN_API '-D_Static_assert(a,b)=' -I"$HERE/../../common" -I"$HERE/../../../bicat/sdk" -I"$HERE/../../../bicat/gfx" \
    -o "$W/fkhost" "$HERE/fkhost.c" -lm
"$W/fkhost" "$W"
