# Third-party files

| Path | What | Licence | Source |
|---|---|---|---|
| `apps/beast/BEASTDEV.TXT` | APRS device identification list, read by BillyBEAST | CC BY-SA 2.0 | aprs.fi, Heikki Hannikainen OH7LZB |

Fetched at build time, not stored here: `apps/beast/build.sh` downloads the aprs.fi APRS symbol set
(https://github.com/hessu/aprs-symbols, per-symbol licences in its COPYRIGHT.md) to make SYMAPRS.PAK and SYMAPRS.TXT.
The Release carries the copies the site serves.
