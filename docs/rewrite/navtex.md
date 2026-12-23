# NAVTEX rewrite (own code): SITOR-B receiver

Branch `rewrite/navtex`. Replaces `apps/navtex/` (OpenX6X00's `sitorb.c`, LGPL-2.1, plus a GPL `navtex.c`) with
Billy G. Alexander's own code, written on the build side of the clean room (`docs/REWRITE_PLAN.md`): the old
`apps/navtex/` files were deleted unopened, no fldigi or other SITOR / NAVTEX decoder was read. Sources used: the three
ITU-R recommendations below, the golden data (`tests/golden/navtex/`, inputs and expected outputs only), the manual
(`docs/manual/BICAT_USER_MANUAL.md` 3k, `docs/manual/screens/17_navtex/`), our own apps (POCSAG, WEFAX, SSTV, HELL)
for the B-ICAT app pattern, and the running NAVTEX.APP of release 20261204-bbb1cc0 observed as a black box on
emulator 16 (screen and log only).

| File | What |
|---|---|
| `apps/common/navtex_rx.h` | the receiver: 8 kHz s16 in, characters out (header-only, no libc / libm / malloc, ~3 KB state) |
| `apps/navtex/navtex.c` | the app: screen, buttons, HALF, ABOUT, daily log |
| `apps/navtex/build.sh` | build (Arm GNU 13.3, B-ICAT gfx through `gfx_shared.c`) |
| `apps/navtex/test/nvxhost.c` | host test: WAV -> character stream (`-v`: lock / drop trace) |
| `apps/navtex/test/run_golden.py` | all golden inputs -> the checker's JSON |
| `apps/navtex/test/mknvx.py` | our own SITOR-B signal generator, written from M.476 / M.625 |
| `apps/navtex/test/stress.py` | tests beyond the golden set (SNR sweep, phasing orientation, tune-in, clock error, offsets, long noise) |

## Specifications

- **ITU-R M.476-5** (1995), Annex 1: s.1.2-1.4 (100 Bd, F1B / J2B, 170 Hz shift; B = the higher frequency),
  s.2 Table 1 (32 traffic signals, 7-unit constant-ratio 4B/3Y code, letter and figure case) and Table 2 (service
  signals: idle alpha = phasing signal 1 = BBBBYYY, signal repetition RQ = phasing signal 2 = YBBYYBB, idle beta =
  BBYYBBY), s.3.2 mode B (DX, four other signals, RX: 280 ms time diversity; phasing; CBRS prints the unmutilated copy).
- **ITU-R M.625-4** (2012), s.4: s.4.2 time diversity, s.4.3 "use the unmutilated one; both unmutilated but different
  = mutilated", s.4.4 phasing (phasing 2 in DX, phasing 1 in RX; lock on the pair plus two more), s.4.6.1 CR LF before
  the traffic, s.4.6.2 phasing pairs during breaks, s.4.6.7 end: idle alpha in DX, stand-by after two of them.
- **ITU-R M.540-2** (1990), Annex II: ZCZC B1 B2 B3 B4 (area, message type, serial) ... NNNN; s.7 redundant letter /
  figure shifts; s.10 sender tolerance +-10 Hz.
- Detection theory (non-coherent FSK matched filter, soft combining of diversity branches): textbook material, e.g.
  Proakis, *Digital Communications*. No code from anywhere.

## Algorithm (`navtex_rx.h`)

1. **Front end.** Two complex mixers at centre +- 85 Hz (centre 1000 Hz + AFC; REV swaps them), 1 ms partial sums,
   a 10 ms boxcar from the last ten partial sums (the matched filter of one element, no running-sum drift),
   evaluated every 1 ms. Soft element `d = |M|^2 - |S|^2` (the low-SNR form of the non-coherent FSK LLR; measured
   better than `|M| - |S|`: 45 % against 54 % CER at -10 dB on the stress set).
2. **Element timing.** Per 1 ms phase a running mean of `|d|` (time constant ~100 elements), largest at the element
   centre. The sampling instant moves 1 ms towards the best phase: at any element in stand-by, at most every 10th
   element when locked (M.476 s.1.2: senders hold 30 ppm; 300 ppm still decodes).
3. **AFC.** The phase advance of the boxcar outputs over 10 ms, smoothed; applied every 10 elements only when the
   tone is coherent (`|q| > 0.5 x power`), +-60 Hz. +-40 Hz offsets decode as 0 Hz.
4. **Framing.** Every element ends a slot of one of 14 alignments (7 element phases x DX / RX). For alignment
   `k = n mod 14` the pair (DX slot ending 35 elements back, RX slot ending now) gets a fit:
   max over the 35 constant-ratio signals of corr(DX, c) + corr(RX, c), and the phasing pair in either orientation,
   divided by sum |d| (1.0 = perfect). Running mean per alignment, plus the rate of phasing pairs.
5. **Lock.** Stand-by -> SYNC when the best alignment has phasing pairs (rate > 0.5) and stands 0.06 above every
   other alignment except its DX / RX twin and 0.10 above their mean; or, tuned in during traffic, when its
   repetition fit is > 0.85, 0.05 above the neighbours (one element off they still share 6 of 7 elements), 0.20
   above the mean and 0.15 above the twin, three checks running. After a phasing lock the twin is undecided until the
   traffic repeats (one of the two 0.12 ahead); then everything since the last phasing pair is decoded from the
   5 s history, so nothing is lost to the decision.
6. **Decoding.** Soft maximum likelihood over the 35 signals with the DX and RX correlations summed: with one clean
   copy this is M.625 s.4.6.5's choice, with both copies hurt it still finds the likeliest signal. ITA2 letter /
   figure shift; CR dropped, LF = `\n`. Figure case F G H D J (unassigned / WRU / bell, never in NAVTEX text) means
   the letter shift was lost: back to letters.
7. **Hold-back.** Characters wait in a 24-character queue until three confident ones come in a row (fit >= 0.8
   and the alignment clear of the crowd); a stand-by drops the queue. This removes false-lock text on noise and the
   tail after a signal fades, and costs no delay on a good signal.
8. **End.** Two idle alpha (M.625 s.4.6.7.2) or two phasing pairs after at least four printed signals -> stand-by
   (the queue is printed). Also stand-by when the alignment's fit sinks to the mean of the others for 13 decodes
   (signal gone), and re-alignment if another alignment is 0.10 better for 9 decodes (element slip).

### Found on the way

- **The golden generator sends phasing the other way round** from M.476 s.3.2.1.2 / M.625 s.4.4.2 (alpha in DX,
  RQ in RX): with phasing read by the book the traffic repeats on the twin alignment. The receiver accepts both
  orientations and lets the traffic repetition decide DX / RX, so it decodes both (`stress.py`: `swap` = book
  orientation in our generator, golden = the other). Worth a look at `mknavtex.py` on the spec side.
- **All seven rotations of idle alpha are valid letters** (A Z O CR V K): an element slip during the idle tail prints
  KKKK... or AAAA. The steadier timing (point 2) and the stricter re-alignment rule fixed it in the stress set.

## Scorecard (`python3 tests/golden/check.py navtex`)

| group | current CER | new CER |
|---|---|---|
| clean | 2.5 % | 0.0 % |
| snr +10 .. -2 | 3.7 - 9.1 % | 0.0 % |
| snr -4 | 15.9 % | 0.0 % |
| snr -6 | 45.5 % | 0.0 % |
| snr -8 | 30.5 % | 3.7 % |
| snr -10 | 100 % | 35.1 % |
| snr -12 | 100 % | 50.0 % |
| offset +-10 / +-30 Hz | 7.3 % | 0.0 % |
| drift +-6 Hz | 7.3 % | 0.0 % |
| reverse (REV) | 8.5 % | 0.0 % |
| reverse with NORM, noise x 3 | 0 chars | 0 chars |

RESULT: PASS. The current decoder's 2-7 edits at good SNR were end-of-message junk (`NNNN\nN\n...`); the new one stops
cleanly on the end signal.

`stress.py` (our generator, 5 seeds per SNR): 0 % to -6 dB, 4 % at -8, 35 % at -10, 89 % at -12; book phasing 0 %;
tune-in at -3 dB decodes from the first full line (the 12.5 % is the partial header line it also prints); 300 ppm
clock 0 %; +-40 Hz 0 %; three messages back to back with phasing breaks 0 %; REV 0 %; 2 x 10 min noise, both
polarities: 0 characters.

## App (`navtex.c`)

Same screen as 0.1 (`docs/manual/screens/17_navtex/01_rx.png`): title bar "NAVTEX", frequency in kHz and mode, the
filter (touch: RX pop-up), HALF, "?" (touch the title: ABOUT with the QR code to
`https://billytech.org/ham/icom/ic705/navtex`); 11 text rows (finished lines white, the line being received orange,
58 characters, wrapped; empty lines skipped); buttons NORM / REV, CLEAR, EXIT. New: the free button slots show the
receiver state ("SYNC +2 Hz" green, or "listening"). HALF: the last lines in Icom's panel; a touch there returns.
Every finished line goes to the daily log through `icap_decode_out` as `NAVTEX <line>`. Audio: ICAP's 8 kHz.

## Sizes

| | old 0.1 | new 0.2 |
|---|---|---|
| NAVTEX.APP file | 17 632 B | 18 884 B |
| code (text) | - | 18 084 B (app_main 12 KB: about / QR / gfx calls inlined) |
| RAM (bss) | 28 KB calloc pool + app | 9 080 B (receiver 2.7 KB, text 2.3 KB, QR scratch 3.3 KB, audio 1 KB) |
| stack | 20 KB reserved | 20 KB reserved (receiver < 1 KB per call) |

Memory move for `docs/MEMORY_MOVES.md`: the 28 KB calloc pool (bss) of 0.1 is gone; no heap at all.

## Emulator smoke test (instance 16, release 20261204-bbb1cc0 + this NAVTEX.APP, 2026-12-04)

Screenshots in `docs/rewrite/navtex_img/`: `00_launcher`, `01_start` ("listening"), `02_about` (QR to the manual
page), `03_rx` (message arriving, SYNC +1 Hz), `04_rx_end` (NNNN, then back to "listening", no junk), `05_half`,
`06_full_again` (next pass of the looped signal locking again), `07_exit` (Icom's screen). Signal:
`emufarm/stim/navtex_emu.wav` (looped). Daily log `LOGS/261205.TXT`: `06:38:17 NAVTEX 14100.00 NAVTEX RADIO
NAVIGATION WARNING. NIL.` etc., the same form as 0.1 (checked by running 0.1 on the same instance first). No crash
file, no fault in `live.log`. After the test two cosmetic changes were made and not re-run on the emulator (a boot
costs ~9 min here): "-0 Hz" shows as "+0 Hz", and EXIT no longer logs the unfinished line (0.1 did not either).

## Not done / open

- On-air check (518 kHz) still pending, as for 0.1.
- B1 / B2 filtering and "print each message once" (M.540 Annex II s.2.1, s.4) are not implemented; neither was in 0.1.
- No selective B-mode (SBRS, inverted 3B/4Y): NAVTEX does not use it.
