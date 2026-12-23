# Bench test runner for the real radio (tools/radio_bench.py)

The first install day, made repeatable: after B-ICAT is on the radio (docs/RADIO_TODO.md "Firmware update"), one run
checks everything the radio can prove over its USB CI-V port and writes a report. The same runner was proven
against the emulator first (2026-12-03, emu1).

## On radio day

The radio is on the bench laptop's USB cable, and B-ICAT runs (the HOMEBREW button is on MENU). On the laptop
(Windows, Python 3.14 with pyserial, already installed), in `C:\Users\<you>\bicat_bench`:

```
py radio_bench.py --port COM5                  receive-only checks (safe with an antenna)
py radio_bench.py --port COM5 --tx             + transmit test: DUMMY LOAD, asks for YES, power to minimum
py radio_bench.py --port COM5 --checklist      + every manual item of RADIO_TODO.md, asked one by one (y/n/s/note)
py radio_bench.py --port COM5 --soak 30        + FT8 and CWDX 30 minutes each, receive-overrun watch
py radio_bench.py --port COM5 --crashtest      bench card only (CRASHD/P/U, HANG): crash isolation
```

The COM port is the radio's first USB serial port (Device Manager > Ports, "USB Serial Port"). Each run writes
`bench\<date>_radio\report.md` (+ report.json, run.log). Send it back and it goes into the docs.

## What it checks

| Test | How | Pass when |
|---|---|---|
| Identity | CI-V 19 00 (ID), 03 (frequency), B-ICAT 12 2f (API), 12 24 (running app) | the radio answers as A4 and B-ICAT replies |
| Statistics | the statistics block (0x20830800) over the developer link (12 2e) | valid block; CPU, named busiest tasks, overruns, SD errors |
| SYSMON log | 12 30 on (10 s) and off | the reply echoes the interval |
| Every app | 12 23 start, run `--dwell` s, read faults / overruns / CPU, 12 23 stop | runs, no fault, stops cleanly; overruns = WARN |
| Crash isolation (`--crashtest`) | CRASHD / CRASHP / CRASHU / HANG | each stops with one fault, the radio still answers |
| Soak (`--soak N`) | FT8 and CWDX N minutes each | no receive overrun |
| Transmit (`--tx`) | TXTEST: three 1 s bursts at 8 / 24 / 48 kHz in USB-D, power at minimum | 3 transmissions, unkeyed after, last burst underrun <= 50 ms (unkey tail) |
| Checklist (`--checklist`) | the `- [ ]` lines of RADIO_TODO.md | your answers, recorded in the report |

## Safety

- **Read-only.** It never writes radio memory (no 12 2d) and never sends Icom's service command 1A D0.
- **Transmit** only with `--tx` and a typed YES:
  - power is set to minimum and restored, and the mode is set to USB-D and restored;
  - PTT-off (1C 00 00) is sent at the end of the test and on any exit;
  - a refused TX (not armed, wrong mode, DATA MOD not WLAN) is a SKIP that says why.
- **Prerequisites for TX:**
  - BICAT.CFG `tx=1`;
  - DATA MOD = WLAN (MENU > SET > Connectors);
  - a dummy load on the antenna socket.

## Proven on the emulator (2026-12-03, emu1)

- **Passed:** identity, statistics (named tasks), SYSMON log, apps (NIXIE, FT8), crash isolation (all 4).
- **Transmit:** SKIP with "DATA MOD (set WLAN in the menu)" until DATA MOD was set, then 3 transmissions and
  unkeyed after.
- **A missing app** is a WARN ("not on the card").

`python3 tools/radio_bench.py --emu 1 [--crashtest] [--tx --yes-emulator]` repeats this against the emulator.
