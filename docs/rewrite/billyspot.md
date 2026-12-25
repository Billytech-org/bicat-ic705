# BILLYSPT.APP: BillySpot v1.0, a DMR / YSF / P25 / NXDN / M17 hotspot and bridge

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Branch `work/billyspot` (2026-12-25), from the design `docs/superpowers/specs/2026-12-25-billyspot-design.md` with the
owner's decisions of 2026-12-25 (below), on runtime RA (B-ICAT API 34), app only. Nothing pushed or deployed.

## 1. Owner decisions taken into the build (they override the design)

| # | Decision | How v1 does it |
|---|---|---|
| S1 | AMBE+2 modes relayed without decoding; local listening only through the bring-your-own module slot of work/ambe2 (`AMBE2RX.MOD`) | DMR bursts and YSF air frames are moved and re-framed (no AMBE+2 code in BillySpot; build.sh refuses `vox_ambe2*.h` and `VOXOWN.MOD`); `a2rx_abi.h` copied byte for byte from work/ambe2; with the module DMR / NXDN / YSF DN play on the 705, without it the caller and ID only. **NXDN:** the reflector form carries 49-bit parameters without vocoder FEC, so network -> RF needs a 49 -> 72 FEC encoder that neither BillySpot nor the module ABI has (refused with its reason); RF -> network uses the module's `fec72` when it is loaded |
| S7-S10 | Every RF limit a user setting with an off and choosable values | power cap, satellite guard + own refused ranges, CW ID interval and speed, attended / unattended with presence and inactivity times, time-out per over, hourly and in-a-row budgets, SelfOnly: all in BILLYSPT.CFG, SETUP and the wizard (help text with the default's reason) |
| new | RF side "705 only" / "Bridge to handheld" / Custom (handheld TX, handheld RX) | `rfside=0` (705 only) on every new card: no transmit path is reachable (the gate chain stops before B-ICAT's gate is even asked; no tune), nothing from RF forwarded |
| S18 | A note to the BrandMeister team | draft at `docs/outreach/brandmeister-billyspot-note.md`, not sent |
| S2-S6, S11-S17 | the design's recommendations | one app, `BILLYSPT.*` names, HOTSPOT kept, `--cap tune` (bridge only), TALK network-only and greyed until RB, D-STAR = Icom's gateway (steps shown), no host lists, passwords in BILLYSPT.KEY, own licence |

Deviations from the design, with the reason: **no VOXSPOT.MOD** (VOXIMBE.MOD already carries our own IMBE and Codec 2
decoders); **profiles are blocks of BILLYSPT.CFG** (one per mode, `mode=` picks) instead of BSPOTNET.CSV, so the
wizard twin covers every key (the CSV of extra profiles is a v1.1 item); **no DMR+ raw options string** (the wizard
refuses `=` in values): the options are built from the static talk groups and the start reflector; **the RF POWER byte
is not located yet**, so with the cap on the user confirms the power on screen ([POWER OK]); **unattended** stays
refused until RB's heartbeat (radio check R8) as the design said.

## 2. What works, at which level

| Mode | Network link | Network -> RF (handheld TX) | RF -> network (handheld RX) | Hear on the 705 |
|---|---|---|---|---|
| DMR (BM, TGIF, FreeDMR, DMR+, XLX) | host-tested + emulator (login, ping, calls shown) | host-tested: bursts re-framed with our CC and LC, decoded back by FRANKEN's receiver bit for bit | host-tested: DMRD with our repeater ID, the handheld's IDs, TS2, one stream | AMBE2RX.MOD only |
| YSF | host-tested | host-tested (our FICH, DG-ID, BN/BT 0) | host-tested (whole air frames, end bit) | DN: AMBE2RX.MOD; VW: not decoded (FRANKEN has no VW layer yet) |
| P25 | host-tested | host-tested: 88-bit IMBE info re-coded (vox_imbe.h FEC), back unchanged; a lost record repeats the frame before | host-tested: nine records per LDU, IDs | VOXIMBE.MOD |
| NXDN | host-tested | **refused** (no 49 -> 72 FEC encoder: open decision) | with AMBE2RX.MOD's fec72 only (host-tested with a stand-in) | AMBE2RX.MOD (49-bit form decodes directly) |
| M17 | host-tested (CONN; LSTN with listen=1) | host-tested: stream relayed with our CAN; holes filled with Codec 2 silence | host-tested: stream with the handheld's LSF, CRC good | VOXIMBE.MOD |
| D-STAR | Icom's own DV gateway | Icom | Icom | Icom |

"Host-tested" = the engine against our own fake server over real UDP sockets (run_tests.py). Nothing has been on a
real network or a real radio yet: the wire formats marked unconfirmed in `docs/research/billyspot_protocols.md` (YSF
byte 34, the P25 record lengths, the NXDN layouts, DMRD 55) wait for the radio-day captures (RADIO_TODO B2).

## 3. Files

| File | What |
|---|---|
| `apps/common/spot_net.h` | the call unit, the protocol-neutral client link (connect, keep-alive, lost, back-off, password refusals) |
| `apps/common/net_hbp.h`, `net_ysf.h`, `net_p25.h`, `net_nxdn.h`, `net_m17.h` | the gateways |
| `apps/common/spot_core.h` | the engine: floor, gate chain, limits, jitter pacer, underrun fill, CW ID, heard list, RF -> network from dv_rx |
| `apps/common/a2rx_abi.h` | the bring-your-own module ABI (work/ambe2's, identical) |
| `apps/billyspot/billyspot.c`, `build.sh` | the app |
| `apps/billyspot/test/t_net.c`, `t_spot.c`, `bshost.c`, `run_tests.py` | host tests |
| `tools/bspot_fake.py` | fake Homebrew master, YSF / P25 / NXDN reflectors (every field checked, faults) |
| `docs/research/billyspot_protocols.md` | the protocol notes with a confidence mark per field |
| `docs/outreach/brandmeister-billyspot-note.md` | the draft note |

## 4. Settings (BILLYSPT.CFG; tools/cfgschema.py has the help texts)

RF side and limits (the owner's defaults):

| Key | Choices | Default |
|---|---|---|
| `rfside` | 0 705 only, 1 Bridge to handheld, 2 Custom | **0 (705 only)** |
| `hhtx` / `hhrx` | Custom: handheld TX (net -> RF) / handheld RX (RF -> net) | 0 / 0 |
| `rftx_on` | RF transmit armed (class auto; also needs BICAT.CFG tx=1) | **0** |
| `rfshow` | show RF calls heard when not forwarded | 1 |
| `rfmhz`, `txtrim` | hotspot frequency (MHz), TX trim (Hz, -3000..3000) | empty (never keys), 0 |
| `pwrcap` | Off, 5, 10, 25, 50, 100 % | **10** |
| `satguard`, `noband` | refuse 145.8-146.0 / 435-438 MHz; up to 4 own ranges | **on**, none |
| `cwid`, `cwidwpm` | Off, every 5 / 10 / 15 min; 15 / 20 / 25 wpm | **10 min**, 20 wpm |
| `attend`, `presmin`, `idlemin` | Attended / Unattended; presence 5-30 min; inactivity 15-240 min | **attended**, 15, 60 |
| `tot` | 30, 60, 90, 120, 180, 300, 600 s (kept under txmax) | **180** |
| `callsph`, `netrun` | No limit / 30 / 60 / 120 an hour; No limit / 5 / 10 / 20 in a row | 60, 10 |
| `selfonly`, `allow` | only my IDs to the network; up to 8 more IDs | on, none |
| `txhang`, `rfhang`, `nethang` | ms / s / s | 1000, 10, 3 |

Profiles (one block per mode): DMR `dmr_net` (BM / TGIF / FDMR / DMRPLUS / XLX / HBP), `dmr_host`, `dmr_port`
(62031), `dmr_key` (the password line), `dmr_tg`, `dmr_cc` (1), `dmr_slot` (2), `dmr_ts1` / `dmr_ts2` (statics),
`dmr_ref` (DMR+ 4000), `dmr_bs` (base-station framing, off until R3), `dmr_loc`; YSF `ysf_host`, `ysf_port` (42000),
`ysf_dgid` (0); P25 `p25_host`, `p25_port` (41000), `p25_tg`, `p25_nac` (293); NXDN `nxdn_host`, `nxdn_port`
(41400), `nxdn_tg`, `nxdn_ran` (1); M17 `m17_host`, `m17_port` (17000), `m17_mod` (A), `m17_can` (0), `m17_listen`
(0). Station: `call` (= mycall), `dmrid`, `essid`, `nxdnid`, `p25id`. Network: `mode`, `autolink`, `netjit` (360).
Audio: `hear` (1), `mute` (2). BILLYSPT.KEY: `bm`, `tgif`, `fdmr`, `dmrplus`, `xlx`, `hbp` (secret).

## 5. The gate chain (every key-up, NET>RF and CW ID; first closed gate shown and logged)

705 only / handheld TX off -> rftx_on -> call -> the mode's ID -> hotspot frequency set -> not in a refused segment ->
radio on the frequency in FM-D -> power cap (reading or the operator's confirmation) -> attended presence / unattended
heartbeat + inactivity -> hourly budget -> run limit -> PTT or another transmitter -> the floor -> B-ICAT's own gate
(txguard.h `gate`: tx=1, FM-D, DATA MOD = WLAN, Icom's permit) -> `tg_begin`. Encrypted calls and NXDN network -> RF
are refused per call. While keyed: the time-out cuts the over with the release; txguard's 400 ms lead; HALT by a
touch on the state box, EXIT or PTT.

## 6. Tests

`python3 apps/billyspot/test/run_tests.py` (about 1 minute; `--quick` = units only):

| Part | Checks |
|---|---|
| t_net (ASan / UBSan) | 355: every packet of the five gateways against the protocol page (RPTC widths, SHA-256 key, DMRD flags, YSFD byte 34, P25 records and a lost one, NXDN poll / data, M17 CONN / LSTN), state machines, keep-alive, lost link, back-off 10/20/40/60 s, password refusals (a minute apart, REFUSED after three) |
| t_spot (ASan / UBSan) | 353: the four RF-side combinations (705 only asks not even B-ICAT's gate), every gate alone, the power cap at each choice and with the operator's confirmation, attended presence at each choice (a handheld kerchunk and a touch resume), unattended time-out at each choice (a touch does not count), budgets, time-out at 30 / 60 / 180 s with the release twice, CW ID off / 5 / 10 / 15 min and its speed, jitter buffer and no gap on the air, underrun (AMBE+2: three repeats then a terminator; M17: silence), relay per mode decoded back by FRANKEN's receiver, RF -> network per mode through dv_rx, SelfOnly, RF priority, NXDN refusals, encrypted calls, HALT, EXIT |
| sessions (bshost + fake servers, real UDP, real time) | 43: login with every field checked by the master, the transmitted AMBE+2 / IMBE bits equal to the network's, RF -> master, the parrot round trip, 5 % loss + 0-150 ms jitter + duplicates + a spoofed port, a wrong password, NAK and MSTCL from the master, a lost link (clock x4), retries, the FreeDMR options packet, the four RF-side combinations and tx=0 / rftx_on=0 through the socket, YSF / P25 / NXDN / M17 links and relays, a reflector restart |
| tests/cfgschema | test_billyspot_drift (BS_CK order, kinds, defaults, ranges, SETUP form, limit defaults, key names), secret keys, profiles (worst case, twin) |

## 7. Size

Image 68,060 + bss 25,116 = **93,176 of 98,304 B** (5,128 B left), big stack 20 KB; FRANKEN's receiver (41,832 B)
in the app heap (icap_heap) only when the RF side is used; SETUP's form (4.7 KB) after it while open. `.APP` 72,624 B.
TALK (v2) will need code moved out of the window (docs/SIZE_AND_STORAGE.md).

## 8. Emulator

2026-12-25, farm instance 2 (owner bspot), the **gated PRJ-20261224c E140 flash `rel-e3f509e08d.bin`**, RAM filled
at reset with random seed 2526 (QEMU generic loader at 0x20000000, every boot), N0TEST only. Card: the hotspot lane's
release card plus this branch's LAUNCH.APP, BILLYSPT.APP / .BIC, BILLYSPT.CFG (DMR, BM, 127.0.0.1:62131, TG 3100) and
BILLYSPT.KEY (`bm=` test password). Network: `tools/emu_netsim.py` (WLAN stand-in) to `tools/bspot_fake.py hbp`
on the host. TX runs: `emu_txsetup.py tx 2 --fmd` (FM-D, DATA MOD = WLAN, minimum power; gate read back 0). Screens,
the master's event logs, the DR_AF recording and its decode: `<work>/publish/reports/billyspot/` (outside
the repo).

| Check | Result |
|---|---|
| 705 only (boot 1, `rfside=0`) | linked (RPTL, SHA-256 key accepted, RPTC with every field checked, no "bad" event); network calls shown in the heard list with `not sent: 705 only`; `keyups 0`; the log never says TX on (01-04) |
| First-start notice | shown until touched; text fits the panel after a fix (10) |
| Bridge (boot 2, `rfside=1 rftx_on=1 rfmhz=446.550`) | BillySpot tuned the radio to 446.550 FM-D (tune capability); the RPTC position came from the emulated GPS (51.477, -0.001) |
| Power cap with no power reading | the first call refused: `NO TX: RF POWER unknown: confirm the power cap`, logged; [POWER OK] logged `power cap confirmed by the operator` (11, 12) |
| Network -> RF | the next calls transmitted (`TX on`, NET>RF red, keyups 1), the CW ID at the end (`CW ID sent`), `TX off` (13, 14). **The recorded TX audio (DR_AF L), decoded with FRANKEN's receiver (`bshost decode`): 60 DMR voice bursts, 59 bit-identical to the network's.** Segments repeat in the recording: the farm guest's audio clock and its tick clock differ, so TDMA timing is a radio test (design 10.3) |
| RF -> network (boot 3) | a DMR handheld call (dv_tx test call, `bshost rfwav`) played into the receive audio: the master logged 2 voice LC headers, all 30 voice bursts and the terminator from 3123456 to TG 3100, TS2, one stream, sequence checked, no bad field; the panel showed RF>NET (20, 21) |
| SETUP, EXIT | SETUP opens with the relay running (22); EXIT sent RPTCL (the master logged it) |

Found on the emulator and fixed (each a commit): a missing voice module retried per voice frame (the UI starved and
lost taps); FRANKEN's receiver asked from B-ICAT's small heap (refused: now the app heap); HANDHELD closed on the
touch-up of the tap that opened it; SETUP labels overlapping their values; the notice text too long for the panel.
Re-run after a session restart (boot 6, the same flash, seed and card, 705 only): the radio stayed on 14.100 USB
(no tune in 705 only), three network calls logged `not sent: 705 only: handheld TX is off`, no `TX on`; the missing
module said once per link; HANDHELD opens and stays (30-31); SETUP labels fit (32-33). Scrolling the long SETUP form
by taps on the farm is erratic (taps lost or doubled), so the RF-side and limits pages were not captured there.

## 9. Open decisions for the owner

1. **NXDN network -> RF** needs a FEC-only AMBE+2 frame encoder (49 -> 72 bits, no speech code): allow one (in
   BillySpot or as a second entry of the module ABI), or leave NXDN network -> RF out.
2. **Provenance of the P25 record layout and the NXDN 33-byte form** (the owner's TH-D74 notes say they were read from
   MMDVMHost's source in that GPL project): accept them as facts, or require our own capture first (RADIO_TODO B2).
3. **Unattended before RB:** v1 refuses it without the heartbeat (the design's rule). Allow it earlier with the
   confirm screen, or keep the refusal.
4. **The power cap without a power reading:** v1 asks the operator to confirm on screen; alternatively refuse to key
   until the RF POWER byte is found (R6).
5. **Restoring the mode at EXIT:** B-ICAT's tune can set FM-D / AM / keep only; BillySpot puts the frequency back and
   leaves FM-D. A runtime change would restore the user's mode.
6. **D-STAR hand-off** to Icom's DV mode needs `bicat_frnk_dv` to accept BillySpot (a name check in the runtime):
   v1 shows the steps only.
