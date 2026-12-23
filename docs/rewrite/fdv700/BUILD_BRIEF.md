# Build brief: FreeDV 700D and 700E for FREEDV.APP (own code)

Task for the build-side agent. Read `docs/REWRITE_PLAN.md` ("Method") and `docs/REWRITE_AGENT_BRIEF.md` first; the
hard rules there apply. Golden data: `tests/golden/freedv700/` (README there). Spec side's measurements and the
reasoning behind them: `SPEC_JOURNAL.md` (this folder). Log what you read and ran at the end of `CLEANROOM_LOG.md`.

## Goal

Add FreeDV 700D and 700E receive and transmit to our own FREEDV app (`apps/freedv2/`, today FreeDV 1600 on
`own_fdv1600.h`, `own_c2dec.h`, `own_c2enc.h`, `own_c2dsp.h`), interoperable with the reference FreeDV
implementation (freedv-gui, SM1000, ezDV, OpenWebRX users):

1. **Codec 2 700C** decoder and encoder in our own header (`apps/common/own_c2_700c.h` or an extension of the own
   Codec 2 headers): 28-bit frames, 40 ms.
2. **OFDM modem** for 700D and 700E (`apps/common/own_fdv700.h`): TX bit-exact symbol streams; RX with acquisition,
   timing / frequency / phase tracking, pilot-aided coherent QPSK demodulation, soft LDPC decoding, unique-word sync
   handling, the varicode text channel, optionally the reliable-text callsign channel.
3. Mode selection 1600 / 700D / 700E in the app UI (same screen layout as today), ABOUT unchanged.

## What you may read

Public documents (fetch from the web; do not open the codec2 repository's `src/`, `octave/`, `unittest/`, `stm32/`
or any other code, on the web or on disk):

| # | Document | Use |
|---|---|---|
| P1 | codec2 `README_freedv.md` (`https://github.com/drowe67/codec2/blob/main/README_freedv.md`): mode table, notes on 700C/D/E | mode facts: carriers, FEC sizes, text rate, SNR targets |
| P2 | codec2 `README_ofdm.md` (same repository): "Specifications" table (17 carriers, 18 ms symbol, 2 ms cyclic prefix, 1 pilot in 8 symbols, 160 ms frame, 10-bit unique word, (224,112) LDPC, operating points, +-60 Hz sync range, 0.2 Hz/s drift) and its reference list | 700D design numbers |
| P3 | D. Rowe, "Codec 2 Algorithm Description", codec2 `doc/codec2.pdf` (the PDF only; the `.tex` source is fine as a document): sections 3 (analysis, synthesis, NLP, voicing, phase synthesis) and "Codec 2 700C" (rate K resampling, mel warp, two-stage VQ with m-best search, energy, post filter, decoder figure) | the vocoder algorithm |
| P4 | codec2 `doc/modem_codec_frame_design.ods` (spreadsheet, "OFDM" tab) | waveform budget |
| P5 | Rowe's blog (rowetel.com is retired; use `https://web.archive.org/` copies): "Modems for HF Digital Voice" Part 1 (`?p=5420`) and Part 2 (`?p=5448`); "FreeDV 700C" (`?p=5456`); "Towards FreeDV 700D" (`?p=5573`); "FreeDV 700D - First Over The Air Tests" (`?p=5630`); "Steve Ports an OFDM modem from Octave to C" (`?p=5824`); "FreeDV 700D Released" (`?p=6103`); "FreeDV 700E and Compression" (Dec 2020; a mirror: `https://symmetricaldatasecurity.blogspot.com/2020/12/freedv-700e-and-compression.html`) | design rationale: pilot-assisted coherent QPSK, acquisition, 700E's 6 ms prefix and 80 ms frame, clipping |
| P6 | freedv.org, FreeDV GUI `USER_MANUAL.md` (`https://github.com/drowe67/freedv-gui/blob/master/USER_MANUAL.md`) | user-facing behaviour (sync indicator, SNR, text, reporting) |
| P7 | LDPC / RA literature: Gallager, "Low-density parity-check codes" (1963); Jin, Khandekar, McEliece, "Irregular repeat-accumulate codes", Turbo Codes Symp. 2000; MacKay, "Information Theory, Inference, and Learning Algorithms" ch. 47; Richardson & Urbanke, "Modern Coding Theory" | sum-product / min-sum decoding of the measured codes |
| P8 | OFDM synchronisation: Schmidl & Cox, IEEE Trans. Commun. 45(12), 1997; van de Beek, Sandell, Borjesson, "ML estimation of time and frequency offset in OFDM systems", IEEE Trans. SP 45(7), 1997; pilot-symbol-assisted modulation: Cavers, IEEE Trans. Veh. Tech. 40(4), 1991 | acquisition and tracking (your design) |
| P9 | McAulay & Quatieri, "Speech analysis/synthesis based on a sinusoidal representation", IEEE TASSP 34(4), 1986; Oppenheim & Schafer, "Discrete-Time Signal Processing", cepstrum / minimum phase chapter | 700C synthesis and phase from magnitude |
| P10 | PSK31 varicode (our `apps/common/varicode.h`, already clean) | text channel |
| P11 | Watterson, Juroshek, Bensema, "Experimental confirmation of an HF channel model", IEEE Trans. Commun. Tech. 18(6), 1970; ITU-R F.1487 | fading test channels (the golden set uses this model) |

Our own code (all clean): `apps/common/own_c2dsp.h`, `own_c2dec.h`, `own_c2enc.h` (analysis window, NLP, voicing,
synthesis, phase model already built and measured for 1300 / 3200), `own_fdv1600.h`, `apps/freedv2/`, `mdsp.h`,
`varicode.h`, `ftx_ldpc.h` (a sum-product LDPC decoder for FT8, as a pattern), `docs/rewrite/codec2.md` and its
journal, `tools/vox_score.py`, `tools/c2own/`.

**Never open**: anything in a codec2 tree (`<work>/golden_build/codec2_ref/`, `/usr/share/doc/codec2`,
system `libcodec2`, the GitHub sources), `<work>/golden_build/` as a whole, `apps/freedv/`,
`apps/common/c2enc.h`, `c2dec.h`, `fdv1600.h`, `apps/vocoder/`, freedv-gui / ezDV / SM1000 sources, codec2 Python
packages. Do not run the reference binaries either: the golden data has everything they would tell you.

## Data you get (`tests/golden/freedv700/`)

| File | Gives you |
|---|---|
| `structure/ofdm_700D.json`, `ofdm_700E.json` | symbol / prefix lengths, carrier bins and frequencies, pilot row and pilot signs, edge pilots (700D), packet order, frame map with unique-word and text positions, QPSK map, amplitude scale, TX filter response, PAPR / RMS with and without clipper |
| `structure/ldpc_700D.json`, `ldpc_700E.json` | the (224,112) and (112,56) codes: parity masks (encoder) and the sparse check rows (decoder: each check = 3 data bits + two neighbouring parity bits) |
| `structure/interleaver_*.json` | the symbol permutation (and its closed form) |
| `structure/text.json`, `reliable_text.json` | varicode text channel; reliable-text blocks for 96 strings + its bit interleaver |
| `<mode>/tx/tx_expected.json` | 100 / 200 TX frames: payload -> codeword -> symbols, text bits; the test-frame payload |
| `<mode>/inputs/*.wav` + `expected.json` | 76 channel files with the reference receiver's packets, sync, SNR, offset, text |
| `codec700c/bit_layout.json` | 28-bit frame: bits 0-8 VQ stage 1, 9-17 stage 2, 18-21 energy, 22-27 pitch (0 = unvoiced); natural binary, MSB first |
| `codec700c/vq_probe.f32` + `probes.json` | rate K responses: both VQ stages (512 x 20 each), energy levels, Wo per pitch index, the 20 mel sample frequencies, post-filtered stage-1 responses |
| `codec700c/c2_expected.json`, `probes_enc.wav` | encoder output for the speech and for probe signals, with the reference's analysis per frame (Wo / voicing per subframe, rate K vector, mean) |
| `codec700c/dec_700c.wav`, `dec_model.bin`, `probes_dec.wav` | decoder output and its model per 10 ms subframe (Wo, L, voicing, rate K surface, A_m, synthesis-filter phases) |
| `resources.json` | reference heap / stack / CPU |

The journal states what was verified against the documents (mel endpoints rounded to whole mels, post-filter
normalisation domain, F0 grid, energy step, subframe interpolation, L rule); treat these as measured facts and check
them against the data yourself.

## Acceptance

1. `python3 tests/golden/check.py freedv700 <rx.json>` PASS: per file payloads identical to the transmitted ones >=
   reference - max(2, 5 %), coded BER <= reference + 0.5 %, text and reliable text received at least reference - 1
   times, per mode and category >= reference - 1 %, nothing on noise, test-frame PER <= reference + 8 %. The
   numbers to meet: 700D 86 / 100 exact payloads at -2 dB AWGN, 700E 156 / 200 at +1 dB; +-50 Hz offset; 1-2 frames to
   lock (README table).
2. `check.py freedv700 --tx` PASS for both modes: payload, text bits, codeword and symbols bit-exact (the payload part
   needs the 700C encoder bit-exact; check the modem alone first by feeding the golden payloads).
3. `check.py freedv700 --c2enc` PASS (voicing >= 95 %, pitch within one step >= 95 %, energy within one step >= 98 %;
   quantiser stage on the reference analysis bit-exact but 2 frames) and `--c2dec` PASS (segSNR >= 15 dB, LSD <= 5.5
   dB, level +-0.5 dB, model match with `dec_model.bin`).
4. Interop loop on the host: your TX -> golden channel model -> your RX, and your TX WAV decoded by your RX; the
   lead will play your TX WAV into a reference receiver (spec side) as an extra check.
5. Emulator smoke test (as for every rewrite) with a 700D and a 700E golden input injected; FreeDV 1600 still passes
   `check.py freedv`.
6. Sizes into your report for `docs/SIZE_AND_STORAGE.md` / `docs/MEMORY_MOVES.md`.

## Memory and CPU planning (from `resources.json`)

* Today's FREEDV app uses 93.4 of the 98.3 KB big-stack window (1600 RX + TX). 700D / 700E will not fit beside it in
  the window: plan a code module or the large heap (`t2exec=1`, 248 KB region; see section 4 of
  `SIZE_AND_STORAGE.md`), or a separate FDV700 app sharing the screen code.
* Reference RAM (host, float): heap 78 KB (700D) / 61 KB (700E) without host-only statistics, the largest piece a
  receive buffer of 3 frames + 3 symbols of complex floats (34.6 KB for 700D); stack high-water 58 / 50 KB. An own
  design can do much better: keep the input as int16 and mix per symbol (700D: 3 frames = 3840 samples = 7.7 KB), LDPC
  edges 112 x 3 + 2 x 112 = 560 messages (2.2 KB float), LLRs 224 floats, per-symbol pilots.
* The 700C VQ: 2 x 512 x 20 values = 80 KB as float, 40 KB as int16 at 0.01 dB (the measured values have more
  precision; check the decoder criterion still holds) - put it in a data file on the card and load it into the heap
  (memory note: data files on SD).
* CPU, host Xeon D-1541 2.1 GHz, 16.9 s of audio, receiver incl. Codec 2 decode: 700D 64 ms clean, 136 ms at -2 dB
  (100 LDPC iterations), 87 ms with 10 iterations; 700E 77 ms clean, 365 ms at -2 dB (100), 110 ms (10). Codec 2 700C:
  encode 64 ms, decode 29 ms per 16 s. Rough Cortex-A9 / 400 MHz factor 15-25x: 700D RX 6-10 % CPU clean, 13-20 %
  near threshold with <= 10-20 iterations and early stop on satisfied checks; 700E similar with a cap (uncapped at
  threshold it would reach 30-55 %); TX (encoder + modulator) 6-10 %. Cap the LDPC iterations (the test-frame PER
  cost of 10 against 100 iterations is in `resources.json`: 700D -2 dB 0.32 vs 0.20).

## Notes

* Unvoiced harmonics get random phases in the reference decoder; your audio will not be bit-exact (the criterion
  allows for it). Everything else in the decoder model is deterministic and can match closely.
* The TX band-pass filter and the clipper are TX quality items, not interop items; the clipper raises RMS by about
  3.5 dB (`tx_level`). The receiver must cope with clipped input (`clean_clip`, `clip_snr_*`).
* Licence: the VQ values are measured from an LGPL-2.1 implementation (`CLEANROOM_LOG.md`, licence notes): keep them
  in a separate data file and record their provenance in `docs/provenance.json`.
