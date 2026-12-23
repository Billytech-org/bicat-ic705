# Billy-O-Matic NIXIE (NIXIE.APP)

A nixie tube clock for the IC-705: six tubes (HH:MM:SS) with blinking neon colons, drawn in the B-ICAT overlay
over the empty lower part of the main screen, from the radio's own clock.

- **Original art, no bitmaps.** The numerals are wire polylines (`gen_glyphs.py` -> `glyphs.h`, IN-12/IN-14 style),
  rendered with a distance-field glow (white-hot core, orange neon, halo), the unlit cathodes stacked faintly behind
  as in a real tube, smoky glass with a highlight and a honeycomb anode mesh. 7.7 KB app.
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
- Build: `./build.sh` -> `NIXIE.APP`; host preview: `gcc -O2 host_test.c nixie_draw.c -o nx && ./nx THEME FULL out.raw`
  (ARGB4444 raw; `preview_themes.png` shows all five themes and the full-screen tubes).
- Start it from `BICAT.CFG` (`run=NIXIE.APP`) or, later, from the B-ICAT launcher.

![preview](preview.png)
