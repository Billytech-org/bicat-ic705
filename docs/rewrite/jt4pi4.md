# JT4 and PI4 rewrite (own code, build side)

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Wave 2 of `docs/REWRITE_PLAN.md`: JT4.APP and PI4.APP were sq6emm's icap-sdk apps (GPL, with WSJT-X-derived JT4 code).
They are replaced by one own source, `apps/jt4pi4/digi4.c`, built twice (`apps/jt4pi4/build.sh` -> `JT4.APP`,
`PI4.APP`), on own modules in `apps/common/`. Both stay decoder-panel apps: header mode `JT4` / `PI4`, B-ICAT's
`digi.c` draws the panel, the views, TEXT / CQ / BCN / STOP, as before.

| File | What |
|---|---|
| `apps/common/jt4_msg.h` | JT4 72-bit source encoding (standard messages, 13-character free text), channel symbols, beacon text |
| `apps/common/pi4_msg.h` | PI4 8-character base-38 encoding, channel symbols |
| `apps/common/wspr_fec.h` | (changed) the K = 32 r = 1/2 code, interleaver and Fano decoder take the length; WSPR unchanged (golden output identical) |
| `apps/common/fsk4_tx.h` | TX audio: 4-FSK with exact fractional symbol timing; the PI4 beacon minute (CW ID, carrier) |
| `apps/common/fsk4_rx.h` | the receiver for both modes (capture store, candidates, sync search, soft bits, Fano, SNR) |
| `apps/jt4pi4/digi4_modes.h` | the JT4 A..G and PI4 parameters |
| `apps/jt4pi4/digi4.c` | the app (capture timing, decode lines, QSO, CQ, beacon, logs, ABOUT) |
| `apps/jt4pi4/test/` | host tests: `run_tx.sh` (encoders + TX audio), `run_rx.sh` (receiver), `digi4tx.c`, `digi4rx.c` |

## Sources (all published or measured; no decoder source opened)

* **WSJT-X User Guide 2.7**, section 18.1 (72-bit payload: two 28-bit call fields, 15-bit locator, free-text flag,
  CQ / QRZ in spare call values, reports in place of the locator), 18.2.4 (JT4: K = 32 r = 1/2 code, polynomials
  0xf2d05351 / 0xe4613c47, zero tail, 206 symbols, 4-FSK at 11025 / 2520 = 4.375 baud, symbol = 2 x data + sync, the
  206-bit sync vector), section 7.1 / 7.2 (QSO sequence, 2500 Hz SNR reference, 13-character free text).
* **J. Taylor K1JT, "The JT65 Communications Protocol", QEX Sept./Oct. 2005**, section 4 and appendix A (the call-sign
  count 37 x 36 x 10 x 27 x 27 x 27, 180 x 180 locators, reports -01..-30, CQ / QRZ, 13 characters of text, the 72 bits
  as twelve 6-bit symbols). The paper points to K1JT's Fortran for "arbitrary choices" of packing: **not opened**; those
  choices were measured on the golden TX data instead (below).
* **PI4 specification**, B. Mosgaard OZ2M / K. von der Heide DJ5HG (rudius.net/oz2m/ngnb/pi4.htm): character set,
  base-38 source encoding (42 bits), the code, the 8-bit bit-reversal interleaver (with pseudo code), the 146-bit sync
  vector, symbol mapping, 234.375 Hz spacing, 1/6 s symbols, the one-minute sequence (PI4 0-24.333 s, CW from 25 s at
  12 WPM, 500 ms pause, carrier to 59.5 s).
* Textbook DSP and coding: Proakis (non-coherent FSK, Rician likelihood), Lin / Costello 13.3 (Fano metric),
  Oppenheim / Schafer (FFT, periodogram), J. Max 1960 (uniform quantiser steps for Gaussian input). ITU-R M.1677-1
  (Morse, via `morse.h`).
* **Golden data** (`tests/golden/jt4`, `pi4`; data only, made on the spec side).

## Measured on the golden TX vectors (where the documents stop)

The TX vectors were inverted by hand (strip the sync bit, undo the bit-reversal interleaver, invert the code bit by
bit: the first polynomial has its lowest bit set, so each new input bit = code bit XOR parity of the old register;
the 31 tail bits came out zero for every message, which confirmed the interleaver). From the 72 recovered bits:

* **Call sign** (28 bits): `" K1ABC"` = ((((c0 x 36 + c1) x 10 + c2) x 27 + c3 - 10) x 27 + c4 - 10) x 27 + c5 - 10,
  characters 0-9 = 0-9, A-Z = 10-35, space = 36; a call with the digit in position 2 is padded with a leading space.
  CQ = 262177561 (NBASE + 1), QRZ = NBASE + 2.
* **Locator** (15 bits): ((178 - west edge longitude) / 2) x 180 + (south edge latitude + 90): FN42 = 22632,
  EN37 = 24617. -NN = 32401 + NN, R-NN = 32431 + NN, RRR = 32463, 73 = 32464 (RO = 32462 inferred, not in the data).
* **Layout:** call 1 (28) | call 2 (28) | locator field (16, top bit = free-text flag), MSB first.
* **Free text:** 13 characters of `0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ +-./?` (values 0-41) as three base-42 numbers
  (characters 1-5, 6-10, 11-13); each 28-bit field = 27 bits of text << 1 | one bit of the third number (bit 15 in
  field 1, bit 16 in field 2), its low 15 bits in the locator field with the flag set.
* **Interleaver** = WSPR's / PI4's 8-bit bit reversal.
* **JT4 sync vector:** the radio sends the guide's 206-bit listing **shifted by one symbol** (guide bits 1..205, then
  a 1). The guide's listing was used as the check, the golden data as the truth (TX must be bit-exact). Whether the
  guide's listing or the app is off by one is not decidable from the documents; on-air interoperability with WSJT-X
  JT4 should be checked on the radio day.
* **Report messages are sent with the sync vector inverted** (`W9XYZ K1ABC -12`, `K1ABC W9XYZ R-09`: all 206 sync
  bits flipped; RRR / 73 / locators not). The receiver tries both polarities (`fsk4_mode.flip`).
* Encoder refusals (the numbers today's app prints): -2 a character outside the set, -3 too long, -4 a word that is
  no standard call, -5 locator, -6 message shape; free text that a receiver could take for a standard message (it is
  one, starts with CQ / QRZ / DE, or two calls) is refused with -6 (OWNER_TEST_2026-11-29: "CQ CALL GRID" then goes
  as a standard message). Beacon text = `CALL LOC4`, -5 for a bad locator, -3 when longer than 13.
* PI4's reference encoder (spec): more than 8 characters are cut, other characters become space; the beacon
  refuses them (-3 / -2), as the golden data shows.
* TX audio: 26029 peak (-2 dB FS), 40-sample raised-cosine edges; PI4 CW: dot 800 samples, letter gap 3 dots, word
  gap 5 dots, carrier 5 dots after the last element; the 800 Hz oscillator starts at phase 0 where the frame ends.

## Receiver (`fsk4_rx.h`)

1. **Capture store:** JT4 55 s from second 59 of the previous minute, PI4 29 s from second 58, as today's apps (the
   signal 2 s in). 4-bit samples in 64-sample blocks with a 1/8-octave step (Max's step 0.335 sigma of the block):
   220 KB for JT4, in the app heap. The full-screen view's 112 KB heap: JT4 2-bit (54 s), PI4 3-bit; the SNR report
   adds the quantiser's noise back (+0.45 / +0.13 dB). Lost audio (ring overrun, a late start) is zero-filled so the
   time base holds.
2. **Candidates:** periodogram of symbol-length rectangular windows (two real windows per 2048-point FFT), noise floor
   per 32-bin block (mean of the lower half), score of tone 0 at f = the excess at f, f + df, f + 2 df, f + 3 df on a
   half-bin grid; local maxima above a threshold set on noise (max 1.9 on the golden noise files; threshold 2.2),
   at most 12, strongest first.
3. **Per candidate:** one pass over the capture makes 1/8-symbol complex dumps at the four tone frequencies (8-bit,
   23 KB for JT4). A symbol's tone energies = |sum of 8 dumps|^2 after a correction phasor per dump (frequency offset,
   and a quadratic phase for linear drift). The sync vector is correlated over the start (1/8-symbol steps, DT
   -2 .. +4.5 s JT4, -2 .. +2.5 s PI4) and polarity for offsets -1, 0, +1 Hz, then +-0.5 Hz, drift +-10 Hz (JT4) /
   +-8 Hz (PI4) in quarters, +-0.25 Hz. Choices use the raw sync sum (the normalised one saturates on strong signals
   and picked a 1 Hz offset, 8 dB low SNR, in a first version); the normalised one (> 0.10) gates the candidate.
4. **Soft bits:** the sync bit leaves two tones per symbol; noise per tone from the other two; Rician log-likelihood
   ratio with the signal-to-noise estimate; Fano metrics 8 x (log2 2p - 1/2); Fano decoding (delta 16, 200 000 /
   100 000 moves), retried with the LLRs x 0.6, and at +-1 dump of timing. Checks: the mode's unpacking (JT4: only
   standard calls, CQ, QRZ, locators, reports, RRR, 73, RO, or valid free text), the polarity the message is sent
   with, **not all-zero data** (a decoder two tones above a real signal reads every data-1 symbol as data 0 and the
   rest as noise: the all-zero codeword; seen on PI4 as "00000000" next to every strong decode), no image of an
   earlier decode one to three tones away.
5. **Report:** SNR = decoded tone energy minus noise, over noise, x baud / 2500 Hz; DT against the nominal start; freq
   = tone 0; quality = % of symbols whose hard data bit agrees with the decoded message.

Decode time is limited by the next capture: the decoder's poll callback drains the audio ring between steps and stops
the candidate loop 1.5 s into the next capture (JT4; the next capture then starts late, zero-filled, inside its
pre-roll second). PI4 has 31 s.

## Scorecard (host, `apps/jt4pi4/test/run_rx.sh`, `run_tx.sh`)

| | current decoder | own |
|---|---|---|
| JT4 golden (21 entries, 22 signals) | 19 decoded | **19 decoded, same messages, 0 false; PASS** |
| JT4 SNR vs truth (clean A / D / G at -5 dB) | -7.4 / -6.9 / -5.8 | -5.3 / -5.3 / -5.1 |
| JT4 drift F (+8 Hz), truth -17 | -20.5 | -17.1 |
| PI4 golden (20 entries, 21 signals) | 17 decoded (DT -1.5 s missed) | **18 decoded (DT -1.5 s found), 0 false; PASS** |
| JT4 TX (17 messages x 2 encoders, 5 beacon texts) | | **bit-exact, PASS** |
| PI4 TX (11 messages x beacon / reference encoder) | | **bit-exact, PASS** |
| TX audio against the golden WAVs | | JT4 within 2 LSB, PI4 minute within 4 LSB, same length |
| 2-bit store, 112 KB heap | | JT4 PASS, PI4 (3-bit) PASS |
| 120 synthetic noise / carrier / random-4-FSK captures | | 0 decodes |

Thresholds: JT4G down to -24 dB and JT4A to -23 (current: the same), PI4 down to -23 (current: the same). Host time:
max 120 ms per file (current 100-314 ms), up to 470 ms on QRM captures with 12 candidates.

## App (`apps/jt4pi4/digi4.c`)

* Same panel protocol as today: decode lines `HHMMSS SNR DT FREQ ~ MSG` (HHMM00 = the minute), `@SPOT` per decode,
  `JT4DEC.TXT` / `PI4DEC.TXT` (newest ~2 KB), JT4 QSOs to `ICAPQSO.ADI` through `@QLOG` (MODE JT4, SUBMODE JT4A..G).
* `JT4.CFG`: `sub=A..G` (`#` comments); default G as today's app (the card builder writes `sub=A`).
* JT4: touch a line -> `TX? <reply>` (CQ -> call + locator, locator -> report, report -> R + report, R + report ->
  RRR, RRR -> 73 + log), touch TX? -> grant for the other minute; CQ every other minute (`@QTXC`); BCN every minute:
  `@TXTEXT` (the panel's TEXT keyboard) or `CALL LOC4`, free text, or a standard message when it is one ("CQ ...");
  "beacon: <why not>" in console line 0 (the panel shows it). TX 1.0 s after the minute at 1000 Hz (replies on the
  other station's frequency).
* PI4: BCN = the beacon minute every minute (frame of `mycall`, max. 8 characters; CW `CALL LOCATOR`; carrier to
  59.5 s), tone 0 682.8125 Hz (800 Hz carrier); no CQ / replies (as today).
* ABOUT: the first list line `ABOUT JT4 1.0 - JT4G (JT4.CFG sub=)` / `ABOUT PI4 1.0 - beacon mode`; touching it opens
  the shared ABOUT screen (QR to billytech.org/ham/icom/ic705/jt4 / pi4) when the full screen is free (it is not with
  the 248 KB decoder heap: the emulator printed the address instead), else a compact ABOUT with the QR code in the
  panel (the app takes the panel surface, `bicat_gfx_open`, until a touch, EXIT or 20 s). The panel has no
  title-touch hook for decoder apps (digi.c), hence the line.
* Sizes: JT4.APP image 31 228 B + bss 41 700 B = 72 928 of 81 920 (today 50 316 + 14 212 = 64 528); heap: capture
  226.9 KB of 248 KB. PI4.APP image 23 784 + bss 18 600 = 42 384 (today 31 000 + 13 832 = 44 832); heap: work 20.5 KB
  + capture 119.6 KB. Stack 8 KB classic (as today). Today's apps used the 248 KB heap as work area and wrote the
  capture to the card (`DIGI_CAPBUF`); the own apps write nothing to the card while receiving.

## Independence

No icap-sdk, WSJT-X, golden_build or `tools/build_digi.sh` / `tools/digi_patch` file was opened; the K1JT paper's
Fortran listing (appendix A, the main program only) was read as text but the packing it calls was not available and
not looked for. Where a document did not settle a detail the golden data did (list above). Places where the code
might resemble the original only through the shared specification: the base-37/36/10/27 call count and the
free-text bit layout (fixed by the transmitted bits), the sync vectors and polynomials (published), the Fano
decoder (our WSPR one, from Lin / Costello).

## Emulator smoke test (instance 20, release 20261207-179ba86 card + these apps, random RAM, 2026-12-07)

Booted twice with random RAM (QEMU loader at 0x20000000: seed 1 for the first build, seed 2 after the ABOUT change),
`mycall=K1ABC`, `locator=FN42AA`, `JT4.CFG sub=G`, USB-D 14.074 MHz, apps started by CI-V `12 23`. Audio: the golden
`two_G.wav` / `two.wav` padded to 60 s and started on the guest's second 59, looped. Screens in
`docs/rewrite/jt4pi4_shots/`.

* JT4: the first captured minute decoded both signals on the panel (`165400 -16 0.0 800 ~ K1ABC FN42`,
  `165400 -18 0.6 2000 ~ CQ W9XYZ EN37`; truth -15 / -17 dB, DT 0.0 / 0.6), decode done ~4 guest seconds after :54.
* ABOUT line: the full screen is not free with the 248 KB decoder heap (first build printed the address); the second
  build shows the compact ABOUT with the QR code in the panel, a touch returns to the decode list.
* PI4: 19 consecutive minutes decoded both beacons (OZ7IGY 683 Hz, DB0ABC 1900 Hz, -12..-13 / -15..-16 dB) in the
  panel, the day log, `SPOTS.TXT` and `PI4DEC.TXT`. DT grew from 0.1 to 1.8 s over the 19 minutes: the looped WAV
  drifts against the guest clock (about 0.1 s per minute, an emulator effect). The first minute after the app start
  (the minute the WAV started in) was not decoded; not explained (open item: check on the radio).
* EXIT key: app ended (`app_state` 3), app faults 0, forced stops 0.
* Not exercised on the emulator: transmit (tx=0 on the card), JT4 replies / CQ / BCN, the 112 KB heap (hfview=A).
