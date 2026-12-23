#!/bin/bash
# BillyBEAST vs Dire Wolf atest on synthetic APRS: 100 frames per SNR, flat and de-emphasised audio, 12 kHz.
# usage: bench_snr.sh [DIREWOLF_ATEST]   -> table on stdout (frames decoded out of 100; BEAST: correct frames vs the
# generator's truth, false decodes in brackets)
H=$(cd "$(dirname "$0")" && pwd); DW=${1:-<scratch>
W=${TMPDIR:-/tmp}/beast_snr; mkdir -p $W
printf "%-8s %5s | %12s | %8s %8s\n" tilt SNR "BEAST ok/false" "DW" "DW -F1"
for tilt in flat deemph; do for snr in 12 9 8 7 6 5 4; do
  f=$W/${tilt}_$snr.wav; [ -f $f ] || python3 $H/gen_noise.py $f $snr --n 100 --tilt $tilt --seed $((snr+7)) >/dev/null
  b=$($H/beast_atest -q -r 0 -t $f.frames $f | awk '/^truth/{printf "%s/%s", $2, $8}')
  d=$($DW $f 2>&1 | awk '/packets decoded/{print $1}')
  d1=$($DW -F 1 $f 2>&1 | awk '/packets decoded/{print $1}')
  printf "%-8s %5s | %12s | %8s %8s\n" $tilt $snr $b $d $d1
done; done
