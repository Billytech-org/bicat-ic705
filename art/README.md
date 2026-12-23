# Hellbilly art

| Folder | What |
|---|---|
| `masters/` | All 62 masters as delivered by the image model (`<id>.png`) plus its manifests (`manifest_1..6.json`, style and palette) |
| `radio/` | What goes on the SD card: launcher icons `NAME.BIC` (64 x 40) and SSTV pictures `SSTV1-5.BMP` (320 x 256); `tools/mkcard.py` copies them |
| `build/` | Converter output and `*.preview.png` (what the radio will draw); scratch, rebuildable |
| `incoming/` | Drop folder for new or replacement art (`<id>.png` + manifest) |

- The list of every asset (id, size, format, where it is used, drop-in or needs code): `docs/graphics_assets.json`,
  readable as `GRAPHICS_ASSAY.md`. The brief for the image model is `CHATGPT_REQUEST.md`; both come from `tools/mkgfxreq.py`.
- Theme: primary #FF6600, accent #00BBFF, background #080C10 (#001111 on the radio), text #EEEEEE. Catchphrase "Well,
  Hell Billy!", tagline "I Didn't Know a Radio Could Do That.", slogan "Sending One FeldHell of a Message."
- Rebuild the radio icons after changing a master:
  `python3 tools/mkbic.py --all art/masters art/build`, then copy the launcher icons to `radio/`.
