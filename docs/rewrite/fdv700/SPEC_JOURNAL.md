# FreeDV 700D / 700E and Codec 2 700C: spec-side journal

Spec side of the clean-room rewrite (`docs/REWRITE_PLAN.md`, "Method: spec side and build side"), 2026-12-11, branch
`work/fdv700` (from main `dae3755`). The spec side ran and probed the reference codec2 and hands over **data and
measured responses only** (`tests/golden/freedv700/`). Who read and ran what: `CLEANROOM_LOG.md`. The build side's
task: `BUILD_BRIEF.md`.

Reference: `https://github.com/drowe67/codec2` commit `c7d739e5d3b1f3dd90a5324c20e016715c204865` (2026-12-11),
built unmodified in `<work>/golden_build/codec2_ref/build` (CMake Release, gcc 12.2, x86-64). Harness:
`<work>/golden_build/fdv700/fdv700_ref.c` (links `libcodec2.so`, calls the API and the library's exported
functions, prints JSON lines); generator `gen_fdv700.py`.

---

### S1. The transmitter, frame by frame

**Did.** Ran the reference `freedv_tx` path (`freedv_open(700D / 700E)`, text callback `N0CALL B-ICAT test `,
clip off, TX band-pass on) on `speech_16s.wav`, 1280 (700D) / 640 (700E) speech samples per call. For each modem
frame the harness rebuilt the frame through the library's own stages (LDPC encode, QPSK map, interleave, packet
assembly, OFDM modulation) on a second instance and compared the audio sample for sample: **0 mismatching frames**
in both modes, so the dumped intermediate data (payload, codeword, symbols, text bits) are exactly what was sent.

**Data.** `<mode>/tx/tx_expected.json`: 100 (700D) / 200 (700E) frames; `modem_tx.wav` (+ clip, + no BPF variants:
the symbols are identical in all three).

### S2. OFDM waveform, measured

**Did.** Fed the modulator single-symbol packets (one packet symbol = j, everything else 0), an all-zero packet
(pilots only) and an all-ones packet; took the M-point DFT of the body of every symbol (after the cyclic prefix).

**Measured** (`structure/ofdm_<mode>.json`):

| | 700D | 700E |
|---|---|---|
| samples per symbol | 160 = 144 body + 16 cyclic prefix (18 + 2 ms) | 160 = 112 body + 48 cyclic prefix (14 + 6 ms) |
| carrier spacing = symbol body rate | 8000 / 144 = 55.556 Hz | 8000 / 112 = 71.429 Hz |
| symbols per frame | 8: 1 pilot row + 7 data rows (160 ms) | 4: 1 pilot row + 3 data rows (80 ms) |
| data carriers | 17, DFT bins 19..35 (1055.6..1944.4 Hz) | 21, bins 11..31 (785.7..2214.3 Hz) |
| pilot row | 19 bins 18..36 (the data carriers plus one "edge pilot" each side, 1000.0 and 2000.0 Hz) | the 21 data bins only |
| pilot values | BPSK +-1, per bin in `pilot_values` | same, own list |
| cyclic prefix | the last Ncp body samples copied in front (max error 0.0) | same |
| amplitude | a unit symbol gives a DFT coefficient of 245000 (= 1701 per sample peak per carrier) | 155000 (1384) |

The TX audio is the real part of the complex baseband-at-audio signal (positive-frequency carriers only). The cyclic
prefix check, the bin map and the "pilots only" packet leaving rows 1..Ns-1 empty were exact.

**Public documents agree** on 700D's 17 carriers, 18 ms symbol, 2 ms cyclic prefix, 1 pilot row in 8, 160 ms frame
(README_ofdm.md "Specifications") and on the mode table (README_freedv.md: 700D 17 carriers / LDPC (224,112), 700E
21 carriers / LDPC (112,56)); the 700E blog post gives the 6 ms cyclic prefix and the 80 ms frame. They do not give
the edge pilots, the pilot signs, the carrier bin numbers or the frame map: those are measured only.

### S3. Packet assembly: unique word, payload, text

**Did.** Marker probe: payload symbol n replaced by the real value 10 + n, then the assembled packet read back; text
bits set one at a time.

**Measured.** Packet symbol s sits in data row 1 + s div Nc, carrier s mod Nc (lowest frequency first: checked on all
symbols). 700D: 119 symbols = 112 payload + 5 unique-word symbols at s = 9, 18, 27, 36, 45 + 2 text symbols (the
last two, s = 117, 118). 700E: 63 = 56 payload + 6 unique-word symbols at s = 10, 20, ..., 60 + 1 text symbol (s =
62). The unique word is all-zero bits = symbol value +1 (quadrant 0) in both. Payload symbols fill the remaining
positions in order. QPSK map (codeword bits b[2i], b[2i+1]): 00 -> 0, 01 -> 90, 11 -> 180, 10 -> 270 degrees (Gray);
text bits use the same map (t0 t1 -> text symbol 0, t2 t3 -> text symbol 1). Frame maps per row are in
`frame_map_rows`.

**Check.** All 100 / 200 TX frames' symbol strings are reproduced from the payload with the measured LDPC,
QPSK map, interleaver and assembly alone (`tx_frames_reproduced_from_measured_tables`): **no scrambler** in the voice
modes.

### S4. LDPC codes

**Did.** Unit-vector probe of the encoder (data bit i alone -> codeword), the all-zero word, 8 random words.

**Measured** (`structure/ldpc_<mode>.json`): 700D (224,112), 700E (112,56); both **systematic** (codeword = data then
parity) and linear (the random words are the XOR of the unit responses). Differencing consecutive parity columns
gives a sparse structure: parity p_j = p_(j-1) XOR (three data bits), p_(-1) = 0, for every j in both codes, checked
on the random words. So each code has a parity-check matrix [Hd | dual diagonal] with three data bits per check
(`accumulator_form.rows`): an irregular repeat-accumulate code. This is the sparse form a belief-propagation decoder
needs; the dense masks are the encoder.

**Public.** README_freedv gives the (224,112) and (112,56) sizes; the 700E post credits "one of Bill's LDPC codes";
the RA structure is a measured fact.

### S5. Interleaver

**Did.** Marker probe of the symbol interleaver (symbol i = value i).

**Measured** (`structure/interleaver_<mode>.json`): interleaved symbol i = codeword symbol (71 i) mod 112 (700D),
(53 i) mod 56 (700E); 71 and 53 are prime. It acts on QPSK symbols (bit pairs), between the QPSK map and the packet
assembly.

### S6. TX level, band-pass filter, clipper

**Measured** (`tx_level` in `ofdm_<mode>.json`, from `modem_tx*.wav`): peak 16383 in every variant; RMS 4999 (700D) /
4456 (700E) with the filter, PAPR 10.3 / 11.3 dB; clipper on: RMS 7547 / 7738, PAPR 6.7 / 6.5 dB. The band-pass
filter (cross-spectrum of filter-off vs filter-on TX of the same frames): 700D within 0.25 dB from 875 to 2125 Hz,
-7 dB at 750 and 2250 Hz, below -38 dB outside 625..2375 Hz; 700E within 0.5 dB from 625 to 2375 Hz, -7 dB at 500
and 2500 Hz, below -46 dB outside. The receiver does not need it; a transmitter should have a filter of this order.

### S7. Channel set and the reference receiver

**Did.** 76 inputs (README table): AWGN, offsets, drift, fading (our own Watterson model: `ch` needs Octave-made
fading files), late start, odd lead-in, clock error, noise, test frames, reliable text. The harness fed
`freedv_rx` with `freedv_nin()` samples per call and recorded sync events, every payload, the error flag, SNR and
frequency estimates, the text, the test-frame counters; `freedv_rx --reliabletext` for the reliable-text strings.

**Findings** (`expected.json`, summary in README): 700D is usable to about -2 dB (86 / 100 payloads exact, test-frame
PER 0.25), breaks at -3 dB; 700E to about +1 dB (156 / 200), gone at -1 dB. Offsets of +-50 Hz are acquired (the
offset estimate is within 0.2 Hz); 1.2 Hz/s drift breaks 700D (36-52 %) and costs 700E 20 %; 700E survives mpd
(4 ms / 2 Hz: 177 / 200) where 700D fails (16 / 100) because 4 ms exceeds its 2 ms prefix. Lock: the first payload
comes 0.21-0.37 s after the signal starts (700D, 1-2 frames) / 0.13-0.21 s (700E, 2-3 frames). Noise only: no sync, no packets. The receiver's SNR estimate tracks the
true SNR within about 1 dB above 0 dB (700D) and reads high for 700E below 2 dB.

### S8. Codec 2 700C frame layout

**Did.** Base frame (37, 300, 10, 30); each of the 28 bits flipped alone and decoded three times with a fresh
decoder, the last subframe of the model compared (`codec700c/bit_layout.json`); then each field swept as a binary
number.

**Measured.** Bits 0-8 and 9-17 change only the spectral shape (two VQ stages), bits 18-21 shift the whole rate K
vector by -20 / +10 / -5 / +2.5 dB (energy, natural binary with 2.5 dB steps), bits 22-27 change only Wo / voicing.
Sweeping bits 0-8 reproduces the stage-1 probe of S9 exactly; sweeping 18-21 the energy levels; sweeping 22-27 the
Wo table, with value 0 = unvoiced. **Natural binary, MSB first, no Gray code**; the 28 bits sit MSB first in 4 bytes,
last 4 bits zero. A payload of 700D carries 4 such frames in time order (112 bits), 700E 2 (56 bits): checked
against the encoder output for all frames.

**Public.** codec2.pdf table "Summary of Codec 2 Modes" gives 700C = 28 bits: 18 A_m, 4 E, 6 Wo, voicing "-"
(folded into Wo); its "Bit allocation" table (5 / 18 / 3 / 1) disagrees; the measurement settles it.

### S9. Decoder responses in the rate K domain

**Did.** The library's rate K decoder stage was called for every stage-1 index (stage 2 = 0), every stage-2 index
(stage 1 = 0), every energy index and every pitch index (`vq_probe.f32`, `probes.json`).

**Measured.**
* The two stages add: vector(n1, n2, e) = s1[n1] + s2[n2] - s1[0] + E[e] - E[0], exact (post filter off).
* Energy: E[e] = 10 + 2.5 e dB (e = 0..15), exact.
* Pitch: F0 = 50 x 8^(w/64) Hz for w = 1..63 (Wo = 2 pi F0 / 8000; max error 4e-5 Hz); w = 0 = unvoiced, the decoder
  then uses F0 = 80 Hz. codec2.pdf says the pitch is log-quantised between 50 and 400 Hz; the exact grid is measured.
* Rate K sample frequencies: codec2.pdf eq. "warp(k,K)" (K = 20 points evenly spaced in mel between 200 and 3700 Hz)
  with **mel(200) and mel(3700) rounded to whole mels (283, 2072)**: max error 3e-6 kHz; the unrounded formula is
  up to 1 Hz off.
* Post filter: codec2.pdf eq. for p with P_gain = 1.5, R_k = 20 log10(f_k / 300 Hz), and G chosen so that the
  **linear power sum of the pre-emphasised vector** is unchanged: matches all 512 stage-1 probes within 1e-5 dB
  (normalising on the un-pre-emphasised vector misses by up to 4.7 dB). It acts on the mean-removed vector; the mean
  is added after.

### S10. Decoder: interpolation and model per subframe

**Did.** The decoder's model (Wo, L, voicing, rate K surface, A_m, synthesis-filter phase per harmonic) dumped for
every 10 ms subframe of the 400 frames (`dec_model.bin`); the dump path's own synthesis equals the normal decode
sample for sample (decoded as separate processes: the random-phase generator is process-global).

**Measured from the dump.**
* Rate K surface of subframe k (k = 0..3) of frame n = (1 - k/4) v(n-1) + (k/4) v(n) (max error 8e-6 dB): subframe 0
  repeats the previous frame's vector.
* Wo: voiced -> voiced linear in Wo with the same weights; voiced -> unvoiced: subframes 0-1 keep the old Wo, 2-3
  unvoiced at 80 Hz; unvoiced -> voiced: 0-1 unvoiced, 2-3 the new Wo.
* L = floor(pi / Wo) in float arithmetic (80 Hz unvoiced: pi / Wo is a hair under 50 -> L = 49).
* Unvoiced harmonics get random phases: two decodes with different generator states differ (segSNR 18.8 dB, LSD
  4.73 dB by `tools/vox_score.py`), so the decoder criterion is a model match plus a speech-quality floor.

### S11. Encoder

**Did.** The encoder on `speech_16s.wav` (400 frames) with the analysis per frame dumped (Wo and voicing of the four
10 ms subframes, the unquantised rate K vector and mean of the last subframe, full float precision); 26 synthetic
probe signals (harmonic complexes at 55..390 Hz, a level sweep -50..0 dBFS, noise) through fresh encoders.

**Measured.** The frame sends the **last** subframe's analysis (Wo, voicing, rate K vector); checked on the 400 speech frames: the energy
index is the level nearest the mean (400 / 400), the pitch index of a voiced frame the grid point nearest in log F0
(372 / 372), an unvoiced frame sends 0 (28 / 28). Float sensitivity: a second build with -ffast-math -march=native -mfma gives **400 / 400 identical frames**,
so a careful re-implementation can get most frames identical; the checker asks for parameter agreement and reports
identical frames, and the quantiser stage alone (on the reference analysis) must be bit-exact (at most 2 near ties).
The probe frames show the pitch tracker on clean harmonic complexes and the energy index over level.

### S12. Text channels

* **Varicode** (`structure/text.json`): 700D 4 text bits per frame (2 QPSK symbols), 700E 2 (1 symbol), both 25 bit/s,
  no FEC, no scrambling. The bits concatenated in frame order decode with the PSK31 varicode table of our own
  `apps/common/varicode.h` to the sent text (characters MSB first, "00" between characters), as in FreeDV 1600.
* **Reliable text** (`structure/reliable_text.json`, `<mode>/tx/tx_reliable_text.json`): freedv-gui's callsign
  channel. The text channel then carries raw bits (one per text bit) in 128-bit blocks repeated back to back from the
  first frame: 16 ones, then 112 bits. 96 string probes and a unit probe of its bit-pair interleaver (56 pairs) were
  recorded. Check (spec side): after de-interleaving with the measured permutation, every probe block is a codeword of
  the 700E (112,56) code (96 / 96). The 56 data bits hold an 8-bit check value and up to eight 6-bit character codes;
  the build side can read the character codes, bit order and the 8-bit check from the probes (single characters,
  pairs, eight-character strings). The reference receiver decoded "N0CALL" 3 times (700D, +2 and 0 dB) and 2 times
  (700E, +4 and +2 dB).

### S13. Resources (`resources.json`)

Host (Xeon D-1541 2.1 GHz, -O2, float):

| | 700D | 700E |
|---|---|---|
| heap after open | 217.7 KB, of which 139.9 KB host-only statistics arrays -> **78 KB** (largest: receive buffer 34.6 KB = 4320 complex floats) | 200.3 KB -> **61 KB** |
| stack high-water (open + RX + TX) | 58.5 KB | 50.1 KB |
| static tables | VQ 2 x 512 x 20 float + 16 levels = 80 KB; LDPC tables 2.5 KB; filter coefficients (all filters of the library) 4.6 KB | the same VQ; LDPC 1.3 KB |
| RX CPU incl. Codec 2 decode, 16.9 s file | clean 64 ms; 0 dB 96 ms; -2 dB 136 ms (100 LDPC iterations) / 87 ms (10) | clean 77 ms; 0 dB 255 ms / 108 ms; -2 dB 365 ms / 110 ms |
| Codec 2 700C, 16 s | encode 64 ms, decode 29 ms | same |

LDPC iterations matter at threshold: 700D test frames at -2 dB PER 0.20 (100 iterations) / 0.32 (10) / 0.47 (5);
700E at +1 dB 0.18 / 0.23 / 0.32 (12.9 s files).

### Problems on the way (harness)

* Interposed `calloc` was compiled into a call to itself (gcc turned malloc + memset into calloc): `-fno-builtin`.
* The model dump first "mismatched" the decoder: the two decoder instances shared the process-global random
  generator. Decoding in separate processes shows them identical.
* One reported config value printed garbage (a float field printed as int); the measured values were right.
