# Third-party files

| Path | What | Licence | Source |
|---|---|---|---|
| `apps/beast/BEASTDEV.TXT` | APRS device identification list, read by BillyBEAST | CC BY-SA 2.0 | aprs.fi, Heikki Hannikainen OH7LZB |
| `tools/data/naturalearth/ne_110m_land.geojson` | Natural Earth 1:110m land 5.1.2, input of `tools/mkworld.py` (NIXIE's NIXWORLD.BIC) | public domain | naturalearthdata.com, github.com/nvkelso/natural-earth-vector v5.1.2 |
| `tools/data/naturalearth/ne_110m_lakes.geojson` | Natural Earth 1:110m lakes 5.1.2, input of `tools/mkworld.py` | public domain | as above |
| `tools/data/naturalearth/LICENSE.md` | Natural Earth terms of use | public domain | as above |

Fetched at build time, not stored here: `apps/beast/build.sh` downloads the aprs.fi APRS symbol set
(https://github.com/hessu/aprs-symbols, per-symbol licences in its COPYRIGHT.md) to make SYMAPRS.PAK and SYMAPRS.TXT.
The Release carries the copies the site serves.
