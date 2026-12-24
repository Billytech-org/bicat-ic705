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

Not in v1 (as designed): the answering mailbox (v2, `pmstx=1` behind `tx=1`), Winlink over packet (v2), ARDOP (v3),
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
