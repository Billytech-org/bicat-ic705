# Card-full protection

B-ICAT design, 2026-12-06. Branch `rewrite/cardfull`. Owner: Billy G. Alexander. Covers both product lines: every
write of every app and of the runtime goes through the same few functions in `bicat/runtime/sd.c`, so the guard is
central and apps need no change to be protected.

**Why.** On a nearly full card, BACKUP's half-written FLASH.BIN made Icom's own GPS logger stop with Icom's "SD card
full" pop-up (`docs/rewrite/backup/DESIGN.md` section 7, `docs/rewrite/LESSONS.md`). B-ICAT writes logs all the time
(daily `LOGS\YYMMDD.TXT`, `SPOTS.TXT`, `ICAPQSO.ADI`, `HEARD.CSV`, `SYSMON.CSV`) and apps write pictures,
recordings, dumps and settings. None of that may take the last space the radio's own writers (GPS logger, voice
recorder, screen capture, QSO recorder) need, and nothing may be left half-written.

## 1. Rules

1. **Reserve.** B-ICAT never writes into the last **max(4 MiB, 1 % of the card)**: 4 MiB up to a 400 MiB card,
   80 MiB on 8 GB, 320 MiB on 32 GB. Icom's voice recorder (about 32 KB/s) gets two minutes even on a small card.
2. **Refused, not failed.** A write, a new file or an append that would reach the reserve is refused before
   anything is written: `ICAP_E_FULL` (-13) to apps, `SD_E_FULL` (-4) inside the runtime. The file stays as it was.
3. **No half-written file.** A file an app opened with truncate (`ICAP_O_WRITE`) and that a refusal (or a short
   write) cut off is **emptied when the app closes it** (the same truncate BACKUP used; ICAP offers no delete). A
   recording (`rec_*`) that hits the reserve is stopped and emptied. Appends (logs) are refused whole: B-ICAT's
   logs check room for 4 KiB before they open, and each record is one open.
4. **Existing files can still be rewritten.** On a full card, opening an *existing* file with truncate is allowed
   (it gives space back). That handle may write again up to the file's old clusters until it is closed: a settings
   save does not lose BICAT.CFG, and the ICAP decoders keep rewriting their capture files. The card ends no fuller
   than it was. A *new* file is refused.
5. **One notice, then quiet.** The first refusal opens B-ICAT's pop-up **SD CARD FULL** ("SD card full: logging
   paused", the reserve and the free space; EXIT closes it). While paused, the status strip shows `SDFULL` in red,
   logs drop their lines (counted in `log_dropped`), apps get `ICAP_E_FULL`.
6. **Resumes by itself.** When at least 256 KiB more than the reserve is free again (files deleted on a PC, a file
   truncated), the next write goes through, the pause ends, the strip shows the free space again. A new full spell
   shows the notice again.
7. **Other firmware**: the guard needs the `SDF` binding (below). Without it nothing is guarded, as before.

## 2. Where the free space comes from (705E140)

Icom keeps the card's free space in RAM. `FUN_20065240(drive)` (ARM; drive 0 = `"sd2a"`, the SD card) sends FS
request **0x17** through `FUN_201f2c08(3, list, &count)`: the mounted drives, 128 bytes each, `+0x0c` name, `+0x54`
bytes per cluster, `+0x58` clusters, `+0x60` free clusters. `FUN_20065234` turns clusters into 512-byte blocks and
`FUN_20065240` stores **free blocks at `0x203802fc`** and **total blocks at `0x20380300`** (`0x203802bc + 0x40/0x44`).

Icom reads that copy before its own writes: the QSO recorder's start (`0x200ba73c`: fewer than 2 blocks = card full,
error -7), the file writer behind screen capture `FUN_20067860` (free blocks against the file size: -7), a
remaining-time figure (`0x200f49b4`), and SET > SD Card Info (`0x200f7ba0`). Icom refreshes it only at mount
(`0x20066304`), format (`0x20070500`, `0x20070560`) and one message of its own (`0x20071d80`). So after B-ICAT has
written, Icom's copy is too high, and Icom's own pre-checks pass on a card that is in fact full. That is how a card
filled by B-ICAT made Icom's writers fail half-way with their own pop-up.

The FAT layer keeps the free-cluster count in RAM (it trusts FSInfo at mount, `docs/FIRMWARE_UPDATE_EMU.md`), so
request 0x17 is cheap: no FAT scan.

**B-ICAT calls `FUN_20065240(0)` itself** (bind entry `sd_space`, group `SDF`). B-ICAT's figure is then fresh, and
Icom's own pre-checks see the truth again too. The bind table was full (32 entries, `ctl.bind_bad` is a 32-bit mask):
`sd_space` took the slot of `svcThreadCreate`, a reference-only TASK entry that nothing calls. The runtime also checks
that `FUN_20065240`'s literal pool still names `0x203802bc` before it trusts the two words.

### Refresh policy (`sd_room`, `sd_space_tick`)

| When | What |
|---|---|
| first write after boot / card ready | refresh |
| every write | estimate = last free - blocks B-ICAT wrote since (rounded up) - one 32 KiB cluster of slack per write |
| the estimate says "no room" | refresh first (at most once a second), then refuse if still no room |
| more than 10 s since the last refresh, at a write | refresh |
| a write fails in Icom's FS (someone else filled the card) | refresh; if now below the reserve: `SD_E_FULL`, else `SD_E_IO` |
| a truncate on a tight card | the next write refreshes (counts what the truncate freed) |
| B-ICAT's task, idle | refresh every 30 s (not while transmitting): the strip follows Icom's own writers |

## 3. Code (runtime)

| File | Change |
|---|---|
| `sd.c` (now Thumb) | `sd_room()`, `refresh()`, `sd_truncate()`, `sd_space_tick()`, per-handle credit (4 slots); checks in `sd_create` (new file refused, existing file allowed with credit), `sd_append` (4 KiB + slack), `sd_write` |
| `sd.h` | `SD_E_FULL`, the functions, `SD_PATHS` (5 x 48 B in the Tier-0 carve `0x20830e40..0x20830f30`) |
| `svc.c` | `f_open` / `f_write` return `ICAP_E_FULL`; a truncate-mode handle cut short is emptied at `f_close` (path kept in `SD_PATHS[fd]`) |
| `rec.c` | full: recording stopped and emptied (`SD_PATHS[4]`); `rec_open` returns -13 on a full card |
| `log.c` (now Thumb) | `bicat_logs_append`: a full card is a pause, not a folder fault (no fallback to the Apps folder, `logs_dir` unchanged) |
| `stats.c` | stats block version 3: `sd_free_mb`, `sd_total_mb`, `sd_reserve_mb`, `sd_full`, `sd_refused`; SYSMON.CSV column `sd_free_mb`; calls `sd_space_tick` once a second |
| `strip.c` | `SD` + free space (` 12M`, `840M`, ` 31G`; orange below twice the reserve), `SDFULL` in red while paused; with SYSMON logging on, `SD LOG` every other 2 s |
| `builtin.c` | pop-up 6 "SD CARD FULL"; STATUS shows free / size / reserve and "PAUSED (card full)"; ABOUT says API 30 |
| `bicat_ctl.h` | `+0x3dc..+0x3f8`: `sd_free`, `sd_total`, `sd_used`, `sd_reserve`, `sd_ref_ms`, `sd_full`, `sd_refused`, `sd_refreshes` |
| `gen_bind.py` | `sd_space` 0x20065240 (group `SDF`, bit 12) in place of `svcThreadCreate` |
| `tools/check_ram_rule.py` | ALLOW `0x20830e40..0x20830f30` (past Icom's zero fill; written before it is read) |
| `bicat/sdk/bicat.h`, `apps/common/app_api.h` | `ICAP_E_FULL` (-13; ICAP's own codes end at -12), API 30, stats version 3. No layout change |

Size: runtime 88,184 -> **88,664 of 89,088 B (424 free)**. `sd.c` and `log.c` built Thumb paid for most of it
(-720 / -640 B). Tier-0 carve: 240 B at `0x20830e40` (of the 448 B that were free there). No buffer moved.

## 4. Per-app table

"Covered" = the central guard is enough; nothing in the app changes. Every app gets `ICAP_E_FULL` instead of
`ICAP_E_IO` for a refusal; every app that checks `< 0` or `!= len` (all of them) already handles it.

### Original line (third-party code)

| App | Licence | Writes | Full card | Change |
|---|---|---|---|---|
| FT8, JT4, PI4, WSPR (sq6emm `digi-common`) | GPL-3.0 / MIT | capture `<MODE>CAPA/CAPB.PCM` (rewritten each period), `<MODE>DEC.TXT` (rewritten), `@SPOT`, `@QLOG` | rewrites stay in their own clusters (credit); first capture on a full card refused: the app says once "SD error - cannot create the capture file (card full / locked?)"; a cut capture is emptied and reported "SD write error (capture cut short)"; spots / QSO log refused whole (`@QLOG` answers r=-3, the app says the card did not take it) | none |
| JS8, Q65, FreeDV | GPL-3.0, GPL-3.0, LGPL-2.1 | decode lines only (`decode_out` -> daily log) | log paused centrally | none |
| B-BIT (BBIT) | GPL-3.0 | `BBIT.CFG` | rewrite fits (credit); new file refused, the app ignores it | none |
| FRANKEN-Verter v0.22 | GPL-2.0 | `LOGS\HEARD.CSV` append, recordings (`rec_*`), `FRNK.CFG`, `FRANKRX.RAW` (debug) | before: a refused heard-list append switched to `LOG.CSV` for the session and then disabled the list ("not writable") | **changed** (licence kept): "heard list paused: SD card full" once, no fallback, resumes; "recording: SD card full". Recordings emptied centrally |
| BEAST | MIT | `LOGS\P*.CSV` positions, GPX export, `LOGS\STATA/STATB.DAT` history, `BEAST.CFG`, `MAPS.TXT` | covered: position appends refused whole (the minute's lines dropped), a cut GPX or history file is emptied, settings save fits (credit). Not covered by the runtime: BEAST does not check the history writes and switches to the emptied file, and reports a cut GPX as written | none here (other session): section 6 |

### Own code

| App | Writes | Full card | Change |
|---|---|---|---|
| SYSMON | none (SYSMON.CSV is the runtime's) | shows the free space, `FULL` in red | **changed**: SD line shows `free N MB` / `FULL` |
| FT8, FT4, WSPR | `FT8DEC.TXT` (rewritten), `@SPOT` | covered (credit / refused whole) | none |
| SSTV | `SRXnnn.BMP` (245 KB) | before: a cut picture stayed half-written and the message just left out "saved" | **changed**: "Received ..., not saved: SD card full"; the half picture is emptied centrally |
| WEFAX | `FAXnnn.BMP` | as SSTV | **changed**: "chart done: N lines, not saved: SD full" |
| BACKUP | 16.3 MiB per run | before: wrote until the card was full, then emptied | **changed**: refuses at START when less than 17 MiB is free above the reserve ("card full: needs 17 MiB, N MiB usable"); a refusal later says "card full"; the empty-on-failure path stays |
| FRANKEN2 | `LOG.CSV` append, `FRNK.CFG` | "LOG.CSV not writable" once | **changed**: "heard list paused: SD card full", warns again after a later success |
| BBIT2, CWDX / CWDXSET, NIXIE, LAUNCH (settings, BICAT.CFG) | settings files | rewrite fits (credit); otherwise the form says "SD card: not saved" | none |
| NAVTEX, POCSAG, HELL | decode lines only | log paused centrally | none |
| ACARS (2026-12-08) | `ACARS.TXT` append (whole message), daily-log lines | appends refused whole (`ICAP_E_FULL`): "ACARS.TXT paused: SD card full" once, `TXT FULL` on the status line, dropped blocks counted, "ACARS.TXT writing again" after the next success | own code, written with the guard |
| VOXPLAY, VOXTEST, PTTSCAN, SEEKT, SDWTEST (tools) | one-shot result files | covered | none |

### Runtime writers

| Writer | Full card |
|---|---|
| daily log `LOGS\YYMMDD.TXT` (log.c), `SPOTS.TXT`, `ICAPQSO.ADI` (digi.c) | append refused before open: lines dropped and counted, no partial line, no fallback to the Apps folder |
| `LOGS\SYSMON.CSV` (stats.c) | as above |
| recordings (rec.c) | stopped, file emptied |
| app files (svc.c), BACKUP paths | refused, half-written truncate-mode files emptied at close |

## 5. Proof

**Host test** (`tests/cardfull/test_cardfull.py`, run by `bicat/runtime/build.sh` after the RAM rule and ramtest;
Unicorn runs `bicat.bin` against a model of Icom's FS, under a second): 29 checks PASS. A nearly full card refuses
app writes with `ICAP_E_FULL` before the free space reaches the reserve; nothing of a refused write reaches the file;
the half-written file is emptied at close and its space comes back; the notice opens once per full spell; new files
and appends are refused, the daily log does not fall back to the Apps folder; existing files can still be truncated;
a settings save rewrites its old size while the card is below the reserve, a bigger rewrite is refused; a capture
file and a decode log are rewritten at the same time in their own space (per-handle credit); freed space resumes
writing; space taken behind the runtime's back is caught as full after a fresh look; a recording is refused without
room and emptied when it hits the reserve; without the `SDF` binding nothing is guarded.

**Emulator 17** (`tools/emu_local.py`, 2026-12-06/07). Firmware: this branch's runtime (blob SHA-256
`624a07be...2dce`, 88,664 B) built with `tools/make_image_own.py`, **in slot B with the marker set**, factory 1.40 in
slot A; **RAM filled with random bytes (seed 17)** before reset (QEMU loader at `0x20000000`). Card: 128 MiB image
(`emulator/tools/mksdimg.py`, 512-byte clusters), the 20261204 release card plus this branch's LAUNCH, BACKUP, SSTV,
WEFAX, SYSMON, FT8 (own) and SDWTEST, a 6 MiB `SDWTEST.BIN`, and `\IC-705\FILLER.BIN` sized so that **the reserve
(4 MiB) + 213 KiB** is free. GPS on (34.73 N 86.59 W): Icom's GPS logger writes `\IC-705\Gps\*.log` all the time.
SYSMON.CSV every 2 s (CI-V `12 30 00 02`).

| Step (final build, run 2) | Result |
|---|---|
| boot | main screen; all 13 binding groups (`bind_ok = 0x1fff`, `SDF` included); B-ICAT free 4.196 MiB = Icom's own copy; top row `SD 4M` in orange (`01_boot.png`) |
| FT8 decoding, SYSMON logging | decodes in `LOGS\261207.TXT`, `SPOTS.TXT`, `FT8DEC.TXT`; SYSMON.CSV with the new `sd_free_mb` column |
| SSTV receive (Robot 36, 230 KB) | refused part-way (room 213 KiB); `SRX001.BMP` emptied to **0 bytes**; pop-up **SD CARD FULL** once (`03_sstv_full_notice.png`); SSTV says "Received Robot 36, not saved: SD card full"; top row `SDFULL` red (`04_sstv_not_saved.png`) |
| logs while full | the daily log stops after "SSTV RX Robot 36" (the "not saved" line is dropped, not half-written); SYSMON.CSV pauses (uptime 61 -> 123 s gap); `log_dropped` counts |
| BACKUP START | "BACKUP FAILED: card full: needs 17 MiB, 0 MiB usable", no `BACKUP\` folder made (`05_backup_refused.png`) |
| FT8 while full | decodes on screen, none logged; `FT8DEC.TXT` still rewritten in its own space (per-handle credit) (`06_ft8_while_full.png`) |
| space freed (SDWTEST truncates its 6 MiB file: allowed on a full card, an existing file) | free 10.1 MiB, pause ended, top row `SD 10M`; SDWTEST PASS (`07_sdwtest_frees.png`) |
| FT8 again | decodes logged again in `261207.TXT` / `SPOTS.TXT`, SYSMON.CSV continues with `sd_free_mb` 10 (`08_resumed.png`) |
| radio | no Icom pop-up at any time; Icom's GPS log kept growing (0 -> 2048 B) while B-ICAT was paused; app faults 0, forced stops 0; PC samples never in Icom's abort loop `0x20125798` |
| lowest free space seen | 4.191 MiB: B-ICAT never went into the 4 MiB reserve |

Run 1 (same card with reserve + 393 KiB, an intermediate build whose rewrite credit was one global counter in
blocks; everything else identical) added: a first SSTV picture **saved** (`SRX001.BMP` 230 454 B), the second
refused and emptied; **WEFAX** while full: no `FAX001.BMP` made, "chart done: 89 lines, not saved: SD full"
(`09_wefax_not_saved_run1.png`); the GPS log grew 0 -> 4096 B; same pause / resume. The host test found the global
credit's flaw (a decode log took a capture file's credit) and the final build fixed it before run 2.

**Random-RAM gate** (`tools/gate_randomram.sh`, final build, seed 1, emulator 17): **PASSED**: slot B + marker, random RAM, 60 s standby, power-on by CI-V `18 01`, main screen after 408 s, SYSMON and NAVTEX started (`app_state` 2), app faults 0, forced stops 0, no PC sample in the abort loop. Card: the 20261204 release card plus this branch's apps.

Screenshots: `docs/cardfull_img/`.

## 6. Left to do

- **BEAST** (other session; not changed here): (1) treat `ICAP_E_FULL` from the position-log append and the GPX
  export as "card full" (today: "cannot write the GPX file"); (2) `beasthist.h`: when the new `STATA/STATB.DAT` is
  refused, keep `h_cur` on the old file (it is intact; the refused one is emptied); (3) optional: show the stats
  block's `sd_free_mb` next to the map-pack total ("a live total against the card's free space", proposal section).
- `ICAP remove` is still not offered: emptied files stay as 0-byte files (`SRX003.BMP`, `FLASH.BIN`).
- Radio check: Icom's own "SD card full" message of the GPS logger and the voice recorder on a card at the reserve;
  that `FUN_20065240` costs only milliseconds on a real 32 GB card (the FAT layer keeps the count).
- The 1 % part of the reserve is 320 MiB on a 32 GB card. If that is felt as too much, cap it (one constant in sd.c).
