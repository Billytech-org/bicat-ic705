# HOTSPOT.APP: M17 reflector listener (network terminal), v1.0

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Feature 5 of `docs/superpowers/specs/2026-12-24-eight-features-design.md`, branch `work/hotspot` (2026-12-25).
Defaults taken as the design recommends: **M17 first (D9), listen first, the on-screen TALK button later (D10)**.

## 1. What v1 does

- Links to one M17 reflector module (host or IP, UDP port, module A-Z from `HOTSPOT.CFG` or the SETUP form) with an
  11-byte **LSTN** (listen-only client; `listen=0` sends CONN for a reflector that refuses LSTN).
- Plays every voice stream of that module on the speaker (`spk_write`, 8 kHz) with our own Codec 2 3200 decoder
  (`apps/common/own_c2dec.h`).
- Shows the caller (the LSF source, or the originator from Extended Callsign Data), the destination / module, the
  talk timer, an RX / IDLE box, the link state and the last 6 heard (full view).
- Keeps the link: answers each PING with a PONG, sends its own PONG after 10 s without one, treats 30 s without
  anything as a lost link and reconnects on a new socket; sends DISC on exit and resends it until the 4-byte DISC
  acknowledgement comes (at most 3, or one DISC without waiting when the runtime is ending the app).
- Logs every stream (`M17 N0TEST -> M17-TST C 15.4 s, lost 2`) and every link change to B-ICAT's daily log.

**No RF at all.** HOTSPOT never calls `tx_begin`, never opens the mic, and never sends voice to the reflector. The
build fails if a transmit call appears in its sources (`build.sh`). The radio's PTT still keys the radio (it is
Icom's): the first-start notice and the bottom line say "do not press PTT"; while the radio transmits, the bottom
line turns red and the event is logged.

Not played (shown, logged): encrypted streams (scrambler / AES), voice+data streams (Codec 2 1600: our decoder has
3200 and 1300 only), data streams. Packet mode (`M17P`) is ignored.

## 2. Sources (clean room)

- M17 Protocol Specification **Part II - Internet Interface (Draft)**, M17 Project, `github.com/M17-Project/M17_inet`,
  file `M17 Internet Interface.md` at commit `133299a` (2026-10-14). The repository is GPL-2.0; it is a prose
  specification: we implement from it and copy no text into code.
- M17 Protocol Specification **Part I - Air Interface 2.2.0** (`github.com/M17-Project/M17_spec`, `M17_spec.tex`,
  2026-12-09; GFDL): LSD, CRC, TYPE, META, address encoding. Its appendix has example C code for the address encoder;
  ours (`m17ip.h`) is written from the rules, not from that listing.
- `spec.m17.dev` did not resolve on 2026-12-25 and the readthedocs IP page is gone (404); the repositories above are
  the published sources.
- No reflector or client code was read (mrefd, urfd, ShackBox, Open705, sq6emm/open705, any client). On 2026-12-25
  the coordinator relayed that the owner now allows reading ShackBox and Open705 (MIT). This lane did not need to and
  did not: everything came from the specification text.

## 3. Files

| File | What |
|---|---|
| `apps/common/m17ip.h` | CRC, addresses, control packets, stream packet, the link state machine |
| `apps/common/m17rx.h` | stream reassembly, jitter buffer, concealment, stream end |
| `apps/hotspot/hs_core.h` | the engine behind a platform table (the app and the host harness run the same code) |
| `apps/hotspot/hotspot.c` | the app: screen, SETUP form, HOTSPOT.CFG, B-ICAT's UDP socket and speaker |
| `apps/hotspot/test/t_m17ip.c` | unit tests (140 checks) |
| `apps/hotspot/test/hshost.c`, `run_tests.py` | the engine on the host against the fake reflector |
| `apps/hotspot/test/c2tool.c`, `mkspeech.py`, `data/n0test.*` | the N0TEST test stream (Piper speech, own Codec 2) |
| `tools/m17_fakerefl.py` | fake reflector (own, from the spec) with fault injection |
| `art/gen_icon_hotspot.py`, `art/masters/icon_hotspot.png`, `art/radio/HOTSPOT.BIC` | launcher icon |

## 4. Protocol details as implemented

| Packet | Bytes | Direction | Handling |
|---|---|---|---|
| `LSTN` / `CONN` | 4 magic + 6 call + 1 module = 11 | client -> reflector | sent at start, then every 2 s while unanswered (5 tries), then a backoff of 10, 20, 40, 60, 60 ... s |
| `ACKN` | 4 | reflector -> client | linked (the 37-byte form is reflector-to-reflector: ignored) |
| `NACK` | 4 | reflector -> client | REFUSED; no automatic retry (RECONNECT button) |
| `PING` | 4 + 6 (reflector designation) | reflector -> client, every 3 s | answered with `PONG`; the designation names the reflector on screen. A PING while connecting counts as the link (lost ACKN) |
| `PONG` | 4 + 6 (our call) | client -> reflector | per PING, and on our own timer after 10 s |
| `DISC` | 10 | either way | from the reflector: wait 30 s (maintenance), reconnect |
| `DISC` | 4 | reflector -> client | acknowledges our DISC |
| `M17 ` stream | 4 + SID 2 + LSD 28 + FN 2 + payload 16 + CRC 2 = 54 | reflector -> client | CRC over bytes 0..51; one stream at a time (another SID is ignored until the current one has been silent 1.5 s) |

Address coding: base 40, first character in the least significant digit, 6 bytes big endian; `@ALL` = BROADCAST,
`#xxx` hash addresses; reserved and application addresses show as `?`. HOTSPOT refuses to link with an empty call,
N0CALL, or a text that is not a call (no digit or no letter) (`m17_call_ok`).

The runtime's UDP socket (API 34) already drops every datagram from any other address or port, so a spoofed stream
from another port never reaches the app (tested with the fake reflector's `--spoof`).

## 5. Jitter buffer and play-out

- 64 slots by frame number (15 bits, wraps). Play-out starts when `jitter=` ms of frames are buffered (default 480 ms
  = 12 frames) or the last frame has arrived.
- The speaker is kept only 120 ms ahead (3 frames); the jitter buffer does the work, so a burst cannot overfill
  B-ICAT's 0.5 s speaker buffer.
- A frame more than 63 ahead of the player moves it forward; frames already buffered that it passes are counted as skipped and shown as lost with the missing ones.
- A missing frame with newer ones behind it is lost: the previous frame is played once at half level, then silence.
  A frame that arrives after its turn is dropped (counted late), never played out of order.
- Underrun (nothing buffered): play-out waits for the buffer to fill again. No packet for 1.5 s: the stream ends
  (its last-frame packet was lost); the same SID within 10 s resumes it as one stream (a network stall), and the
  heard line is written only once it can no longer resume. - A new stream resets the Codec 2 decoder, so the first frames decode like a fresh decoder (host test: the clean
  run's 123,200 samples equal `c2tool dec` sample for sample).

## 6. TALK (designed, not built: needs runtime release RB)

The design's D10: an on-screen **TALK** button (hold to talk), the radio never on RF.

1. **Mic in receive (runtime RB).** `audio_set_stream(BICAT_STREAM_MIC_DIRECT | BICAT_MICF_LISTEN)` makes B-ICAT's
   hook answer "voice screen" to Icom's audio routing, so ring B carries the hand mic without keying
   (MIC_PATH.md 7.1). Only after MICPROBE stage 2/3 passes on the radio. Without RB, HOTSPOT stays listen-only.
2. **Link as a client.** TALK needs `CONN` instead of `LSTN` (a listen-only client may not send). The setting
   `listen=` becomes "Connect as: Client (talk allowed)" vs "Listen only"; v1's `listen=0` already sends CONN.
3. **Encoder.** `own_c2enc.h` (3200): 160 samples -> 8 bytes; two per 40 ms stream frame.
4. **Stream out.** A new random SID per over; LSD: DST = `<reflector> <module>` padded as the spec's legacy form
   (`M17-XXX C`; a legacy reflector forwards only that), SRC = our call, TYPE = stream, voice (3200), no encryption,
   CAN 0, META empty; FN from 0, bit 15 on the last frame; CRC over the 52 bytes (the builder exists:
   `m17_stream_build`, host-tested). One packet every 40 ms from the app task, paced by the mic ring.
5. **Rules.** Not while a stream is being received (half duplex: TALK greyed while RX); a 3-minute limit as a
   hotspot; release = last frame + a fresh SID next time. PTT is never used: the PTT keys the radio, the screen
   says so, and a PTT while TALK is held ends the over.
6. **Checks.** The fake reflector already logs a client stream (`client_stream`, with its CRC): the host test turns
   from "never sends" to "sends a decodable stream only while TALK is held". The emulator cannot give the mic in
   receive: a WAV stands in for ring B. On the radio: an RF power meter or a second receiver confirms no emission
   while talking (design section 7).

Estimated cost: encoder 4-6 KB of code (c2enc is ~8 KB in FREEDV2 with its tables shared with the decoder), 2 KB of
state, a TALK button; the window has 62.9 KB free.

## 7. Size

Image 21,924 B + bss 13,460 B = **35,384 of 98,304 B** (big stack 20 KB for the full view, SETUP and ABOUT; no
t2exec needed). `.APP` file 23,440 B. The design estimated 35-40 KB for listen + talk; listen alone is 35.4 KB
because the decoder's FFT state (6.3 KB) and the 64-slot jitter buffer (1 KB) are in bss.

## 8. Tests

- `apps/hotspot/test/run_tests.py` (`--quick` skips the two 45 s runs): t_m17ip with ASan / UBSan, then clean,
  faults (5 % loss, 0-150 ms jitter, 3 % duplicates, spoofed port), nack, retry, conn, call, lost, refldisc. Every
  run checks that HOTSPOT sent no stream packet.
- `tests/cfgschema`: HOTSPOT.CFG drift test (CK[] order, buffers, defaults, cfg_clamp, SETUP form, option lists).
- Emulator: section 9.

## 9. Emulator check

2026-12-25, emu1 (owner hotspot), the **gated PRJ-20261224c E140 image** (rebuilt from the site's patch JSON with
`icom_patch.py`: MD5 e3f509e08dde..., the release's random-RAM gate output), RAM filled at reset with random seed 2512
(QEMU generic loader at 0x20000000, checked on the QEMU command line at each of the three boots). Card: the release's
apps, this branch's LAUNCH.APP, HOTSPOT.APP and HOTSPOT.BIC, `HOTSPOT.CFG` host=127.0.0.1 port=17017 module=C. Network:
`tools/emu_netsim.py` (WLAN stand-in) to `tools/m17_fakerefl.py` on the host. Screens and logs:
`<work>/publish/reports/hotspot/` (outside the repo).

| Check | Result |
|---|---|
| First start | the notice (never RF, do not press PTT) until touched; linked meanwhile (01) |
| Link | LSTN N0TEST module C, ACKN, 79 PONGs answered over the run; the reflector's name from its PING in the title (02) |
| Receive (paced run, `--pace 10 --frames 125`) | RX box, caller N0TEST, `-> M17-TST C` (03); the speaker slot of DR_AF matches the reference decode (`c2tool dec`) in every 0.5 s window, correlation 0.998-1.000, in order, the whole 5 s stream (`dr_af_paced.wav`) |
| Heard list, full view, SETUP | 04-07; the second stream arrived while SETUP was open (the form keeps polling) |
| Overload counted | stream 2 ran faster than the guest: "lost 5" shown (skipped frames are counted since 188f940) |
| EXIT | DISC sent, acknowledged: daily log `link closed (DISC acknowledged)`, reflector `disc` event (08) |
| Listen only | the reflector logged no stream packet from HOTSPOT (`client_stream` 0) |
| Daily log | `v1.0 LSTN 127.0.0.1:17017 module C`, `link LINKED`, `M17 N0TEST -> M17-TST C 5.0 s`, `link closed (DISC acknowledged)` |

Found on the emulator and fixed (each with a host test): a stalled stream split into pieces (9e042c6), the talk timer
on the guest clock (9e042c6), overflowed frames not counted (188f940), a stream cut by EXIT not logged (this commit).
The emulated guest runs 0.04-0.2x of the wall clock with 4 instances on the farm, so a real-time reflector overflows
it (run 2, `run2_unpaced/`: pieces of the speech in order, the rest skipped); `--pace` matches the stream to the guest.
The final HOTSPOT.APP differs from the emulator-run build only by the exit-logging line in `hs_stop`.

## 10. Owner decisions

- **Default reflector: none.** `host=` is empty on a new card; HOTSPOT shows "no reflector: set host in SETUP". We do
  not ship a public reflector's address (a list file is deferred in the design). Module default `A`.
- **LSTN by default** (listen-only tells the reflector HOTSPOT never talks); `listen=0` is there for a reflector
  that refuses LSTN.
- **Mute default 2 (while playing)**, as Icom's voice player.
- **Not ticked by default on the site** (it needs the reflector's address); catalogue group "voice".
- Radio checks before a release: a real reflector over a phone hotspot (WLAN jitter, NAT keep-alive with PONG every
  10 s), and that B-ICAT's UDP bind to port 0 works on the real NWP (RUNTIME_RA.md 3).
