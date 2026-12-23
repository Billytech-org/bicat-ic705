# CWDX rewrite: own multi-signal CW decoder (build side, 2026-12-04)

Branch `rewrite/cwdx`. CWDX is rebuilt as Billy G. Alexander's own code: a new decoder core
(`apps/cwdx/cwdx_core.h`), the shared ITU Morse table (`apps/common/morse.h`: B-BIT 2's `CW_TAB`, extended in the
merge with `CW_PRO` (<SN> <HH> <AS> <SK> <KA>) and `cw_rare()`; CWDX had its own table first, the 54 codes were
cross-checked equal before it was dropped), the spot finder (`apps/cwdx/spot.h`), the
app (`apps/cwdx/cwdx.c`) and the settings form (`apps/cwdx/cwdxset.c`). The old `apps/cwdx/` (CWDX core, app, form,
tests) was deleted with `git rm` **without being opened**. The engine on the selected signal stays the CW lab's own
engines NN / FIT / MF (`apps/cwlab`, origin "own" in `docs/provenance.json`); SKIM (EA5JLJ, third party) is out.

## 1. Sources (clean room)

| Read | What for |
|---|---|
| ITU-R M.1677-1 (10/2009), Annex 1 Part I 1.1.1-1.1.3, 2.1-2.4 (fetched from itu.int) | code table, timing 1 : 3, gaps 1 / 3 / 7 |
| Proakis & Salehi, *Digital Communications* 5th ed., 4.1-4.3, 4.5 | matched filter, envelope (non-coherent) detection of on/off keying, halfway decision |
| Oppenheim & Schafer, *Discrete-Time Signal Processing* 3rd ed., 7.1.2-7.2 | Butterworth low-pass by the bilinear transform |
| Cooley & Tukey 1965; J. O. Smith, *Spectral Audio Signal Processing*, quadratic peak interpolation | finder FFT, tone to ~1 Hz |
| ITU Radio Regulations Art. 19 (call sign form), M.1677 Part II 1.1 (CQ ... DE call K) | spot finder |
| our docs: `CWDX_PLAN.md`, `CWDX_HANDOFF.md`, `CW_LAB.md`, `CW_BENCHMARK.md`, `SCOPE_AND_OVERLAY.md`, `APP_LAYOUT.md`, the manual and `docs/manual/screens/08_cw_apps` | behaviour, screens, settings keys, spot format |
| our code: `bicat/sdk/bicat.h`, `bicat/gfx`, `bicat/runtime/digi.c` (@SPOT), `apps/common/about.h` + `qr.h`, `apps/launch/launch.c` (form pattern), `apps/audmon`, `apps/nixie`, `apps/sysmon`, `apps/hell` (panel / input / radio-state use), `apps/cwlab` own files (`cwlab.h`, `cwl_front.*`, `cwl_util.h`, `eng_mf.c`, `eng_nn.c`, `app/cwapp.c`, `app/mem.c`, `build.sh`) | app shell, engines |
| golden data `tests/golden/cwdx` (inputs, expected.json, README) | score, and the generator's timing (measured on `snr_p09.wav`: letter gap 5 dots, word gap 11) |

Not opened: `apps/cwdx/*` (old), `apps/cwlab/skim/*`, `eng_skim.c`, the old `eng_cwdx.c` (replaced unread),
`cwl_lm.h`, `apps/bbit/*`, `icap-sdk`, `golden_build`. Build: the own app glue from main (`apps/common/app_api.h`
via `-DBICAT_OWN_API`, `app_start.S`, `app.ld`, `tools/mkapp_own.py`); the first builds on this branch used the ICAP
SDK's stub / link script / packer as tools (not read), before the merge.

## 2. Finder (which tones are CW signals)

- 512-point FFT, Hann window, every 256 samples (32 ms, 15.6 Hz bins, 0-3000 Hz kept); per bin a ~0.8 s average of
  the power P and of P^2 (averages started from zero are bias-corrected).
- Every 8 frames (0.256 s), in the decode window: a bin is a candidate when it is a local maximum over +-2 bins,
  `det_db` (6 dB) over the window's median, and **keyed**: E[P^2] / E[P]^2 exceeds the value a steady carrier at
  the same level over noise gives, 1 + (2r - 1) / r^2 (r = level / floor; noise power is exponential, a carrier
  plus noise non-central), by 0.25. Carriers and birdies stay out.
- A candidate seen in two searches in a row becomes a channel, strongest first, >= 40 Hz from other channels; tone
  from a parabola through the log power of the peak and its neighbours.
- Retire: no character for 20 s (8 s if it never printed), left the window, or ran onto another channel.

## 3. Channel (one per signal, up to 24)

- NCO (complex rotator, renormalised) -> 16-sample sum -> 500 Hz ticks (the sum's zeros sit on the alias
  frequencies); **4th-order Butterworth low-pass** on I and Q (two biquads, Q 0.541 / 1.307), cut-off
  `0.55 / dot` (matched to the measured speed, redesigned when the dot changes > 12 %); envelope |I + jQ|.
- AFC: the phase step of the filtered signal during key-down well above the noise moves the NCO (0.3 %/tick,
  +-40 Hz from where the channel opened).
- **Replay**: the last 2 s of audio are kept (shared ring). A new channel first measures them with three filters
  (dot 7 / 14 / 28 ticks, i.e. ~60 / 30 / 15 WPM): levels (25th / 92nd percentile of the envelope), marks and gaps,
  a speed by 2-means of the marks (dash - dot = 2 dots) or, with one kind of mark only, from the gaps between them,
  and how well marks and gaps fit 1 : 3 timing (mean squared log error). The best-fitting speed wins; then the
  2 s are replayed through the decoder, so the start of the transmission is read. Without a speed yet the channel
  waits and probes again at the next searches (forced after 6).

## 4. Slicer, timing and letters

- Levels: mark level follows the envelope during marks, rises at once on a stronger peak, decays slowly; noise
  level follows the envelope during gaps (falls fast, rises slowly). Decision **halfway in amplitude** with
  +-8 % hysteresis; a change must last 0.12 dot (min 2 ticks).
- Squelch: mark / noise >= `sql_db` (12 dB, -2 dB to close) **and** the last 8 marks and gaps fit the timing
  (fit < 0.25 to open, > 0.4 closes): noise after a signal ends stops printing within a few marks.
- Timing: the slicer lengthens marks and shortens gaps by the same amount, so the unit is taken as
  (dash - dot) / 2 and (dot + inner gap) / 2, averaged; dot / dash / inner-gap lengths are updated only from
  confidently decoded letters (decision-directed). Letter gap = the lower quarter of the last 8 gaps between
  letters or words (most are letter gaps); word space when a gap exceeds max(1.55 x, x + 2.2 dots) of it, so both
  ITU spacing (3 / 7) and wide spacing (5 / 11, as B-BIT's keyer and the golden generator send) work.
- Speed watchdog: every 4 marks the last 16 raw marks are clustered again; a speed that fits much better (and the
  channel is not squelched) replaces the one in use; if nothing fits for 3 checks the filter is widened.
- Letter decision at the letter gap: every table entry with as many elements, cost = sum of
  (ln(observed / ideal))^2 / (2 x 0.35^2) over marks (ideal 1 or 3 dots) and inner gaps (ideal 1), plus a small
  prior (figures 0.6, ? / = + . , 1.5, other signs 3.5). Also tried: a dropout inside a dash (merge over the
  shortest gap, +2.5), a noise mark (drop the shortest mark, +3), two letters (split at the longest gap, cost of
  that gap as a letter gap, +1). The cheapest hypothesis is printed.

## 5. Results

Golden scorecard (`python3 tests/golden/check.py cwdx`, defaults 300-2700 Hz, det 6 dB, sql 12 dB, 24 channels,
256-sample feeds; CER = semi-global edit distance, key-down SNR in 2500 Hz):

| group | current (old CWDX) | rewrite |
|---|---|---|
| snr +9 .. -3 | 0-2.8 % | **0.0 %** |
| snr -5 | 11.9 % | **0.0 %** |
| snr -7 | 20.2 % | **17.4 %** |
| snr -9 | 58.5 % | **35.8 %** |
| multi (crowded_10, close_60hz, strong_weak) | 3.0 % | **0.0 %** |
| speed (8-55 WPM) | 3.7 % | **0.0 %** |
| drift (+-10 Hz) | 0.0 % | 0.0 % |
| band edges (250 / 320 / 2680 / 2800 Hz) | 74.0 % | 47.9 % (2680 now decoded; 250 / 2800 are outside the window) |
| noise only | 0 characters | 0 characters |
| clean_5sig | 100 % (the golden file is silent: peak 0) | 100 % |

RESULT: PASS. Independent check on signals from our own generator (`apps/cwdx/test/gen.py`: 3-8 stations, 12-45 WPM,
ITU or wide spacing, +-8 % hand-keyer jitter, drift, 2 x 24 files of 40 s; `score.py`): CER 0 % down to -2 dB,
1-2 % at -4, 8 % at -6, 24-26 % at -8, 65-69 % at -10 dB; 0 characters in 60 s of noise. The parameters (filter
0.55 / dot, minimum run 0.12 dot, spread 0.35) were chosen on both sets together.

Host cost (gcc -O2, Xeon D-1541): 1.7 ms per second of audio with 10 signals (crowded_10). The CW lab measured the
NN engine at 9.5 ms and SKIM at 4 ms per second for one signal.

## 6. App (unchanged behaviour)

Half-screen B-ICAT panel (480 x 120), as the manual's screens: title `CWDX  n sig  lo-hi Hz` + SET / WIN /
ENG x / EXIT; tag row (last `tag=` letters of each signal at its tone: on Icom's scope via `bicat_scope_x(tone,
pitch)` when it is shown, else on the waterfall's 0-3 kHz scale; overlapping tags: the leftmost is labelled, the
selected one always); waterfall from the decoder's own spectrum (no second FFT); four lanes (selected first, green,
with the engine's copy and its name; then the most recently active). `bicat_scope_panel(1)` keeps the panel under
Icom's scope. Touch: tag / waterfall / lane = select (the selected one again = automatic: the signal printing
most), title text = ABOUT (shared `about_show`, QR to `https://billytech.org/ham/icom/ic705/cwdx`). WIN cycles
300-2700 / 400-1200 / 500-1000 / 200-3000 Hz; ENG cycles NN / FIT / MF / OFF (NN only with CWNN.BIN; SKIM removed);
SET starts CWDXSET.APP. CWDX.CFG keys unchanged: `lo hi det sql maxch eng tag pitch spots` (an old `eng=SKIM` reads
as the default). Daily log: `CWDX <tone> <WPM>: text` per signal (a line per ~60 characters or 5 s of quiet).
Spots: `CQ [CQ] [DX|POTA|SOTA|...] [DE] <call>` / `TEST <call>` -> `@SPOT` -> SPOTS.TXT,
`CW <call> CQ <wpm>WPM tone <Hz> pitch <Hz> CWDX`, once per call and 10 minutes (17 host cases, `test/t_spot.c`).

ABOUT: B-ICAT refuses the full screen while an app holds the large heap (`screen.c`: heap_t2 -> ICAP_E_BUSY, seen
in the emulator), so CWDX draws its ABOUT in the panel (text, version, the manual's QR code from `qr.h`; the decoder
keeps running; any touch or EXIT returns). With the small heap it uses the shared `about_show`. CWDXSET (20 KB
stack, full screen) has an "About CWDX (touch)" line that opens `about_show`.

## 6b. Emulator smoke test (instance 15, release 20261204-bbb1cc0 + this card)

CW, 14.030 MHz, `crowded_10.wav` (10 stations, 12-39 WPM, -3..+9 dB) injected (looped). Screens in
`docs/rewrite/cwdx_shots/`: `01_cwdx` (11 signals, lanes decoded), `02_scope` / `03_scope_span` (M.SCOPE on: the
panel stays under Icom's scope, tags at dial + (tone - pitch), +-25 kHz and +-2.5 kHz spans), `04_second_loop`,
`08_cwdxset` (SET -> form), `09_back_from_set` (form EXIT -> CWDX again), `10_exit` (EXIT -> Icom's screen).
Daily log: all ten messages, e.g. `CWDX 1307 24: VVV CQ TEST DL1ABC DL1ABC`, `CWDX 914 18: VVV QRZ DE VE3NEA PSE K`;
SPOTS.TXT: K1ABC, JA1XYZ, K5ZD, DL1ABC, W1AW (one false `4VV` at the loop junction: the call rule now needs a
letter after a digit). No fault in the log; app stack high-water 5.3 KB of 12 KB. The full-screen ABOUT was refused
(large heap), hence the panel ABOUT: `05_about_panel` on the final build (own glue): text, version, QR code.

## 7. Sizes

| | |
|---|---|
| CWDX.APP | 48.8 KB file; text 44.5 KB, rodata 2.7 KB, data 48 B, bss 11.6 KB = 58.9 KB image + bss, + 12 KB stack = 71 KB of the window (old: 84 KB); stack high-water 5.3 KB (emulator) |
| CWDXSET.APP | 9.7 KB file; 15.4 KB image + bss, 20 KB stack |
| heap | decoder `struct cdx` 61.8 KB (24 channels x 432 B, 2 s audio ring 32 KB, replay 8 KB, FFT 7 KB) + engine state (largest, FIT ~48 KB) + CWNN.BIN 63.6 KB = ~174 KB of the 248 KB large heap; with the 96 KB heap: decoder only (ENG OFF) |

Memory moves (for `MEMORY_MOVES.md`): none in the runtime; CWDX's decoder state grows from 22 KB to 62 KB in the app
heap (the 2 s replay ring), the app image shrinks 15 KB (gfx_shared, no SKIM).

## 8. Not done / open

- On-air check (real fists, QRN, fading) - the golden and own sets are synthetic machine / jittered CW.
- CPU on the radio with 24 signals + NN (SYSMON): estimated 2-4 % for the decoder from the host timing.
- The engines' own front end replays its own 2 s; with the decoder's ring both are kept (memory could be shared).
- CWDXSET SAVE with nothing changed wrote no CWDX.CFG in the emulator (the form may report SAVE only when dirty);
  saving an edited value is not tested.
- (fixed) In the emulator some lanes / tags showed a single "?" glyph: a letter of 10 elements (noise) let the gap
  after it be stored one past the element array, over the first byte of the channel's text (a control character,
  drawn as "?"). Reproduced on the host by dumping `ch.txt`; the gap now forces the letter decision first.
  Re-checked in the emulator on the final build: `11_final_build` (full text in every lane, EXIT clean, no fault).
