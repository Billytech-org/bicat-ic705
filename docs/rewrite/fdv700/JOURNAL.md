# FreeDV 700D / 700E and Codec 2 700C: build-side journal

Build side of the clean room (`BUILD_BRIEF.md`). Sources: the public documents of the brief (codec2.pdf for the
vocoder), the golden data in `tests/golden/freedv700/`, the spec journal, and our own code. What was read and run:
`CLEANROOM_LOG.md`, "Build side". Branch `work/fdv700`.

Files:

| File | What |
|---|---|
| `apps/common/own_ofdm700.h` | OFDM modem 700D / 700E: TX (bit-exact), RX (acquisition, tracking, soft demod, LDPC, UW, text) |
| `apps/common/own_ldpc_ra.h` | the two repeat-accumulate codes (224,112) / (112,56): encoder, layered normalised min-sum decoder |
| `apps/common/own_c2_700c.h` | Codec 2 700C decoder and encoder; the VQ values are not in the file |
| `apps/common/own_rtext700.h` | reliable text (FEC-protected callsign) builder and soft receiver |
| `apps/freedv2/FDV700C.BIN`, `tools/mkfdv700c.py` | the 700C VQ (2 x 512 x 20 int16, dB x 256) from `codec700c/vq_probe.f32` |
| `apps/common/test/t_fdv700.c`, `run_fdv700.py` | modem / chain host tests: `txm`, `tx`, `rx`, `loop` |
| `apps/common/test/t_c700.c`, `run_c700.py` | codec host tests: `--c2dec`, `--c2enc` |
| `apps/freedv2/freedv2.c` | FREEDV.APP 0.4.0: modes 1600 / 700D / 700E |

The brief names the modem header `own_fdv700.h`; it is `own_ofdm700.h` (the OFDM part), the codes and the text are
separate headers.

## B1. Transmitter

Everything from the spec side's measured structure (S2-S6): packet symbol s in row 1 + s / Nc, carrier s % Nc; UW
(quadrant 0) at every 9th / 10th packet symbol from s = 9 / 10; the text symbols last; QPSK 00 -> 0, 01 -> 1,
11 -> 2, 10 -> 3; interleave codeword symbol (71 i) mod 112 / (53 i) mod 56; RA LDPC parity p_j = p_(j-1) ^ data of
check j. The time signal is an IDFT on the absolute bins at 8 kHz with the cyclic prefix, a closing pilot row at the
end and a 101-tap Hamming band-pass at 1500 Hz (half width 700 / 850 Hz). `run_fdv700.py txm`: golden payloads ->
our modem -> `check.py --tx`: **bit-exact for 700D and 700E**, varicode text and reliable text (4 / 4 PASS).

## B2. Receiver design

* Acquisition at 2 kHz complex baseband (mix 1500 Hz, 32-tap low-pass, decimate by 4): pilot-template correlation
  on a 9-point frequency grid (-60..+60 Hz, 15 Hz) with two pilot rows one frame apart; the frequency comes from the
  pilot phase step, which gives f mod 1 / Tf, the ambiguity resolved by a parabolic coarse estimate plus trying the
  hypotheses (LDPC satisfied and UW errors <= nuw / 3).
* Demodulation per symbol at 8 kHz on the pilot bins (DFT with an absolute-phase mixer); channel estimate from the
  pilot rows (3-carrier smoothing after removing the common phase slope), linear in time between the rows; soft
  bits from z e^(-j pi / 4).
* Tracking: frequency from the pilot row-to-row phase (gain 0.3 / frame), timing from the pilot phase slope across
  carriers (back-off Ncp / 4); sync lost after 8 (700D) / 16 (700E) bad frames.
* Bugs found on the way (all in the journal of commits f647bb0..aa979ea): the UW rule (s > 0 && s % uwstep == 0),
  the band-pass centre tap, the frequency hypothesis (f_true mod 1 / Tf, not the grid residual).

## B3. LDPC decoder

Layered normalised min-sum, early stop when every check holds. Fitted on the low-SNR subset of the golden set
(sum of identical payloads over 700D -3..-1 dB, 700E -2..+1 dB, test-frame files):

| Decoder | total | 700D -3 dB |
|---|---|---|
| alpha 0.80, 30 it | 860 | 39 |
| alpha 0.90, 30 it | 901 | 45 |
| alpha 0.95, 30 it | 911 | 48 |
| alpha 1.00, 30 it | 894 | |
| sum-product, 30 / 100 it | 903 / 912 | |
| alpha 0.95, 10 / 20 / 50 it | 866 / 897 / 925 | 35 / 44 / 48 |

Chosen: **alpha 0.95, cap 50 iterations** (early stop: the mean is 1-2 iterations on clean signals, 38 at the
worst golden file). Sum-product stays in the header as an option (`LDPC_RA_SP`, off): no better, slower.

## B4. Receive scorecard (`run_fdv700.py rx`, `check.py freedv700`): PASS, 76 / 76

Identical payloads, candidate vs reference, per group:

| Group | 700D ref / ours | 700E ref / ours |
|---|---|---|
| clean | 200 / 200 | 400 / 400 |
| snr | 887 / 927 | 1443 / 1758 |
| offset | 392 / 398 | 791 / 800 |
| drift | 285 / 400 | 715 / 800 |
| fading | 278 / 367 | 671 / 727 |
| timing | 290 / 295 | 592 / 595 |
| clock | 199 / 200 | 398 / 400 |
| testframes | 196 / 219 | 307 / 470 |
| reliable_text | 193 / 200 | 361 / 399 |

Thresholds: 700D -2 dB **87** / 100 (reference 86), -3 dB **48** (45); 700E +1 dB **198** / 200 (156), 0 dB 178 (95),
-1 dB 132 (33). Noise files: 0 packets. Varicode text: equal to or better than the reference on every file except
700D +1 dB (1 / 0, inside the "reference - 1" rule). Reliable text: 3 / 3 and 3 / 3 (700D +2 / 0 dB; reference 3 / 3),
3 / 3 (700E +4 / +2 dB; reference 2 / 2). Host CPU: 1.85 s for all 76 files (~1270 s of audio), no codec decode.
SNR display: our Es/N0-based estimate read 1.3-2.2 dB above the reference's on the SNR files; a constant -1.8 dB
(`O7_SNR_CAL`) leaves a mean difference of +0.2 dB (sd 1.5 dB over the 72 files with sync; fading files spread most).

## B5. Varicode text

`O7_TEXT_LEN` (default 48, the app's display) keeps the last characters; the host test uses 512 so that the whole
string reaches the scorecard (with 48 the first "N0CA" scrolled out and the count fell by one).

## B6. Codec 2 700C decoder (`--c2dec`): PASS

segSNR 18.92 dB, LSD 4.75 dB, level 0.00 dB, voicing error 0.010 (reference against itself with another random-phase
state: 18.8 / 4.73 / 0.00 / 0.010). Model: Wo / L / voicing differ in 0 of 1600 subframes, rate K max 0.007 dB, A_m
max 0.008 dB. Details that mattered: L = floor(3.1415925f / Wo) (float pi rounds up: L = 50 at 80 Hz instead of 49),
the OLA offset of one sample, phi1 advanced by N Wo and wrapped (float accumulation drifts), the phase from a "no pad"
3-point interpolation, and random phases for harmonics below the background + 6 dB (EMA 0.1 of 10 log10 mean A^2
over unvoiced subframes) - without that rule the voicing error was 0.021.

## B7. Reliable text

From the 96 probes in `structure/reliable_text.json` (no other source):

* block = 16 one bits + 112 bits; codeword pair i sits at block pair 37 i mod 56 (the probe's pair table is
  74 i mod 112 in bits); de-interleaved, every probe is a 700E codeword (data first).
* data: 8-bit check, then eight 6-bit character codes, all LSB first, 0 = unused. Codes from the one-character
  probes: `& ' ( ) * + , - .` = 1..9, `0..9` = 10..19 (`/` is sent as `0`, same block), `A..Z` = 20..45; lower case
  as upper case; at most 8.
* check: a search over 8-bit CRCs (poly 0..255, init 0 / FF, reflected or not, xorout 0 / FF, over the codes, the
  codes padded to 8, or ASCII; result bit-reversed or not) has exactly one hit: **CRC-8 poly 0x1D, init 0, MSB first,
  over the non-zero codes**, sent LSB first.
* `rt7_build` reproduces all 96 probe blocks bit for bit; `txm` with `@N0CALL` matches `tx_reliable_text.json`
  for both modes.
* Receiver: a 128-bit soft ring; when the oldest 16 bits look like the sync word (<= 2 hard errors), de-interleave,
  LDPC_700E (shares the modem's decoder scratch), CRC, at least one character; then hold 128 bits.

## B8. Codec 2 700C encoder (`--c2enc`): PASS

First version (the house 1300 analysis, own_c2enc.h): voicing 0.895, pitch within 1 0.733, energy 0.970 - fail.
The spec side dumped the reference's per-subframe Wo and voicing for the 400 speech frames and 26 probes
(`c2_expected.json`, `probes.json`), so each analysis stage could be fitted separately:

1. **Pitch grid.** Every voiced reference Wo is exactly 2 pi / P with P = 8000 / (3.125 b) + 0.25 k, b an integer
   NLP bin, |k| <= 24: the NLP returns the peak bin (no parabolic interpolation) and the refinement works on the
   pitch period, +-5 samples in steps of 1, then +-1 in steps of 0.25 (max offset 6 samples = 24 quarter steps,
   which the data show). Our Hz-domain refinement made near misses: pitch within 1 0.733 -> 0.874.
2. **NLP buffer.** A streaming buffer of the newest 320 notched squares (notch state carried) instead of a fresh
   block per subframe: exact-Wo subframes 68 % -> 81 %; window over the decimated block Hann j / (D - 1) instead of
   (j + 0.5) / D: 85 %. Delays other than 0, decimation phases 1-4 and other low-pass windows: worse or equal.
   Window position of the analysis DFT: 0 is best (+-10 samples: 69 %).
3. **Voicing SNR.** Rowe eq. 24 read as a sum of band ratios cannot be what the reference does: with a least-squares
   fit every ratio is >= 1, so the sum is >= 10 log10(bands) (10 dB at 100 Hz) and every low-pitch frame is voiced; the
   probes at 55-100 Hz (pitch tripled by the NLP, unvoiced in the reference) show it. Total band energy over total fit
   error gives 1.6-1.9 dB there and 14-29 dB on clean harmonic probes: that is the definition (> 6 dB).
4. **Voicing post rules.** On speech the reference is voiced in 94 % of the subframes, many with a poor harmonic fit
   (pitch doubled, SNR ~0 dB, but low-pass speech). A search over simple rules on our features finds the energy tilt:
   energy of the harmonics below 1 kHz against those above 2 kHz. "SNR > 6 dB, or tilt > +10 dB -> voiced; tilt < -10 dB
   -> unvoiced": 98.3 % of the speech subframes, 99.0 % of the probe subframes agree.
5. **Sub-multiple search.** Most remaining pitch errors: we kept a doubled pitch where the reference took kmax / 2. A
   local maximum searched within +-20 % of each sub-multiple (instead of +-2 bins) fixes most: pitch within 1 0.984.
   Thresholds 0.3 / 0.15 (near the previous F0, within 20 %) stay; 0.25-0.35 and 0.1-0.2 were worse.

Result: voicing **0.983**, pitch within 1 **0.984** (exact 0.978), energy within 1 **0.990**, 305 / 400 frames
identical, quantiser 400 / 400 on the reference analysis. The 1300 encoder (own_c2enc.h) is unchanged; the same
findings probably apply to it (open item).

## B9. Full TX chain and loop

* `run_fdv700.py tx` (speech -> our 700C encoder -> modem) against the reference TX: 39 / 100 (700D) and 122 / 200
  (700E) identical payloads; the rest differ where the encoder frames differ (305 / 400 identical). Expected: the
  encoder criterion is parameter agreement, not bit-exactness.
* `run_fdv700.py loop` (our TX -> AWGN, 0 / 25 Hz offset, 0.25 s of silence around -> our RX): 700D 100 / 100 sent
  payloads at +10 / +2 / 0 / -1 dB; 700E 200 / 200 at +10 / +4 / +2 dB, 197-199 / 200 at +1 dB. The receiver puts out
  one extra packet after the end of a transmission (the frame after the closing pilot, LDPC flagged): 40 / 80 ms of
  noise-decoded speech before sync drops; the reference set does the same on its clean files (open item: mute frames
  with unsatisfied checks).

## B10. App and memory

See "FREEDV.APP 0.4.0" in `docs/SIZE_AND_STORAGE.md` and the moves in `docs/MEMORY_MOVES.md`. Decision: **one app in
the 96 KB big-stack window**, not a module and not a split app:

* every mode's state goes to the app heap (76 KB after the 20 KB stack) as one union: 1600 RX (17.9 KB) | 1600 TX
  (18.2 KB) | 700 RX (o7_rx 27.6 KB + 700C decoder 5.9 KB + reliable text 0.5 KB = 34.1 KB) | 700 TX (o7_tx 2.2 KB +
  700C encoder 15.0 KB + air buffer 3.1 KB); RX and TX never run together (the app re-initialises the receiver after
  PTT); the 700C tables (40 KB) follow the union, loaded from FDV700C.BIN at the first 700D / 700E start: 74.6 KB.
* the window: 1600 state (36 KB of bss) out, the 700 code in: 84.2 of 98.3 KB (was 93.4).
* why not a module: the full screen borrows the module region (t2exec=1), and FREEDV runs full-screen; why not the
  248 KB large heap: the same region. Why not a split FDV700 app: one mode button is what the brief asks for and it fits.

(Emulator results: B11.) After the B11 fix: image 67,816 + bss 16,432 = **84,248 of 98,304 B**, crc 54fc0ac6.

## B11. Emulator (instances 27 / 28, release 20261211-e207f6f + this FREEDV.APP + FDV700C.BIN)

Golden WAVs played into the RX audio (`emu_local.py`), SYSMON CSV (CI-V 12 30 00 05) for CPU and stack:

| Signal | Result | App CPU (SYSMON `cpu_app_pct`) |
|---|---|---|
| 700D clean | SYNC, SNR +17, text N0CALL, speech | 4 % |
| 700D -2 dB | SYNC, speech | 5-8 % |
| 700E reliable text, +1 dB | SYNC, callsign "N0CALL" (reliable text) | 4-5 % |
| 700E -2 dB | not measured (host ratio suggests ~3.5x the +1 dB LDPC load at worst) | - |

Total busy ~34 % (Icom main task 22 %). App stack used 6,048 of 20,480 B. Screenshots (N0CALL):
`docs/manual/screens/24_freedv/02_700d_sync.png`, `03_700e_rt.png`.

**TX round trip (700E):** radio in USB-D (CI-V 26 00 01 01 01), DATA MOD = WLAN (CI-V 1A 05 01 19 03), PTT on pin
5.5, TX monitor recorded (`rec`, channel L). Our receiver decodes the recording ("N0CALL N0CALL" text); the first 7.4 s
all good. Then one **121 ms TX underrun** (emulator speed, ~0.02x real time) and the receiver stayed falsely in sync:
63 LDPC-bad frames, because an LDPC run that converges to a wrong codeword counted as "good" and reset the loss
counter. Fix, `O7_LOSE_RULE` in `own_ofdm700.h`: a frame counts bad when the unique word is bad (> nuw/3 errors) and
either LDPC fails or the UW is badly wrong (> nuw/2); the counter resets only on a frame with both good. Synthetic
gap files: 700E bad frames 63 -> 23, sync lost and reacquired; RX scorecard still PASS 76 / 76, host loop PASS. The
app also clears the plain-text line on sync loss after a reliable-text session (the reliable-text bits are read as
varicode garbage by the plain-text decoder).

**Screen during TX:** the app's full screen was replaced by the Icom main screen while transmitting (app task still
running, no faults). The transmit loop (unchanged from 0.2) does not redraw; open item.

**Random-RAM gate** (`gate_randomram.sh --app FREEDV`, inst 28, seed 1, `--no-ff`, FREEDV.CFG mode=700D): PASS, zero
faults, FREEDV running in 700D (build crc 96f44f0a); rerun on the final build (crc 54fc0ac6): PASS, zero faults
(11,094 blocks, app faults 0, forced stops 0).

