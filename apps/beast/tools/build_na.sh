#!/bin/bash
# BillyBEAST North America tier 1: TOPO / SAT / RELIEF (USGS, US only) and HEIGHT (worldwide) at zoom 3-9, ELEV at z10.
# Output <work>/maps_na/, tile cache <work>/recordings/map_tiles (resumable: rerun to continue).
T=$(cd "$(dirname "$0")" && pwd); O=<work>/maps_na; C=<work>/recordings/map_tiles
Z=${1:-3-9}
( python3 $T/mkmaps.py --layer height --region na --zoom $Z --out $O/HEIGHT.MAP --cache $C
  python3 $T/mkelev.py --bbox 14,-170,72,-50 --zoom 10 --out $O/ELEV.MAP --cache $C --rate 20 ) &
for L in topo relief sat; do
  python3 $T/mkmaps.py --layer $L --region na --zoom $Z --out $O/$(echo $L | tr a-z A-Z).MAP --cache $C
done
wait
ls -la $O; echo "NA tier 1 done $(date)"
