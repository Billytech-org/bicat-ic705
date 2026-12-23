# Own Codec 2 and FreeDV 1600: journal (build side)

This journal follows the method of `docs/rewrite/vocoder/JOURNAL.md`: published descriptions first, then black-box
measurement on the golden data for everything they leave out. The build side never opened the codec2 source tree,
`apps/common/c2enc.h`, `c2dec.h`, `fdv1600.h`, `apps/freedv/` or any harness that compiles them
(`CLEANROOM_LOG.md`). Figures are in `img/`, the scripts that made them in `tools/c2own/`.

Golden data used (spec side, 2026-12-04): `tests/golden/freedv/` = the current FreeDV app's transmitter on
`speech_16s.wav` (Harvard sentences, Open Speech Repository) with channel variants, the reference `freedv_api`
transmitter on the same speech, `tx/tx_expected.json` (per frame: the 52 codec bits and the DQPSK phase quadrants of
all carriers after both symbols), and `codec2/c2_expected.json` (the current Codec 2 encoder's 1300 and 3200 frames
for the speech) with the current decoder's output `dec_1300.wav`, `dec_3200.wav`.

---

## Part M: the FreeDV 1600 modem

### Step M1: the frame, read off the phases

**What the documents give.** The FreeDV specification (freedv.org) describes the original 1450 bit/s waveform: DQPSK
carriers 75 Hz apart at 50 baud, a DBPSK pilot with about twice a carrier's power, RRC filtering with 50 % excess
bandwidth split between TX and RX, two modem symbols per 40 ms codec frame, one text bit per frame in varicode. The
codec2 README's mode table says FreeDV 1600 is Codec 2 1300 with Golay (23,12) and 1600 bit/s raw. Neither says how
the bits sit on the carriers.

**Measured.** `tx_expected.json` gives, for each of 400 frames, the codec bits and the absolute phase quadrant of the
17 tones after each symbol. Differencing consecutive quadrants gives the transmitted quarter turns. For every tone
and both symbols we tested both bits of the turn under each of the four 2-bit maps against every codec bit:

* 50 of the 52 codec bits matched one (symbol, carrier, bit) exactly in all 400 frames: symbol 1 carries bits 0-31
  (carrier c: bits 2c and 2c+1), symbol 2 bits 32-51 on carriers 0-9. The map is Gray: 00 -> 0, 01 -> 90, 11 -> 180,
  10 -> 270 degrees.
* Codec bit 2 matched only 56 % of the time. Decoding that position's stream with our PSK31 varicode table gives
  `N0CALL B-ICAT test N0CALL ...`: **the text bit replaces codec bit 2**, MSB first, characters separated by "00".
* The remaining 12 positions (symbol 2, carriers 10-15) are linear in the others. Solving over GF(2) for each gave
  the dependencies: each of positions 52-62 is a sum over the bits **0-7 and 11-14** (with the text bit in place); 63
  is always 0. With the standard Golay generator 0xC75 and those 12 bits as the data word (MSB first) the parity
  matched 400 / 400 frames. The 11 parity bits are on air in positions 52-62.
* The pilot's quadrants run 0, 2, 2, 0, 0, 2, 2, 0: no turn on symbol 1, 180 degrees on symbol 2.

![frame map](img/M1_frame_map.png)

*Figure M1. The 64 bits of a frame on the 16 carriers.*

**Check.** `fdvtest tx` on the golden codec bits reproduces all 400 frames' phase strings; `check.py freedv --tx`
passes (`tools/c2own/run_tx.py`).

The reference waveform (`modem_app_tx.wav`, `ref_clean.wav`) shows the pilot 6.0 dB above each carrier and the two
pilot lines at 1487.5 / 1512.5 Hz that a 0, 0, 180, 180 degree pattern produces; our transmitter does the same.

### Step M2: the receiver

Our design (`own_fdv1600.h`): mix to 1500 Hz plus the offset, low-pass and decimate to 2 kHz, 17 matched RRC filters,
timing from the symbol-rate component of the envelope, acquisition on the pilot's line pair, frequency tracking from
the squared pilot difference, Golay with `vox_fec.h`.

**Problem 1: a dead timing loop.** The first run decoded the loopback with 231 Golay corrections. The energy points
meant to sit 10, 20, 30 samples after the strobe were never taken (an index ran from -40 to 0). **Fix:** sample them
relative to the last strobe; also rotate the averaged timing phasor when the strobe moves, so the loop does not
chase itself. Loopback: no errors.

**Problem 2: frames from nowhere.** After the signal ends the receiver kept putting out about ten frames; the first
one maps onto the last truth frame and counts as 30 bit errors. Dropping frames whose pilot looked weak fixed the
clean file but wrecked 0 dB and below: the checker aligns frames by one fixed offset, so one missing frame shifts
everything after it. **Fix:** never drop a frame in the middle; when the pilot power of both symbols falls below
6 % of its average, end the sync (a frame is lost only where the signal really ends).

**Problem 3: the last tenth of a dB at -2 dB.** The checker allows the current receiver's bit error rate + 0.1 %.
At -2 dB the current receiver has 18.16 %. Plain differential detection gave 18.0-18.5 % depending on the loop
constants. We tried three detectors:

| detector | 6 dB | 4 dB | 2 dB | 0 dB | -2 dB |
|---|---|---|---|---|---|
| current receiver | 0.46 % | 1.68 % | 4.62 % | 9.93 % | 18.16 % |
| plain differential | 0.54 % | 1.49 % | 4.52 % | 9.87 % | 18.01 % |
| reference averaged over past decisions (beta 0.5) | 0.37 % | 1.12 % | 4.04 % | 10.13 % | 18.79 % |
| coherent, y^4 phase reference | 0.27 % | 1.21 % | 4.63 % | 11.5 % | 20.7 % |
| 4-symbol multiple-symbol differential | 0.40 % | 0.98 % | 3.81 % | 10.17 % | 18.44 % |

A simulation of ideal DQPSK at the same Es/N0 explains the pattern: at 2.8 dB Es/N0 (-2 dB in 3 kHz) plain DQPSK
gives 17.1 %, four-symbol detection 17.4 %, coherent detection with differential decoding 16.9 %. There is nothing to
gain at -2 dB, while at 2 dB and above the four-symbol detector gains about 1 dB. **Fix:** switch on the receiver's
own SNR estimate (below 3 dB: plain). The y^4 reference first failed for a different reason: its phase estimate
jumped by 90 degrees whenever the carrier phase crossed +-45 degrees; unwrapping fixed the jumps, but at low SNR its
cycle slips stay costly.

**Problem 4: the checker's view of the reference files.** For `ref_*.wav` the checker compares against the current
receiver's own frames, so its BER is 0 by definition, and it only searched frame offsets >= 0 (a receiver that locks
earlier than the current one, 0.8 s against 1.6 s, cannot align). Against the error-free `ref_clean` decode (the
reference transmitter's real bits) the current receiver has 0.42 % / 2.62 % at 6 / 3 dB and ours 0.12 % / 2.10 %.
The worktree's `check.py` now uses `ref_clean`'s frames as the truth of the reference files and searches negative
offsets too; the current receiver still passes against itself (`--self`).

**Scorecard** (`tools/c2own/run_rx.py`, `check.py freedv`, worktree checker):

| file | current frames | own frames | current BER | own BER | text current / own |
|---|---|---|---|---|---|
| clean | 359 | 389 | 0 | 0 | 1 / 1 |
| +10 / +8 dB | 364 / 364 | 389 / 389 | 0.17 % / 0.17 % | 0.01 % / 0.02 % | 1 / 1 |
| +6 / +5 / +4 dB | 361 / 365 / 362 | 390 / 389 / 389 | 0.46 / 1.03 / 1.68 % | 0.35 / 0.40 / 0.92 % | 1 / 1 |
| +3 / +2 dB | 361 / 362 | 392 / 389 | 2.78 / 4.62 % | 2.12 / 3.79 % | 0 / 1 |
| +1 / 0 / -2 dB | 361 / 362 / 363 | 387 / 382 / 382 | 6.80 / 9.93 / 18.16 % | 6.79 / 9.91 / 17.98 % | 0 / 0 |
| +-37, +-80 Hz, +-6 Hz drift (8 dB) | 359-364 | 389 | 0.04-0.22 % | 0.01-0.04 % | 1 / 1 |
| noise (2 files) | 0 | 0 | | | |
| reference TX clean / 6 / 3 dB / +37 Hz | 359-363 | 388-390 | 0 / 0.42 / 2.62 / 0.05 % * | 0 / 0.12 / 2.10 / 0.01 % * | 3/3, 3/3, 2/2, 3/3 |

\* against the reference transmitter's bits (Problem 4).

![BER](img/M2_ber_vs_snr.png)

*Figure M2. Codec bit errors after Golay against the transmitted frames.*

---

## Part C: Codec 2 1300 and 3200

### Step C1: the published description

Rowe's "Codec 2 Algorithm Description" (2025) gives the whole signal path in equations: the analysis window
(Nw = 279, shifted Hann, energy normalised to 1 / Ndft, Ndft = 512), harmonic amplitudes as band energies, the NLP
pitch estimator (square law, DC notch, 48-tap low-pass at 600 Hz, decimation by 5, 512-point DFT, sub-multiple
search, refinement by eq. 17), MBE voicing (eq. 18-25, SNR over the bands up to 1 kHz, threshold 6 dB), the phase
model (excitation phase of the fundamental advanced by N w0, phi_m = m phi_1, plus arg H at the harmonic centre;
random phases for unvoiced speech at F0 = 50 Hz), LPC order 10 and LSPs, linear interpolation to 10 ms at the
decoder, the post filter (beta 0.2, gamma 0.5, +3 dB below 1 kHz) and the IDFT synthesis with triangular overlap-add.
Table 2 gives the bits: 3200 = 50 (LSP differences) + 5 (energy) + 7 (pitch) + 2 (voicing) per 20 ms; 1300 = 36 + 5 +
7 + 4 per 40 ms. The document refers to the source code for the quantiser tables and the bit order; we measured them.

### Step C2: the bit layout

Pitch and energy were found by correlating every 7- and 5-bit window of the golden frames with F0 and level measured
on `dec_*.wav`, in natural and Gray code: **Gray** wins by far (Spearman 0.91 against 0.65 for 1300 pitch at bits
4-10). The 1300 voicing bits are 0-3 (one per subframe; 358 of 400 frames are 1111, silent frames included: the
reference calls low-level background voiced). The LSP fields came from correlating each bit with the LSPs of the
input speech (our own LPC analysis): MSB positions show up as bits that are almost always 0 or 1 and correlate
strongly with one LSP. 1300: 4,4,4,4,4,4,4,3,3,2 bits at 16-51; 3200: ten 5-bit fields at 14-63. The LSP indices are
Gray coded too: natural binary gave Spearman -0.68 for LSP 9, Gray +0.80.

### Step C3: the pitch grid

The reference synthesises exact harmonics of w0, so F0 can be read off the decoded speech by a harmonic-sum fit at
0.05 Hz resolution. On frames whose index stays the same over three frames: **F0 = 49.9 + 2.734 i Hz** (1300) and
49.8 + 2.738 i (3200), rms 0.2 Hz. That is w0 linear from 2 pi 50 / 8000 to 2 pi 400 / 8000 in 128 steps
(F0 = 50 + 350 i / 128), the NLP range of the description.

![pitch grid](img/C1_pitch_grid.png)

*Figure C1. Pitch index against F0 measured on the reference decode (scatter: transitions, unvoiced frames and our
estimator's errors).*

### Step C4: the LSP tables

**Method.** For each LSP and each pair of neighbouring indices we found the LSP value (our analysis of the input)
that best separates the frames the reference encoder put into the two cells. For a nearest-level quantiser these
thresholds are the midpoints between levels.

**1300.** The thresholds fall on uniform grids: LSP 1 at 239, 267, 287, 304 Hz (25 Hz apart), LSP 3 at 518, 566,
619, 672 ... (50 Hz), LSP 4 at 739, 848, 954, 1048 ... (100 Hz). Reading base and step off each set gives the ten
grids in `codec2.md` (figure C2). LSP 10's two thresholds disagreed with the cell medians (3300 / 3500 against 3400 /
3600); the medians are pulled towards the data's centre, the thresholds are not, and the threshold reading also
gives the better encoder agreement.

![1300 LSP grids](img/C2_lsp1300_grids.png)

*Figure C2. 1300: our LSP measurement of the input against the reference encoder's index, with the fitted levels.*

**3200.** The fields are differences of consecutive LSPs. With the previous LSP replaced by its reconstructed value
(closed loop) the cell medians line up on 25 Hz steps for differences 1-3 and 7-10 (25 (i + 1) Hz), and on 25 Hz up
to 200 Hz, then 50 Hz steps, for differences 4-6. Closed loop agrees better with the reference indices than open
loop (63-94 % against 43-85 % per field).

### Step C5: the decoder

Written from step C1 with the measured tables (`own_c2dec.h`). Tuned against `dec_*.wav` (vox_score):

* the energy step: 50 / 31 dB per index gives the lowest LSD for both modes (1.2 ... 2.1 dB per step tried);
* the post filter exactly as printed (beta 0.2, gamma 0.5, x2 power below 1 kHz) is the optimum: beta 0 or 0.4,
  gamma 0.3 or 0.7, no boost or +1.5 dB all score worse;
* the output level: x 0.876;
* energy interpolated in dB, not in power (power: 1300 LSD +0.13 dB);
* unvoiced subframes at F0 = 50 Hz as the description says: right for 3200 (LSD 4.86 against 5.29 with the
  transmitted pitch) but not for 1300 (5.45 with the transmitted pitch against 5.63; voicing disagreement of the
  output 5 % against 12 %). We keep the measured choice per mode;
* w0 interpolated only between voiced subframes (interpolating always: 1300 LSD 5.94).

| golden frames decoded by | LSD vs reference decode | level | F0 gross error | voicing disagreement |
|---|---|---|---|---|
| own decoder, 1300 | 5.4 dB | 0.0 dB | 0.8 % | 5 % |
| own decoder, 3200 | 4.9 dB | 0.0 dB | 1.5 % | 14 % |

The remaining distance is frame-to-frame (2.5 dB standard deviation per band, no systematic tilt beyond +3 dB below
100 Hz and -1.5 dB at 4 kHz). The decoder is not bit-exact; it renders the same parameters.

### Step C6: the encoder

Written from step C1 (`own_c2enc.h`). Fitted to the reference frames:

* **energy**: our prediction-error energy in dB plus -25.5 dB (76 % of indices exact, 99 % within one);
* **analysis timing**: the LSP agreement peaks sharply with the window centred 80 samples before the frame's last
  subframe (3200: 0.68 at the peak, 0.55 at +-10 samples); NLP over the newest 320 samples (53 % of pitch indices
  exact on loud voiced frames against 36 % with the NLP window 80 samples earlier);
* **NLP sub-multiples**: only true local maxima (the low bins of the squared signal's spectrum carry the syllable
  envelope; accepting a band edge produced 50 Hz pitch on voiced frames);
* **voicing**: equation 24 is a *sum* of per-band ratios, not a ratio of sums. Implemented as printed with the 6 dB
  threshold: 90 % agreement, no bias (the ratio of sums gave 60 %);
* **LPC**: a 0.995 bandwidth expansion raises the 3200 LSP agreement from 68 % to 78 % (0.990-0.998 tried).

| reference frames vs ours | voicing | pitch | energy | LSPs | identical frames | bits differing per frame |
|---|---|---|---|---|---|---|
| 1300 | 90 % | 47 % (|d| <= 1: 70 %) | 76 % | 85-99 % | 64 / 400 | 2.5 of 52 |
| 3200 | 90 % | 46 % | 76 % | 63-94 % | 68 / 800 | 4.4 of 64 |

**Not bit-exact**, as expected without the source: the encoders agree on the coarse parameters and differ in the
estimators' fine decisions. For interoperability the layout and tables matter, and those are exact: a reference
decoder reads our frames as the parameters we meant.

**Speech quality** (vox_score against the original speech):

| chain | 1300 LSD | 3200 LSD |
|---|---|---|
| reference encoder + reference decoder | 8.63 dB (level -0.1 dB) | 8.12 dB (+1.4 dB) |
| own encoder + own decoder | 8.72 dB (-0.5 dB) | 8.24 dB (+0.9 dB) |

![spectrograms](img/C3_spectrograms.png)

*Figure C3. 3 s of the speech: original, reference chain, own chain (3200).*

**Interoperability.** The reference transmitter's signals (`ref_*.wav`: libcodec2 encoder + `freedv_api` modem)
through our receiver and our decoder: LSD against the original speech 9.2 dB (clean, 6 dB) and 10.1 dB (3 dB),
text received. Our transmitter's phases are bit-exact with the app's transmitter (step M1), so a reference receiver
sees the same modem frames; its Codec 2 decoder reads our encoder's frames with the same tables.

---

## Part A: the apps

### Step A1: FREEDV.APP on the own code

`apps/freedv2/` (installs as FREEDV.APP 0.3): the screen of FREEDV.APP 0.2 (`docs/manual/screens/24_freedv`): title bar
(frequency, filter, HALF, ?), 0-3 kHz waterfall with the pilot marker and the signal's band in green, SYNC / SNR /
offset line, VOICE switch, the text channel in large letters; PTT transmit with BICAT.CFG `mycall=` as text.
Size: 40.7 KB code + 52.5 KB bss = 93.2 of 96 KB (the old app: 44.3 + 50.8 = 94.2).

### Step A2: M17 voice in FRANKEN2

The vocoder modules (VOXIMBE.MOD, VOXOWN.MOD 1.1) now carry the own Codec 2 3200: VOXIMBE image 31.8 KB + bss 5.6 KB
(was 19.6 + 4.6 KB), VOXOWN 51.5 + 5.6 KB; the state FRANKEN2 hands the module grows to 34.9 KB (decoder and encoder
states of IMBE and Codec 2). M17 frames are packed bytes, 8 per frame, exactly as `dv_rx.h` hands the stream payload over and
`dv_tx_m17_stream` takes it. FRANKEN2 plays M17 voice through the module and sends PTT voice in M17 (LSF, stream
frames, terminator): 97 968 of 98 304 B (336 B left, was 424). Host loop `voxtx m17` -> 24 kHz audio -> `voxdec`:
400 air frames, 802 voice frames back, speech identical to the direct decode.

---

## Open items (2026-12-07)

* **Bit-exactness.** Encoder: 16-17 % of frames identical to the reference encoder's, 2.5 (1300) / 4.4 (3200) bits
  differing per frame on average; `check.py freedv --tx` therefore fails on the codec bits with our encoder and
  passes with the golden codec bits (the modem alone). Decoder: not sample-exact (LSD 5.4 / 4.9 dB against the
  reference decode). Neither is needed for interoperability, which rests on the frame layout and the tables.
* **Reference-side interop checks the build side cannot run** (spec side, black box): our transmitter's audio
  (`tools/c2own/fdvtest tx` on `c2test enc 1300` frames) through the reference FreeDV receiver; our 1300 / 3200 frames
  through the reference Codec 2 decoder; FRANKEN2's M17 voice transmission through a reference M17 receiver.
* **Encoder estimators.** Pitch agrees exactly on about half of the loud voiced frames; the reference's NLP
  post-processing and voicing rules are not published and were not reproduced.
* **check.py** (worktree): the freedv reference-file truth and negative offsets need the lead's review before merge.
