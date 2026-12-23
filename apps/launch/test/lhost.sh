#!/bin/sh
# Build and run lhost.c: LAUNCH on the PC against a fake B-ICAT (see the file's head).  sh lhost.sh [WORKDIR]
set -e
HERE=$(cd "$(dirname "$0")" && pwd); W=${1:-/tmp/lhost}; mkdir -p "$W"
gcc -O1 -Wall -Wno-unused-function -Wno-misleading-indentation -DBICAT_OWN_API '-D_Static_assert(a,b)=' -I"$HERE/../../common" -I"$HERE/../../../bicat/sdk" -I"$HERE/../../../bicat/gfx" \
    -o "$W/lhost" "$HERE/lhost.c"
"$W/lhost"
