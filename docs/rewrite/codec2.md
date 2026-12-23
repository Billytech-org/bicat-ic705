# Codec 2 (1300, 3200) and the FreeDV 1600 modem: own implementation

Build-side rewrite, branch `rewrite/codec2`. Replaces `apps/common/c2enc.h`, `c2dec.h` and `fdv1600.h` (LGPL-derived)
with `own_c2dsp.h`, `own_c2dec.h`, `own_c2enc.h` and `own_fdv1600.h`. Journal: `codec2/JOURNAL.md`; clean-room log:
`codec2/CLEANROOM_LOG.md`.

## Sources

| # | Source | Used for |
|---|---|---|
| S1 | D. Rowe, "Codec 2 Algorithm Description", codec2 `doc/codec2.pdf` (rev. ff00a6e, Feb 2025), sections 3.2-3.7, 4 | analysis window (Nw 279, Ndft 512, eq. 2-9), synthesis (eq. 10-15), NLP pitch (s. 3.4, eq. 16-17), MBE voicing (eq. 18-25), phase model (eq. 26-31), LSP / LPC decoder and post filter (eq. 32-37: beta 0.2, gamma 0.5, +3 dB below 1 kHz), bits per mode (table 2) |
| S2 | FreeDV Specification, freedv.org/freedv-specification (K0PFX, VK5DGR) | DQPSK carriers 75 Hz apart at 50 baud, DBPSK pilot of about twice a carrier's power, RRC alpha 0.5 split TX/RX, varicode text MSB first with two zeros between characters, the varicode table |
| S3 | codec2 `README_freedv.md` (mode table), `README_fdmdv.md` | FreeDV 1600 = Codec 2 1300 + Golay (23,12), 25 bit/s text, 1600 bit/s raw |
| S4 | Griffin & Lim, "Multiband excitation vocoder", IEEE TASSP 36(8), 1988 | MBE voicing measure |
| S5 | Makhoul, "Linear prediction: a tutorial review", Proc. IEEE 63(4), 1975; Kabal & Ramachandran, IEEE TASSP 34(6), 1986 | LPC (autocorrelation, Levinson-Durbin), LSP root search |
| S6 | Divsalar & Simon, "Multiple-symbol differential detection of MPSK", IEEE Trans. Commun. 38(3), 1990; Proakis, Digital Communications, 5.2.8 | DQPSK receiver |
| S7 | M17 specification (m17project.org): stream frame payload = 2 x Codec 2 3200 frames (16 bytes) | FRANKEN2 M17 voice (framing already in `dv_m17.h` / `dv_tx.h`) |
| S8 | Golden data `tests/golden/freedv/` (inputs, `tx/tx_expected.json`, `codec2/c2_expected.json`, `dec_1300.wav`, `dec_3200.wav`) | everything the documents do not print: measured, see below |

## What was measured (not in the documents)

* **FreeDV 1600 frame** (from `tx_expected.json`): carrier c at 1500 + 75 m Hz, m = c-8 (c < 8) or c-7; pilot at 1500 Hz,
  amplitude 2 (6 dB above a carrier); Gray dibits 00 -> 0, 01 -> 90, 11 -> 180, 10 -> 270 degrees; symbol 1 carries
  frame bits 0-31 (carrier c: bits 2c, 2c+1), symbol 2 bits 32-63; the pilot turns 0 degrees on symbol 1 and 180 on
  symbol 2; codec bit 2 is replaced by the text bit; Golay (23,12), g(x) = 0xC75, over bits 0-7 and 11-14 (MSB
  first, after the text bit is in place), parity in bits 52-62; bit 63 = 0.
* **Codec 2 1300 frame** (52 bits): voicing of the four 10 ms subframes (bits 0-3), pitch index (4-10), energy index
  (11-15), ten LSP indices (16-51: 4,4,4,4,4,4,4,3,3,2 bits). **3200** (64 bits): voicing of the two subframes (0-1),
  pitch (2-8), energy (9-13), ten LSP-difference indices of 5 bits (14-63). All indices Gray coded, MSB first.
* **Pitch**: F0 = 50 + 350 i / 128 Hz (w0 linear between 2 pi 50 / 8000 and 2 pi 400 / 8000 in 128 steps).
* **Energy**: 32 levels, 50 / 31 dB apart (fitted step; base and level matched to the reference decode).
* **LSPs, 1300**: value = base + step x index, (base, step) Hz = (225, 25), (325, 25), (500, 50), (700, 100), (950, 100),
  (1100, 100), (1500, 100), (2300, 100), (2500, 100), (2900, 200).
* **LSP differences, 3200**: 25 (i + 1) Hz, except differences 4-6 above index 7: 200 + 50 (i - 7) Hz. Closed loop
  (each difference against the previous quantised LSP).
* **Encoder timing**: the parameters sent are those of the frame's last 10 ms subframe; the LPC / LSP analysis
  window (Hann, 279) is centred 80 samples before that subframe's first sample; NLP over the newest 320 samples;
  LPC with a 0.995 bandwidth expansion (best agreement with the reference indices).

## Design (ours)

* **Modem RX** (`own_fdv1600.h`): mixer to 1500 Hz + offset, 64-tap low-pass, decimation to 2 kHz; 17 matched RRC
  filters (4 symbols) evaluated at four points per symbol; timing from the Rs component of the summed envelope;
  acquisition from the pilot's two lines at +-12.5 Hz (512-point FFT, averaged); frequency tracking from the
  squared pilot difference; sync check by pilot coherence and the 0 / 180 degree frame pattern; detection: plain
  differential below 3 dB estimated SNR, four-symbol multiple-symbol differential detection above; Golay decoding
  with `vox_fec.h`; varicode with `varicode.h`; a frame is not put out when the pilot has gone (signal end).
* **Modem TX**: RRC 6 symbols at 8 kHz, carrier table, the measured frame layout; phases bit-exact.
* **Decoder** (`own_c2dec.h`): S1 sections 3.3, 3.6, 3.7 with the measured tables: LSP interpolation per 10 ms
  subframe (1300: 1/4..3/4, 3200: 1/2), energy interpolated in dB, LSP -> LPC, 512-point LPC power spectrum, post
  filter as S1 eq. 37, harmonic amplitudes by band energy (eq. 35), phases from the excitation model + arg 1/A,
  unvoiced: random phases (3200 at F0 = 50 Hz as S1 says, 1300 at the sent pitch: measured), IDFT synthesis with
  triangular overlap-add.
* **Encoder** (`own_c2enc.h`): S1 sections 3.2, 3.4, 3.5, 3.7: Hann 279 window, NLP (square, notch, 48-tap low-pass,
  decimation by 5, 512-point DFT, sub-multiple search, eq. 17 refinement), MBE voicing (eq. 24: sum of the per-band
  ratios, > 6 dB), LPC (autocorrelation, Levinson-Durbin), LSPs by Chebyshev sign search + bisection, nearest-level
  quantisation, Gray coding.

## Interfaces

| Header | Calls |
|---|---|
| `own_fdv1600.h` | `fdv_tx_init(&t, text)`, `fdv_tx_frame(&t, codec7, pcm320)`; `fdv_rx_init(&r)`, `fdv_rx_feed(&r, pcm, n, cb, ctx)`; `r.sync == 2`, `r.snr_db`, `r.foff`, `r.text` |
| `own_c2dec.h` | `c2dec_init(&d, 1300 / 3200)`, `c2dec_frame(&d, bits, pcm)` -> 320 / 160 samples |
| `own_c2enc.h` | `c2enc_init(&e, 1300 / 3200)`, `c2enc_frame(&e, pcm, bits)` -> 7 / 8 bytes |
| `voxown_mod.h` (VOXIMBE / VOXOWN 1.1) | codec `DV_VC_C2_3200`: packed frames, 8 bytes MSB first per 64 bits (as `dv_rx.h` and `dv_tx_m17_stream` carry them) |
