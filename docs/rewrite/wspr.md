# WSPR rewrite (own code, build side)

Branch `rewrite/wspr`. Replaces sq6emm's ICAP WSPR app (a port of WSJT-X wsprd, GPL-3.0) with Billy G. Alexander's
own decoder, encoder and app. Clean room: written from the published protocol description, textbook DSP and the
golden data only; no WSJT-X / wsprd / icap-sdk WSPR source was opened (see "Independence" below).

| File | What |
|---|---|
| `apps/common/wspr_msg.h` | message source coding: types 1 / 2 / 3, text in / text out, 15-bit call hash, heard-call table |
| `apps/common/wspr_fec.h` | K = 32 r = 1/2 convolutional encoder, interleaver, sync vector, Fano sequential decoder |
| `apps/common/wspr_rx.h` | receiver: front end, search, sync, coherent soft bits, Fano, subtraction, SNR |
| `apps/wspr/wspr.c`, `build.sh` | the app (WSPR.APP): views, BAND, BCN beacon, ABOUT, logging |
| `apps/wspr/test/wsprhost.c`, `wsprtx.c`, `run_golden.sh` | host tests on `tests/golden/wspr` (checker JSON) |

## Sources

- G4JNT, *Non-normative specification of WSPR protocol* (2009): 50-bit block (28-bit call N, 15-bit locator +
  7-bit power M), call alphabet and mixed radix, locator formula, power values 0..60 ending in 0 / 3 / 7, the
  compound-call (type 2) and hashed-call (type 3) extensions, the K = 32 r = 1/2 code with the Layland-Lushbaugh
  polynomials 0xF2D05351 / 0xE4613C47, 31 zero tail bits, bit-reversal interleaving, the 162-bit sync vector,
  symbol = sync + 2 x data, 4-FSK at 12000 / 8192 Hz spacing and symbol rate, start 1 s after the even minute.
- K1JT, WSPR 2.0 user guide / WSJT-X user guide: SNR in 2500 Hz, DT, drift, `<...>` for an unknown hash, 6-character
  locators with type 3.
- J. W. Layland, W. A. Lushbaugh, IEEE Trans. Commun. Technol. COM-19 (1971): the code.
- R. M. Fano, IEEE Trans. IT-9 (1963); S. Lin, D. J. Costello, *Error Control Coding*, 2nd ed., section 13.3: the
  Fano algorithm (threshold, tightening on first visit, look forward / look back) and the Fano metric
  log2(P(r|c) / P(r)) - R.
- B. Jenkins, `lookup3.c` hashlittle() (2006, public domain): the call hash, seed 146, 15 bits.
- A. V. Oppenheim, R. W. Schafer, *Discrete-Time Signal Processing*: polyphase rational resampling, window-method
  FIR design (Blackman), radix-2 FFT. J. G. Proakis, *Digital Communications*, 4th ed.: non-coherent FSK (Rician
  likelihood with I0), coherent orthogonal FSK likelihood, decision-directed carrier recovery.
- Golden data `tests/golden/wspr/` (inputs, expected outputs, TX tones): used to check the type 2 / 3 field layout
  and the hash, and to calibrate the SNR report (see below).

## Encoder

Text to 50 bits (`wspr_pack_text`): type 1 `CALL GRID4 DBM`, type 2 `PFX/CALL DBM` (prefix 1-3 characters, base 37,
right-aligned) or `CALL/X` / `CALL/NN`, type 3 `<CALL> GRID6 DBM` (the locator rotated by one character and packed as a
call; M = 128 x hash + 64 - (dBm + 1)). Type 2: M = 128 m + dBm + 1 + nadd + 64 with m >= 32768 folded (nadd = 1);
suffix m = 60000 + value (one character), 60036 + NN (two digits: **not in the golden data, layout chosen so it cannot
collide with the one-character suffixes; to check against a real station**). Power goes in as given (0..63), as the
golden vectors require (`61` and `1` are sent unchanged). Error codes as the golden vectors (-5 locator, -6 message).
Encoder: register shifted left, parity of register AND polynomial 1 then 2; interleave by 8-bit bit reversal.
**Golden TX: 29 messages bit-exact** (`check.py wspr --tx`: PASS).

Beacon audio: phase-continuous 4-FSK from `tone.h` (accumulating fractional samples, so 162 x 682.667 ms is exact),
centre `txhz` (1500 Hz default, 1410-1590), 5 ms ramps, first symbol 1.0 s after the even minute.

## Receiver

1. **Front end (real time).** Complex mix of the 8 kHz audio by -1500 Hz (16-entry table, 1500 / 8000 = 3 / 16),
   polyphase resampler x 3 / 64 to 375 Hz (960-tap Blackman windowed sinc at 24 kHz, cutoff 187.5 Hz, flat to
   +-118 Hz, 320 taps per output). 375 Hz gives exactly 256 samples per symbol. Stored as **6-bit block-floating
   I/Q** (64 samples share an exponent): 114 s = 42752 samples in 64,796 B. The exponents of the first packing are
   kept (668 B) for the noise budget (step 7).
2. **Search.** Average spectrum (512-point FFT, Hann, hop 256, 0.732 Hz bins). Noise floor = 20th percentile of the
   +-110 Hz band x 1.07 (the percentile's ratio to the mean for this averaging, measured on noise). Candidates:
   local maxima of the sum of the 4 tone bins (-3, -1, +1, +3 half-tone bins) above 0.08 x the floor, at most 48,
   strongest first, inside 1390..1610 Hz.
3. **Per candidate: decimation.** Mix to 0 Hz, 161-tap Blackman low-pass (9 Hz), decimate by 16: 23.4375 Hz, 16
   samples per symbol, 2672 samples as int16 I/Q (10.7 KB).
4. **Coarse sync.** For drift 0, +-2, +-4 Hz and frequency offsets in 0.2 Hz steps: 4-tone correlations at every
   quarter symbol, then the sync vector's correlation (sum of +-((P1 + P3) - (P0 + P2)), normalised) for start
   times -5..+6 s. **Fine sync**: drift (0.5 Hz, then 0.25 Hz), frequency (0.05, then 0.025 Hz), start (1/16 symbol),
   maximising sum(max power of the sync parity - max of the other parity).
5. **Carrier recovery.** WSPR is continuous-phase 4-FSK with h = 1: every symbol starts with the same carrier phase
   (tones at half-integer offsets add pi per symbol, removed). The stronger allowed tone of each symbol is taken as a
   carrier sample; for drift corrections -0.75..+0.75 Hz the dechirped 162-sample sequence goes through a 512-point
   FFT and the peak gives the residual frequency (resolution 0.003 Hz). This step is what made the decoder work at
   threshold: it took -29..-31 dB from 9 to 29 of 30 decodes.
6. **Soft bits, Fano.** Coherent: carrier phase from a +-10 symbol window (decision-directed, 2 soft iterations),
   per-tone phase corrections (they absorb a timing offset), LLR = 2 A (y1 - y0) / N for the two tones the sync bit
   allows. Fano metric log2(2 P) - 1/2 per code bit, x 8, threshold step 16, 60,000 moves. If that fails: non-coherent
   Rician LLR. Checks: message must unpack (call / locator / power valid), at least 100 symbols in the record, energy
   at the decoded tones.
7. **Subtraction, second pass, SNR.** Each decode's model (tones, coherent amplitude, per-tone phases, carrier phase as
   a quadratic fitted to the +-8 symbol phase) is subtracted from the store after the pass, all at once (one repack
   per block: repacking after every single subtraction piled up 6-bit quantisation noise). Then a second search
   finds signals next to strong ones (the 4 Hz pairs of `multi`). The final noise floor comes from the residual,
   minus the storage's quantisation noise (from the block exponents: step^2 / 12 per part). SNR = 0.4 x coherent
   estimate (amplitude against the neighbours' carrier phase, leave-one-out) + 0.6 x spectral estimate (power of the
   +-5 bins over the floor) + 0.16 dB, in 2500 Hz: 10 log10(Es / N0) - 32.32 dB. The 0.4 weight and 0.16 dB were
   fitted on the golden decodes (the two estimates have partly independent noise; the blend tracks the reference
   decoder best, worst case 0.87 dB). With the quantisation term the reports match the truth at high SNR within
   0.05 dB.
8. Duplicates (same text within 3 Hz) once; a type 3 decode whose call becomes known later in the same period is
   listed again with the call (as the reference decoder does).

## Scorecard (host, `apps/wspr/test/run_golden.sh`)

```
group                               current     cand  false  missing
clean                                    16       16      0        0
snr -10 .. -29                     10 each  10 each      0        0
snr -30                                   9       10      0        0
snr -31                                   7        9      0        0
snr -32                                   2        9      0        1
snr -33                                   0        3      0        0
snr -34                                   0        0      0        0
multi                                    19       19      0        0
dt                                        8        8      0        0
drift                                    12       12      0        0
edge                                      2        2      0        0
noise                                     0        0      0        0
RESULT: PASS (decoder), PASS (TX bit-exact)
```

50 % point about **-32.5 dB** (reference: -31.5 dB). Host time 0.05-0.4 s per period (-O2), about 20 % more at -Os.

## App

Native B-ICAT app (20 KB stack: the 96 KB carve heap gives 76 KB, of which the decoder takes 75.5 KB, and the full
screen stays available for the full view and ABOUT). Views as the decoder panel: half screen LIST (6 lines) or WF
(call tags, waterfall strip, 4 lines), full screen (tags, waterfall, scale with the TX marker, 5 lines, EXIT app).
Title strip `WSPR <dial kHz>` + state, buttons BAND (short: next band; hold 0.7 s: list) / VIEW (LIST -> WF -> full;
HALF back) / BCN / STOP; **touch the title text: ABOUT** (shared `about_show`, QR to billytech.org/ham/icom/ic705/wspr).
Decode lines `HHMM SNR DT RF-MHz DRIFT MESSAGE`, also to the daily log (`WSPR ...`) and `@SPOT` (SPOTS.TXT with
spots=1). Per period a log line `WSPR period: N decodes, T ms`. BCN: `CALL LOC4 dBm` (BICAT.CFG mycall / locator;
optional `WSPR.CFG`: `dbm=`, `txhz=`), transmitted every other period, STOP aborts. Decoding stops 2 s into the next
period (the strongest candidates come first); audio missed while busy is filled with silence so times stay aligned.

Differences to the old app: CQ button gone (WSPR has no QSO; it did nothing); BAND tunes through `bicat_tune`, which
the runtime allows only for BEAST.APP today, so BAND shows "tune not allowed" until the lead / owner adds WSPR.APP
to `x_tune` (svc.c, one line); Icom-scope tag view (C) and the ICOM SCOPE sweep (B) are runtime features of the
ICAP decoder panel and are not in this app; the waterfall spans 0-3000 Hz (as the panel).

## Independence

Only the published documents above, our own code (`bicat/`, `apps/common/`, FT4's `ft4.c` UI as a model) and the
golden data were read. `bicat/sdk/icap.h` (third party, MIT) is compiled in through `bicat.h` as in every app but was
not opened; the build uses icap-sdk's `icap_start.S`, `app.ld`, `mkapp.py` (run, not read) like the other own apps,
until the ICAP glue rewrite lands. Values recalled rather than read from a document during the work: the sync vector
(checked against the golden tones: identical), the two polynomials, the lookup3 mixing (checked: both golden hashes).

## Emulator smoke test (instance 13, release 20261204-bbb1cc0 + this WSPR.APP, 2026-12-04)

Card: the release SD card with this `WSPR.APP`, `t2exec=1`, `mycall=N0CALL`, `locator=EM73TU`, `spots=1`. 14.0956 MHz.
Started with `emu_local.py launch 13 WSPR` (CI-V 12 23; the launcher was opened and shown, WSPR is on its page 2).
`snr_m22.wav` (10 signals at -22 dB) played into the receive audio from 2 s before an even minute.

- **10 of 10 decoded** on screen and in the daily log, `WSPR period: 10 decodes, 1590 ms` (guest time; QEMU runs
  with a fixed instruction count, so this is roughly the radio's time; noise-only periods 38-460 ms, the first
  partial period with the emulator's test tone 6.8 s). Frequencies within 0.1 Hz, DT = truth - 2 s (the early
  start). SNR reads -25..-28 dB: the injected audio passes the emulator's resampling and Icom's AF chain, so the
  in-band SNR differs from the file's -22 dB (not a decoder difference: the host run of the same file is within 0.3 dB).
- VIEW: LIST -> WF (waterfall strip) -> full screen; title text -> ABOUT with the QR code; any touch back; EXIT app
  returns to Icom's screen. No crash or fault in the log.
- Screenshots: `docs/rewrite/wspr_emu/` (01 launcher, 02 start, 03 decodes, 04 WF view, 05 full screen, 06 ABOUT,
  07 after EXIT).

Not tested in the emulator: BCN transmit (needs tx=1 and the TX recording path), BAND (expected "tune not allowed"
until the runtime permits WSPR.APP).

## Merge note (lead, 2026-12-04)

The card (`tools/mkcard.py`) still ships the old sq6emm WSPR.APP. Switching it to this app is an owner decision, because
this app loses call tags on Icom's scope and the ICOM SCOPE sweep, and BAND needs `x_tune` allowed for WSPR.APP in
`bicat/runtime/svc.c`. The switch is one line in mkcard.py:
`'WSPR.APP': (A('wspr', 'WSPR.APP'), 'WSPR-2 receiver + beacon (own code, apps/wspr; docs/rewrite/wspr.md)')`.
