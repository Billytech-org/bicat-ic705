# JS8 own-code rewrite (branch `rewrite/js8`)

Own JS8 core `apps/common/js8_proto.h` (protocol, CRC-12, LDPC (174,87) encoder, frame packing / unpacking, typed
message -> frames), `apps/common/js8_rx.h` (receiver), `apps/common/js8_ldpc_tab.h` (generated), a new `apps/js8`
(JS8.APP 0.2, same screens and controls as 0.1) and the host tests in `apps/js8_test/`. Clean room, build side: the old
`apps/js8/` sources were removed with `git rm` without being opened; no JS8Call, js8core, WSJT-X, ft8_lib or icap-sdk
code was opened (details under "Clean-room notes").

There is no published JS8 specification. The JS8Call User Guide gives the speeds, the command and group names and the
message forms; the QEX FT8 / FT4 paper gives the family structure JS8 shares with FT8 (79 symbols, three 7 x 7 Costas
arrays, 8-FSK, CRC + LDPC (174, n)). **Everything else was measured**: from the golden vectors (spec-side output,
`tests/golden/js8`) and from real JS8 traffic recorded from public KiwiSDR receivers. Each finding below says how.

## Sources

| Source | Used for |
|---|---|
| JS8Call User Guide (js8call-improved.github.io/downloads/JS8Call_User_Guide.pdf, 2025; KN4CRD's guide continued by the JS8Call-improved project) | speeds and periods (Slow 30 s, Normal 15 s, Fast 10 s, "JS8 40" = Turbo 6 s), bandwidths, frame durations (12.6 / 7.9 / 3.95 s); character set; group names (@ALLCALL, @HB, @APRSIS ...); directed commands (SNR?, GRID, STATUS, HEARTBEAT SNR ...); CQ forms ("CQ CQ CQ" default, CQ DX ...); heartbeat form `CALL: @HB HEARTBEAT GRID`; display of directed / group messages |
| Franke, Somerville, Taylor, "The FT4 and FT8 Communication Protocols", QEX July/August 2020, sections 3, 4, 6 | shared structure: 79 symbols S MA S MB S with Costas arrays at 0 / 36 / 72, 3 bits per 8-FSK symbol, CRC then systematic LDPC (174, n); receiver method (candidates from the average spectrum, Costas sync, soft demapping, BP then OSD) |
| A. Talbot G4JNT, "The Coding Process for the FST4, FST4W, FT8, FT4 and MSK144 Modes used in WSJT-X" (2021, g4jnt.com) and the WSPR / JT65 descriptions it cites | the classic 28-bit call packing (37 x 36 x 10 x 27^3, "N1..N6") and the 15-bit locator ((179 - 10 c1 - c3) x 180 + 10 c2 + c4); both found again in JS8 frames (below) |
| Lin & Costello, Error Control Coding 2nd ed. ch. 3, 17.6; Fossorier & Lin, IEEE Trans. IT 41(5) 1995; J. Stern, LNCS 388 (1989) | GF(2) elimination (generator from the parity checks), sum-product BP, OSD-1, low-weight dual codewords by meet-in-the-middle |
| R. Williams, "A Painless Guide to CRC Error Detection Algorithms" (1993) | the CRC parameter space searched (width, polynomial, padding, reflection, xorout) |
| Proakis, Digital Communications 4th ed. 5.4; Lyons, Understanding DSP 3rd ed. ch. 10, 13 | noncoherent M-FSK log I0 metric; polyphase resampling, complex down-conversion |
| Our own FT8 / FT4 receiver (`apps/common/ftx_modem.h`, own) and `ftx_math.h` | structure of the receiver; math (no libm) |

Data (not code): `tests/golden/js8` (inputs, `expected.json`, `tx/tx_expected.json`); the farm's stimulus WAVs
`emufarm/stim/js8.wav`, `js8tx.wav` (audio); on-air recordings, 2026-12-07 16:24-16:55 UTC, public KiwiSDRs
(Zierikzee NL 7.078 MHz, Glueckstadt DE 14.078 MHz, Trent DE 10.130 MHz, Lincoln UK 3.578 MHz, USB 200-3200 Hz,
`kiwirecorder.py`); kept outside the repo (scratch). The 49 codewords the code was measured from are in
`docs/rewrite/js8_data/codewords.txt` (32 golden, 2 stimulus, 15 on-air); `dual.c` + `measure.py checks` on that file
reproduce `h_rows.txt` exactly.

## Measurements (what no document gives)

| Item | Result | How it was measured |
|---|---|---|
| Tone mapping | tone = the 3 codeword bits (MSB first), **no Gray code** | golden TX tones: the payload hex appears bit for bit in symbols 43-71 only with the identity map (26 of 26 frames) |
| Codeword order | **87 parity bits first, then the 87 message bits** (72-bit payload, 3 type bits, CRC-12) | same: the payload sits at codeword bits 87-158 |
| Costas arrays | Normal 4256130 three times; Fast / Turbo 0623541, 1502364, 2506413 | golden TX tones, symbols 0-6 / 36-42 / 72-78 |
| CRC-12 | 12-bit register, polynomial word 0xc06, the 75 bits MSB first then one 0 bit, result XOR 0x02a (low bit always 0) | search over all 4096 polynomials x padding 0-24 x reflection on XOR differences of golden frames (cancels init / xorout), then the constant; unique (`measure.py crc`) |
| LDPC (174,87) | 87 parity checks: 75 of weight 6, 9 of weight 5, 3 of weight 7; every bit in exactly 3 checks except bits 159 (type MSB) and 173 (CRC LSB), which are 0 in every frame and are treated as known zeros | `dual.c`: all vectors of weight <= 7 orthogonal to 49 received codewords (32 golden + 17 clean on-air), meet-in-the-middle on column syndromes; after removing the two always-zero bits exactly 87 checks remain, rank 87, invertible on the parity half -> generator (`gen_ldpc_tab.py`). Validation: TX bit-exact on all golden frames (3 x 26), and the parity of every further clean on-air frame predicted exactly (see Results) |
| Frame header | payload bit 0 = 1: data ("10" Huffman text, "11" JSC-compressed text); "000" heartbeat / CQ; "011" directed; "001" / "010" not seen in clean frames | golden + on-air frames |
| Heartbeat / CQ frame | 000, call (50 bits), CQ flag (1: CQ, 0: heartbeat), locator (15), form (3) | golden CQs: the locator field fits the JT65 formula exactly (least squares over 9 frames); on-air heartbeats have flag 0 |
| 50-bit call | three groups of three characters (base 38: 0-9, A-Z, space, /), each of the first two followed by a bit that stands for a "/" after it: V = (((T0 2 + f1) 38^3 + T1) 2 + f2) 38^3 + T2 | base-38 digits of the golden calls (N0XYZ, EA8/G4ABC ...) showed the first group exact and a factor 2 after it; the model then fits all 9 golden calls; on-air heartbeats decode to real calls with plausible locators (shown here as N0ABC JN37, N0DEF JO60, N0GHI IO75 ...) |
| CQ forms | 6 = "CQ CQ" (golden), 1 = "CQ DX" (stimulus screen), 0 = the default (guide: "CQ CQ CQ"); 2-5, 7 unknown | golden TX + the 0.1 screenshot; on air form 0 is the common one |
| Directed frame | 011, from (28-bit call), to (28-bit call or group), command (5), number (8) | golden directed frames; the 28-bit fields equal the JT65 call packing |
| Groups | @ALLCALL = 262177560 + 2, @APRSIS = 262177560 + 33 (above the standard call range); other groups unknown | golden frames |
| Commands | 31 = plain directed (text follows), 15 = GRID, 7 = STATUS, 25 = SNR (number = SNR + 31), 29 = heartbeat acknowledgement "HEARTBEAT SNR" (number = SNR + 31) | golden TX ("SNR -12" = 19); 29 from on-air context: sent by many stations to each heartbeat sender within the next two slots, numbers in the SNR range (see Clean-room notes) |
| Huffman text | 40 codes (space E A T R H S N I O G F W M U C L D 5 3 2 Q 1 J 0 X ! ? + - K V . B / 7 6 8 9 4); data frame = "10", codes, a 0 end mark, 1s to the end; a frame takes characters while the codes use <= 69 bits | backtracking over the 13 golden data frames: one solution for 38 (`measure.py huffman`); on-air Huffman frames then read as real text ("ME MICHEL QTH", "TNX FER QSO", "BONNE FETES DE F"); U and K from on-air frames whose text is clear in context ("UR SNR +00. NAME MICHEL", "GL SK", "TNX KRUNO FER"): the only codes in the free code space that make them read |
| Typed messages | as JS8.APP 0.1: "TO text" = directed frame (GRID command when the text starts with GRID: the data then keeps the leading space, " " if empty) + data frames; types first 1 / last 2; a lone "TO" = one frame of type 3 | golden TX lists |

Unknown (no data): the other CQ forms, group codes, command numbers; Huffman codes of P Y Z and other
punctuation (on air they show as `<?>`); the JSC compression (header "11": JS8Call's dictionary, GPL data, not used:
those frames show `<?>`); the compound frames "001" / "010".

## Receiver (`js8_rx.h`)

1. **Capture**: 8 kHz audio -> complex baseband (161-tap polyphase low-pass), 8-bit I/Q with a scale per 64 samples:
   Normal 2400 Hz centred 1550 Hz (14.8 s = 71 KB), Fast / Turbo 3200 Hz centred 1600 Hz (10 s = 64 KB, 6 s = 38 KB).
2. **Candidates**: average Hann spectrum (symbol windows, half overlap, 1024-point FFT); floor = 30 % quantile of
   segments of 4+ signal widths (100 / 200 / 400 Hz), clamped 40 dB under the peak; comb of the 8 tones / floor; local
   maxima above 1.10, f0 300-2700 Hz, up to 80.
3. **Per candidate**: down-convert to a narrow channel (Normal 200 Hz, Fast 160 Hz, Turbo 320 Hz; 32 / 16 / 16
   samples per symbol), int8 with a scale per 32 samples. Coarse sync: one zero-padded FFT per quarter symbol
   (half-tone bins) -> Costas power / mean of the other tones over starts from delay - 1.4 s to delay + 2.4 s and +-2 tones (symbols before the
   slot count as noise); the best 3 peaks. Fine sync on Costas power (half / quarter / 1-sample steps, 1/16 tone).
4. **Demod**: per-symbol DFT of the 8 tones; log I0 metric with signal / noise from the frame; bit LLRs by
   log-sum-exp (no Gray map); bits 159 / 173 forced to 0. BP (40 iterations, early stop) -> CRC; else OSD-1 (30 flips)
   when the sync is > 2.6, accepted within 30 hard errors.
5. **Plausibility**: only frame kinds we can read; no unknown groups; OSD decodes must be readable data or a directed
   frame with a known command. Duplicates dropped.
6. **SNR** (2500 Hz; host output only, not shown by the app, not scored): signal / noise per tone bin x baud / 2500.

## Results

### Golden scorecard (`python3 tests/golden/check.py js8 cand.json`): **PASS**

| | current (0.1) | own (0.2) |
|---|---|---|
| Normal, decodes per 10 frames | 10 to -12, 8 -14, 5 -15, 8 -16, 6 -17, 0 -18 | 10 to -18, 8 -19, 3 -20, 1 -21, 0 -22 |
| Fast | 9-10 to -14, 4 -15, 0 -16 | 10 to -16, 9 -17, 6 -18, 0 -20 |
| Turbo | 9 at 0..-7, 6-8 -8..-10, 4 -12, 2 -13, 0 -14 | 10 to -13, 9 -14, 1 -16 |
| DT files (14 frames each) | 14 / 10 / 4 | 14 / 14 / 14 |
| drift / edge | 3 / 2, 4 / 1, 3 / 1 | 4 / 3, 4 / 4, 4 / 4 |
| false decodes, noise files | 0 | 0 |

So about 3-4 dB more sensitive than 0.1 at every speed (Normal about -20 dB, Fast -18, Turbo -14 in 2500 Hz; JS8Call's
guide quotes -24 / -20 / -18). TX: `check.py js8 --tx` **PASS** for normal, fast and turbo (all payloads, types, tones
and texts identical). Noise: 0 decodes in 720 further slots of Gaussian noise (240 per speed). Host time: 1.5 s for
all 120 golden files (8 threads).

### On air (host, the 30-minute recordings)

Recordings 2026-12-07 16:24-17:09 UTC (45 min per band), decoded slot by slot with `js8host rx` (all three speeds):

| band | frames decoded | notes |
|---|---|---|
| 40 m (7.078, Zierikzee) | 150 | heartbeats of about 15 European stations and their acknowledgements, CQs, 7 QSOs with text |
| 80 m (3.578, Lincoln) | 37 | a German QSO (mostly JSC text), heartbeats |
| 30 m (10.130, Trent) | 3 | heartbeats, two of them from the US (shown here as N0JKL FN32 -18.3 dB, N0MNO FN41) |
| 20 m (14.078, Glueckstadt) | 0 | no JS8 heard |

190 frames: 185 by BP, 5 by OSD; 187 Normal, 3 Fast; 40 heartbeat / CQ, 93 directed, 57 text (46 of them JSC: `<?>`).
**Independent check of the recovered code**: for every decoded frame, hard tone decisions straight from the audio
were compared with the 79 tones our encoder makes from the decoded payload: 52 frames match in all 79 tones, and all
32 frames whose every symbol is clean (strongest tone >= 4.8 dB above the next) match exactly. Two OSD decodes of
nonsense calls with unknown commands at about -20 dB in an earlier run ("ZE8XIB: 056MDY CMD22") led to the stricter
OSD acceptance now in the receiver (30 hard errors, known commands only); none remained. Commands seen that we cannot name:
0, 9, 19 (a reply to a CQ, probably "HW CPY?"), 28 (followed by text).

## Memory and size

| | JS8.APP 0.1 | JS8.APP 0.2 |
|---|---|---|
| window (image + bss) | 39.8 + 45.6 = 85 KB of 96 KB | 42.2 + 46.6 = 88.7 KB of 96 KB (stack 20 KB) |
| heap | slot waterfall 68 KB | slot baseband 71 KB + scales 2.2 KB = 73.3 KB of the 76 KB carve heap |
| card | JS8.APP + JS8.DIC (2.96 MB) | JS8.APP (43.6 KB file); JS8.DIC is no longer read |

Largest bss: decoder work area 19.5 KB (spectrum / coarse table / demod + LDPC share one union), waterfall 9.3 KB,
channel 6 KB, front end 4.5 KB. Moves: none outside the app (the channel buffer is in the app's bss, the baseband in
the heap as before).

## Emulator smoke test (instance 17, release 20261207-179ba86 + this JS8.APP)

* **Random-RAM gate** (`tools/gate_randomram.sh ... --inst 17 --app JS8 --seeds 1 --no-ff`): slot B + marker, RAM
  filled with seed 1 at reset, standby, power-on, main screen after 667 s, SYSMON and JS8 running, zero faults (app
  faults 0, forced stops 0), no PC in Icom's abort loop: **PASS** (`js8_screens/00_gate_randomram_seed1.png`).
* **Interactive** (normal boot, 14.078 MHz USB-D, card call N0XYZ / FN20AA, tx=0): `emufarm/stim/js8.wav` played into
  the receiver on a 15 s boundary. All 8 frames decoded on screen and in `LOGS/261208.TXT`: the two CQs (ours red), the
  four-slot message joined into one line "N0XYZ: W1AW HELLO FROM THE IC-705 B-ICAT JS8 TEST 73 #" (same as the 0.1
  screenshot), "@ALLCALL STATUS", "K1ABC SNR -12". ABOUT with QR opens and closes; MSG opens the keyboard, typed text
  (CI-V keyboard) is queued and at the next slot B-ICAT refuses TX (tx=0) with the app's message; MODE switches to
  FAST; EXIT (key and on-screen button) returns to Icom's screen and frees the app's RAM; a relaunch starts clean.
  App fault / forced-stop counters 0 at the end. Screens: `docs/rewrite/js8_screens/` (01-10). After the test the
  ABOUT text was shortened by a few characters (two lines touched the QR code); not re-shot.
* Not tested on the emulator: transmitting (card tx=0), the emulator's guest speed (about 0.03x real time here) says
  nothing about decode time on the radio.

## Clean-room notes

* Never opened: `apps/js8/` (the 0.1 sources were `git rm`-ed unread; `JS8.DIC` and the old `JS8.APP` binary were left
  untouched for `tools/mkcard.py` and are not read by 0.2), JS8Call / js8core / WSJT-X / ft8_lib / icap-sdk trees,
  `golden_build/`, `research_thirdparty/`, `<work>/xiegu/*/third-party/js8core` (seen only as a path in a
  file search).
* Read: the JS8Call User Guide (documentation), the QEX paper, G4JNT's coding document (FT8 / FST4 77-bit chapters; it
  has no (174,87) data), the golden data, our own FT8 / FT4 core.
* The LDPC (174,87) code, the CRC-12, the 50-bit call packing, the Huffman code and all numbers above were derived
  from received frames only. The derivation tools are in `apps/js8_test/measure/` (`measure.py`, `dual.c`) and the
  derived parity checks in `docs/rewrite/js8_data/h_rows.txt`; `gen_ldpc_tab.py` turns them into the table.
* Uncertain independence (for the lead / owner): the author of this rewrite is a language model whose training data
  may include JS8Call and WSJT-X sources. Nothing here was copied from memory: every constant was measured and
  checked against data in this session. Places where a choice was made without data and could coincide with JS8Call
  for that reason: the name "HEARTBEAT SNR" for command 29 (context + the guide's wording), "CQ CQ CQ" for form 0 (the
  guide's default), the SNR text "+03" / "-12" (two digits with a sign), and the heartbeat line form
  "CALL: @HB HEARTBEAT GRID" (the guide's example).

## Not done / open

* JSC-compressed text (header "11") shows `<?>`: decoding it needs JS8Call's dictionary (GPL data) and its packing,
  which no document describes. 0.1 read JS8.DIC for it; 0.2 does not. Owner decision needed (a user-supplied dictionary
  file would need its format, which can only be measured from JS8.DIC itself).
* Unknown Huffman codes (P Y Z, most punctuation), CQ forms 2-5 / 7, group codes other than @ALLCALL / @APRSIS,
  most command numbers (on air: 0, 9, 19, 28 seen; shown as `CMDn`), compound frames 001 / 010: more on-air data with
  known text (e.g. our own JS8Call station, or JS8Call's own display next to a recording) would close them.
* Our TX sends commands only as 0.1 did (GRID, and the plain directed form); "SNR?" etc. go out as text.
* Slow (30 s) speed, relays, inbox, auto-reply: not in 0.1 either.
* SNR: estimated by the host test only (the app shows none, as 0.1), not calibrated (the golden set has no reference).
* Decode time on the radio not measured (host: ~10-30 ms per slot).
