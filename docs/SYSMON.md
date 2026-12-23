# SYSMON: system statistics, logging, PC streaming, GPS locator (B-ICAT API 22, 2026-11-29)

Owner's request: SYSMON able to run and log app-related CPU, RAM and other process data for firmware and app analysis
(efficiency, CPU limits, data RAM, SD-card bottlenecks). It should log to the card when needed without conflicting
with other writes, and stream to a computer over CI-V (or Wi-Fi if Bluetooth or USB is saturated). Also: an
automatic locator from GPS, with a setting to turn it on.

## Design

Only one app runs at a time, so a monitor *app* could not watch FT8 or FRANKEN while they run. **B-ICAT measures all
the time** (`bicat/runtime/stats.c`), whatever app is up. SYSMON.APP and `tools/bicat_stats.py` only display it.

Statistics block: `struct bicat_stats` (`bicat/sdk/bicat.h`), 232 bytes at **0x20830800** (Tier-0 carve), refreshed
once a second (`seq` advances).

| Group | Fields | How it is measured |
|---|---|---|
| CPU | `cpu[32]` samples per RTX task id, `cpu_n` total, `idle_id`, `app_id`, `bicat_id` | B-ICAT owns the IRQ vector (literal 0x20005038, `hook.S bicat_irq_hook`). At every interrupt it notes which task was interrupted (`os_tsk.run` 0x20381e90, id = byte 3) and then runs Icom's IRQ handler unchanged. Id 0 = RTX kernel or other exception mode. Busy % = 100 - idle task. The idle task is the busiest task while no app runs. |
| memory | app window (`icap_mem_info`), app stack size and high water, heap (tier-2 or carve), loaded module size, B-ICAT task stack high water | B-ICAT's own counters; stacks are painted and scanned |
| audio | receive overruns (per s / total, counted only while an app runs), TX underruns, speaker underruns | ring counters |
| SD card | writes, bytes, total and slowest write time (per second and since start), errors | every write through B-ICAT (`sd.c sd_write`): apps' files, logs, recordings. Icom's own card writes (QSO recorder, settings) are not seen. |
| radio | frequency, mode byte, raw S-meter (0x203e1ea6), TX (1 B-ICAT, 2 other) | Icom RAM |
| GPS | fix, latitude / longitude (1e-5 deg), 6-character locator | the newest checksummed RMC sentence in Icom's GPS receive windows (0x204995a0, 288 B; 0x205da200, 512 B; status A, time advancing) |
| log | lines written, bytes dropped | |

## Logging to the card

`BICAT.CFG sysmon=N` (SETTINGS > "SYSMON log (s, 0=off)") adds one CSV line every N seconds to
`\IC-705\Apps\LOGS\SYSMON.CSV`.
- **No conflicts:** B-ICAT's own task writes the file, the same single writer as the daily log and spots. Lines are
  collected in RAM (1 KB) and written every 30 s or when nearly full, never while transmitting. If the card is busy or
  missing, lines are dropped and counted (`log_dropped`).
- **Columns:** `uptime_s, app, cpu_app_pct, cpu_bicat_pct, cpu_busy_pct, rx_overruns, tx_under, sd_writes, sd_bytes,
  sd_max_ms, app_stack_used, app_stack_size, module_bytes, freq_hz, mode, smeter, tx, locator`.

## Switching the log on and off (API 23)

`BICAT.CFG sysmon=N` is the default at power-on; the interval can be changed at any time without touching the file:
- SYSMON's **LOG** button (full screen): off <-> the last interval (10 s if none);
- PC / development: `bicat_stats.py COM5 --log 10`, `--log off` (CI-V `12 30 hi lo`, 7-bit halves, no data = ask);
- an app under development: `bicat_sysmon_log(10)` / `bicat_sysmon_log(0)` (`< 0` only asks); e.g. switched on by
  the app's own debug setting, so a test run leaves a SYSMON.CSV next to the app's results.
The runtime value is not saved: after a restart BICAT.CFG decides again.

## SYSMON v0.3 screens

Full screen ("btop" style, needs t2exec=1): CPU % with a 60 s history, the six busiest tasks as bars (idle, B-ICAT,
the app by name, kernel, task N), memory bars (app stack, app window, module region, B-ICAT stack), SD writes / KB /
slowest write with a 60 s history, audio over/underruns, radio and GPS; buttons LOG / HALF / EXIT. HALF: the four
half-screen pages (touch: next page; right edge: full screen). SYSMON declares a 20 KB stack so the loader gives it
the carve heap and leaves the 248 KB region free for the full screen.

## Streaming to a PC

`tools/bicat_stats.py PORT [--csv FILE]` reads the block once a second with CI-V `12 2e`. That is the developer
link: read-only, always on, 32 bytes per request.
- **Pull, not push:** the radio sends nothing unasked, so a saturated link never fills with statistics. On a slow
  link, poll less often (`--interval 5`).
- **Every CI-V path works:** USB (the radio's CI-V COM port), the bt705 Bluetooth bridge, and Icom's own **Wi-Fi
  remote**. Icom's network protocol carries CI-V; a program such as wfview offers it as a virtual serial port, and
  `bicat_stats.py` reads that port. So Wi-Fi works without network code in B-ICAT.
- **Direct UDP from the radio** (B-ICAT's `net_*` services; ICAP implements them, B-ICAT still answers "no network")
  is a later step. It needs the WLAN stack reverse-engineered.
- `bicat_stats.py emu2` reads the emulator, for testing.

## GPS locator

`BICAT.CFG gpsloc=1` (SETTINGS > "Locator from GPS"):
- The locator for the decoders (`@MYLOC`), STATUS and SYSMON follows the GPS fix, as 6-character Maidenhead.
- Without a fix (status V, receiver off, or the RMC time not changing for 10 s), the configured `locator=` stays.
- Tested in the emulator at 40N 75W (FN20ma), 35N 90W and Greenwich (IO91xl).
- Parser host tests include $GNRMC and the southern / eastern hemispheres.

## Strip in Icom's status row (2026-11-30, owner: "SYSMON should go in the status bar")

`bicat/runtime/strip.c`, about 1 KB of B-ICAT code, no RAM beyond two `bicat_ctl` words (+0x3d0 `strip`, +0x3d4
`strip_steps`). Shows `CPU nn% RAM nn%` in the empty gap of Icom's top row between the GPS and SD icons (x 238..341) and `SD LOG`
right of TX (x 50..97; E140 emulator). RAM = the running app's image + bss + stack high water + heap high water, of
its window + stack + heap. The heap is measured like the stack: B-ICAT zeroes it when the app loads (apps no longer see
the previous app's data) and once a second finds the highest non-zero word (`bicat_ctl` +0x3d8 `heap_used`; statistics
block `heap_used_kb`, the former `rsv2`). An app that writes zeros counts low; the figure is a high-water mark.
Emulator: no app `RAM--`, FT4 `RAM73%` (46 KB of its 76 KB heap part-way through a slot). GR3, our own plane, shows one window at a time (panel, button, full screen), so the strip is written into
Icom's GR2 frame itself (RGB565, both buffers `0x208ae000` / `0x208edc00`) every B-ICAT tick (50 ms). A buffer is
written only while every pixel of the area is black or a strip colour; anything else is Icom's and the strip steps
aside (`strip_steps`). Off: BICAT.CFG `strip=0` / SETTINGS > SCREEN; switching off wipes the strip once.
Since API 30 the `SD` area also shows the card's free space (` 12M`, `840M`, ` 31G`; orange below twice B-ICAT's
reserve) and `SDFULL` in red while B-ICAT's writing is paused; with logging on it takes turns with `LOG` (docs/CARD_FULL.md).
The statistics block (version 3) carries `sd_free_mb`, `sd_total_mb`, `sd_reserve_mb`, `sd_full`, `sd_refused`, and
SYSMON.CSV has a last column `sd_free_mb`.
CPU = 100 % minus the idle task; the idle task is RTX id 0 (the busiest id with no app; `idle_id` 0 is a real id,
not "unknown"). Emulator: `CPU29% SD` with FT8 decoding, `LOG` after `bicat_stats.py --log 10` (CI-V 12 30).

## Task names (2026-12-03)

RTX gives Icom's tasks only numbers. The id is the creation order, the same on every boot of E 1.40, so a table
(`bicat/sdk/bicat_tasks.h`, shared by B-ICAT and SYSMON) names them by role. Read live from `os_active_TCB`
(0x204b9f30, entry at TCB + 0x30); each entry was identified from its code and the strings it uses (headless Ghidra
with functions created at the entries, plus objdump), not guessed: an unidentified task stays `t<N>`.

| id | name | evidence | typical CPU (emulator) |
|---|---|---|---|
| 0 | idle | RTX idle | ~70 % |
| 1 | rtx-tmr | entry inside the RTX kernel code, 800 B stack, high priority | |
| 2 | main | "FS_CTL", "IcomCloneFormat3", "PartialVFO", module versions | ~22 % |
| 5 | gui | EGL / NCGSYS graphics calls, glyph table | 1-26 % (start-up) |
| 6 | png | libpng 1.6.12 | |
| 8 | dstar | "CQCQCQ" | ~4 % |
| 9 | gps | position template "--.--.---" | |
| 11 | picture | "C:\IC-705\Picture" | |
| 13 | dial | MTU2 phase counting + GPIO, 512 B stack, very high priority | |
| 15 | fs-task | next to the FS request API (fs_* 0x201f2450..) | |
| 16 | grp-fs | "GRP_FS: no task environment" | |
| 17 | flash | SPIBSC (serial flash), PNG, "TX Picture History" | |
| 18 | voicrec | "IC-705 Voice Recorder Data" | |
| 20 | voice-tx | "C:\IC-705\VoiceTx\voicetx1.wav" | |
| 22 | declog | "IC-705 RTTY Decode" / "PSK Decode" HTML | |
| 23 | sd-files | SD folder list, "TX Picture History" | |
| 3, 4, 7, 10, 12, 14, 19, 21, 25, 26 | t<N> | not identified yet | |

B-ICAT's own task (24 on a normal boot), the app's task and idle are named at run time from the statistics block.
Where they show: SYSMON's task bars and the half-screen CPU page, and the **`busiest_tasks`** column of
SYSMON.CSV (the three busiest tasks except idle, `name:percent`, space-separated, the app under its file name),
e.g. `main:20 dstar:4 gui:2`, so a log taken with no screen up still says what was busy.

## Emulator results (2026-11-29)

| Situation | Busy | Notes |
|---|---|---|
| idle, no app | 27 % | task 2 (Icom) about 21 % |
| FT8 decoding | 30 - 32 % | app stack high water 9.9 of 16 KB; FT8 writes about 50 times / 16 KB per second to the card |

These are emulator numbers (QEMU is not cycle-accurate); the radio's own figures go in `RADIO_TODO.md`.

## Limits

- CPU shares are statistical: interrupts at a few kHz, enough for percentages per second.
- Icom's tasks appear as ids (t2, t8, ...); naming them is reverse-engineering work for later.
- Icom's own SD writes are not timed (only writes through B-ICAT).
