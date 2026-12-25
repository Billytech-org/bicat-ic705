# Billy-O-Matic NIXIE (NIXIE.APP)

A nixie tube clock for the IC-705: six tubes (HH:MM:SS) with blinking neon colons, drawn in the B-ICAT overlay
over the empty lower part of the main screen, from the radio's own clock.

- **Original art, no bitmaps.** The numerals are wire polylines (`gen_glyphs.py` -> `glyphs.h`, IN-12/IN-14 style),
  rendered with a distance-field glow (white-hot core, orange neon, halo), the unlit cathodes stacked faintly behind
  as in a real tube, smoky glass with a highlight and a honeycomb anode mesh. 7.7 KB app (v0.3 with the MAP face: 41.1 KB file, 45,576 of the 98,304 B window).
- Inspired by reyco2000/NixieClockCYD (ESP32 CYD). That project has no licence and its digits are 64 x 106 RGB565
  bitmaps (135 KB, more than the whole app window), so nothing was taken from it.
- **Runtimes:** on B-ICAT it uses `bicat_gfx_open()` (API 2) and `icap_clock_now()`; only changed tubes are
  redrawn. On ICAP (no graphics service) it shows a text clock line.
- B-ICAT shows the overlay only while the screen area under it is empty, so menus and popups always win.
- **v0.2 (owner's test 2026-11-29):** half screen (six tubes in the overlay) and full screen (four big HH:MM tubes,
  or six, with the date, seconds and the radio's frequency; touch the date: ABOUT with a QR code to the manual page). Short touch: half <-> full (EXIT in full: half). Hold
  0.7 s ("release for SETTINGS" appears) and release: SETTINGS (theme, start in half / full, full screen after N s idle, full screen shows, 12 / 24 h, ABOUT).
  Idle = no touch and no frequency / mode / TX change. Needs `t2exec=1` for the full screen and the settings.
- **Themes:** Classic neon, Ice blue, Phosphor, Violet argon, Red alert, and **Custom**.
- **Your own theme (the template):** SETTINGS > SAVE writes `\IC-705\Apps\NIXIE.CFG` with every key, including
  seven `custom_*` colours (RRGGBB hex). Edit them on a PC and choose Theme = Custom (theme=5):

  | key | what it colours |
  |---|---|
  | `custom_core` | the white-hot centre of the lit wire |
  | `custom_hot`, `custom_neon`, `custom_halo` | the glow, from the wire outward |
  | `custom_cathode` | the unlit wires behind |
  | `custom_glass` | the tube body |
  | `custom_bg` | the background |
- **v0.3 (2026-12-24): MAP, the gray-line world map** (full screen; short touch cycles HALF -> FULL -> MAP -> HALF,
  EXIT goes back to half). A 480 x 240 equirectangular map with the night side shaded by the Sun's real elevation:
  day, civil, nautical and astronomical twilight, night (`nxsun.h`, the NOAA solar calculator equations after Meeus,
  checked against the US Naval Observatory to 0.02 degree and under a minute). The sub-solar point is a small sun, the
  own station a cross (GPS fix, else `locator=` of BICAT.CFG). Top band: UTC (from the GPS when the radio says it is
  valid, else the radio's clock minus `utcoff=`), local time, the date, the own sunrise and sunset. Dots: the stations
  heard in the last 1, 3, 12 or 24 h, read from the card (`nxlog.h`; not live: only one app runs at a time):
  `LOGS\SPOTS.TXT` (FT8 / FT4 / WSPR / Q65 / JT4 spots, UTC), the daily logs `LOGS\YYMMDD.TXT` of today and yesterday
  (JS8 and the rest, the radio's clock), BillyBEAST's `LOGS\PYYMMDD.CSV` (APRS positions) and `LOGS\ICAPQSO.ADI`
  (GRIDSQUARE). Big logs are bisected by time with `f_seek`; a rescan every 5 minutes reads only what was appended.
  Colours: FT8 / FT4 orange, WSPR green, JS8 cyan, APRS red, other white. Touch a dot: call, mode, time and distance.
  SETTINGS gains WORLD MAP: stations of the last (`maphours=1|3|12|24`), stations shown (`mapmodes=0..5`), clock ahead
  of UTC in hours (`utcoff=-5`, `5.5`), and Start in = World map (`start=map`).
- World map: **`NIXWORLD.BIC`** on the card (10,268 B, a .BIC image: classes 1 sea, 2 land, 3 coast), made by
  `python3 tools/mkworld.py` from Natural Earth 1:110m land and lakes 5.1.2 (public domain; copies with their SHA-256 in
  `tools/data/naturalearth/`). Without the file the map is a plain sea with the 30-degree grid.
- Host tests: `test/run.sh` (the Sun against USNO, locators and projection, every log format, the renderer against a
  terminator mask computed apart in Python) and the preview `preview_map.png` (N0 test stations).
- Build: `./build.sh` -> `NIXIE.APP`; host preview: `gcc -O2 host_test.c nixie_draw.c -o nx && ./nx THEME FULL out.raw`
  (ARGB4444 raw; `preview_themes.png` shows all five themes and the full-screen tubes).
- Start it from `BICAT.CFG` (`run=NIXIE.APP`) or, later, from the B-ICAT launcher.

![preview](preview.png)

## v0.4 (2026-12-25): local time from the position, HAM face

- **Local time** comes from the GPS position (else the locator) and **`NIXTZ.BIN`** on the card (25,699 B,
  `tools/mktz.py`: Natural Earth borders + the IANA tz database's POSIX rules, 0.25 degree cells; reader
  `apps/common/tzgps.h`). `tz=manual` in NIXIE.CFG (SETTINGS > LOCAL TIME) goes back to the hand-set `utcoff=`. With a
  GPS time the radio clock's offset is measured for the logs, so `utcoff=` is only the fallback there.
- **HAM face** (`nixie_ham.c`, preview `preview_ham.png`): UTC and local tubes, half-size gray-line map with the Sun
  and the Moon (`nxmoon.h`), next sunrise / sunset and moonrise / moonset, the Moon's phase. Touch cycle HALF -> FULL
  -> MAP -> HAM -> HALF; `start=ham`.
- Tests: `test/run.sh` adds `t_tz.c` (every zone.tab point, each rule vs zoneinfo 2027-2031, 100 cities) and
  `t_moon.c` (USNO: declination 0.12 degree, rise / set 1.5 min, lit fraction 0.4 % worst).

