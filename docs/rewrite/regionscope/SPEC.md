# Region band plans (J140) and scope auto-level: clean-room spec

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Owner request 2026-12-11: "We want the region unlock and the autolevel ... clean room, get it working."

**Where the ideas come from.** A third-party project (Dfinitski, IC-705-Main-CPU-Firmware, no licence, built on
BI1BIF 1.8.1) describes both features in its docs. The lead (session a4a45e82) read only its **documents** (README,
firmware/README, src/README, docs/*.md), never its sources, and wrote this spec in our own words: goals, behaviour and
**facts to verify** in our own disassembly of Icom's **stock** 1.40 images. Their addresses are against a BI1BIF
1.8.1-based image, so every one may be off and must be found again in ours. **Build side: never open that repository
(github.com/Dfinitski/...), any BI1BIF tree or any bring-your-own-firmware tree.** Design the code yourself; nothing
below is their code, and the auto-level algorithm is deliberately left to you (their constants are not given).

Keep `docs/rewrite/regionscope/CLEANROOM_LOG.md` (what you read and ran, as in `docs/rewrite/bootkey/CLEANROOM_LOG.md`).

## A. Region band plans for the Japanese radio (J140)

### Goal
A J140 (Japanese) IC-705 running B-ICAT can use the band plan of another version: **USA** (region 1 style, amateur
bands only) or **Europe** (region 2 style), including the automatic repeater offset of that region. Default stays
**Japan** (no change for anyone who does not ask). Transmit stays limited to the amateur band lists Icom itself ships
for those versions; **no "extended / out-of-band" transmit**. The USA plan must not include 68-74.8 MHz (not an
amateur band there; Icom's E list for the region may contain it, check).

### User interface (our design; adjust if the code demands)
- `BICAT.CFG` key `region=` with `jp` (default), `us`, `eu`. AUTOSET gets a row ("Band plan"). Applied at boot; a
  change needs a power cycle (say so in the UI and the manual).
- Version screen or B-ICAT status shows the active plan so the owner can see it took.
- E140: the same key may optionally override the factory option bits (if trivial and safe); otherwise E140 ignores it
  and the doc says so.

### Facts to verify (reported, not yet ours)
1. J140 has a "which region am I" function that is hard-wired to return 0; E140's version of it reads option bits
   (bits 1..4 of a byte loaded from the radio's EEPROM-backed settings) through a small map table to a region number.
   Reported addresses (third-party image, J/E): `0x200984a0` / `0x20098408`; settings byte `0x203804c2`; map
   `0x2030091c` = `00 01 02 02 03 04`.
2. Receive range tables are the same in J and E (regions 1..3: 0.03-200 MHz and 400-470 MHz).
3. Transmit range tables: a pointer per region. **In J140 the region 1..3 entries are empty**, so only changing the
   region number would block all transmit. E140 has the full lists. Reported J pointer table `0x20300844`, E
   `0x20300908`.
4. J140 has a band-edge list used only for region 0 (reported `0x203007ac`, 132 bytes) - a possible home for a copied
   E list, or put the list in B-ICAT's own space.
5. Auto repeater: a RAM table (4 bands x 3 entries x 10 bytes: direction 1 = minus / 2 = plus, u32 start, u32 end;
   reported RAM `0x203870c8`, EEPROM `0x370e0`). Factory tables differ per region (Japan: 439-440 MHz minus; others:
   51.62-54, 145.2-145.5 minus, 146.61-147.0 minus, 147.0-147.39 plus, 442-445 plus, 447-450 minus). A load-factory-
   table call at start (reported `0x2007b4d0`) picks the table; a branch applies the shift only with an option flag
   (reported `0x2000aa54`); per-band default offsets are region-dependent (reported `0x20300aec`), and the Japanese
   radio keeps 0 for 2 m, so the 2 m shift did not engage until that default was fixed.
6. The EEPROM must **not** be written by us for this feature (load the region table into RAM at each start).

### Acceptance
- Emulator (J140 farm instance): with `region=us` the band list, transmit edges (CI-V or menu; TX into the emulator's
  dummy), receive ranges and 2 m / 70 cm repeater shift match an E140 instance set to the same region; `region=jp`
  is byte-for-byte today's behaviour. Random-RAM gate (`tools/gate_randomram.sh ... --mainwait 2400`) passes for J140,
  and E140 is unchanged (same output md5 when the feature is not applicable).
- Manual section + screenshot (N0CALL), SIZE_AND_STORAGE, MEMORY_MOVES rows for anything placed.

## B. Spectrum scope auto-level

### Goal
An option that keeps the scope's **noise floor pinned near the bottom of the trace** whatever the band noise, so
the owner never rides the REF control. REF then sets **how high the noise sits** (or the headroom) instead of an
absolute offset. Smooth (no pumping on a strong carrier or FT8 burst), frozen while transmitting, instant reset on
band / span change. Off = Icom's stock behaviour exactly.

### UI
- `BICAT.CFG` `scopeal=1` (default **on**, owner asked for it), AUTOSET row "Scope auto level". Optionally a
  FUNCTION-menu toggle if cheap.
- The REF readout should make sense in auto mode (reported: they relabelled it as +0.0 ... +40.0 dB). Our choice.

### Facts to verify (reported, against a third-party image; ours: `docs/SCOPE_AND_OVERLAY.md` 3a)
1. Somewhere a small function turns the raw sweep (reported 238 words of 9-bit values at `0x20498F04`) into the
   display heights (475 bytes, 0..160, reported at `0x204992BC`) by adding an offset derived from REF
   (stock: `REF/5 - 80`). Reported converter addresses J `0x201202D0` / E `0x201203B4`, 188 bytes, one caller.
   Our own notes already have the sweep pipeline `FUN_200ea874`, raw points at `0x203e1bb8`, counter `0x203ff000`:
   reconcile the two.
2. REF is a u16 in the big state block (reported `0x203e1b30 + 134`), `raw = 200 + 10 * dB` (-20..+20 dB -> 0..400).
3. REF text formatter (reported J `0x200918E0` / E `0x20091848`).
4. Transmit flag: `0x203806f4` bit 7 (we already use `& 0xa0` in `radio_state()`).

### Design latitude
Our own estimator (a low percentile / histogram floor, min-of-averages, whatever measures best on recorded or
synthetic sweeps), our own smoothing. Prefer a B-ICAT hook calling a runtime C function over hand-patched Icom code.
Runtime budget is tight (1,384 B free in 89,088 at 20261211a): measure, and log the bytes in SIZE_AND_STORAGE.
Host test with synthetic sweeps (noise floors from -10 to +25 dB, carriers, bursts, band change) proves the floor
lands where intended within N sweeps and does not pump. Emulator: poke sweeps (the DSP model sends none; see
SCOPE_AND_OVERLAY 3a) and check the drawn trace/screenshot. Both E140 and J140.
