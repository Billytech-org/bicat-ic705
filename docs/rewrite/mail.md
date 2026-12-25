# MAIL.APP: packet BBS mailbox and Winlink over telnet (v1, 2026-12-24)

Design: `docs/superpowers/specs/2026-12-24-eight-features-design.md`, features 3 and 7 (owner decisions D4, D5, D13,
D14, D17 at their recommended defaults). Branch `work/f8-mail`. Own code, LicenseRef-BICAT-Proprietary (-PRJ line).

## Before anyone announces Winlink support

**Ask the Winlink Development Team first** (D13). Their developer page (winlink.org, "For Developers", read
2026-12-24) says: products that interface with the Winlink system must observe their minimum requirements, and
third-party products go through the developer contact address given on that page. Ask:

1. may a new client (B-ICAT MAIL) log in to the CMS, and under which SID name (`B2F_SID` in `apps/common/b2f.h`,
   now `[BICAT-1.0-B2FHM$]`);
2. the description of the secure-login answer (`;PQ` / `;PR`). It is not in any published Winlink document
   (Open B2F 2018 lists the comments only; the Data Flow document says the client "hashes the challenge number with
   the user's password"; the 2015-2016 notices describe keyboard mode's 3-character scheme, not B2F's). The only
   descriptions are client programs' source, which this clean-room line does not read. Until then MAIL has no
   answer: `b2f.h` takes it from a host hook, `mail.c` sets none, and MAIL refuses `*.winlink.org` hosts before
   connecting (nothing is sent);
3. confirm two details the published texts leave open: the `F> HH` proposal checksum (implemented as the FBB data
   checksum rule over the FC lines with their CR) and the CRC-16 of the compressed image (implemented as
   CRC-16/XMODEM; MAIL keeps a message whose CRC differs when its block checksum and length are right, and says so).

Nothing in the release notes, the site or the manual may call Winlink "supported" before those answers.

## What v1 does

| Part | File | Source |
|---|---|---|
| AX.25 frames + connected-mode link (modulo 8) | `apps/common/ax25.h` | AX.25 v2.2 (TAPR), SDL appendix C4 subset |
| which heard frames become mail | `apps/mail/mailrx.h` | own |
| mail store (log file A/B) | `apps/common/mailstore.h` | own |
| B2F client session | `apps/common/b2f.h` | Open B2F, WDT data flow, F6FBB pages, AirMail telnet note |
| LZHUF | `apps/common/lzhuf.h` | published algorithm; bit-exact against an -lh1- decoder (black box) |
| MD5 | `apps/common/md5.h` | RFC 1321 (for the secure login, once described) |
| telnet session driver | `apps/mail/mailwl.h` | own |
| the app | `apps/mail/mail.c` | own |

Receive: BillyBEAST's `afsk1200.h` and `aprs_tx.h` are included from `apps/beast/`. One change to `afsk1200.h`:
the shortest frame passed on became the macro `BM_MINFRAME` (default 18 as before, BEAST.APP rebuilt byte for byte
identical); MAIL sets 17, because SABM, UA and RR without digipeaters are 15 bytes + FCS and were dropped.

Not in v1 (as designed): the answering mailbox (v2, `pmstx=1` behind `tx=1`: **done in 1.1**, below), Winlink over packet (v2), ARDOP (v3),
VARA (excluded). Also not done: resuming a cut download from the server (MAIL always answers `+` from offset 0;
sending a resumed message when the server asks `!offset` works), SREJ, XID, modulo 128 (SABME gets DM).

Deviation from the design: no `MAIL\IN`, `MAIL\OUT`, `MAIL\SENT` folders. The runtime lets an app open only its
Apps folder and one level of `LOGS\`, and has no delete or rename (`s_f_open`, `s_remove` NOSYS), so the store is an
append-only log `LOGS\MAILA.DAT` / `MAILB.DAT` (mailstore.h explains the records). Folders need a runtime release.

## Tests

`sh apps/mail/test/run.sh` (host): t_md5 (RFC 1321 suite), t_lzhuf (round trips, the container, the black-box -lh1-
check with `LHASA=`), t_ax25 (frame bytes, single transitions, 300+ lossy two-link runs), t_mailstore (power-loss
cuts), t_b2f (scripted server), t_mailrx, pktwav (the N0 test channel decoded back), and seven Winlink sessions of
`host_wl` against `fake_cms.py` on 127.0.0.1 (plain, prompt without CR, ;PQ with a TEST-ONLY stand-in answer, ;PQ
with none, a wrong answer, a message too big, six messages in two blocks) plus a second session.

The secure-login tests use a stand-in answer in `t_b2f.c`, `host_wl.c` and `fake_cms.py`, marked TEST ONLY: it
proves the plumbing, not Winlink's construction.

## Emulator check (2026-12-24)

emu4, gated E140 firmware of PRJ-20261223c (MD5 350c1915..., random-RAM gate PASSED), RAM filled with random seed 5824
through QEMU's generic loader. The generated N0 channel (test/pktwav) decoded 5 of 5 frames, 4 stored as mail; read and
delete; a message written by CI-V typing; WINLINK SEND through `tools/emu_netsim.py` (the farm's WLAN stand-in) to
`test/fake_cms.py` on 127.0.0.1: 1 sent, 2 received; the store file on the card image; the launcher badge. Screens:
`<work>/publish/reports/f8-mail/` (outside the repo).

## Radio checks (docs/RADIO_TODO.md)

- receive on a busy 1200 Bd channel: mail for the owner's call lands in the inbox;
- connect out to a BBS (dummy load / low power first): T1 against the radio's TX turnaround;
- Winlink telnet: only after the WDT answers (above).

## v2 (MAIL 1.1, 2026-12-25, branch `work/f8v2`): the answering mailbox

| Part | File | Source |
|---|---|---|
| the mailbox (session, commands, privacy, limits, idle, log) | `apps/mail/pms.h` | own; the link is `ax25.h` in `AX25_ANSWER_ACCEPT` |
| the transmit path (gate probe, 20 s per transmission, 400 ms lead, HALT) | `apps/common/txguard.h` | own (docs/TX_GUARD.md) |

- **Answers** a SABM to `MYCALL-<pmsssid>` (MAIL.CFG `pmsssid=`, default 1) only while it is armed: `pmstx=1`, a call
  sign, FM-D, no LINK or Winlink session, and B-ICAT's gate open (`bicat_probe(BICAT_F_TX_MODES)` cur 0: tx=1, DATA MOD
  = WLAN, Icom's permit). Checked every 500 ms and before every answer. Disarmed, nothing is sent and the SABM is stored
  as a connect attempt (v1). A gate that closes between the connect and the answer drops the session silently.
- **Commands:** `L`, `R n`, `S [CALL]` (subject, text, `/EX` or Ctrl-Z), `K n`, `B`, `?`. A caller sees only their own
  mail: messages they left (inbox, From: their call) and messages the owner left for them (outbox, To: their call,
  no `@`; read = moved to SENT). Mail for another call is refused (no forwarding). 20 messages per caller, 2 KB each,
  3-minute idle limit, T1 x (2 x digis + 1). Every session in the daily log, never message text.
- **Memory:** the mailbox shares MAIL's one AX.25 link with LINK (roles; never both) and borrows the reader's buffer,
  so `struct db` grew by 4,412 B to 72,836 B (MEMORY_MOVES.md).
- **HALT:** while MAIL transmits, any touch or EXIT stops it (txguard poll) and turns the mailbox off. MONITOR's
  [PMS ON] / [PMS OFF] turns it on and off (and writes `pmstx=`).

Tests: `apps/mail/test/t_pms.c` (73 checks: a simulated peer over a simulated 1200 Bd channel; the exact UA bytes,
banner, S / L / R / K / B, privacy, delivery, limits, digipeater T1, 20 % loss, the peer gone, idle, disarmed silence,
a gate closing after the connect), `apps/common/test/t_txguard.c` (31 checks). Both run from `test/run.sh`.
Radio checks: docs/RADIO_TODO.md PM1-PM5 (dummy load first).

### Emulator check (2026-12-25, instance 2, owner f8v2)

Gated PRJ-20261224c E140 firmware (705EBICT.dat MD5 e3f509e0...), RAM filled with random seed 2513, FM-D 145.050,
DATA MOD = WLAN (`emu_txsetup.py tx`), MAIL.CFG `pmstx=1 pmsssid=1 paclen=256 t1=30`. Screens and records:
`<work>/publish/reports/f8v2/` (outside the repo).

- **The first boot (seed 2512) found a bug:** MAIL stopped with a data abort at address 0x64. The mailbox had no link
  yet but was disarmed through it (commit c01bb0a, t_pms `t_uninitialised`). Screen 00.
- **A whole session, N0 calls only.** `test/pmswav.c gen` is N0ABC-3's side: SABM, L, S + subject + text /EX, L, B, RR,
  UA. MAIL answered all of it:
  - UA, then the banner as I0,0;
  - "Subject:", "Enter the text", "Message stored as 1" with the prompt;
  - the list with the new message;
  - "73 de N0TEST", then DISC P, answered by UA F.
  - The daily log has 9 transmissions (each "TX off" without a gate) and "PMS N0ABC-3 connected / L / stored 1 / L / B /
    disconnected: bye, 4 commands".
  - The DR_AF recording decoded 8 of the 9 back (`pms_tx_decoded.txt`; the answer to the first L was missed by the
    decoder, the log has it).
  - INBOX shows the message from N0ABC-3, BELL 1 (screens 01-04).
- **Gate closed:** DATA MOD set to USB (gate 4), the SABM played again. The recording had 0 frames, there was no TX line,
  MONITOR said `TX off: DATA MOD is not WLAN`, and the SABM was kept as a connect attempt (BELL 2; screen 05).
- **The same run, DTMF 1.1:** emu_netsim and `apps/dtmf/test/fake_broker.py` on 127.0.0.1:18883. `*1234 20 #` and
  `*1234 21 #` gave "MQTT sent" twice. The broker got CONNECT (user radio, the DTMF.KEY line-2 password, keep alive 60,
  clean), PUBLISH `home/porch/set` OFF, then ON with retain, PINGREQ, DISCONNECT and a close: 0 errors, 0 warnings
  against MQTT 3.1.1. `*9999 20 #` was "refused: PIN" with no connection (screen 06, `dtmf_broker_log.jsonl`).
- **Transmit guard apps:** docs/TX_GUARD.md 6.2.
