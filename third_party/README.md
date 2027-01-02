# Third-party files

| Path | What | Licence | Source |
|---|---|---|---|
| `apps/beast/BEASTDEV.TXT` | APRS device identification list, read by BillyBEAST | CC BY-SA 2.0 | aprs.fi, Heikki Hannikainen OH7LZB |
| `tools/data/naturalearth/ne_110m_land.geojson` | Natural Earth 1:110m land 5.1.2, input of `tools/mkworld.py` (NIXIE's NIXWORLD.BIC) | public domain | naturalearthdata.com, github.com/nvkelso/natural-earth-vector v5.1.2 |
| `tools/data/naturalearth/ne_110m_lakes.geojson` | Natural Earth 1:110m lakes 5.1.2, input of `tools/mkworld.py` | public domain | as above |
| `tools/data/naturalearth/LICENSE.md` | Natural Earth terms of use | public domain | as above |
| `apps/nixie/NIXTZ.BIN` | NIXIE's time-zone table, made by `tools/mktz.py` from Natural Earth 1:10m time zones and 1:50m countries / states 5.1.x and the IANA time-zone database 2026f (kept as built: a rebuild depends on the host's tzdata) | public domain | naturalearthdata.com; the IANA tz database (iana.org/time-zones) |

Fetched at build time, not stored here: `apps/beast/build.sh` downloads the aprs.fi APRS symbol set
(https://github.com/hessu/aprs-symbols, per-symbol licences in its COPYRIGHT.md) to make SYMAPRS.PAK and SYMAPRS.TXT.
The Release carries the copies the site serves.

## ICAP, by Dawid SQ6EMM

B-ICAT began on ICAP, Dawid SQ6EMM's app loader for the IC-705, and keeps its app interface, so ICAP apps run on B-ICAT. The `.APP`
format, the service table and the names (`icap_open`, `struct icap_svc`, `ICAP_E_*` and the rest) are his design. `apps/common/app_api.h` was
written from our own loader without opening his header. 23 of its lines equal lines of his `icap.h`, most of them one-line
wrappers and constants. An earlier comment in that file said no third-party header was used and did not name him; that was incomplete.
His icap-sdk is MIT, Copyright (c) 2026 Dawid SQ6EMM: `icap-sdk-LICENSE.txt` in this folder.
