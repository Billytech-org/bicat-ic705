#!/bin/bash
# BillyBEAST-NAV card files: OpenStreetMap state extracts -> ROUTE.NAV (car); + TIGER address ranges -> SEARCH.NAV; Piper -> VOICE.PAK.
#   apps/beast/nav/build_nav.sh [OUTDIR] [state ...]        default: <work>/osm, alabama mississippi tennessee georgia
# Copy OUTDIR/ROUTE.NAV, SEARCH.NAV, ROADS.MAP and OUTDIR/sd/VOICE.PAK to \IC-705\Apps\ on the radio's card (next to BEAST.APP).
# Needs: pyosmium (PYTHONPATH <work>/tools/pylib_nav), piper-tts (<work>/tools/pylib_tts) + a voice.
# Road data (c) OpenStreetMap contributors, ODbL - the card files are a derived database: keep the attribution.
set -e
N=$(cd "$(dirname "$0")" && pwd); O=${1:-<work>/osm}; shift || true
ST=${*:-alabama mississippi tennessee georgia}
mkdir -p "$O/sd"; cd "$O"
for s in $ST; do [ -f $s-latest.osm.pbf ] || curl -sSfL -o $s-latest.osm.pbf https://download.geofabrik.de/north-america/us/$s-latest.osm.pbf; done
gcc -O2 -o "$N/navch" "$N/navch.c"; gcc -O2 -o "$N/navq" "$N/navq.c" -lm
PYTHONPATH=<work>/tools/pylib_nav python3 "$N/navextract.py" graph $(for s in $ST; do echo $s-latest.osm.pbf; done)
"$N/navch" graph ROUTE.NAV
gcc -O2 -o "$N/navroads" "$N/navroads.c" -lm; "$N/navroads" graph ROADS.MAP            # vector roads for the MAP
"$N/navq" ROUTE.NAV --verify graph 100 | tail -1                       # CH vs plain Dijkstra, random pairs
mkdir -p tiger; declare -A FIPS=([alabama]=01 [mississippi]=28 [tennessee]=47 [georgia]=13 [florida]=12 [louisiana]=22 [arkansas]=05 [kentucky]=21 [north-carolina]=37 [south-carolina]=45)
for s in $ST; do f=${FIPS[$s]}; [ -n "$f" ] || { echo "add the FIPS code of $s to build_nav.sh"; continue; }
  for z in $(curl -s https://www2.census.gov/geo/tiger/TIGER2024/ADDRFEAT/ | grep -o "tl_2024_${f}[0-9]\{3\}_addrfeat.zip" | sort -u); do
    [ -s tiger/$z ] || { curl -sSf -o tiger/$z.tmp https://www2.census.gov/geo/tiger/TIGER2024/ADDRFEAT/$z && mv tiger/$z.tmp tiger/$z; sleep 0.3; }; done; done
declare -A AB=([alabama]=AL [mississippi]=MS [tennessee]=TN [georgia]=GA [florida]=FL [louisiana]=LA [arkansas]=AR [kentucky]=KY [north-carolina]=NC [south-carolina]=SC)
PYTHONPATH=<work>/tools/pylib_nav python3 "$N/navsearch.py" SEARCH.NAV tiger $(for s in $ST; do echo $s-latest.osm.pbf:${AB[$s]}; done)
[ -f sd/VOICE.PAK ] || PYTHONPATH=<work>/tools/pylib_tts python3 "$N/mkvoice.py" sd/VOICE.PAK
ls -la ROUTE.NAV SEARCH.NAV ROADS.MAP sd/VOICE.PAK
