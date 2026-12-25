#!/bin/sh
# NIXIE MAP host tests (SPDX-License-Identifier: MIT): the Sun against the US Naval Observatory (usno_2026.txt, made
# by fetch_usno.py from the USNO API), the projection and locators, every log format, the renderer against a Python
# terminator mask, and the preview picture apps/nixie/preview_map.png. v0.4: the time-zone table NIXTZ.BIN through
# apps/common/tzgps.h (t_tz.c: every zone.tab point, each rule against zoneinfo, cities), the Moon against the USNO
# (t_moon.c, usno_moon_2026.txt), the HAM face preview apps/nixie/preview_ham.png. Needs cc, python3 with PIL.
set -e
cd "$(dirname "$0")"
O=${TMPDIR:-/tmp}/nixie_test.$$; mkdir -p $O; trap 'rm -rf $O' EXIT
CF="-O2 -Wall -Wextra -Wno-unused-function -I.. -I../../../bicat/gfx"
cc $CF t_sun.c -lm -o $O/t_sun && $O/t_sun usno_2026.txt
cc $CF t_geo.c -lm -o $O/t_geo && $O/t_geo
cc $CF t_log.c -lm -o $O/t_log && $O/t_log
python3 -I tz_cityvec.py tz_cities.txt > $O/cities.vec
cc $CF -I../../common t_tz.c -o $O/t_tz && $O/t_tz ../NIXTZ.BIN tz_vectors.txt $O/cities.vec
cc $CF t_moon.c -lm -o $O/t_moon && $O/t_moon usno_moon_2026.txt
python3 ref_mask.py 2026-06-21 12:00 $O/ref_0.bin; python3 ref_mask.py 2026-12-21 18:30 $O/ref_1.bin
python3 ref_mask.py 2026-03-20 06:00 $O/ref_2.bin; python3 ref_mask.py 2026-09-23 23:45 $O/ref_3.bin
cc $CF t_map.c ../nixie_map.c ../../../bicat/gfx/gfx.c -lm -o $O/t_map && $O/t_map ../NIXWORLD.BIC $O
cc $CF map_preview.c ../nixie_map.c ../../../bicat/gfx/gfx.c -lm -o $O/prev && $O/prev ../NIXWORLD.BIC $O/map.raw
cc $CF ham_preview.c ../nixie_ham.c ../nixie_map.c ../nixie_draw.c ../../../bicat/gfx/gfx.c -lm -o $O/hprev && $O/hprev ../NIXWORLD.BIC $O/ham.raw
for p in map ham; do python3 - $O/$p.raw ../preview_$p.png <<'PY'
import sys
from PIL import Image
raw = open(sys.argv[1], 'rb').read(); im = Image.new('RGB', (480, 252)); px = []
for i in range(0, len(raw), 2):
    v = raw[i] | raw[i + 1] << 8; px.append(((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17))
im.putdata(px); im.save(sys.argv[2]); print('preview:', sys.argv[2])
PY
done
echo "nixie MAP host tests: all passed"
