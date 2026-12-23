#!/bin/bash
# BillyBEAST region pack (proposal docs/BILLYBEAST_PROPOSAL.md) as BMAP v3, into <work>/carddata/<ID>/ with
# PACK.TXT + SHA256SUMS. Zooms: state "Detail" by default (TOPO + SAT z7-14, RELIEF + HEIGHT z7-13, ELEV z13 = ~65 m);
# override with ZT ZS ZR ZH (ranges) and ZE (one zoom), e.g. the US base:
#   ZT=3-11 ZS=3-12 ZR=3-10 ZH=3-10 ZE=10 build_state.sh US 24.0,-125.5,49.5,-66.5
#   build_state.sh ID S,W,N,E [ID S,W,N,E ...]        e.g. build_state.sh AL 30.14,-88.47,35.01,-84.89
# Card names (flat, until the MAPS\ folders): copy as <ID>TOPO.MAP ... <ID>ELEV.MAP next to BEAST.APP.
# Resumable: the tile cache (<work>/recordings/map_tiles) keeps every download; rerun to continue.
# USGS layers one after another at 8 tiles/s (their polite default); AWS terrain (HEIGHT, ELEV) alongside at 20/s.
set -u
T=$(cd "$(dirname "$0")" && pwd); C=<work>/recordings/map_tiles; D=<work>/carddata
ZT=${ZT:-7-14}; ZS=${ZS:-7-14}; ZR=${ZR:-7-13}; ZH=${ZH:-7-13}; ZE=${ZE:-13}
while [ $# -ge 2 ]; do
  ID=$1; B=$2; shift 2; O=$D/$ID; mkdir -p $O; echo "== $ID $B  $(date)"
  ( python3 $T/mkmaps.py --layer height --bbox $B --zoom $ZH --out $O/HEIGHT.MAP --cache $C
    python3 $T/mkelev.py --bbox $B --zoom $ZE --out $O/ELEV.MAP --cache $C --rate 20 ) > $O/build_aws.log 2>&1 &
  for L in topo sat relief; do
    Z=$ZT; [ $L = sat ] && Z=$ZS; [ $L = relief ] && Z=$ZR
    python3 $T/mkmaps.py --layer $L --bbox $B --zoom $Z --out $O/$(echo $L | tr a-z A-Z).MAP --cache $C 2>&1 | grep -v downloaded
  done
  wait; tail -2 $O/build_aws.log
  { echo "# BillyBEAST map pack $ID  built $(date +%Y-%m-%d)  bbox S,W,N,E $B  format BMAP v3"
    echo "# TOPO / SAT / RELIEF: USGS The National Map (public domain). HEIGHT / ELEV: AWS Terrain Tiles (Mapzen, USGS, SRTM and others)."
    echo "# file  bytes  layer  zooms"
    for f in TOPO SAT RELIEF HEIGHT; do [ -f $O/$f.MAP ] && python3 - $O/$f.MAP <<'PY'
import os, struct, sys
p = sys.argv[1]; h = open(p, 'rb').read(64); print(f'{os.path.basename(p)}  {os.path.getsize(p)}  {h[12:28].rstrip(bytes(1)).decode()}  {h[8]}-{h[9]}')
PY
    done; [ -f $O/ELEV.MAP ] && echo "ELEV.MAP  $(stat -c %s $O/ELEV.MAP)  ELEV  $ZE"; } > $O/PACK.TXT
  (cd $O && sha256sum *.MAP $(ls RPT.TXT 2>/dev/null) > SHA256SUMS)   # RPT.TXT: repeaters, if put there (mkrpt.py)
  cat $O/PACK.TXT; echo "== $ID done $(date)"
done
