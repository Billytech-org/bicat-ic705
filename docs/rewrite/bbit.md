# B-BIT own-code rewrite, wave 1: PSK, QPSK, RTTY, CW (`apps/bbit2/`)

Build side, branch `rewrite/bbit-psk`. Never opened: `apps/bbit/`, fldigi, `research_thirdparty`, `golden_build/`.
Read: `docs/REWRITE_PLAN.md`, `docs/REWRITE_AGENT_BRIEF.md`, `docs/provenance.json`, the manual (3g) and the
`docs/manual/screens/05_bbit` screenshots, our own `apps/common` headers (about, view, wf, txmem, tone, osk) and
`apps/hell/hell.c` as the house pattern, the golden data in `tests/golden/bbit/`.

## Files

| File | What | Sources |
|---|---|---|
| `apps/common/mdsp.h` | shared modem DSP: sin / atan2 / sqrt without libm, complex oscillator, triangle (CIC-2) decimator, 64-point FFT | textbook DSP; Hogenauer 1981 for the sinc^2 decimator |
| `apps/common/varicode.h` | the PSK31 Varicode table | G3PLX RadCom 1998 / QEX 1999; ITU-R M.2034; transcribed from Wikipedia "Varicode" (which cites both). The ARRL web transcription has errors at `.` `/` `Z`..`` ` `` and `p`; the golden TX bits confirm the Wikipedia table for every character they contain |
| `apps/common/psk.h` | PSK31/63/125 BPSK + QPSK receive and transmit | G3PLX papers; ARRL "PSK31 Specification" (N5SK) section 4 table of the 32 five-bit runs and their phase shifts, used as is (`PSK_RUN[]`) and checked against the golden QPSK symbols (207 + 525 + 151 symbols, all equal); Proakis, *Digital Communications* 4th ed. 5.2, 5.2.8, 6.3-6.4, 8.2 |
| `apps/common/rtty.h` | RTTY 45.45 / 50 / 75 Bd, any shift, receive and transmit | ITU-T S.2 / ITA2; amateur practice (mark high on USB, unshift on space); Proakis 5.4 (non-coherent FSK) |
| `apps/common/morse.h` | CW receive (5-60 WPM, AFC) and transmit | ITU-R M.1677-1 Part I (signs) and Part II (timing) |
| `apps/bbit2/bbit2.c`, `build.sh` | the app: today's B-BIT screen on the new modems | manual 3g, screenshots |
| `apps/bbit2/test/bb_host.c`, `golden.py` | host harness: decodes the golden WAVs, dumps TX streams, writes TX audio; runner that scores with `check.py` | - |

## Algorithms

**PSK receive.** Mix to 0 Hz, decimate to 16 samples / symbol with a triangle filter (nulls on every alias), matched
filter = the transmitted cosine pulse (Hann, 2 symbols). Symbol timing: energy per sample phase, collected only over
symbols that changed phase (a steady carrier carries no timing), centroid = symbol centre, the strobe moves at most
one sample per symbol. BPSK decision against a smoothed reference (previous symbols sign-corrected by their decisions,
memory 0.5): close to coherent detection, about 1 dB better than the plain difference at -12 dB. QPSK: a Hann filter
one symbol long on the same centre (4 % inter-symbol interference per neighbour against 17 % for the matched filter;
a 90-degree neighbour otherwise turns the phase), 16-state Viterbi on the correlation of `d = y[k] conj y[k-1]` with
the four shifts, decision depth 24. AFC: (1) search: 64-point spectrum of u^M (M = 2 BPSK, 4 QPSK) every 2 symbols,
a line at M x the error whatever the data; jump when the line is strong (ratio > 30, two searches agree) or weak but
steady (> 4, five agree); (2) tracking once locked: M-th power of the symbol differences. With no signal it drifts
back to the operator's frequency. DCD / squelch: BPSK cos(2 arg d), QPSK a decision-aided cos(phase error) from the
Viterbi's decided bits (cos 4 arg d is useless on weak QPSK); either is averaged over 24 symbols **before and after**
each bit and both halves must pass (output waits 24 symbols), so text starts and stops cleanly. Thresholds: BPSK 0.25
x {1, 0.7, 0.5} for 31/63/125, QPSK 0.75; "tight" 0.4 / 0.82; "off".

**PSK transmit.** Bits: 32 x 0, each character's Varicode + `00` (`\n` = CR LF), idle 0s while waiting for typing,
32 x 1 (BPSK, carrier) or 32 x 0 (QPSK, flushes the coder), one ramp-down symbol. Audio: phasor changes with a
raised-cosine blend over the symbol (the G3PLX "cosine-filtered reversal"); QPSK shift from `PSK_RUN[run of 5]`.

**RTTY receive.** Mix the centre to 0 Hz, decimate to 2 kHz, mark / space filters = one-unit integrators, envelope
difference, start-edge framer (each element read where its filter holds it alone; start must be space, stop mark),
ITA2 with unshift on space. AFC from the phase rotation of two short (1/3 unit) filters at mark and space, +-0.4 x
shift (30-80 Hz). Squelch: each character's |M - S| / (M + S) averaged with its neighbours; a neighbour counts only if
back to back (start edges 7.5 units apart), so a run of characters is a signal and a lone framing in noise is not; a
character goes out when its successor arrives or a two-character pause shows there is none.
**RTTY transmit.** LTRS LTRS, shifts where needed, after a space the case is letters again (receivers unshift),
`\n` = CR LF; 8 units mark lead-in, start + 5 (LSB first) + 1.5 stop, 4 units mark tail, phase-continuous FSK.

**CW receive.** Impulse blanker (a lone sample above 8 x the mean level; a run of them is a signal), mix, decimate to
500 Hz, 11-filter bank +-75 Hz finds the tone (moves only on a clear peak, 4 x the median bin), envelope through a
boxcar of half a dot, key-down / key-up levels, threshold with hysteresis, debounce 0.2 dot; dot learnt from the
dot and dash clusters; letters at 2 dots of gap, word space at max(5 dots, 1.6 x the letter gaps seen). Squelch:
key-down envelope > 4 x key-up. **CW transmit:** dot = 9600 / WPM samples, dash 3, element gap 1; B-BIT's spacing as
the golden key runs show it: letter gap 5 dots, word gap 11 (each character carries 2 dots of extra space, paid
before the next keyed letter), 3 dots after the last letter + 4 per trailing space, + 1 sample; 4 ms raised-cosine
edges.

## Scorecard (`python3 apps/bbit2/test/golden.py --tx`, 2026-12-04)

`check.py bbit` on the PSK / QPSK / RTTY / CW entries (a filtered copy of `expected.json`; Olivia, Contestia, DominoEX,
THOR, MFSK are wave 2): **PASS**, TX **bit-exact** for all ten modes keys. CER per group, current -> new:

| group | current | new | | group | current | new |
|---|---|---|---|---|---|---|
| psk31 snr -10 | 1.8 % | 3.6 % | | rtty45 snr -6 | 7.7 % | 1.9 % |
| psk31 snr -12 | 16.1 % | 8.9 % | | rtty45 snr -8 | 38.5 % | 21.2 % |
| psk31 snr -14 | 57.1 % | 46.4 % | | rtty45 offset (+15 -15 +40) | 33.3 % | 0.0 % |
| psk31 offset (+5 -10 +20) | 70.2 % | 2.4 % | | rtty50_425 snr -9 | 69.2 % | 67.3 % |
| psk63 snr -9 / -12 | 25.0 / 58.9 % | 19.6 / 60.7 % | | rtty75_850 snr -6 / -9 | 25.0 / 100 % | 19.2 / 94.2 % |
| psk125 snr -6 / -9 | 19.6 / 51.8 % | 5.4 / 30.4 % | | cw20 snr 0 / -2 / -4 / -6 | 42 / 90 / 97 / 100 % | 0 / 0 / 6.5 / 25.8 % |
| qpsk31 snr -9 / -12 | 33.9 / 64.3 % | 0.0 / 0.0 % | | cw20 qrm 150 Hz | 138.7 % | 0.0 % |
| qpsk31 offset +5 | 85.7 % | 0.0 % | | cw12 / cw35 snr -4 | 77 / 100 % | 12.9 / 9.7 % |

High-SNR steps are 0 % (the current loses 1-3 characters at the start). Noise-only files: PSK31 0, PSK63 1, PSK125 10
(current 312), QPSK31 2 (current 48), RTTY 0-3, CW 2-5 characters per group of five 30 s files (CW impulses: 0,
current 78). Only psk31 -10 dB is worse than current (2 characters vs 1; within the 2-character slack).

## Size (arm-none-eabi-gcc 13.3, -O2)

BBIT2.APP 49.7 KB; text 47.6 KB + data 32 B + bss 19.1 KB = **66.7 KB** (+ 20 KB stack) of the 80 KB window.
Modem states (one RX and one TX at a time, unions): psk_rx 3.6 KB, rtty_rx 1.3 KB, cw_rx 2.4 KB, TX < 0.4 KB.
App heap (`icap_heap`): TXMEM parsed + 4 KB text + an 8 KB half-second audio ring for touch-to-tune snapping
(~18.5 KB). No stack high-water figure yet (needs a SYSMON run on the radio / emulator). Not measured with -Os.

## App (`apps/bbit2/bbit2.c`) against today's B-BIT

Kept: title (mode, Hz, DCD / Q / WPM, AFC, radio frequency, call, HALF, RX / TX), scale + waterfall (touch = tune with
snap: PSK centre, RTTY mark / space pair, CW peak; +-50 / +-125 Hz), 6 lines of received text with sent text in amber,
TX line (sent part grey), six macro buttons from `TXMEM.TXT` (`[B-BIT]` group first, case-insensitive), MODE / TX-RX /
CLR / group / option / EXIT, keyboard (Ctrl-T, Ctrl-R, Esc, Enter, Backspace, F1-F6, F7, F9, F10, F12, wheel), a macro
returns to RX when sent, daily log `PSK31 1000Hz: text` and `... TX: text`, `BBIT.CFG` (mode 0 / 1 / 2, hz, wpm, rev,
afc, sql), ABOUT with QR (`billytech.org/ham/icom/ic705/bbit`), HALF view.
Added keys in `BBIT.CFG`: `psk=31|63|125`, `qpsk=0|1`, `baud=45|50|75`, `shift=170|425|850` (today's file has no way
to say PSK63 etc.; an unknown `mode` number falls back to PSK31). Option button: PSK = AFC, RTTY = REV, CW = TX WPM.
Not yet: Olivia / Contestia / DominoEX / THOR / MFSK (wave 2), on-screen keyboard, a `sql` button (set in the file),
RTTY baud / shift buttons (set in the file).

## Emulator smoke test (instance 14, release 20261204-bbb1cc0 card + BBIT2.APP, tx=1)

Screens in `docs/rewrite/img/bbit/`. Started by CI-V `12 23` (`launch 14 BBIT2`): `01_start` (same layout as today's
B-BIT). Golden `psk31/inputs/snr_p10.wav` injected: `02_psk31_rx` shows `CQ CQ de NuCALL pse k` / `d{ quick brown fox
012345678io /?.` (the same file decodes without error on the host; the emulator's 8 k -> 48 k -> 8 k audio path costs
a few characters, as the manual notes for today's B-BIT). ABOUT with QR: `03_about`. TX refused while the radio was
USB (message shown; `05_tx_macro`; the message overlapped the TX line - fixed after the run, not re-checked on the
emulator). After USB-D + DATA MOD = WLAN: macro + typed text sent (`07_transmitting`, `08_after_tx`: sent text amber,
sent part of the TX line grey), Ctrl-R returned to RX after the text. The recorded speaker monitor of the transmission
decodes with the new receiver: `CQ CQ CQ DE N0CALL N0CAL...` (recording stopped before the end). EXIT returns to
Icom's screen (`10_exit`); no fault. Daily log:

    06:28:10 BBIT2 14100.00 PSK31 1000Hz: CQ CQ de NuCALL pse k
    06:28:20 BBIT2 14100.00 PSK31 1000Hz: d{ quick brown fox 012345678io /?.
    06:28:30 BBIT2 14100.00 TX on
    06:28:46 BBIT2 14100.00 TX off 15.3 s
    06:28:46 BBIT2 14100.00 PSK31 1000Hz TX: CQ CQ CQ DE N0CALL N0CALL N0CALL PSE K de N0CALL k

Not tried on the emulator: RTTY / CW reception, waterfall-touch snapping, HALF view (all host- or code-checked only).

---

# Wave 2: Olivia, Contestia, DominoEX, THOR, MFSK16 / 32 (branch `rewrite/bbitw2`)

Build side. Never opened: `apps/bbit/`, fldigi, `research_thirdparty`, `golden_build/`. Read: this file (wave 1),
`REWRITE_PLAN.md`, the brief, `provenance.json` (the `apps/bbit` entries list `ifk_tables.h`, `modem_ifk.h`,
`modem_olivia.h` as third party / derived: none of them opened), manual 3g, the `05_thor16_rx` screenshot, the
golden data. With wave 2, BBIT2 has every mode of today's B-BIT.

## Published sources (fetched 2026-12-07; copies in the session scratchpad, not in the repo)

| Source | What it gave |
|---|---|
| P. Jalocha SP9VRC, *The Draft Specification For The Olivia HF Transmission System* (arrl.org/olivia) | tones = BW / tones apart, symbol = 1 / spacing, smooth shaping over two symbols with random +-90 degree steps, Gray-coded tones; 64-symbol blocks, one bit of every symbol per character, 7-bit characters as 64-bit Walsh functions; bit interleaving "1st bit of the 1st symbol, 2nd bit of the 2nd symbol"; scrambling `0xE257E6D0291574EC`, rotated by 13 bits per character |
| F6CTE, *CONTESTIA et RTTYM* (MULTIPSK notes, f1ult.pages-perso.free.fr); Wikipedia *Olivia MFSK*, Contestia section (UT2UZ 2005) | Contestia: 32-symbol blocks, scrambling `0xEDB88320` rotated by 5, 6-bit characters (0 idle, space 59, CR 60, `!`..`Z` = 1..58, small letters as capitals) |
| M. Greenman ZL1BPU, *MFSK16 Technical Specification* rev 1.2 (qsl.net/zl1bpu/MFSK/tech.htm) | B.1 16 tones 15.625 Bd, C.1 / C.5 continuous-phase tones spaced at the baud rate, C.9 R = 1/2 K = 7 FEC + 10 diagonal 4 x 4 interleavers, C.10 IZ8BLY varicode, framing on `001`, C.12 start / end, C.13 Gray weighting, D.1 / D.2 FFT demodulation and soft decisions |
| N. Porcino IZ8BLY & M. Greenman, *The MFSK FEC Coder* (FECcoder.htm) | Dibit1 = O1+O3+O4+O6+O7, Dibit2 = O1+O2+O3+O4+O7 (= 0x6d / 0x4f with O1 the newest bit), Dibit1 first |
| N. Porcino IZ8BLY, *The IZ8BLY Diagonal Interleaver* (Interleaver.htm) | n x n tables read on the diagonal, L of them concatenated: row r delayed by r L symbols |
| N. Porcino & M. Greenman, *The IZ8BLY MFSK Varicode* (Varicode.htm) | the 256 codes (also THOR's primary alphabet) |
| M. Greenman ZL1BPU, *DominoEX Technical Information* (Technical.htm) and *DominoEX Varicode Table* v2.0 (PDF) | IFK+: 18 tones, tone = previous + 2 + nibble mod 18; speeds from 8000 / 11025 / 16000 / 22050 samples/s with 1024 samples per symbol (2048 and double spacing at 8 Bd and below); the nibble varicode (initial nibble 0-7, continuation 8-15); THOR = MFSK16 varicode + K = 7 FEC + interleaver over IFK+ |
| Textbook DSP: Cooley & Tukey 1965 (FFT), Harris 1978 (windows), Hogenauer 1981 (decimator droop), Viterbi 1967 / Forney 1973, Ahmed & Rao 1975 (fast Walsh-Hadamard transform) | the receivers |

## What the documents leave open, taken from the golden TX data (`tests/golden/bbit/<key>/tx`)

Fitted by decoding the golden tone streams with the published code (data, not code), then checked bit-exact:
- Olivia / Contestia: bit 0 of the symbol is "the 1st bit"; code bit k for symbol k (LSB first); the Walsh row is
  sent with bit 1 = + when the character has odd parity (so the 7th bit is not a plain sign); tone = Gray code of the
  bits; framing: 2 idle blocks, the text (newline = CR LF; Contestia CR), then the rest **plus a NUL**, padded with
  NUL, then 1 idle block (a text that fills its blocks exactly gets one more NUL block).
- MFSK: tone = Gray code of the four bits (the spec's C.13 table reads the other way: tone 2 weight 0011 fits both,
  tone 4 does not); 35 zero bits first, `CR STX CR`, the text (CR LF), `CR EOT CR`, then a 1 (closes the last
  character on the `001` framing) and 106 zeros; an odd last bit is padded.
- THOR: 32 zero bits, `NUL CR STX CR`, text, `CR EOT CR`, 8 NUL; an odd last bit is dropped; same code, polynomials
  and interleaver (L = 10) as MFSK; nibble bits MSB first into IFK+ from tone 0.
- DominoEX: one idle character, `CR STX CR`, text, `CR EOT CR`, 8 idle characters; the idle character is the
  three-nibble code 6,15,9, a reserved code of the 2009 table (not listed there).
- Tones are centred on the dial: Olivia tone 0 at hz - BW/2 + spacing/2, MFSK hz - 7.5 spacings, IFK+ hz - 8.5.
- The 2009 DominoEX table gives 0,8,10 for both `:` and `<`; 0,10,8 is the only free code of that run, so `<` sends
  0,10,8 here. Not in the golden data: **needs an on-air check against fldigi**.

## Files

| File | What |
|---|---|
| `apps/common/vcode.h` | IZ8BLY MFSK varicode (256 codes) and the DominoEX primary nibble codes (ASCII 0-127), transcribed from the two published tables |
| `apps/common/conv7.h` | K = 7 rate-1/2 encoder, soft-decision Viterbi (64 states, depth 48), the IZ8BLY diagonal interleaver (TX and soft RX) |
| `apps/common/mt.h` | multi-tone front end: mix to baseband, triangle decimator (droop divided out), windowed zero-padded FFT every hop, energies per bin |
| `apps/common/mfsk.h` | MFSK16/32, DominoEX 4 5 8 11 16 22, THOR 4 5 8 11 16 22: RX and TX |
| `apps/common/olivia.h` | Olivia and Contestia, 4 / 8 / 16 / 32 tones, 250 / 500 / 1000 Hz: RX and TX |
| `apps/bbit2/bbit2.c` | the five modes in the app (MODE / option buttons, title, log, BBIT.CFG) |
| `apps/bbit2/test/bb_host.c`, `golden.py`, `loop.py` | harness (wave-2 modes added), runner (`--keys wave2`, `--tx`), loop-back test of every speed and a long-noise run |

## Receivers

**Front end (mt.h).** 8 kHz -> complex baseband at the dial -> decimate (fs2 = 500..4000 Hz) -> every hop the last
window of samples, zero-padded FFT (bins a quarter tone apart or finer), energies of the band. Olivia: Hann window
over two symbols (the TX shape), 4 hops per symbol. MFSK / IFK+: rectangular one-symbol window (matched to a
hard-keyed tone), 8 hops per symbol; the 11025-based speeds keep fractional symbol and hop lengths.

**Olivia / Contestia.** Per hop (one timing phase) and per frequency offset (+-10 quarter-tone bins, +-2.5 tones):
max-log soft bits against the band's noise level, kept as int8 for the last block; then the block that ends here
is decoded for every offset: per character the descrambled 64 (32) values, an integer fast Walsh-Hadamard transform,
the best row and its polarity = the character; the fit = |peak| / sqrt(N sum v^2) (1 = exact; impulse-proof,
unlike |peak| / sum |v|). Sync: the fit integrated block to block at the same timing (alpha 0.25, +-1 bin of drift);
thresholds in standard deviations of the fit over all candidates (acquire 6.0 / 6.5 Contestia / +0.5 for 4 tones,
hold 2.5, print a block 1.5; capped for strong signals). A block whose two commonest tones fill half of it is a
carrier, not Olivia (left out of the statistics too). When it acquires it prints the block before as well, if that
one fitted. After an idle block (the transmitter's last one or a pause) only a clear block prints, and a lost lock
leaves a "ghost" timing that is not re-acquired for 8 blocks unless strong: no junk after the end.

**MFSK / DominoEX / THOR.** Symbol timing: the hop with the most energy concentrated in one tone (moves one hop at
a time). Tone grid: the fraction of a tone from the circular mean of the strongest bin's position (fast); MFSK's
whole tones from the comb over the long-term spectrum (strongest inside, weakest two positions outside), a steady
start tone taken as tone 0 (MFSK's preamble), held while a signal is decoded. IFK+ needs no absolute tone: an
extended grid of +-4 tones. MFSK soft bits by max-log over the Gray-decoded tones; THOR / DominoEX: the 16 tones that
can follow the previous one (previous + 2 + n, wrapping), max-log for THOR, the best one for DominoEX. Deinterleave,
Viterbi, varicode framing on `001` (THOR, MFSK) or on initial nibbles (DominoEX). Squelch per symbol: how far the
strongest tone stands out (zero when the strongest bin did not move a valid IFK+ step: a carrier), plus for MFSK
that the peak moves; a character passes when the windows of 6 symbols before **and** after it are both a signal, taken
at the bit's own channel time (3 L + 24 symbols before the decoder's output). A new DominoEX transmission drops its
first character (decoded off the noise before it).

## Scorecard (`python3 apps/bbit2/test/golden.py --tx`, 2026-12-07): **PASS**, all 21 keys, TX bit-exact for all 21

Wave 1 unchanged. Wave 2, CER current -> new where they differ (all other groups 0 % -> 0 %):

| group | current | new | | group | current | new |
|---|---|---|---|---|---|---|
| olivia8_250 -16 / -18 / -20 | 3.8 / 46.2 / 100 % | 0 / 46.2 / 100 % | | thor16 -4 / -10 / -12 | 19.6 / 94.6 / 100 % | 0 / 0 / 7.1 % |
| olivia16_500 -16 | 26.9 % | 19.2 % | | thor8 -12 / -14 / -16 | 42.3 / 100 / 100 % | 0 / 0 / 65.4 % |
| olivia32_1000 -16 | 100 % | 100 % | | thor22 -9 / -12 | 53.6 / 100 % | 0 / 66.1 % |
| contestia8_250 -13 / -16 | 7.7 / 100 % | 0 / 69.2 % | | mfsk16 clean / -6 / -8 / -10 / -12 | 5.4 / 39 / 46 / 11 / 100 % | 0 / 0 / 0 / 0 / 7.1 % |
| domex16 -9 / -12 | 28.6 / 96.4 % | 0 / 39.3 % | | mfsk16 offset (+8 -12 +20) / drift | 14.3 / 4.5 % | 0 / 0 % |
| domex11 -12 / offset | 26.8 / 3.6 % | 0 / 1.8 % | | mfsk32 -9 / offset | 100 / 23.2 % | 7.1 / 0 % |

Noise-only files (5 x 30 s per mode, current 0): 0 characters everywhere except olivia32_1000 4 and contestia8_250 3
(limit 5). `loop.py --noise 180` (3 minutes of noise + carriers at 1000 and 1500 Hz through all 24 mode / speed
combinations): 0 characters except MFSK32 2. `loop.py --snr 0,-8`: every speed 0 % at -8 dB (DominoEX16 8.9 %),
4-tone Olivia / Contestia 0 % at -12 dB. Host CPU (one x86 core, 30 s of audio): Olivia 8/250 0.19 s, 32/1000 0.34 s,
Contestia 0.11 s, THOR / DominoEX / MFSK <= 0.09 s, PSK31 0.04 s.

## Size and memory (arm-none-eabi-gcc 13.3)

BBIT2.APP 53.7 KB; text 53.6 KB + data 40 B + bss 19.1 KB = **72.8 KB** of the 80 KB window (wave 1: 66.7 KB).
`bbit2.c` is now built with **-Os** (wave 1: -O2, which made 70 KB of text with wave 2: the modems got inlined into
`audio_poll` and `app_main`); the inner loops keep -O2 through `MD_HOT` (`__attribute__((optimize("O2")))`: `mt_fft`,
`mt_fe_push`, `ol__soft`, `ol__rxblk`, `c7_vit_step`, `mf__symbol`). -Os made gcc call `memset` for local array
initialisers: a freestanding `memset` is in `bbit2.c`.

App heap (96 KB, 20 KB of it the stack -> 76 KB): TXMEM 6.2 KB | its text 4 KB | **one work area** = the touch-snap
buffer (8 KB, PSK / RTTY / CW only) **or** the wave-2 receiver (`struct ol_rx` 53.3 KB, `struct mf_rx` 12.6 KB) |
the wave-2 transmitter (`ol_tx` 0.4 KB / `mf_tx` 0.9 KB) = **64.4 KB, 11.6 KB free**. No wave-2 state in bss.
Moves (for `MEMORY_MOVES.md`): (1) touch-snap buffer from its own heap slot into a union with the wave-2 receiver
(from: heap after TXMEM; to: the same address, now shared; risk: snapping in a wave-1 mode right after a wave-2 mode
reads 0.5 s of zeros: `rx_start` clears it); (2) wave-2 RX / TX states: new, heap only (risk: none for wave 1; without
a heap the wave-2 modes say "no app heap for this mode").

## App (BBIT2 2.1)

MODE cycles PSK31 ... CW, **OLIVIA, CONTEST, DOMEX, THOR, MFSK**; the button shows `OLIVIA` / `CONTEST` / `DOMEX16` /
`THOR16` / `MFSK16`. The option button picks the submode: Olivia / Contestia 8/250, 16/500, 32/1000, 8/500, 4/250;
DominoEX / THOR 4, 5, 8, 11, 16, 22; MFSK 16, 32. Title: `OLIVIA 8/250 1500Hz LOCK` (or `search`), `THOR16 1500Hz
SIG 63`; REV (set in RTTY) also mirrors Olivia / Contestia. No touch-snap in these modes (the receivers search +-2.5
tones / +-25 Hz themselves). Log: `THOR16 1500Hz: text`, `OLIVIA 8/250 1500Hz TX: ...`. `BBIT.CFG`: `mode` 3 Olivia,
4 Contestia, 5 DominoEX, 6 THOR, 7 MFSK; `olivia=` / `contestia=` 0..4, `dex=` / `thor=` 4 5 8 11 16 22, `mfsk=16|32`.
ABOUT text names the new modes and specs.

## Unsure / independence notes

- I know fldigi exists and roughly what it does (as any radio amateur does), but no fldigi / OpenX6X00 / old B-BIT
  code was opened in this session. The provenance file's `evidence` excerpts for `apps/bbit/*` (one header line each)
  were visible in the grep of `provenance.json` I was told to read; nothing else of those files.
- Every on-air detail the documents leave open was fitted to the golden TX data (listed above) and is bit-exact
  against it. The receiver designs are my own; their parameters were tuned on the golden data and loop-back tests.
- Olivia TX shape: a Hann window over two symbols (the spec only says "smoothly shaped"); our own receiver decodes
  the golden (current transmitter's) audio, but **interoperability with other Olivia programs is not tested**.

## Emulator smoke test (instance 18, release 20261207-179ba86 card + BBIT2.APP 2.1, tx=1, **random RAM**: seed-7 fill at 0x20000000 via QEMU's loader)

Screens `docs/rewrite/img/bbit/w2_*.png`. Started by CI-V `12 23` (`w2_01`: OLIVIA 8/250, `search`). Golden WAVs injected
into the receive audio (the emulator's 8 k -> 48 k -> 8 k path): every one decoded without an error, daily log:

    02:23:14 BBIT2 14100.00 OLIVIA 8/250 1500Hz: CQ DE N0CALL K            (olivia8_250 snr -6)
    02:23:23 BBIT2 14100.00 OLIVIA 8/250 1500Hz: fox 0123 /?
    02:23:38 BBIT2 14100.00 CONTEST 8/250 1500Hz: CQ DE N0CALL K           (contestia8_250 snr -4)
    02:23:42 BBIT2 14100.00 CONTEST 8/250 1500Hz: FOX 0123 /?
    02:23:52 BBIT2 14100.00 DOMEX16 1500Hz: CQ CQ de N0CALL pse k          (domex16 snr -3)
    02:23:56 BBIT2 14100.00 DOMEX16 1500Hz: The quick brown fox 0123456789 /?.
    02:24:12 BBIT2 14100.00 THOR16 1500Hz: CQ CQ de N0CALL pse k           (thor16 snr -4)
    02:24:20 BBIT2 14100.00 THOR16 1500Hz: The quick brown fox 0123456789 /?.
    02:24:35 BBIT2 14100.00 MFSK16 1500Hz: CQ CQ de N0CALL pse k           (mfsk16 snr -4)
    02:24:43 BBIT2 14100.00 MFSK16 1500Hz: The quick brown fox 0123456789 /?.

ABOUT with QR (`w2_03`), MODE button cycling OLIVIA -> CONTEST -> DOMEX16 -> THOR16 -> MFSK16, EXIT back to Icom's
screen (`w2_10`); B-ICAT control block: app faults 0, forced stops 0. Two stray characters (`.`) after the DominoEX
file: the fake DSP plays its test tone when a WAV ends. **TX not shown on the emulator**: refused (`TX refused: tx=1,
USB-D, DATA MOD=WLAN`, `w2_08`) although the radio was USB-D and DATA MOD (0x203eaaca) poked to 3; the TX streams are
bit-exact on the host. Idle MFSK title shows the grid search wandering (`MFSK16 1531Hz` with no signal): cosmetic.

---

# B-BIT 2.2: BAND, FREE / split, calling automation, memory editor (branch `work/bbitplus`, 2026-12-09)

Owner's list of 2026-12-09; user guide: [docs/manual/BBIT2_MANUAL.md](../manual/BBIT2_MANUAL.md). Each feature is a
`BBIT.CFG` setting; `classic=1` restores 2.1's screen and behaviour (six buttons, six text lines, no strip, no
touch-to-`{DX}`, no CQ repeat, no marks, no automatic log).

## What was built

| Feature | Where | Notes |
|---|---|---|
| **Tune right** | cherry-pick of `0c2130a` (work/acars): B-ICAT API 31, `BICAT_CAP_TUNE` in the .APP header flags | clean pick; runtime 88,676 of 89,088 B, RAM rule OK, RAMTEST OK, CARDFULL PASS. BBIT2 built with `--cap tune`. The pick also carries BEAST's header bit (its build.sh line and the patched BEAST.APP flags word), part of the same commit: without it BEAST would lose its tune right under API 31 |
| **BAND** | `bt_load`, `band_draw`, `band_pick`, `band_check`; table and parser in `bb2core.h` | `BBITBAND.TXT` (8 mode lines x 11 bands, dial kHz, `kHz@Hz` sets the audio frequency); starter written by the app if the file is missing (mkcard.py not touched). `bicat_tune(hz, BICAT_TUNE_USBD)`, then 1.2 s later `bicat_probe(BICAT_F_TX_MODES)` (`cur` = B-ICAT's `rt_tx_gate()` without keying) -> `as_why()` text |
| **FREE** | `hist_line` (wf.h `WF_LINE_HOOK`), `free_find`, `bb_free_scan` | per 15.6 Hz bin the mean level over 2 s (31 FFT lines), 20 rows = 40 s; the bin's loudest row; the quietest run of `ceil((bw + 2 guard) / 15.625)` bins inside `hzlo..hzhi`: lowest peak (1.5 dB steps), lowest sum, nearest. `free=1` moves RX + TX, `free=2` sets `txhz` (red scale marker, title `TX1890`, TX inits use it) |
| **CQ repeat** | `cq_press`, `cq_tick`, `send_text` | macro (first `CQ` macro of the group or `cqmac=`), listen window `cqgap=` after the CQ went out, count `cqn=`, scheduled windows `sched=`/`slen=`, rest `run=`/`rest=`; stops when the operator takes over; pauses when our call is decoded |
| **`{DX}` by touch** | `capture`, `word_end` | `bb_iscall`; yellow marks; refuses a call in its cooldown (second touch within 5 s overrides) |
| **Worked-before, cooldowns** | autoseq.h's station table (`as_init`, `as_scan_log`, `as_flags`, `as_cooling`, `as_mark_call`) | the same `ICAPQSO.ADI` scan and per-band hashing as the FT apps; `cool=` / `band=` keys as autoseq |
| **ADIF + log line** | `qso_log` | on a sent 73 / SK (`autolog=1`) or LOG; CALL, MODE / SUBMODE (ADIF 3.1.4), BAND, FREQ (dial + TX audio), RST_SENT / RST_RCVD (from `UR` / `RST` / `RPT` in the text), QSO_DATE, TIME_ON, QSO_DATE_OFF, TIME_OFF, STATION_CALLSIGN, MY_GRIDSQUARE; card-full message |
| **Strip, HALT, statistics** | `strip_text`, `draw_strip`, `halt` | strip row at y 90 (text 5 lines from y 107); refusals from `as_gate(0)` / `as_why()` in red for 10 s |
| **Memory editor** | `ed_*`, `edl_*`, `txm_io` | osk.h keyboard + {CALL} {LOC} {DX}; two-file save (TXMEM.NEW, read back; then TXMEM.TXT, read back); restore from TXMEM.NEW at start if TXMEM.TXT is empty; read-only when the file holds more than the editor (`bb_txm_check`) |
| **SET** | `set_open`, `set_poll` | B-ICAT's form (API 9) inside the app: AUTOSET's rows are FT-slot automation (attempts, priority, prefix filters, DX marker) and do not fit chat modes |

Host test: `apps/bbit2/test/t_core.c` (46 checks: calls, RST, FREE scan, band-table starter round trip and parser,
TXMEM check). `golden.py --tx`: PASS, 21 keys TX bit-exact (the modem headers did not change).

## Size and memory (2.2)

Window **78,960 of 98,304 B** (code 69.3 KB + data 48 B + bss 9.6 KB; 2.1: 72,744 B). A 20 KB-stack app has the
96 KB window (`loader.c`), not 80 KB as the 2.0 / 2.1 notes above say; 2.2 still fits under 80 KB. App heap
**75,392 of 77,824 B** (B-ICAT's high-water on the emulator: 75,304 B). Stack high-water on the emulator: **5,624 of
20,480 B** (B-ICAT's `app_stack_used`, after BAND, FREE, CQ, QSO, the editor's save, Olivia RX / TX and SET; ABOUT,
which takes 3.3 KB of QR scratch on another call path, was not opened in the run). Moves: MEMORY_MOVES.md
(2026-12-09 rows).

## Emulator proof (instance 17, 2026-12-09)

Firmware: this branch's runtime (API 31, the cherry-picked tune right) built with `tools/make_image_own.py`; slot A;
**RAM filled with random bytes at reset** (`emu_txsetup.py up --seed N`, the gate's boot sequence). Card: BBIT2.APP,
SYSMON.APP, `mycall=N0BIC`, `locator=EM73ab`, `tx=1`, the mkcard TXMEM starter, `BBIT.CFG` with `free=2 cqn=3
cqgap=12`, and an `ICAPQSO.ADI` holding a 20 m W1AW record. Test signals: B-BIT 2's own transmitter (`bb_host wav`)
plus noise, played into the receive audio. TX recorded from DR_AF (the L channel, the speaker monitor, decodes; R
stayed silent) and decoded on the host with `bb_host rx`. Three boots (seeds 1, 2, 3): runs 1 and 2 found the bugs
fixed in `3672b06` and the own-call fix; the final run (seed 3, build crc 386d56e2; later builds changed only the "Classic (2.1)" label and the typing rule) passed every step. Screens: `docs/manual/screens/bbit2/`, all shots `<work>/captures/20261209-bbitplus/`.

| Step | Seen |
|---|---|
| start | `app_caps` 0x100 (tune right from the header), app_state 2 |
| BAND 20 m before the TX set-up | CI-V `03` read back **14.070000 MHz**, `04` = `01 01` (USB, FIL1), `1A 06` = `01 01` (DATA on): USB-D; line `20m 14070.000 USB-D: TX refused: DATA MOD is not WLAN` |
| `emu_txsetup.py tx` (DATA MOD = WLAN), BAND 30 m | **10.142000 MHz** USB-D, `30m 10142.000 USB-D: ready to transmit` |
| BAND 20 m in OLIVIA | **14.071500 MHz** USB-D, audio moved to 1500 Hz |
| FREE (`free=2`) on ten PSK31 signals 400-1600 and 2200-2600 Hz | `FREE: TX at 2063 Hz, 62 Hz + 2x50 clear` (run 2: 1797 Hz): inside the only wide gap; red marker on the scale, title `TX2063Hz`, button SPLIT |
| macro in split | TX audio decoded back: `CQ CQ CQ DE N0BIC N0BIC N0BIC PSE K` at **2062.5 Hz** (exact) |
| CQ repeat (`cqn=3 cqgap=12`) | strip `TX CQ 1/3`, `CQ 1/3 listen 0:10`; daily log: CQ 1 off 22:29:28, CQ 2 on 22:29:40 (12 s) |
| a station answers in the listen window (`e N0BIC DE K1ABC KGABC KN`) | `CQ paused: your call was heard - touch the caller`; no third CQ in the next 60 s (TX flag 0) |
| touch K1ABC | yellow, `{DX} = K1ABC`, macro button `K1ABC DE`, strip `QSO K1ABC`, LOG enabled |
| report macro, their `UR 579 579`, a W1AW CQ | TX `K1ABC DE N0BIC UR 599 599 QTH EM73ab BK`; strip `RST 599/579`; W1AW cyan (worked before on 20 m) |
| `TNX QSO 73 DE {CALL} SK` | `QSO logged: K1ABC (ICAPQSO.ADI)`; ADIF `<CALL:5>K1ABC <MODE:3>PSK <SUBMODE:5>PSK31 <BAND:3>20m <FREQ:9>14.071000 <RST_SENT:3>599 <RST_RCVD:3>579 <QSO_DATE:8>20261209 <TIME_ON:6>223018 <QSO_DATE_OFF:8>20261209 <TIME_OFF:6>223110 <STATION_CALLSIGN:5>N0BIC <MY_GRIDSQUARE:6>EM73ab <EOR>`; daily log `QSO K1ABC PSK31 20m 14071.000 kHz sent 599 rcvd 579 223018-223110` |
| touch K1ABC again | `K1ABC: cooldown on this band, touch again to call` |
| memory editor: + GROUP, + MACRO with the {CALL} button, SAVE, EXIT, start BBIT2 again, MEM | new group and macro back from the card; `TXMEM.TXT` and `TXMEM.NEW` on the card both end `[TEST]` / `CQ TEST DE {CALL} K` (run 2), the comment header kept |
| Olivia 8/250 | received `CQ CQ DE K1ABC K1ABC PSE K` (K1ABC cyan: worked this session); TX decoded back **exact**: `CQ CQ CQ DE N0BIC N0BIC N0BIC PSE K` at 1500 Hz |
| PSK31 TX decoded back (CQs, QSO) | the text with 2-4 wrong characters over two transmissions (`CQ 2Q CQ`, `N0BpC`): the emulator output-path glitch noted in wave 1; the split CQ was exact in two of three runs |
| SET (F11) | B-ICAT's form `B-BIT 2 SETTINGS (BBIT.CFG)`; Style -> Classic, SAVE: the 2.1 screen (six buttons, no strip); back to 2.2 the same way |
| exit | `B-BIT session: QSO 1 CQ 2 TX 5 0:56 on air, rest 0`; B-ICAT app faults 0, forced stops 0 in every run |

Host: `t_core.c` 51 checks PASS; `golden.py --tx` PASS (21 keys TX bit-exact).

**Random-RAM gate** (`tools/gate_randomram.sh <flash> --inst 17 --card <proof card> --app BBIT2`, slot B + marker,
60 s standby, power-on by CI-V 18 01): **PASSED**: seed 1, 2, 3 and all `0xFF`, each with the main screen, SYSMON
and BBIT2 running and zero app faults / forced stops (BBIT2 build crc 9868ca07). The final build (crc 44f0a3e1: typing
during a CQ listen window now stops the repeat, so the next CQ does not carry your typed text) then ran seed 4:
**PASSED** (SYSMON + BBIT2 running, zero faults). Work files: `<work>/emufarm/gate/ic705_bicat_flash.bin-20261209-080439/` and `-083939/`.

Not run on the emulator: RTTY / CW / Contestia / DominoEX / THOR / MFSK in 2.2 (the modem code is 2.1's, golden PASS);
scheduled CQ windows and rest periods (code and strip only); FREE `free=1`; the card-full path of the editor's save
(the runtime guard is proven in CARD_FULL.md; the two-file logic is the app's). Interoperability with fldigi on the
air: pending, as before.

# B-BIT 2.3: QSO scripts, beacon / ID slots, end-of-transmission ID (branch `work/autoslots`, 2026-12-09)

Owner's request of 2026-12-09: calling automation with user-programmable slots. B-BIT 2.2's automation used one macro
(the CQ); the rest of the QSO was manual. User guide: [BBIT2_MANUAL.md](../manual/BBIT2_MANUAL.md) chapter 16.

## What was built

| Part | Where | Notes |
|---|---|---|
| **Scripts** | `bbscr.h` (pure logic, host-tested), `bbit2.c` `scr_*` | 8 slots; steps cq, answer, reply, report, confirm, close, noans; each off / offer / auto; a macro reference by number, `Group:n` or label (contains); `anycall` for contests |
| **State machine** | `bs_word` / `bs_char` (the received words), `bs_tick` (over end: end word + 1.5 s or 6 s / 12 s of quiet; caller = call after `DE`, else the first call), `bs_sent`, `bs_pick`, `bs_end` | after our CQ: reply, confirm, close; after their CQ: answer, report, confirm, close; their 73 / SK -> close; attempts (`stries`), wait (`swait`), noans + cooldown; a station in its cooldown or worked in the last 2 min is not answered |
| **Rails** | as 2.2 | HALT / Esc / EXIT stop script + beacon; a refused TX stops the script (reason in the strip); MEM / SET stop it; operator overs restart the wait |
| **Offer** | `scr_offer`, `scr_tap`, `draw` | the step's group is shown and its macro button amber; strip `OFFER confirm: ...`; tap the macro or the strip |
| **Beacons** | `bcn_tick` | 4 slots: text, every N min, max count; waits while CQ or a QSO runs; strip `BCN ID 2/6 next 8:20` |
| **End-of-TX ID** | `tx_stop` | `eid=1`: ` DE {CALL}` appended when the transmission lacks our call and the last ID is `eidmin` minutes old |
| **SCRIPTS page** | `scr_draw`, `scr_touch`, `scr_edl_put` | from MEM; the line editor (`edl_*`) gained 7 kinds; USE writes `scr=` |
| **File** | `BBITSCR.TXT` via `bs_parse` / `bs_section`; `scr_io` | safe two-file save as TXMEM (`.NEW` + read-back, card-full message, restore at start); starter from `bs_seed`; `[Scripts]` group added to TXMEM.TXT once |

Host: `test/t_scr.c` 93 checks (starter round trip, lenient parse, references, whole QSOs both paths, offer + tap,
attempts + noans, cooldown, anycall, Hunt, touch, the last call after DE), `t_core.c` 52 (+ `bb_lead_lc`), `golden.py --tx` PASS (21 keys TX bit-exact).

## Size (2.3)

Window **95,152 of 98,304 B** (code 83.6 KB + bss 11.6 KB; 2.2: 78,960). Heap unchanged (75,392 of 77,824 B).
MEMORY_MOVES.md 2026-12-09 (autoslots rows).

## Emulator proof (instance 17, random RAM, 2026-12-09)

Firmware: this branch's runtime (unchanged from main; the image built with `tools/make_image_own.py` is
byte-identical to the 2.2 proof's), slot A, RAM filled with random bytes at reset (`emu_txsetup.py up --seed N`), TX
set up with `emu_txsetup.py tx` (USB-D, DATA MOD = WLAN, gate 0). Card: BBIT2, FT8 (own), FT4, AUTOSET, SYSMON,
LAUNCH, the mkcard TXMEM starter, `BICAT.CFG` `mycall=N0BIC locator=EM73ab tx=1`, `BBIT.CFG` `scr=2 cqn=3 cqgap=15
swait=60 stries=2 eid=1`, `FT8.CFG` `auto=1 tries=3`, no `BBITSCR.TXT`. Responder: the other station's over (B-BIT 2's
own PSK31 transmitter, `bb_host wav`, plus noise) played into the receive audio after our transmission ended (B-ICAT's
statistics TX flag), as the autoseq proof did.

**Run 1 (seed 1, build 1cc033b2 / 1a376ede):**

| Step | Seen |
|---|---|
| start | `app_state` 2, stack 5,632 of 20,480 B, heap 75,304 B; `BBITSCR.TXT` written (the starter, card read back after power-off) and TXMEM.TXT got the `[Scripts]` group (12 macros) |
| MEM > SCRIPTS | the eight scripts, `*Quick QSO` in use, every step's macro found; BEACONS page (a missing NUL after the beacon text showed old text: fixed in 2173edf) |
| end-of-TX ID (`eid=1`) | typed `TEST`, Ctrl-T, Ctrl-R: daily log `PSK31 1000Hz TX: TEST DE N0BIC`; decoded back from the recording ` TESA DE N0BIC` (one wrong character: the emulator's known output glitch) |
| SCRIPT (Quick QSO) | strip `TX SCR CQ 1/3`, button `SCR ON`; CQ sent from the script's macro |
| the answer | received as `ooN0BIC DE J1ABC K1ABC KN`: two noise characters glued in front of our call (`bb_mycall` allows one) and the first copy of the caller's call garbled. The script did not see the call and went on calling CQ. **Fixed** (2173edf): lower-case noise in front of a word is dropped before the call tests (`bb_lead_lc`; PSK prints noise in lower case, calls come in capitals), and after `DE` the last call of a row counts (host tests for both) |

**Run 2 (seed 2, build 033bd05c, the same card fresh):** all screenshots `<work>/captures/20261209-autoslots/`.

| Step | Seen |
|---|---|
| start | `BBITSCR.TXT: starter scripts written`, `TXMEM.TXT: [Scripts] group added for the starter scripts (BBITSCR.TXT)` in the daily log; stack 5,632 B, heap 75,304 B; SCRIPTS and BEACONS pages correct |
| SCRIPT (Quick QSO) | `SCRIPT Quick QSO: CQ`; TX `CQ CQ CQ DE N0BIC N0BIC N0BIC PSE K` |
| the caller | received `o N0BIC DE K1ABC KDABC KN` (second copy garbled: the last call after DE that is a call counts) |
| reply, by itself | 5 s (guest ~1 s) after their over: strip `TX reply to K1ABC`, TX `K1ABC DE N0BIC TNX FER CALL UR 599 599 QTH EM73ab BK`; then `SCR K1ABC reply sent, wait 0:59 1/2` |
| their report | received `eN0BIC DE K1ABC R   TNX UR 579 579 NAME BOB Q iH FN42 BK` |
| close, by itself | (confirm is off in Quick QSO) TX `K1ABC DE N0BIC TNX QSO 73 GL SK`; `SCRIPT: QSO K1ABC complete`; strip `SCR CQ 0/3 listen 0:12`; LOG greyed (logged) |
| their 73 | `N0BIC DE X1ABTNX FB QSO 73 SK`: nothing sent; the script's next CQ went out after the listen window |
| ADIF (card read after power-off) | `<CALL:5>K1ABC <MODE:3>PSK <SUBMODE:5>PSK31 <BAND:3>20m <FREQ:9>14.101000 <RST_SENT:3>599 <RST_RCVD:3>579 <QSO_DATE:8>20261210 <TIME_ON:6>035155 <QSO_DATE_OFF:8>20261210 <TIME_OFF:6>035243 <STATION_CALLSIGN:5>N0BIC <MY_GRIDSQUARE:6>EM73ab <EOR>` (one record) |
| TX decoded back | `CQ CQQ DE N0BIC N0BIC N0BIC PSE K K1ABC DE N0BIC TNFER CALL OR 599 9 QTH EM73ab BK  K1A_C DE N0BIC TNX QSO 73 GL TK ... CQ CQ DE N0BIC ...` (the emulator's known output glitch: 1-2 characters per transmission) |
| HALT | script, CQ and TX off; `tx_count` 4 |
| Ragchew (USE on the SCRIPTS page) | CQ, then `N0BbC DE W9XYZ "YZ K`: strip (amber) `OFFER reply: W9XYZ DE N0BIC TNX FER CALL UR 599 599`, macro button 6 amber; a touch on the strip sent it (`TX reply to W9XYZ`) |
| beacon ID (RUN) | TX `DE N0BIC N0BIC EM73ab` at once; strip `BCN ID 1/6 next 9:50`; HALT ended it |
| app health | `app_state` 2, faults 0, forced stops 0 after every step |

**Random-RAM gate** (`tools/gate_randomram.sh <flash> --inst 17 --card <proof card> --app BBIT2`, slot B + marker,
60 s standby, power-on by CI-V 18 01; the card with the final BBIT2 033bd05c, AUTOSET f12600fd, FT8, FT4, SYSMON):
**PASSED**: seeds 1, 2, 3 and all `0xFF`, each with the main screen, SYSMON and BBIT2 running and zero app faults /
forced stops. Work folder: `<work>/emufarm/gate/ic705_bicat_flash.bin-20261209-134359/`. The three proof
boots (seeds 1, 2, 3, random RAM) ended with faults 0 and forced stops 0 as well.

Not run on the emulator: the scripts in RTTY / CW / Olivia (the script reads the same received text in every mode;
the over-end silence is 12 s for the MFSK family), the Contest script's anycall, the noans step and the attempt limit
on the radio (host-tested), the SCRIPTS page's edits and SAVE (the parser / writer round trip is host-tested; the
safe save is TXMEM's code path), the card-full path. FT4 / Q65 / JT4 / JS8 slots: host-tested (pack round trip,
autoseq), not sent on the emulator (FT8 was, through the same autoseq code; FT4 and Q65 pack with the full rules
already).

---

# B-BIT 2.4: measured signal report `{RST}` / `{SNR}` (branch `work/rst`, 2026-12-09)

Owner's approval of 2026-12-09. User guide: [BBIT2_MANUAL.md](../manual/BBIT2_MANUAL.md) chapter 17 (the tables).

## What was built

| Part | Where | Notes |
|---|---|---|
| **Measurement** | `bbrpt.h` (pure logic, host-tested), `bbit2.c` `rpt_line` in the waterfall's line hook | every 64 ms while the decoder hears the signal on the RX marker (PSK / RTTY squelch open, CW `snr_ok`, Olivia `lock`, MFSK family `sig`): the bins across the signal (width + 2, PSK 2 + width / 62.5, keyed modes 6 bins), the noise in 12 bins each side (quieter side), the core / shoulder split for the IMD figure, the decoder's quality figure. Linear powers from wf.h's Mitchell log2 by the exact inverse |
| **The over** | `struct rp`: `fresh` set by `rx_start` (after our TX, a mode change); the sums restart at the first gated line; the last over's figures stay until the new one has 1 s (`RP_MIN` 16 lines); `rp_clear` on a retune by more than half the width or a mode change |
| **Report** | `rp_fmt`: S from the SNR in 2.5 kHz (5 dB a step, RSQ odd steps); R from the quality figure (`RP_R`, per mode family, the bench's 5 / 20 / 60 / 80 % character-error points); RSQ Q from the IMD figure (`RP_Q`); T 9 |
| **Macros** | `xp()` replaces every `txm_expand` call: `{CALL} {LOC} {DX}` (txmem.h, unchanged: other apps share it), then `{RST}` / `{SNR}`; buttons and the offer strip show the live value; a sending call stores the `{RST}` in `tx_rst` |
| **Log** | `tx_stop`: `RST_SENT` = `tx_rst` when the transmission carried one, else `rst_scan` of the text as before; `tx_rst` cleared at every end / refusal |
| **Settings** | `rstmode` (0 measured, 1 fixed; `fixed` / `measured` read), `rstfix` (599, digits 1-9 checked when used), `rsq` (1); SET rows under SIGNAL REPORT {RST} |
| **Editor** | seventh insert button `{RST}` (buttons 68 px wide) |
| **Starters** | `BS_MACROS` 6, 7, 10: `UR {RST} {RST}`, `{DX} {RST} {LOC} {LOC}`. mkcard.py's `[B-Bit]` starter (`UR 599 599`) not changed (not to be edited in this branch) |
| **Fix** | `tx_start2` calls `word_end()`: a received word left pending through our transmission glued onto their next over (`KN` + `N0BIC`), so the script missed their 73 (found in emulator run 1) |

## Why Q is not the phase quality

The brief proposed RSQ Q from "the phase / IMD figure the PSK receiver has". The bench showed the phase quality (DCD)
cannot see IMD: a PSK31 transmitter hard-clipped at 10 % of its peak still reads 99.7 at +20 dB (the matched filter
removes the sidebars before the phase is judged). Q therefore comes from the spectrum: the power outside the signal's
own width (the IMD sidebar pairs) against the power inside, less the noise, judged when the signal is 7 dB over the
noise in those bins. Clean -25 to -33 dB; clipped at 70 / 50 / 35 / 20 % of the peak -24 / -20 / -17 / -15 dB.

## Host tests

`test/t_rpt.c`: 287 checks (S table edges RST / RSQ, every R threshold and just under it, every Q threshold, known
cases from the bench, `{SNR}` formatting, the measurement on synthetic lines: SNR 10.97 dB exact, the neighbour rule,
the 1 s rule, the last over kept, the retune clear, `rp__db` within 0.06 dB, the exp2 round trip). `t_rpt --bench`:
the calibration bench (manual chapter 17 has its table). `t_scr.c` 93 (starter macros now `{RST}`), `t_core.c` 52,
`golden.py --tx` PASS (the modem headers are unchanged).

## Size (2.4)

Window **97,416 of 98,304 B** (2.3: 95,152; code +2.1 KB Thumb-2, bss +148 B). Heap unchanged. MEMORY_MOVES.md row.

## Emulator proof (instance 17, random RAM, 2026-12-09)

Firmware: main's runtime (the 2.3 proof image, `emufarm/autoslots/img/ic705_bicat_flash.bin`; the runtime is
unchanged), slot A, RAM filled with random bytes at reset (`emu_txsetup.py up --seed N`), TX set up with
`emu_txsetup.py tx` (gate 0). Card: BBIT2.APP 2.4, SYSMON, LAUNCH, the mkcard TXMEM starter, `BICAT.CFG` `mycall=N0BIC
locator=EM73ab tx=1`, `BBIT.CFG` `scr=6` (Hunt: answers CQs; report step auto, macro 7 `{DX} DE {CALL} R R UR {RST}
{RST} QTH {LOC} BK`) `swait=120 stries=2`, no `BBITSCR.TXT`. The other stations: B-BIT 2's own transmitter
(`bb_host wav`) + white noise at a known SNR in 2.5 kHz (as `t_rpt --bench`), played into the receive audio after each
of our transmissions (B-ICAT's `tx_count`). Our transmissions recorded from DR_AF (L) and decoded on the host
(`bb_host rx`). Screens: `<work>/captures/20261209-rst/`.

| Run | Signal | Seen |
|---|---|---|
| 1 (seed 1) | PSK31 +10 dB, K1ABC | caller decoded `K` + newline + `ABC J1ABC K1ABC` (the emulator's receive glitch): the script answered J1ABC; report step `J1ABC DE N0BIC R R UR 579 579 QTH EM73ab BK` (decoded back from the radio: `... R R UR 579 579 ...` twice). Their `73 SK` was not taken: the pending-word bug (`KN` + `N0BIC`), fixed in `tx_start2`; the script repeated the report after its wait (again 579) |
| 2 (seed 2, the fix) | PSK31 +10 dB, K1ABC | answer, report step **`UR 579 579`**, close at once after their 73, logged: ADIF `RST_SENT 579 RST_RCVD 579` |
| 2 | PSK31 -6 dB, W9XYZ | report step **`UR 539 539`**, close, logged: ADIF `RST_SENT 539 RST_RCVD 559` |
| 2 | CW 20 WPM +7 dB, K2DEF (MODE to CW, script again) | report step **`UR 569 569`** (decoded back `K2DEF DE N0BIC R R UR 569 569 QTH EM73AB BK`), close sent; the record did not reach the card (stopped without a radio power-off) |
| 3 / 4 (seed 3) | CW +7 dB | run 3: the CW receiver had learned the idle test carrier (5 WPM) and the caller came out `V2DEF`; run 4 by hand (noise playing before the app, touch K2DEF, the `[Scripts]` macro 6, LOG, EXIT, CI-V `18 00`): TX `K2DEF DE N0BIC TNX FER CALL UR 569 569 QTH EM73ab BK` (decoded back the same), ADIF `<RST_SENT:3>569` |

Every report matched the bench's prediction (PSK31 +10 dB RSQ 579, -6 dB RSQ 539, CW +7 dB RST 569): higher for the
stronger signal, and `RST_SENT` is the report that went out. B-ICAT: app faults 0, forced stops 0 in every run.

Not run on the emulator: RTTY, Olivia / Contestia, the MFSK family, QPSK (same measurement code, figures from the
bench); `rstmode=1`; the RSQ Q below 9 (needs a distorted transmitter; bench only).

**Random-RAM gate** (`tools/gate_randomram.sh <flash> --inst 17 --card <proof card> --app BBIT2`, slot B + marker,
60 s standby, power-on by CI-V 18 01; BBIT2 2.4 build crc ca0fd1d9): **PASSED**: seeds 1, 2, 3 and all `0xFF`, each
with the main screen, SYSMON and BBIT2 running and zero app faults / forced stops. Work folder:
`<work>/emufarm/gate/ic705_bicat_flash.bin-20261209-182052/`. Instance 17 is down.

---

# Open items run (2026-12-10, branch `work/openitems`)

The paths listed above as "not run on the emulator" were run on farm instance 17 with random RAM: the scripts in RTTY,
CW and Olivia 8/250 (one hands-free QSO each, logged), the Contest script's anycall caller, the no-answer step and
the attempt limit, scheduled CQ windows and rest, FREE in move-RX+TX mode, a SCRIPTS page edit + SAVE + restart, and
the TXMEM / BBITSCR saves on a card filled to the reserve. Fixed on the way: the QPSK off-tune false lock (psk.h), the
RTTY AFC walking on noise and being dragged by a steady neighbour (rtty.h; B-BIT 2's RTTY transmitter followed it),
and the script's "worked just now" for a station it had given up. Results, screens and the host tests:
[docs/testing/OPEN_ITEMS_2026-12-10.md](../testing/OPEN_ITEMS_2026-12-10.md). BBIT2.APP 97,848 / 98,304 B.
