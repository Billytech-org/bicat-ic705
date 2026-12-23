# billytech.org BillyBEAST map maker (2026-12-19, deployed 2026-12-19)

Page `/ham/icom/ic705/maps/` (site: `app/ham/icom/ic705/maps/page.tsx`, `components/ic705/MapMaker.tsx`). The user
picks a box, layers and zooms, optionally a tower list and the FAA obstacle file, and the browser builds the BEAST
map pack on the user's computer. Nothing is built or stored on our server; it only serves the page and three scripts.

## Pieces

| File | Where | What |
|---|---|---|
| `installer/beastmaps.js` | repo, copied to `public/ic705-maps/` | pure functions: grid, palette, Floyd-Steinberg, relief stretch, terrarium, HEIGHT render, ELEV cells, v3 tile encode, BMAP / BELV headers, RPT.TXT, tower list + FAA DOF parsing, `placeTower`, `lineOfSight` (= beast.c `draw_los`), `cellReader` (= `elev_at`) |
| `installer/beastmaps-worker.js` | same | fetch (rate-limited per lane, 4 in flight, 3 retries), decode (`createImageBitmap`, `colorSpaceConversion: 'none'`), encode; jobs `layer`, `elev`, `cells`, `ground` |
| `pako.min.js` + `pako-LICENSE.txt` | from the site's node_modules | pako 2.1.0, MIT AND Zlib; `deflateRaw({level 9, windowBits 9, memLevel 9})` = Python zlib byte for byte |
| `tools/mksite_maps.py` | repo | runs `test_beastmaps.py`, scans for private strings, copies the four files |

## Sources (CORS checked 2026-12-19)
- USGS The National Map base maps (USGSTopo / USGSImageryOnly / USGSShadedReliefOnly): `Access-Control-Allow-Origin: *`,
  public domain, US only. 8 tiles/s (mkmaps.py default).
- AWS Terrain Tiles (terrarium PNG): CORS `*`, worldwide, attribution per tilezen/joerd. 20 tiles/s.
- FAA DAILY_DOF_CSV.ZIP has no CORS: the user downloads it and drops it in (unzipped in the browser with
  DecompressionStream deflate-raw). hearham has no CORS and unclear terms: not used.

## Output
`<picked folder>\IC-705\Apps\MAPS\<ID>\{TOPO,SAT,RELIEF,HEIGHT,ELEV}.MAP, RPT.TXT, PACK.TXT` (a picked folder named
IC-705 / Apps / MAPS is recognised). File System Access (Chrome/Edge): header + zeroed index first, tiles streamed,
index written at the end; the writable is aborted on any error, so a half pack never replaces a good one. Tiles are
written in grid order (a reorder buffer; the worker reports missing tiles as `data: null`), so the same tiles always
give the same file. Without File System Access: in memory, one download per file, capped at 1.5 GB.
Caps: 50,000 USGS tiles and 100,000 AWS tiles per build; 4 GiB per file (FAT32 and 32-bit offsets).

## Tests
- `tests/installer/test_beastmaps.py` (node + Python, tile cache, no network if cached): palette, header, zoom
  table and index positions = mkmaps.py; v3 tile bytes = bmap3.encode_tile = the mkmaps pack; JS dither error <=
  Pillow's (not byte-equal: different error diffusion order); HEIGHT render = height_render (max diff 0); ELEV.MAP =
  mkelev.py byte for byte; LOS cases (flat, masts, ridge blocked, ridge in Fresnel, tower below ground+2, >400 km);
  RPT.TXT format = mkrpt.py, FAA snapping, CSV / RPT.TXT parsing (311/311 AL rows).
- `tests/installer/e2e_maps.py --www out/` (headless Chromium, live sources): ELEV.MAP from the browser = mkelev.py
  byte for byte (browser decodes terrain exactly); HEIGHT tiles = node on Pillow's decode; every tile inflates;
  RPT.TXT ground = mkrpt.ground, O / DOF:300 / EST; PACK.TXT; page LOS = beast.c algorithm in Python; the download
  path gives the identical ELEV.MAP. Result 2026-12-19: 20/20 PASS locally and against https://billytech.org after the deploy.

## Line of sight (as beast.c does it; the page explains it)
h0 = ELEV(me) + `ant=` (default 2); h1 = ELEV(tower) + 2, or RPT.TXT ground_m + ant_agl_m if higher; 120 samples
linear in lat/lon; missing ELEV = 0; bulge d(D-d)/(2*1.3333*6371000); r1 = sqrt(lambda d (D-d)/D), lambda 2.0763 m
(144.39 MHz, fixed); interior samples only: c < 0 BLOCKED, c < 0.6 r1 Fresnel obstructed, else CLEAR; > 400 km
refused. The page's tester can also use the tower's own frequency (off by default, labelled). Note: a 2 m antenna
on flat ground is nearly always "Fresnel obstructed" (60 % of r1 is ~11 m at 150 m from the low end); the page says
so.

## Not made here
ROADS.MAP, routing and search data (OSM processing), whole states (use build_state.sh).
