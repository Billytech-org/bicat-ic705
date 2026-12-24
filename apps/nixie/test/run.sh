#!/bin/sh
# NIXIE MAP host tests (SPDX-License-Identifier: MIT): the Sun against the US Naval Observatory (usno_2026.txt, made
# by fetch_usno.py from the USNO API), the projection and locators, every log format, the renderer against a Python
# terminator mask, and the preview picture apps/nixie/preview_map.png. Needs cc, python3 with PIL.
set -e
cd "$(dirname "$0")"
O=${TMPDIR:-/tmp}/nixie_test.$$; mkdir -p $O; trap 'rm -rf $O' EXIT
CF="-O2 -Wall -Wextra -Wno-unused-function -I.. -I../../../bicat/gfx"
cc $CF t_sun.c -lm -o $O/t_sun && $O/t_sun usno_2026.txt
cc $CF t_geo.c -lm -o $O/t_geo && $O/t_geo
cc $CF t_log.c -lm -o $O/t_log && $O/t_log
python3 ref_mask.py 2026-06-21 12:00 $O/ref_0.bin; python3 ref_mask.py 2026-12-21 18:30 $O/ref_1.bin
python3 ref_mask.py 2026-03-20 06:00 $O/ref_2.bin; python3 ref_mask.py 2026-09-23 23:45 $O/ref_3.bin
cc $CF t_map.c ../nixie_map.c ../../../bicat/gfx/gfx.c -lm -o $O/t_map && $O/t_map ../NIXWORLD.BIC $O
cc $CF map_preview.c ../nixie_map.c ../../../bicat/gfx/gfx.c -lm -o $O/prev && $O/prev ../NIXWORLD.BIC $O/map.raw
python3 - $O/map.raw ../preview_map.png <<'PY'
import sys
from PIL import Image
raw = open(sys.argv[1], 'rb').read(); im = Image.new('RGB', (480, 252)); px = []
for i in range(0, len(raw), 2):
    v = raw[i] | raw[i + 1] << 8; px.append(((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17))
im.putdata(px); im.save(sys.argv[2]); print('preview:', sys.argv[2])
PY
echo "nixie MAP host tests: all passed"
