#!/bin/sh
# ACARS golden test: build the host decoder, decode the public-domain recording, generate the golden sets (fixed seeds,
# made-up messages: mkacars.py) and score them. Output folder: $1 (default /tmp/acars_golden); WAVs are not kept in git.
#   apps/acars/test/run_golden.sh [OUT] [--quick]
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
set -e
cd "$(dirname "$0")"
OUT=${1:-/tmp/acars_golden}; N=200; [ "$2" = "--quick" ] && N=40
mkdir -p "$OUT"
gcc -O2 -Wall -Wextra -o "$OUT/achost" achost.c
ffmpeg -hide_banner -loglevel error -y -i data/Acars_sample.ogg -ac 1 -ar 24000 -c:a pcm_s16le "$OUT/commons.wav"
"$OUT/achost" "$OUT/commons.wav" | grep -q '^MSG .* B-18722 ! B9 2 0 |L05ACI5118/KLAX.TI2/024KLAXA91A1|$' \
  && echo "public-domain recording: decoded, BCS good" || { echo "public-domain recording: NOT decoded"; exit 1; }
[ -f "$OUT/sweep/ebn0_14.wav" ] || python3 mkacars.py sweep "$OUT/sweep" --frames $N --seed 1 >/dev/null
[ -f "$OUT/off/tilt_04.wav" ] || python3 mkacars.py offsets "$OUT/off" --frames $((N / 2)) --seed 2
[ -f "$OUT/noise600.wav" ] || python3 mkacars.py noise "$OUT/noise600.wav" --sec 600 --seed 3
python3 score.py "$OUT/achost" "$OUT"/sweep/ebn0_*.wav "$OUT"/sweep/tilt3_*.wav "$OUT"/off/*.wav "$OUT/noise600.wav" 2>"$OUT/false.txt" | tee "$OUT/score.txt"
F=$(grep -c FALSE "$OUT/false.txt" || true)
echo "false decodes: $F"; [ "$F" = 0 ]
