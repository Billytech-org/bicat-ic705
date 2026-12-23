# SSTV 24+: 28 modes, own JPEG (branch `work/sstv24`)

SSTV.APP 0.5. Goal: match and beat BI1BIF's SSTV (23 modes, JPEG pictures; facts in
[../COMPETITIVE_BI1BIF.md](../COMPETITIVE_BI1BIF.md)). All code is ours:

- `apps/common/sstv_rx.h`, `apps/common/sstv_tx.h`: receiver and transmitter, 28 modes.
- `apps/common/jpeg_tab.h`, `jpeg_dec.h`, `jpeg_enc.h`: baseline JPEG decoder and encoder, written from ITU-T T.81.
- `apps/common/imgscale.h`: streaming scale and crop (no frame buffer).
- `apps/sstv/sstv.c`: the app.

## Result

| | BI1BIF v1.8.1 | SSTV 0.4 (before) | **SSTV 0.5** |
|---|---|---|---|
| Modes, RX | 23, auto (VIS) | 9 | **28**, VIS auto **or started by hand** (RX > mode) |
| Modes, TX | 23 | 9 | **28** |
| BI1BIF's list covered | - | 9 of 23 | **23 of 23** (Robot 36/72, Martin M1-M4, Scottie S1/S2/DX, SC2-180, PD 50-290, BW 8/12/24, P3/P5/P7), plus Scottie S3/S4, Robot 12/24 colour, AVT 90 |
| RX output | slots in Icom's picture screen | 24-bit BMP, 320 wide (PD 120/180 every other line) | the mode's own size (up to 800 x 616), **JPEG** (~25-80 KB) or BMP or both |
| TX pictures | baseline JPEG via Icom's picker | 24-bit BMP, exactly 320 x 256 | **any .JPG / .BMP** in Apps, any size, cropped and scaled to the mode (12 MP photos too) |
| SSB reception | broken per users (#38) | works | works; host-tested to about -4 dB SNR (VIS) |

## Sources

| Source | Used for |
|---|---|
| JL Barber N7CXI, "Proposal for SSTV Mode Specifications", Dayton SSTV forum, 20 May 2000 ("the Dayton Paper"; copy: <https://www.darc.de/fileadmin/filemounts/distrikte/q/ortsverbaende/01/images/SSTV/Dayton_Paper.pdf>, local copy `<work>/research/sstv_specs/dayton.pdf`, outside the repository) | VIS header and code (7 bits LSB first, even parity); Martin M1/M2, Scottie S1/S2/DX, Robot 36/72, Wraase SC2-180, Pasokon P3/P5/P7, PD 50/90/120/160/180/240/290: VIS codes, scan sequences, sync / porch / scan / separator times, line counts; Appendix A (1500 + 3.1372549 x value) and B (BT.601 Y, R-Y, B-Y) |
| M. Bruchanov OK2MNM, "Image Communication on Short Waves" (SSTV handbook, <https://sstv-handbook.com>, version of 13 Nov 2025; local copy `<work>/research/sstv_specs/sstv-handbook.pdf`) | Martin M3/M4 (table 4.4), Scottie S3/S4 (table 4.5), Robot 12/24 colour (table 4.3, section 4.2.2), AVT 90 (table 4.6, section 4.2.5: digital header, 102.4 Bd, 1600 / 2200 Hz, mode bits 101, 5-bit count), chapter 5 table "List of SSTV modes" (VIS codes 36, 32, 52, 48, 0, 4, 2, 6, 10, 68; durations; Robot B/W) |
| PY4ZBZ mode table, <https://www.qsl.net/p/py4zbz/sstv/Tabemodo.htm> | cross-check of lines / columns / durations (M3/M4, S3/S4: 128 lines shown doubled; Robot B/W 8 and 12: 120 lines) |
| ITU-T T.81 (09/92) = ISO/IEC 10918-1 | the whole JPEG codec; clauses cited in the headers: A.2.2-A.2.4 (block / MCU order, partial MCUs), A.3.1 (level shift), A.3.3 (FDCT / IDCT), A.3.4 (quantisation), Figure A.6 (zigzag), B.1.1.2 / B.1.1.5 (markers, byte stuffing), B.2.2 / B.2.3 (frame, scan headers), B.2.4.1 / B.2.4.2 / B.2.4.4 / B.2.4.5 (DQT, DHT, DRI, COM), Annex C (Huffman code generation, Figures C.1-C.3), E.2.4 (restart intervals), F.1.2.1-F.1.2.3 (encoding DC / AC, stuffing), F.2.2.1-F.2.2.5 (decoding: EXTEND, Figure F.13, DECODE Figure F.16, Decoder_tables Figure F.15, RECEIVE, NEXTBIT), Annex K.1 / K.3 (example quantisation and Huffman tables) |
| ITU-T T.871 (05/2011) JPEG File Interchange Format | YCbCr <-> RGB (section 7), the JFIF APP0 segment (section 10.1) |
| ITU-R BT.601 (via Barber appendix B) | Robot / PD colour (studio range) |

**Clean room.** BI1BIF's repository has no licence: nothing under `research_thirdparty/bi1bif*` was opened; only the
facts in COMPETITIVE_BI1BIF.md (mode list, JPEG pictures) were used. No libjpeg, stb_image, QSSTV, MMSSTV, slowrx or
other SSTV / JPEG source was read. Two outside programs were used **only as black-box test oracles**, never read and
nothing copied: Pillow 12.3 (libjpeg) in `apps/common/test/jpeg_check.py`, and the MIT `sstv` 0.2.0 Python package
(Rust core) in `apps/sstv/test/xref.py`.

### Mode facts that the sources leave open (our decisions)

- **Robot 12 colour**: the handbook gives line sync 7.0 ms, colour sync 3.0 ms, Y 60 ms, colour 30 ms (100 ms, 120
  lines, 160 wide, R-Y / B-Y alternating like Robot 36). We send sync 7 ms, Y 60 ms, separator 3 ms (1500 Hz even /
  2300 Hz odd line), colour 30 ms, no porches.
- **Robot 24 colour**: handbook 12 / 6 / 6 ms syncs with Y 88, R-Y 44, B-Y 44 ms = Barber's Robot 72 layout with
  shorter scans: sync 9 + porch 3, Y 88, separator 4.5 + porch 1.5, R-Y 44, separator 4.5 + porch 1.5, B-Y 44 =
  200 ms x 120 lines = 24 s. Width 320 (table 4.3; the chapter 5 table says 160).
- **Robot 72's second porch**: Barber writes "(8) Porch 1.5 ms 1500 Hz" after the 2300 Hz separator. We send that.
- **Robot B/W 8 / 12 / 24**: VIS 2 / 6 / 10 (the green-component codes of chapter 5), 8 / 12 / 24 s. We use sync 7 ms
  + Y 60 ms, 160 x 120 (B/W 8, 67 ms x 120 = 8.0 s), sync 7 + Y 93 ms, 320 x 120 (B/W 12) and 320 x 240 (B/W 24),
  100 ms lines. The handbook's B/W rows have their line / column columns mixed up; these timings fit its durations.
- **AVT 90 header**: 32 frames, each a 1900 Hz mark and 16 bits (mode 101, 5-bit count 0..31, then the byte
  inverted), MSB first, 1 bit = 1000 / 102.4 ms, 1600 Hz = 0, 2200 Hz = 1; we take the mark as one bit long (the
  handbook's figure does not settle it). Lines R, G, B 125 ms each, no line sync. Our receiver times the picture from
  the VIS stop bit's trailing edge + the header length. **Interworking with MMSSTV / the original AVT is not verified.**
- **Pasokon**: Langner's 4800 Hz clock (Barber): sync 25, porch 5, pixel 1 tick for P3, x1.5 P5, x2 P7. We use the
  exact values (5.2083 ms ...), Barber rounds to 0.001 ms.
- **120 / 128-line modes** (M3, M4, S3, S4, Robot 12 / 24, B/W 8 / 12): each received line is shown twice; 160-pixel
  modes each pixel twice, so every saved picture is about 4:3. Martin M2 / M4 and Scottie S2 / S4 send 320 pixels
  per line as Barber specifies for M2 / S2 (the handbook lists 160).

All 28 total times computed from our table agree with the sources (Barber: M1 114.3, M2 58.06, S1 109.6, S2 71.1,
DX 268.9, PD 50 ... 290: 49.7 / 90.0 / 126.1 / 160.9 / 187.1 / 248.0 / 288.7, SC2-180 182, P3 / P5 / P7 203 / 304.6 /
406.1 s; OK2MNM: M3 57, M4 29, S3 55, S4 36, R12 12, R24 24, B/W 8 / 12 / 24 s).

## The modes (`SSTV_MODES[]` in sstv_rx.h)

| # | mode | VIS | sent | saved | line (ms) | time (s) | source |
|---|---|---|---|---|---|---|---|
| 0 | Martin M1 | 44 | 320x256 | 320x256 | 446.446 | 114.3 | Barber |
| 1 | Martin M2 | 40 | 320x256 | 320x256 | 226.798 | 58.1 | Barber |
| 2 | Scottie S1 | 60 | 320x256 | 320x256 | 428.220 | 109.6 | Barber |
| 3 | Scottie S2 | 56 | 320x256 | 320x256 | 277.692 | 71.1 | Barber |
| 4 | Scottie DX | 76 | 320x256 | 320x256 | 1050.300 | 268.9 | Barber |
| 5 | Robot 36 | 8 | 320x240 | 320x240 | 150.000 | 36.0 | Barber |
| 6 | PD 90 | 99 | 320x256 | 320x256 | 703.040 | 90.0 | Barber |
| 7 | PD 120 | 95 | 640x496 | 640x496 | 508.480 | 126.1 | Barber |
| 8 | PD 180 | 96 | 640x496 | 640x496 | 754.240 | 187.1 | Barber |
| 9 | Martin M3 | 36 | 320x128 | 320x256 | 446.446 | 57.1 | OK2MNM t4.4, ch5 |
| 10 | Martin M4 | 32 | 320x128 | 320x256 | 226.798 | 29.0 | OK2MNM t4.4, ch5 |
| 11 | Scottie S3 | 52 | 320x128 | 320x256 | 428.220 | 54.8 | OK2MNM t4.5, ch5 |
| 12 | Scottie S4 | 48 | 320x128 | 320x256 | 277.692 | 35.5 | OK2MNM t4.5, ch5 |
| 13 | Robot 12 | 0 | 160x120 | 320x240 | 100.000 | 12.0 | OK2MNM t4.3, ch5 |
| 14 | Robot 24 | 4 | 320x120 | 320x240 | 200.000 | 24.0 | OK2MNM t4.3, ch5 (Barber's R72 layout) |
| 15 | Robot 72 | 12 | 320x240 | 320x240 | 300.000 | 72.0 | Barber |
| 16 | PD 50 | 93 | 320x256 | 320x256 | 388.160 | 49.7 | Barber |
| 17 | PD 160 | 98 | 512x400 | 512x400 | 804.416 | 160.9 | Barber |
| 18 | PD 240 | 97 | 640x496 | 640x496 | 1000.000 | 248.0 | Barber |
| 19 | PD 290 | 94 | 800x616 | 800x616 | 937.280 | 288.7 | Barber |
| 20 | Wraase SC2-180 | 55 | 320x256 | 320x256 | 711.023 | 182.0 | Barber |
| 21 | Pasokon P3 | 113 | 640x496 | 640x496 | 409.375 | 203.1 | Barber |
| 22 | Pasokon P5 | 114 | 640x496 | 640x496 | 614.062 | 304.6 | Barber |
| 23 | Pasokon P7 | 115 | 640x496 | 640x496 | 818.750 | 406.1 | Barber |
| 24 | Robot B/W 8 | 2 | 160x120 | 320x240 | 67.000 | 8.0 | OK2MNM ch5 |
| 25 | Robot B/W 12 | 6 | 320x120 | 320x240 | 100.000 | 12.0 | OK2MNM ch5 |
| 26 | Robot B/W 24 | 10 | 320x240 | 320x240 | 100.000 | 24.0 | OK2MNM ch5 |
| 27 | AVT 90 | 68 | 256x240 | 256x240 | 375.000 | 95.3 (+ header) | OK2MNM t4.6, 4.2.5 |

Entries 0-8 are SSTV 0.4's modes in the same order. Long modes need `txmax=` in BICAT.CFG above their time (B-ICAT
allows up to 600 s; P7 is 407 s).

## Receiver changes

- Seven line layouts (Martin-like with colour order GBR / RGB: Martin, SC2-180, Pasokon; Scottie; Robot 36-like;
  Robot 72-like; PD; B/W; AVT without line sync). Lines come out at the mode's own width (up to 800); each pixel is
  the box integral of the demodulated frequency over its time span (partial samples weighted): at 8 kHz a PD 120 /
  P3 pixel is only 1.5-1.7 samples long. PD 120 / 180 are now 640 x 496 (before: 320 wide, every other line).
- **VIS hardening.** The narrow 1200 Hz path that reads the VIS bits returns "about 1200 Hz" for noise alone, so a
  window lying partly on the leader passed the start-bit test; at +80 Hz tuning error and 10 dB SNR every mode was
  started as PD 120 (SSTV 0.4 too), and in the stress test Scottie S4 / Robot B/W 12 / AVT 90 were read one bit
  shifted (PD 180 / Robot 72 / Robot 36). Now (a) start, stop and each data bit must carry clearly more narrow-path
  power than the leader did, and (b) of the alignments that pass in a row (5 ms apart) the one with the clearest
  bits wins; its time is the picture's start. Sensitivity unchanged (`vis_sweep`: -2 dB 24/24, -4 dB 14/24), 0 false
  starts in 2 x 30 min of noise.
- **Line count kept through fades** after a valid VIS: a picture now ends after 60 lines in a row without a sync (it
  was 20 until 8 syncs were fitted), drawn on the predicted timing (BI1BIF's Robot 36 feature, for every mode).
  Robot 36 at 0 dB: 240 lines instead of 20.
- **Manual start** (`sstv_rx_start`): a picture in a chosen mode from now, the first sync searched over a whole line
  period, then the usual tracking. For when the VIS was missed.
- AVT 90: no line sync; t0 = the VIS stop bit's trailing edge (found 60 ms later in the ring) + 30 ms + the header.

## Transmitter changes

`struct sstv_tx_cb` has the source size (`sw`, `sh`); 0 = the classic 320 x 256. Scan line k takes row k * sh / lines
and each scan sends the row's sw pixels in the scan's time. With a 320 x 256 source the nine old modes send exactly the
old samples: `apps/sstv/test/compat.sh` builds a dumper against SSTV 0.4's headers (git `bf30d94`) and the new ones and
compares the raw output byte for byte (all 9 identical, e.g. Martin M1 1,844,002 bytes, sha256 d62e82efeaa4dc33...).
The app gives card pictures at the mode's own size, so PD 290 really sends 800 pixels per line.

## JPEG

**Decoder** (`jpeg_dec.h`, 5,448 B state on ARM): SOF0 / SOF1, 8-bit, Huffman, 1 or 3 components, interleaved scan,
sampling 1 / 2 / 4 (4:4:4, 4:2:2, 4:2:0, 4:1:1 ...), restart intervals, APP14 Adobe RGB, JFIF YCbCr. Refused with a
reason: progressive ("save it as baseline"), arithmetic, lossless, 12-bit, CMYK, non-interleaved colour scans, DNL,
Huffman table ids 2-3. Huffman: Annex C tables and the F.16 DECODE procedure plus our 8-bit look-ahead. IDCT: the
A.3.3 formula, separable, Q13 basis, rows with all-zero coefficients skipped, DC-only blocks flat. **DC-only mode**:
when the (cropped) source is at least 8 x the target in both directions, each block becomes one pixel (its mean,
A.3.3 at u = v = 0), the AC coefficients are only Huffman-skipped: a 4000 x 3000 photo to 320 x 256 in 133 ms on the
host (the full IDCT to 640 x 496 takes 0.97 s).

**Scaler** (`imgscale.h`): crop to the target's aspect ratio around the centre, then area mean when shrinking and
the nearest pixel when enlarging; horizontally while the producer hands over a band (one JPEG MCU row, or one BMP
row), vertically when `isc_row()` pulls the next target row. No division per source pixel (the next boundary is
kept per row). Work memory: bandrows x tw x 3 + tw x 12 + 16 x bandrows bytes (4:2:0 to 800 wide: 48.3 KB).

**Encoder** (`jpeg_enc.h`, 4,036 B state): baseline 4:2:0, Annex K tables (quality 85 by default, the usual
scaling, 50 = Annex K as printed), JFIF APP0, a COM with the mode name, rows streamed one at a time (16-row band:
32 x width bytes, 25.6 KB at 800). A picture that ends early is completed with black rows, so the file is always a
valid JPEG of the announced size.

## Memory (docs/MEMORY_MOVES.md, docs/SIZE_AND_STORAGE.md)

App window: image 48,100 + bss 46,428 = **94,528 of 98,304 B** (3,776 B free; SSTV 0.4: 76,600; 94,016 at the first sstv24 commit, then the preview time in the log and the 2026-12-11 screen fixes). `sstv.c` is now built `-Os`
(as B-BIT; with `-O2` it was 107 KB) with its own `memset` / `memcpy`. bss grew by the transmitter's six line buffers
at 800 px (4.8 KB, were 1.9 KB). Heap (76 KB = 96 KB minus the 20 KB stack):

| phase | heap use |
|---|---|
| listening | receiver state 25,616 B (2 s ring 16 KB, VIS history, five 800-px line buffers) |
| receiving, save JPEG | + encoder 4,048 + 32 x width (PD 290: 25,600) = 55.3 KB worst |
| preview of a card picture (not while receiving) | + decoder 5,456 + scaler for 240 wide (<= 14.7 KB) after the receiver state |
| sending a card picture | the receiver rests (re-initialised after TX): 4-row cache 12 x width + decoder 5,456 + scaler (4:2:0: 48 x width + 12 x width) = 63.3 KB at 800 |

A preview decode feeds the receiver every 8 rows; when a VIS starts a picture, the preview stops at once (the
encoder takes the same area).

## Tests (host, `apps/sstv/test`, `apps/common/test`)

- `compat.sh`: the nine SSTV 0.4 modes, TX byte-identical (above).
- `golden.py BUILD OUT`: all 28 modes, spec generator at clean / 20 / 10 / 5 dB and a stress case (10 dB, +80 Hz,
  +150 ppm clock, 2 s fade), and our own transmitter clean / 10 dB, decoded by our receiver; PSNR against the
  source. Table: `apps/sstv/test/results/golden.md`; WAV SHA-256s `results/golden_SHA256SUMS`; the WAVs are in
  `<work>/emufarm/stim/sstv24/` (outside the repository). Every mode is detected by its VIS in every case.
  Clean: 44.6-47.6 dB RGB / B/W, 36.0-40.1 dB colour-difference modes (chroma subsampling of the test picture).
- `mksstv.py` (generator) is **not independent**: the same author wrote it and the C code from the same tables.
- `xref.py`: the independent check with the `sstv` package (18 of our modes). Their TX -> our RX: RGB modes 44.5-46.6
  dB; Robot / PD 27.3-27.6 dB, 37.6-43.2 dB after a gain / offset fit (that package sends Robot / PD colour full range,
  Barber appendix B is studio range: the timing is right, the colour scale differs). Our TX -> their RX: decoded in
  all 18 modes, PSNR 17.6-26.9 dB: RGB modes 1-8 dB above their own loopback (19.2-21.6 dB), Robot / PD within
  1.5 dB of it (17.3-19.0 dB; the colour-range difference again). At 10 dB SNR their decoder decodes
  nothing (also not its own signals); ours decodes all 18 of their transmissions (15.5-27.3 dB).
  Tables: `results/xref_clean.md`, `results/xref_10dB.md`.
- Independent RX references on Linux: **QSSTV 9.5.8-3 installs from Debian bookworm** (`apt-get install qsstv`) but
  is GUI-only (Qt; its replay-from-file is a menu action, no batch mode, no `xdotool` here), so it was not automated;
  **slowrx is not packaged** in bookworm.
- `vis_sweep` (scratch script, results above): VIS detection over 8 seeds x 3 modes with -90..+70 Hz offsets.
- 2 x 30 min of noise (two levels): 0 false starts.
- `apps/common/test/jpeg_check.py` (Pillow as oracle): decode 4:4:4 57.2 dB, 4:2:2 38.7, 4:2:0 36.4 dB against
  Pillow's decode (Pillow smooths upsampled chroma, we repeat samples: T.81 leaves it open), grey 60.7 dB, restart
  markers by blocks and by rows, progressive / CMYK refused, truncated and random files handled; a 4000 x 3000 photo
  to every SSTV size (33.9-48.5 dB against Pillow's crop + box resize); encoder: DQT at quality 50 and all four DHT
  byte-identical to the Annex K tables Pillow writes, Pillow decodes ours at the same PSNR as its own encoder gives
  (q75: 28.0 / 28.0 dB, 11,661 vs 11,857 B; a 320 x 256 BMP is 245,814 B), sizes 17x9 .. 800x616, a cut picture.
- Fuzz: 1,200 mutated JPEGs through the decoder under ASan / UBSan: no fault.

## Emulator run (2026-12-11, farm instance 28)

Release `20261210-ce6b388` (firmware unchanged by this track: `git diff main -- bicat/` is empty) with this branch's
SSTV.APP on its card, plus `BICAT.CFG` `tx=1 txmax=600`, `SSTV.CFG` `save=both`, the test pictures `PHOTO1.JPG`
(4000 x 3000 baseline), `PHOTO2.JPG` (1024 x 768, 4:2:2, restart markers), `PROG.JPG` (progressive), `WIDE.BMP`
(1280 x 720, 32 bit). USB-D on 14.230 MHz, DATA MOD = WLAN poked for TX. Driver `apps/sstv/test/emu_sstv24.py`
(steps `start`, `lists`, `save`, `manual`, `pictures`, `tx`, `rec`, `exit`); screenshots and the card's pictures in
`<work>/captures/sstv24_20261211/` (N0CALL). The guest ran at 0.055-0.07x real time (host shared), so all
28 modes (about 3,300 guest seconds, 7-9 hours) were not received: a representative set of 13 covers every line
layout (B/W, Robot 36-like, Robot 72-like, Martin, Scottie, PD, AVT) and the largest picture (PD 290, 800 x 616).

**RX.** The golden WAVs (`<work>/emufarm/stim/sstv24/*_clean.wav`) concatenated with 4 s gaps, played into
the receive audio (`emu_local.py audio`). Every picture was started by its VIS, received to the end and saved as
JPEG and BMP (SRX001-013); B-ICAT's receive-ring overrun counter did not move during the whole run.

| mode | size | PSNR on the emulator (BMP) | same WAV on the host | JPEG on the card | JPEG vs the BMP |
|---|---|---|---|---|---|
| Robot B/W 8 | 320x240 | 34.42 dB | 45.51 dB | 5,830 B | 48.8 dB |
| Robot 12 | 320x240 | 23.40 dB | 36.02 dB | 8,941 B | 35.4 dB |
| Robot B/W 12 | 320x240 | 46.75 dB | 47.31 dB | 5,082 B | 49.3 dB |
| Robot 24 | 320x240 | 28.64 dB | 36.52 dB | 7,669 B | 37.1 dB |
| Robot B/W 24 | 320x240 | 39.88 dB | 47.90 dB | 5,020 B | 48.9 dB |
| Martin M4 | 320x256 | 32.81 dB | 44.63 dB | 6,762 B | 40.5 dB |
| Robot 36 | 320x240 | 30.08 dB | 37.40 dB | 7,263 B | 37.0 dB |
| Scottie S4 | 320x256 | 29.25 dB | 44.59 dB | 6,747 B | 39.1 dB |
| PD 50 | 320x256 | 32.88 dB | 36.67 dB | 7,885 B | 38.6 dB |
| Robot 72 | 320x240 | 28.46 dB | 39.54 dB | 7,106 B | 34.1 dB |
| AVT 90 | 256x240 | 15.37 dB | 46.07 dB | 5,618 B | 38.2 dB |
| Martin M1 | 320x256 | 33.27 dB | 47.20 dB | 7,554 B | 37.2 dB |
| PD 290 | 800x616 | 35.26 dB | 39.83 dB | 30,453 B (BMP 1,478,454 B) | 40.8 dB |

The pictures are right except for a few lines each that come out shifted sideways for 1-4 lines (Robot 12 also with
the wrong colour difference for those lines). The cause is in the input, not in the decoder: the same concatenated
WAV, resampled to 48 kHz and decimated with B-ICAT's own `FIR_D6` table on the host, decodes clean (Martin M4 43.95
dB, Robot 12 36.01 dB, no bad row), and host runs with 6-24 samples cut out (one to four 0.75 ms Icom audio blocks)
give the same picture. AVT 90 shows it best: having no line sync, its lines move right in steps (6 px at the top,
50 px = about 24 ms at the bottom), so the slips add up to about 0.025 % of the 95 s. They happen before B-ICAT's ring
(its overrun counter stays put), so they are lost or repeated 48 kHz blocks in Icom's audio task on the emulator. The
transmit side shows the mirror image (below). **Whether the real radio does this is open**: on radio day, receive
Martin M1 and AVT 90 from a file played into the radio and look for the same steps.

A receiver tweak that takes such a step whole when two syncs in a row are off the same way (0.4 ms) was tried and
dropped: the 28-mode golden table stayed identical, but on drop tests over ten modes it gave -0.36 .. +0.64 dB.

**UI.** Both mode lists (MODE: 28 modes with their length; RX: start a mode now, SAVE JPEG / BMP / JPEG+BMP), the
SAVE cycle (kept in `SSTV.CFG`), a manual start (RX > R36 with no signal: the picture ends after 20 lines without a
sync and is saved), the picture list (alphabetical: PHOTO1, PHOTO2, PROG, SSTV1-5, WIDE, then the five test images;
preview decode times in the daily log: 4000 x 3000 JPEG 527 ms (DC-only), 1024 x 768 4:2:2 JPEG 855 ms, 320 x 256 BMP
228 ms, 1280 x 720 32-bit BMP 2,844 ms; PROG.JPG refused with "progressive JPEG: save it as baseline"). Taps on IMAGE
while a big picture is still loading count once (the input loop keeps the last button). Fixed from these screens: the
RX button now follows a picture's start and end (it was redrawn only on input, so a VIS start never showed
"receiving" and a manual start kept it after the end; it shows the short name, `receiving R36`), and the refusal
text and the listening hint no longer run past the preview / the screen edge (re-checked on the emulator with the
final build: `final/` in the capture set).

**TX.** `tx=1`, the app's SEND, the radio's transmit audio recorded from the emulator (`emu_local.py rec`; on the farm
it is DR_AF **L**, the right channel stays silent), taken to 8 kHz and decoded by our receiver on the host
(`sstvhost --each`). End of transmission read from B-ICAT's control block (`tx_count`, `tx_keyed`, `tx_blocks`,
`tx_under`). Text overlay `N0CALL` on every picture.

| mode | picture | on the air | underrun blocks (key-up / picture / drain) | decoded on the host |
|---|---|---|---|---|
| Robot 36 | test image "grid + ramps" (320 x 256, row-mapped) | 36.9 s | not sampled | VIS, 240 / 240 syncs, 21.0 dB vs the source |
| Scottie S1 | `PHOTO1.JPG` 4000 x 3000 JPEG, cropped and scaled to 320 x 256 (DC-only path) | 110.6 s | 30 / 0 / 164 | VIS, 233 / 256 syncs, 19.8 dB |
| Martin M1 | `PHOTO2.JPG` 1024 x 768 JPEG, 4:2:2, restart markers | 115.3 s | 24 / 0 / 181 | VIS, 224 / 256 syncs, 20.9 dB |
| PD 120 | `SSTV1.BMP` 320 x 256 BMP, scaled up to 640 x 496 | 127.1 s | 18 / 0 / 166 | VIS, 228 / 248 syncs, 14.7 dB (sharp-edged card) |

All four went out complete and at the right length, every picture decodes with its VIS and is plainly the right
picture (decoded PNGs in the capture set, `tx_decoded/`). STOP was tried twice by accident (a driver step's SEND
during a running TX: Martin M1 stopped after 6.3 s, `SSTV stopped` in the log; EXIT during a PD 120: TX stopped after
1.8 s and the app stayed open; EXIT when idle leaves the app, back to the radio's main screen). The PSNR is lower than the host loopback (our TX -> our RX on the host: 24-42
dB, golden table) for the same reason as on receive: the recorded TX audio has about one 1.4 ms insertion every 5 s
(19-24 steps per picture, two 0.75 ms blocks each, always the same way) while `tx_under` stays at 0 during the
picture, so the app kept B-ICAT's ring fed and Icom's audio-out side repeated blocks; the receiver follows each step
over a few lines (jagged edges, colour fringes in Martin / Scottie). The underruns counted at key-up are the app
opening the picture after keying (silence before the VIS, harmless); those at the end are the ring draining before
key-down. **On-air check:** record the radio's own TX (a second receiver or the USB audio) and look for the same steps.

**Random-RAM gate (2026-12-11, after the merge of main 3451270: UI style API 32, boot key default).** Firmware built
by hand from this branch (`git diff main -- bicat/` empty): `bicat/runtime/build.sh` (87,704 of 89,088 B) and
`tools/make_image_own.py` (E140, boot key, re-decode identical, `.dat` md5 dc8a2acd8c) into a scratch release folder
(not under `releases/`), card = the test card with `LAUNCH.APP` / `SYSMON.APP` / `SSTV.APP` from this tree and the
release's `BICAT.CFG` (`tx=0`). `tools/gate_randomram.sh <folder> --app SSTV --seeds "1 2" --inst 28`: **PASSED**,
seed 1, seed 2 and all-0xFF, each with the main screen, SYSMON and SSTV running (picture `PHOTO1.JPG` shown) and zero
faults (no app fault, no forced stop, never in Icom's abort loop).

## Not done / limits

- **SSTV folder**: B-ICAT (API 30-32) lets apps open and list only the Apps folder, `LOGS\`, `MAPS\` and `BACKUP\`.
  The app already lists `SSTV\` first (`bicat_dir_list("SSTV")`) and opens `SSTV\NAME.JPG`; it works once the
  runtime allows the folder (a small change in `svc.c` `s_f_open` / `dir_list`, like `LOGS\`; the runtime has 1,384 B
  free on main 2026-12-11). Not done here: it changes the firmware, not the app.
- Progressive JPEGs are refused (with the reason on screen); EXIF orientation is ignored.
- AVT 90 is checked only against our own generator and transmitter. With no line sync it is also the mode most hurt
  by lost audio blocks (emulator run above).
- Weak-signal picture quality is unchanged from SSTV 0.4 (sync search); 0 dB Robot 36 keeps its lines now but stays
  poor. The 640 / 800-wide modes are decoded at full width from 8 kHz audio: sharper than SSTV 0.4's 320, noisier
  per pixel.
