# ACARS receiver (own code): ACARS.APP 0.1, `apps/common/acars_rx.h`

**Status (2026-12-08):** host-tested on golden vectors and on one real public-domain recording; emulator smoke test
on farm instance 25 with random RAM (section 8). No real radio, no on-air check yet.

ACARS is the character-oriented air/ground data link of ARINC 618: 2400 bps MSK on an AM carrier in the VHF airband.
On the IC-705, 118-137 MHz AM is receive-only, and this app never transmits. Gap closed: ACARS was the one receive
feature BI1BIF ships and we lacked (`docs/COMPETITIVE_BI1BIF.md` sections 3 and 6).

| Path | What |
|---|---|
| `apps/common/acars_rx.h` | the receiver (MSK demodulator, block parser, BCS check and repair) and label decoding; header-only, freestanding |
| `apps/acars/acars.c`, `build.sh` | the app: MESSAGES / FLIGHTS / RADAR / DETAIL, HALF, ABOUT; log; TUNE |
| `apps/acars/test/mkacars.py` | own ARINC 618 frame generator: blocks, MSK audio, receiver noise, offsets, tilt |
| `apps/acars/test/achost.c`, `score.py`, `run_golden.sh` | host decoder, scorer, the whole golden run |
| `apps/acars/test/data/Acars_sample.ogg` | one real ACARS block, public domain (Wikimedia Commons), with `SOURCE.txt` |
| `apps/acars/test/emu_smoke.py` | emulator smoke test (random RAM, injected signal, every screen, logs, tune, faults) |
| `bicat/runtime/svc.c`, `loader.c`, `bicat_ctl.h`, `bicat/sdk/bicat.h` | API 31: tune capability flag, tune to AM |
| `tools/mkapp_own.py --cap tune`, `tools/appcap.py` | set the capability in an .APP header |

## 1. Sources (as used)

Facts only. Not opened: acarsdec, libacars, JAERO, BI1BIF's code (`research_thirdparty/bi1bif*`), sdr-acars or any
other ACARS decoder's source. The ARINC specifications themselves are paywalled; copies found on the web were not used.

| # | Source | What it settled |
|---|---|---|
| S1 | ARINC Specification 618, *Air/Ground Character-Oriented Protocol Specification* (AEEC), through its public summaries S2-S4 | the protocol this implements |
| S2 | Wavecom decoder online help, "ACARS" (https://www.wavecom.ch/content/ext/DecoderOnlineHelp/worddocuments/acars.htm) | 2400 Bd, "NRZI coded coherent audio frequency MSK", centre 1800 Hz, shift 1200 Hz; ITA-5 7-bit + odd parity, LSB first; pre-key and BCS without parity; block layout: pre-key 16 chars of ones, '+' '*', SYN SYN, SOH, mode, address (7), technical acknowledgement, label (2), block ID, STX (or ETX when no text), text <= 220, ETX / ETB, BCS 16 bit, DEL; downlink MSN (4) and flight ID (6) at the start of the text |
| S3 | J. M. Pauly, Stanford EE179 Lab 8, "Decoding ACARS" (https://web.stanford.edu/~pauly/ee179/Lab8.html) | tone meaning: 2400 Hz = this bit equals the previous one, 1200 Hz = it flips (a 1 is one cycle of 2400 Hz, a 0 half a cycle of 1200 Hz); odd parity; the bit pattern of '+' '*' SYN SYN SOH |
| S4 | "Truth", All things SDR, "ACARS (Aircraft Communications Addressing and Reporting System)", 2016-07-27 (https://allsdr.blogspot.com/2016/07/acars-aircraft-communications.html) | field table (mode examples "2", "R"...; ACK / NAK; label = message type), **the label list** used for `acars_label_name` |
| S5 | Wikimedia Commons, `File:Acars_sample.ogg`, J. Cooper (Ke6jjj), 2006-08-15, 130.025 MHz, **public domain** | the real-signal check, and the **BCS parameters** (measured on it, section 3) |
| S6 | S. Pasupathy, "Minimum shift keying: a spectrally efficient modulation", *IEEE Communications Magazine* 17 (4), July 1979, pp. 14-22 | MSK = offset QPSK with half-sine pulses over 2T; coherent matched-filter detection, BPSK error rate |
| S7 | J. G. Proakis, *Digital Communications*, 4th ed., McGraw-Hill 2001, sections 4.3 (CPM / MSK) and 5.3 / 6.3 (optimum and carrier / symbol synchronisation) | the receiver's matched filter, decision-directed phase and timing loops, data-aided estimation |
| S8 | S. Haykin, *Adaptive Filter Theory*, 4th ed., Prentice Hall 2002, chapter 6 (normalised LMS) | the equaliser's NLMS update |
| S9 | D. Chase, "A class of algorithms for decoding block codes with channel measurement information", *IEEE Trans. Inf. Theory* IT-18 (1), 1972, pp. 170-182 | repair: try flips of the least reliable bits, accept the candidate the check code passes |
| S10 | OAG, "ACARS: Aircraft Communications Addressing and Reporting System - Data Elements and Message Examples" (PDF) | OOOI keywords OUT / OFF / ON / IN, HHMM times, airport codes |
| S11 | airframes.io, `acars-message-documentation` (GitHub, no licence: read for facts only), `research/H1/POS.md`, `research/H1/CFB.md`, `research/H1/Sublabel_M1.md` | H1 sub-labels `#M1B`, `#CFB`, `#DFB`; `POSN43312W123174` = N 43 deg 31.2 min, W 123 deg 17.4 min; "//" field separators in `#CFB` reports |
| S12 | J. Sun, X. Olive, M. Strohmeier, V. Lenders, "OpenSky Report 2025: Improving Crowdsourced Flight Trajectories with ADS-C Data", arXiv:2505.06254 (2025), table I | ADS-C group tags (7 basic report, 9 emergency basic report, ...), citing ARINC 745-2 |
| S13 | Shoc signal reference, "ACARS VHF" (https://cartoonman.github.io/Shoc/acarsvhf.htm) | channel list (131.550 worldwide, 131.725 Europe, 131.450 Japan, 129.125-136.900 ...) |
| S14 | `docs/COMPETITIVE_BI1BIF.md` (facts about BI1BIF v1.7.0-v1.8.1) | the feature bar: flight list, radar, DETAIL, ADS-C range and bearing; their open issue: label H1 `#CFB` not parsed |

Searched and **not found** in any public source: the bit layout of the ARINC 745 ADS-C basic report (section 5).
Also found and not used: acarsdec's `test.wav`, re-published (LGPL-2.0) as test data of the `sdr-acars` crate. It comes
from a GPL tool's project; S5 was enough.

## 2. The signal and the demodulator

Audio from the radio's AM demodulator at **24 kHz** (12 kHz also works): 10 samples per bit.

1. **Mix at 2400 Hz** (the upper tone): one cycle is exactly one bit, so the mixer is a 10-entry table. In this
   frame a "same" bit (2400 Hz) is a constant phasor and a "flip" bit (1200 Hz) turns it by -pi. At each bit boundary
   the phasor is +-A e^(j theta), and the sign *is* the data bit, relative to the pre-key's all-ones. This is why
   ARINC 618 says "NRZI coded **coherent** MSK": with MSK seen as offset QPSK (S6), the NRZI precoding cancels the
   differential relation, so a coherent receiver gets the data with no differential decoding and no error
   propagation. A frequency discriminator would have to integrate the flips; one wrong decision would then invert
   every bit after it.
2. **Matched filter** over 2T: h(t) = cos(pi t / 2T) e^(j pi t / 2T) for |t| <= T (the half-sine OQPSK pulse moved
   into this frame), 21 complex taps, every sample, into a 1024-sample ring.
3. **Acquisition**: the known 56 bits (two pre-key characters + '+' '*' SYN SYN SOH, with parity) are correlated
   against the matched-filter output in four segments of 14 bits, joined differentially:
   q = |sum_k S_k+1 S_k*| / (10.5 sum |Y|^2). The value is 1 on a clean sync and about 0.04 on noise; the threshold
   is 0.40, and the best q over 4 symbols wins. A plain coherent correlation over 56 bits fails at a 25 Hz tone
   offset. Segments joined without phase (sum |S_k|^2) also fail: the all-ones pre-key alone then fired syncs about
   100 bits early. The differential join has neither problem and gives the frequency offset as arg(sum S_k+1 S_k*) / 14.
4. **Start of block**: the phase reference comes from the last segment, turned to the sync's end by the frequency
   estimate. The **equaliser** (3 complex taps at T/2 on the matched-filter output; filters commute, so this equals
   equalising the audio) is trained by NLMS (S8) on the 56 known bits, in four passes with step 0.05. It is kept for
   the block only if it cuts the residual on those bits to below 0.6 of the flat residual, so a flat channel keeps
   the plain matched filter.
5. **Bits**: y = Re(Y P*) / |P|; bit = y > 0. A second-order decision-directed phase loop runs at bit rate
   (Kp 0.08, Kf 0.004), with amplitude follow and equaliser NLMS step 0.002. Timing: |Y| one sample late against one
   sample early, accumulated; the bit clock moves one sample at +-1.5. Decisions wait 2 T/2 + 1 samples so the
   equaliser and timing samples are in. The confidence of every bit, |y| / |P_sync|, is kept as one byte.
6. **End**: the block ends at ETX / ETB + 2 BCS bytes. It also ends when the level (an average over 8 bits) stays
   under 0.4 of the sync level for 8 bits (the carrier is gone), or at 240 characters. After the 13 header characters
   it is dropped early if more than 2 fail parity or character 13 is neither STX nor ETX. A second, better sync
   during the header restarts it.

## 3. Block check and repair

**BCS = CRC-16, polynomial x^16 + x^12 + x^5 + 1 bit-reflected (0x8408), initial value 0, no final XOR, over mode ..
ETX/ETB with the parity bits, sent low byte first.** No public summary gives these parameters. They were found by
trying the usual CRC-16 variants against the BCS of S5: exactly one matched (poly 0x1021 reflected, init 0, xorout 0,
coverage from the mode character, SOH excluded). The generator uses the same code, so the golden tests check
consistency only. S5 is the external check.

Repair (S9): characters that fail odd parity (up to 6) each get their least reliable bit flipped, or the second least
reliable bit. That is 2^n candidates, at most 64, and each is checked against the BCS. When every character passes
parity and the BCS differs in exactly one bit, the error is taken to be in the BCS (it has no parity) and the block is
accepted. A repaired block whose Eb/N0 estimate is below 1 dB is not trusted: at that SNR the bit error rate is far
past what the repair can fix. In the golden sweep the only repaired blocks under 1 dB were the two wrong ones; every
right one was at 1 dB or more. The estimate is Eb/N0 = mean(|y|)^2 / (2 var(|y|)), within about 0.5 dB of the truth
from 4 to 12 dB.

## 4. What the decoder hands out, and the label decoding

`struct acars_msg`: mode, address (leading dots removed), ack (NAK shown as `!` / "NAK"), label (`_` DEL shows as
`_d`), block ID, text, `more` (ETB), `down` (block ID '0'-'9'), `fixed` (bits repaired), `snr_db`.
`acars_info()` adds:

- **MSN and flight** for downlinks (4 + 6 characters at the start of the text, S2, S5);
- the **label meaning** from S4's list (Q0 link test, QA OUT/fuel, QB OFF, QC ON, QD IN/fuel, Q1-Q7, H1, 5Z, B6
  ADS report, SQ squitter, `_d` general response, cockpit printer C0-CA, 80-89 airline defined, ...);
- **OOOI** (Q labels): the airport pair `KORD/KLAX` shown as `KORD-KLAX`, plus the OUT / OFF / ON / IN / ETA keywords
  with their HHMM time (S10);
- **H1**: the sub-label from `#XXB` (M1 / M2 / M3 FMC, CF fault / maintenance, DF flight data, else shown raw). In
  the detail the "//" separators read as " / " and CR LF breaks lines, so a `#CFB` report is readable. BI1BIF's issue
  #11 is exactly "label H1 #CFB not parsed";
- **position** from `POS` + N/S ddmmm + E/W dddmmm (tenths of minutes, S11), on any label (H1 FMC reports, 15, 16, ...);
- **ADS-C** (label B6, text `/<station>.ADS.<registration><hex>`): when the first group is tag 7 or 9 (S12), it is
  read as latitude 21 bits and longitude 21 bits (two's complement, 180 / 2^20 deg), altitude 16 bits x 4 ft, time
  stamp 15 bits x 0.125 s. **This layout comes from memory and has not been checked against a real report or a
  citable source (section 5).** Such positions are marked `ADS-C?` on screen and in the log;
- distance (km) and bearing from the radio's GPS fix, by a local flat-earth projection (fine to about 1000 km; VHF
  ACARS reaches about 400 km).

## 5. Not verified, not done

- **ADS-C bit layout:** no public source located; the generator and decoder share the assumption. Before the `?`
  comes off: a real B6 recording, or ARINC 745 / DO-258A.
- **The IC-705's AM audio response** at 1200 / 2400 Hz is not measured. The decoder is tested flat and with a 2-4 dB
  tilt (first-order roll-off on signal and noise). AM demodulation itself adds no tone offset, so the +-50 Hz offset
  tolerance is spare. At +-100 Hz it fails.
- **Multi-block messages** (ETB) are listed block by block and marked `(more)`; they are not joined.
- **Text formats** beyond the above are airline-specific (ARINC 620 / 702A, not public): the raw text is always shown.
- **Uplinks** are decoded (block ID A-Z) but carry no MSN / flight, so they have no flight in the list.
- **VDL Mode 2** (the 136.975 MHz, 31.5 kbps successor) is a different signal and not covered.

## 6. Measured (host, `apps/acars/test/run_golden.sh`)

Golden sets from `mkacars.py`, fixed seeds, made-up messages (registrations `N0xxxx`, which no real N-number can be;
flights `ZZnnnn`), the 12 block kinds mixed (Q0, OOOI, H1 `#M1B` POS, H1 `#CFB`, 5Z, B6 ADS-C, B9, `_d`, uplinks,
120-220-character texts with ETB, POS labels, SQ). Per frame: random clock offset +-300 ppm, random start phase.
Receiver passband 300-3400 Hz. **SNR = Eb/N0 = SNR in 2400 Hz.** 200 frames per point.

| Eb/N0 (dB) | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9-14 |
|---|---|---|---|---|---|---|---|---|---|---|
| decoded, flat | 0 % | 0 % | 1.0 % | 5.5 % | 30.5 % | 67.0 % | 92.5 % | 99.0 % | 100 % | 100 % |
| decoded, 3 dB tilt | 0 % | 0 % | 1.0 % | 5.0 % | 20.5 % | 55.0 % | 88.0 % | 98.0 % | 100 % | 100 % |
| false decodes | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

The 50 % point is about 4.6 dB flat (5.0 dB tilted). For scale: coherent MSK has a bit error rate of 1e-3 at 6.8 dB,
and a 250-character block has about 2000 bits; the repair accounts for the rest.

| Offsets at 10 dB, 100 frames each | result |
|---|---|
| tone offset +-25, +-50 Hz | 100 % |
| tone offset +-100 Hz | 0 % (out of range; AM gives none) |
| clock +-500, +-1000, +-2000 ppm | 100 % |
| receiver tilt 0, 2, 3, 4 dB | 100 % |

- **False decodes:** none in 600 s of receiver noise (and not one sync there), none in 6000 + 1100 golden frames, and
  none in a stress set of 3000 frames at 2-4 dB with random tilt (1179 of them reached the BCS check and failed it,
  287 were decoded right). Before the 1 dB rule there were 2 false decodes in the tilted 1-3 dB files.
- **Real recording (S5):** decoded, BCS good, no repair:
  `2 B-18722 NAK B9 2 "L05ACI5118/KLAX.TI2/024KLAXA91A1"` (Vorbis-compressed; estimated Eb/N0 10 dB).
- **12 kHz input:** 91 % at 6 dB (24 kHz: 92.5 %).
- **Speed:** host x86 120x real time. On the radio: about 6 MFLOP/s at 24 kHz (21-tap complex matched filter plus a
  112-term sync sum per sample), a few percent of the Cortex-A9.

How the receiver got there, for the record. Phase-blind energy detection of the two tones failed on the real
recording: the receiver's tilt and the lossy codec bias the decisions. A one-bit differential detector decoded it, and
the coherent receiver replaced that, so error propagation went away. A normalised differential sync statistic false-
triggered about 5 times per frame in noise (heavy-tailed products), so a known-pattern correlation replaced it. Later
changes: the 2nd-order loop and segmented sync (tone offsets), the conditional equaliser (tilt: the always-on equaliser
cost 10 points on flat channels at 6 dB), and the 1 dB rule for repairs.

## 7. The app and the runtime change

See the manual, section 3t. Sizes: section 9. The decisions:

- **Tuning capability (API 31).** Before: `x_tune` compared the running app's file name with `BEAST.APP` (the owner's
  exception of 2026-12-03). Now an app declares the right in its .APP header, flags bit 8 = `BICAT_CAP_TUNE`
  (bits 8-15 are reserved for capabilities). The loader copies `flags & 0xff00` to `bicat_ctl.app_caps` (+0x3fc,
  cleared before every load), and `x_tune` checks that bit. Packing: `mkapp_own.py --cap tune`. Apps packed by the
  ICAP SDK's `mkapp.py` (BEAST) get `tools/appcap.py BEAST.APP tune`: the header's flags word is outside the .APP CRC,
  so nothing else changes. `apps/beast/build.sh` runs it, and the committed BEAST.APP carries the bit. `tune` also
  takes `fmd 3 = AM` (CI-V 26 00 02 00 01: AM, data off, FIL1). Runtime cost: **12 bytes**.
  - Why a flag and not a name: a name is not a right. Any file renamed BEAST.APP passed the old check, and adding a
    second name means a runtime release each time. The flag is declared where the app is built, shows in
    `mkapp_own.py check` ("cap tune"), and the rule stays in one place.
  - It is a declaration, not a security boundary: a rogue app can set the bit as easily as it could take the name.
    The owner's rule "apps do not tune unless the owner allows it" is kept by review: only BEAST and ACARS are built
    with it (`grep -- '--cap tune\|appcap' apps/*/build.sh`). WSPR calls `tune` for its BAND button and is still
    refused; whether to give it the flag is the owner's call.
  - On sq6emm's ICAP firmware the flags bit is unknown to the loader. Untested there; ICAP has no `tune` anyway.
- **What the app tunes:** at start, only when the radio is not already on an ACARS channel in AM (to 131.550 AM), and
  on TUNE (the next channel in the list). Never while transmitting (the runtime refuses).
- **Logs:** one line per block to the daily log (`decode_out`), the whole block to `ACARS.TXT` in the Apps folder
  (append). The card-full guard is central (`docs/CARD_FULL.md`): a refused append returns `ICAP_E_FULL` and nothing
  is written. The app then says once "ACARS.TXT paused: SD card full", counts the dropped blocks, shows `TXT FULL`,
  and tries again with the next block ("ACARS.TXT writing again").

## 8. Emulator smoke test

`apps/acars/test/emu_smoke.py` on farm instance 25 (`EMU_MAX=10`). It boots the API 31 image the way
`gate_randomram.sh` does: RAM filled from a seed at reset, standby, USB up, CI-V 18 01. The GPS model is set to
35.04 N, 89.98 W, the radio is put on 14.100 USB, and ACARS.APP is started. Then it plays `stim/acars_emu.wav`
(`mkacars.py emu`: 12 made-up blocks, one of each kind, 20 dB, 2 dB tilt, looped), walks the screens, and reads the
card, the control block and the statistics block. Firmware-derived files stay in `<work>/emufarm/acars/`,
outside the repo.

**Run 1 (2026-12-08, random RAM seed 2, farm load average 30-38):**

- boot on random RAM: power-on acknowledged after 217 s, main screen after 1410 s (the farm was heavily loaded);
- ACARS.APP running (`app_state` 2) with capability bits `0x100`. It **tuned the radio itself from 14.100 USB to
  131.550 AM** (statistics block: 131,550,000 Hz, mode 0x60). This proves API 31's capability check and fmd 3;
- **12 blocks in ACARS.TXT and 12 ACARS lines in the daily log** (`LOGS\YYMMDD.TXT`), e.g.
  `ACARS 131.550 N0A524 ZZ5381 QC KLAX-KDFW ON 1807` and `ACARS 131.550 N0235G B6 37.383N 87.697W 35500ft ADS-C?`.
  11 of the 12 blocks decoded in the first pass of the loop. The 12th block (the one Q0 seen twice is the loop's
  second pass) was the longest, a 200-character label-80 text, and it was missed. It decodes on the host. Cause
  taken to be lost audio: the app redrew the full screen once a second even while a block was coming in. Fixed after
  the run: no redraw during a block except for a touch, and audio overruns are counted on the status line;
- screens: MESSAGES with distance and bearing from the GPS fix (109 km 185, 73 km 172; ADS-C `? 331 km 038`), the
  QC summary `KLAX-KDFW ON 1807`, `#CF fault / maintenance`, FLIGHTS with positions (`acars_shots/`);
- **app faults 0, forced stops 0**, EXIT ends the app (`app_state` 3);
- harness problems, fixed in the script: the guest ran so slowly that the screenshots lagged one tap behind (4 s per
  tap is a fraction of a guest second at that load: now 15-25 s); HALF -> full needs the panel visible, which Icom's
  redraw delays (now a longer wait, a full-screen probe, retries). So TUNE was tapped while still in HALF and went to
  Icom: "TUNE did not step" in run 1 is the harness, not the app.

Run 2 (seed 2 again, after the fixes) stalled in the farm: the command channel stopped answering 25 minutes after
power-on, while the CPU samples were in Icom's idle loop (0x201255a4, as on other agents' instances at the same time).
Restarted as run 3.

**The official random-RAM gate** (`tools/gate_randomram.sh ... --inst 25 --seeds 1 --no-ff --app ACARS`, 01:18):
power-on in standby OK, then "no main screen within 900 s", with the CPU not in the abort loop. In the same window the
gate on the unchanged baseline release 20261208-305d5e0 (another agent) failed the same way on seed 2, after passing
seed 1 at 967 s. On the quiet farm of 2026-12-07 these gates passed in 414-700 s. To repeat on a quiet farm.

**Run 4 (2026-12-09, seed 3):** main screen after 771 s, ACARS tuned itself to 131.550 AM, 18 blocks in ACARS.TXT and 18
daily-log lines (the WAV loops), **12 of 12 addresses decoded**, every screen walked, TUNE stepped, EXIT ends the app,
app faults 0, forced stops 0: **SMOKE PASS**.

**Random-RAM gate after merging main (2026-12-11, release 20261210-ce6b388 + ACARS.APP, ACARS.APP byte-identical to
run 4's):** `tools/gate_randomram.sh --inst 26 --seeds "1 2" --app ACARS` -> seed 1, seed 2 and all-0xFF PASS (main
screen 665 s on 0xFF, SYSMON and ACARS running, app faults 0, forced stops 0): **RANDOM-RAM GATE PASSED**.

## 9. Sizes

| | |
|---|---|
| ACARS.APP | 31.0 KB file (31,720 B); image 30,236 B + bss 36,292 B = 66,528 of 98,304 B (big-stack window), 355 relocations, stack 20 KB from the heap, no heap use; `acars.c` at -Os, the receiver's per-sample loops at -O2 (`AC_HOT`) |
| of which the receiver (`struct acars_rx`) | 11.0 KB bss (matched-filter ring 8 KB, characters + bit confidences 2.1 KB) |
| messages kept | 48 blocks (15.6 KB), 32 aircraft (1.5 KB); DETAIL lines 2.3 KB, ABOUT QR 1.1 KB |
| B-ICAT runtime | 88,676 of 89,088 B (412 free), +12 B for API 31; `bicat_ctl` +4 B (`app_caps` at +0x3fc) |
| ACARS.BIC (launcher icon) | 2.0 KB |
