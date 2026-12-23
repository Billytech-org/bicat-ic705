# Region band plans (J140) and scope auto-level: findings and design

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Build-side document for `SPEC.md`. Every address was found in Icom's **stock** 1.40 main images by our own
disassembly (`CLEANROOM_LOG.md`). The addresses are listed for both variants (E = 705E140, J = 705J140). Icom's RAM
(`0x20380000` and up) is the same in both. Code: `bicat/runtime/region.c`, `region_tab.h`, `scopeal.c`, `scopeal.h`,
hook slots `0x44` / `0x48` in `hook.S`. Rows in `bicat/bind/fwaddr.py`: kind `reg` (regional, not ported by
fwport), plus `scope_conv` / `site_scope_conv`.

## Part A: band plans for the Japanese firmware

### A1. The region number

| | E140 | J140 |
|---|---|---|
| region function | `0x20098408`: index = bit1·8 + bit2·4 + bit3·2 + bit4 of option byte `0x203804c2`, through map `0x2030091c` = `00 01 02 02 03 04`, then 0 | `0x200984a0`: `mov r0,#0; bx lr` (always Japan) |
| "is region 0" helper | `0x2009843c` | `0x200984a8` |
| stored region | `0x203804c1` (written by the list builder) | same |

The callers pass the option word in r0 and also on the stack. In J they keep values in r1-r3 across the call
(Ghidra shows `extraout_r2` / `extraout_r3`). The replacement may therefore change only r0. Regions: 0 Japan,
1 USA, 2 and 3 Europe types, 4 other.

### A2. Option bytes (`0x203804c2..c4`, from the settings EEPROM)

The option word is read from settings EEPROM `0x3fc81` at start, can be overwritten from radio state `+0x27c` and
is written back if it differs (J `0x200990e4` → `0x20098424`, `0x200983c0`, `0x20098434`). B-ICAT never calls these
functions and never writes the option bytes. Meaning of the bits, as far as the list builders use them:

| Bits | Use |
|---|---|
| c2 bit 0 | 30-74.8 MHz receive |
| c2 bits 1..4 | region index (E only) |
| c3 bit 0 | TX variant: J `param_7 = (c3&1)+2`, E `param_7 = (c3&1) \| (c2>>7)<<1`. 3 = normal; lower = "expanded TX" (pairs widened) |
| c3 bit 1, bit 2 | 60 m outside region 1, 40 m widening (inverted) |
| c3 bit 6 | auto repeater on at all (`0x2000aa34`, `0x2000a8f4`) |
| c4 bit 6 | EU 70 MHz, UHF clamp (inverted) |

The farm's settings image has all option bytes at 0. Both farm variants are therefore region 0 and "expanded TX".

### A3. Lists and tables

| | E140 | J140 |
|---|---|---|
| list builder (RX, TX, intersect) | `0x20098c10` (`0x200984dc`, `0x20098714`, `0x20098aec`) | `0x20098b50` (`0x20098544`, `0x20098770`, `0x20098a2c`) |
| RX list / count | `0x203dabd8` / `0x203804c0` | same |
| TX list | `0x203dac4c` (pairs, `0xffffffff` end, 0x74 B = 14 pairs + end; no count) | same |
| RX table pointers (regions 0..4) | `0x203008f4` | `0x20300830` (lists equal E's) |
| TX table pointers | `0x20300908` | `0x20300844`: entries 1..4 point at **empty** lists |
| Japan band-edge list | `0x20300860` (has 144-146, 430-440) | `0x203007ac` (does not) |
| default duplex offsets, 3 × u32 per region | `0x20300c10` | `0x20300aec` (equal) |
| auto-repeater factory tables, 120 B | `0x202d7c2a` Japan, `0x202d7bb2` others | `0x202d7b4a`, `0x202d7ad2` (equal) |

E140 TX region 1 (USA, `0x203010b0`) contains **68-74.799999 MHz**. The E builder drops it unless `param_7 == 1`.
The J builder has no such drop, so our USA list leaves it out. The J TX builder also appends 2 pairs from RAM
`0x203e1db0` (zero on the farm). With c3 bit 0 clear it widens pairs to its "expanded" ranges.

### A4. Auto repeater and duplex offsets

- RAM table `0x203870c8`: 4 bands × 3 entries × 10 B (direction 1 = minus / 2 = plus, u32 start, u32 end). The
  EEPROM copy is at `0x370e0`.
- J functions: `0x2000a67c` read, `0x2000a68c` write, `0x2000a69c` load factory (by region), `0x2000a8f4` start-up
  check, `0x2000aa34` apply on tuning.
  - The start-up check `0x2000a8f4` reloads the factory table by region and **writes the EEPROM** in two cases: when
    c3 bit 6 is clear, and on a region-0 radio. So nothing B-ICAT puts in RAM survives a restart.
  - The apply function `0x2000aa34` needs c3 bit 6 and setting `0x20380026+0x52`.
- E load-factory: `0x2000a5a8`.
- The offset used for DUP comes from the VFO settings block `0x203ebae2`. It has four copies of {6 m, 2 m, 70 cm} at
  `+0xe8`, `+0xf4`, `+0x1e7`, `+0x1f3`. They are filled from the per-region table only by reset and
  memory-scratch code (J `0x200996f4`, `0x20099578`, `0x20102b30`, `0x20102bf8`, `0x2009c398`, `0x201043e4`).
- The block is EEPROM-backed: the triple 100000 / 0 / 5000000 is in the farm's settings image.
- Region rows: Japan 100 kHz / 0 / 5 MHz; USA 500 kHz / 600 kHz / 5 MHz; Europe 500 kHz / 600 kHz / 7.6 MHz;
  other 500 kHz / 600 kHz / 5 MHz.

### A5. Spec facts, checked

| Spec | Ours |
|---|---|
| 1 region function J `0x200984a0` / E `0x20098408`, byte `0x203804c2`, map `0x2030091c` | confirmed |
| 2 RX tables equal | confirmed (regions 0..4) |
| 3 J TX pointers `0x20300844` empty for 1..3 (E `0x20300908`) | confirmed; also empty for region 4 |
| 4 J band-edge list `0x203007ac` | confirmed (Japan only); not used by our design |
| 5 repeater RAM `0x203870c8`, EEPROM `0x370e0`, factory tables, "load factory at start `0x2007b4d0`", "branch `0x2000aa54`", offsets `0x20300aec` | RAM / EEPROM / tables / offsets confirmed. `0x2007b4d0` is a call to the EEPROM **read** `0x2000a67c` inside `0x2007b200`; the factory load is `0x2000a69c`, called from the start-up check `0x2000a8f4`. `0x2000aa54` lies inside the apply function `0x2000aa34` (the c3 bit 6 test) |
| 6 no EEPROM writes | design rule (A6) |

### A6. Design

- **Hook** (J only): Icom's region function's first word (`0xe3a00000`) becomes `b ENTRY+0x44`.
  - `bicat_region_hook` returns `ctl.region` (+0x402: 0 / 1 / 2). It returns 0 until ready and for any other value.
  - It keeps ip, the flags and the stack; r1-r3 are untouched.
  - `ramtest` checks it on dirty RAM: r0 = 0, registers and flags kept.
- **region.c**, B-ICAT task, every ~1 s; once per start, after BICAT.CFG was read (no card = Japan); not while
  transmitting:
  1. J TX table entries 1 and 2 (`0x20300848`, `0x2030084c`) are pointed at `region_tx_us` / `region_tx_eu`
     (`region_tab.h`). These equal E140's lists, except that the USA list has no 68-74.8 MHz. Writing the entries is
     harmless while the region is 0.
  2. `ctl.region` is set, then Icom's builder `0x20098b50` runs (RAM only).
  3. **Clip**: every pair of the built TX list is cut to the plan's pairs. A list that is not ascending, or has no
     terminator within 14 pairs, is refused: back to region 0, rebuild, `REGION_ST_REFUSED`.
     - Repeated every second, because Icom rebuilds the lists at times.
     - Nothing outside the plan can transmit, whatever the option bits (expanded TX) or the RAM pairs add.
  4. Repeater table: if RAM still holds J's Japan factory table, J's own other-region table is copied in.
  5. Duplex offsets: each VFO copy that still holds Japan's defaults gets the plan's row.
     - Icom saves this block in its EEPROM as it always does, so the values stay.
     - With `region=jp` again and **all four** copies exactly equal to a us / eu row, Japan's defaults are put back
       (`REGION_ST_JPBACK`). Otherwise a Japanese 439 MHz repeater would get 7.6 MHz after a trip with `eu`.
- **Never called**: reset `0x20079e1c`, `0x2002bb30`, `0x2002e4ac`, the option write-back `0x200990e4`, the
  repeater start-up check / write, the user band-edge rebuild J `0x20098cac`. The user band-edge list (display
  struct `+0x140`) stays as it is.
- **E140**: `region.c` is not linked and `region=` is not parsed, so the E140 runtime and image were unchanged at
  the A commit (runtime MD5 `72a85cd6`, output `.dat` `dc8a2acd` = release 20261211a). Slot `0x44` exists in E140
  since part B but is never branched to.
- ctl: `+0x402 region`, `+0x403 region_st` (bits 0-1 requested, bits 4-7 `REGION_ST_*`; these were `ui_rsv[2]`).
  STATUS shows "Band plan (region): Japan / USA / Europe" and a note when something is wrong.

### A7. Limits (documented in the manual)

- The plan is applied at start; a change needs a power cycle.
- Auto repeater needs option c3 bit 6. On the farm it is clear; the bit on real J radios is a radio-day check.
- Icom's **reset** (SET > Reset) while `region=us/eu` stores the plan's duplex defaults; B-ICAT puts Japan's back
  with `region=jp` (A6.5).
- The user band edges (Icom's band-edge beeps / edge list) are not changed.

### A8. Emulator acceptance (2026-12-11 / 12-13)

| Check | Instances | Result |
|---|---|---|
| status after start | J 20 `region=us`, J 22 `region=eu` | ctl `+0x402/403` = `01 21` / `02 22` (active, ON); TX pointers `0x2037ca78` / `0x2037cae4` |
| RX / TX lists vs E140, same option bits (`f1 0f c1` USA, `e9 0f c1` EU) | J 20 / 22 (real B-ICAT path, builder rerun through `emu_gdbcall.py`), E 21 (builder rerun) | byte-identical lists. USA RX 0.03-200, 400-470; TX 1.8-2, 3.5-4, 5.255-5.405, 7-7.3, 10.1-10.15, 14-14.35, 18.068-18.168, 21-21.45, 24.89-24.99, 28-29.7, 50-54, 144-148, 430-450 |
| TX edges over CI-V 1E 00 / 1E 01 | J 20 vs E 21 (USA), J 22 vs E 21 (EU) | identical: 13 bands (USA) / 12 bands (EU: 1.81-2, 3.5-3.8, 7-7.2, ..., 50-52, 144-146, 430-440) |
| repeater RAM table | J 20 vs E 21 after E's load-factory `0x2000a5a8` with region 1 | identical (= J `0x202d7ad2`) |
| duplex offsets | J 20 / J 22 | all four copies 500000 / 600000 / 5000000 (us), 500000 / 600000 / 7600000 (eu) |
| auto repeater over CI-V 0F / 0C (c3 bit 6 and setting +0x52 poked on both; E offsets set to its US row) | J 20 vs E 21, FM | 146.94 DUP- 600 kHz, 147.30 DUP+, 145.00 simplex, 444.00 DUP+ 5 MHz: identical |
| `region=jp` = today | J 23 (A image, `region=jp`) vs J 24 (baseline image) | RX / TX lists, repeater table, VFO block (0x200 B), TX pointer table: same MD5; `region_st` = `0x10` |
| E140 unchanged | build | runtime MD5 `72a85cd6...` and output `.dat` `dc8a2acd...` at commit `9b52b0f` |

Keying the emulator's transmitter with CI-V 1C 00 01 did not give a usable result: the farm J140 shows TX in every
case. TX permission was therefore checked through Icom's own TX list and its CI-V 1E report, not by keying. The
real keying test at the band edges is a radio-day step.

## Part B: scope auto-level

### B1. Icom's pipeline

| | E140 | J140 |
|---|---|---|
| sweep converter (no arguments) | `0x201203b4` | `0x201202d0` |
| its only caller / call site | `0x20120470` / `0x201204a8` | `0x2012038c` / `0x201203c4` |
| caller's frame | the DSP comms handler `0x2011e2a4` (task context) | `0x2011e1c0` |

- The converter computes `height = level + REF/5 - 80`, clamped to 0..160.
  - level: the 9-bit raw levels, two per word, bits 8..16 and 17..25 of 238 words at `0x20498f04`.
  - REF: u16 at `0x203e1b30+0x86`, 0..400 = -20..+20 dB.
  - Output: 475 bytes at `0x204992bc`.
- The caller runs it when `0x20380bac` [0] and [1] are 1 and [6] is 4. It then clears [1] and [6] and counts
  sweeps in `0x20499498+0x36` (upper nibble). The display copy (E `0x2011ff84`, scroll shift, state `+0x88`, flag
  `+0x263`) and the averaging `0x200ea874` follow.
- REF has 2 units per dB: the raw unit is 0.5 dB.

### B2. Hook

- Slot `0x48` replaces `bl scope_conv` in both variants.
- `bicat_scope_conv()` returns 1 when it wrote the 475 bytes itself. When it returns 0 (auto level off or not
  ready), Icom's converter runs, so **off = stock exactly**.

### B3. Estimator (`scopeal.h`, our design)

- **Floor = mode of a time-averaged level histogram.** The histogram has 128 bins of 4 units (2 dB). Each sweep
  decays every bin by 1/8 and adds 4 per level, so the steady state stays at or below 15,200 and fits uint16. The
  peak of the [1 2 1]-smoothed bins is refined by a parabola.
  - Why the mode: noise is the most common level of a sweep, however many points carriers or FT8 signals cover, as
    long as noise is still the largest group.
  - A quantile does not work: it moves by -10·log10(1 - busy fraction), +1.8 dB at a third of the span busy. The
    first draft (20th percentile) failed the carrier and FT8 tests because of this; our Python model showed every
    quantile estimator about +2.4 dB high at 38 % FT8 coverage.
  - The time averaging also means that without a restart, a new band's noise overtakes the old peak after ~5 sweeps.
- **Floor line**:
  - falls by 1/4 of the gap per sweep, and snaps down if the estimate is 6 dB or more below;
  - rises at most 0.25 dB per sweep, so a span-wide burst cannot lift it;
  - snaps to the estimate after a restart;
  - frozen while transmitting (Icom TX bits `0x203806f4 & 0xa0`, or B-ICAT transmitting) and for 8 sweeps after.
- **Restart** (scopeal.c): the scope window's half-width changes, or its centre moves by more than a half-width.
  This covers band change, span change and Center / Fixed / Scroll. The window is computed as in `rt_scope_x`:
  struct `0x203feff4` / `0x203feffc`, Center mode = dial ± span table. One sweep is skipped after a restart, since
  it may still be the old band's.
- **Offset**: `REF/5 - 40 + SAL_BASE - floor`, with `SAL_BASE` = 20 of 160. At REF 0 dB the floor sits 12.5 % above
  the bottom, and each dB of REF lifts it 2 units, as in Icom's own scale.
- ctl (API 33): `+0x404 scope_al` (set to 1 by init; `scopeal=0` turns it off), `+0x405 scope_ev`,
  `+0x406 scope_floor` (raw units, -1 = none), `+0x408 scope_sweeps`.

### B4. Host test (`tests/scopeal/run.sh`)

The synthetic sweeps use unaveraged exponential noise in dB, the worst case for jitter. Results:

| Test | Result |
|---|---|
| floors -10..+25 dB, REF 0 / +10, after a restart | on target (±1 dB) from the 3rd sweep |
| steady noise, 2000 sweeps | offset range 1 unit, largest step 1 |
| 5 carriers +60 dB with skirts plus a 60-point +30 dB signal | floor 20..22 (target 20) |
| FT8 bursts, 38 % of the span, 12.6 s on / 2.4 s off | 19..21 |
| half the span busy (240 points, +10..+40 dB) | 19..21 |
| span-wide +20 dB burst, 10 sweeps | rose 3.9 units (limit 5) |
| band change | +35 dB with restart: 3 sweeps; -35 dB without: 2 sweeps; +15 dB without: 56 sweeps (rise limit) |
| TX, 100 sweeps at +60 dB plus the 8-sweep hold | floor did not move |
| Icom-like averaged noise, REF +10 dB | 40..40 (target 40) |

### B5. Emulator

The DSP model sends no sweeps. `tools/emu_scopesweep.py` pokes synthetic sweeps into the raw buffer, sets the
caller's flags and runs Icom's caller through the GDB stub, so the whole chain runs: hook, B-ICAT or Icom converter,
Icom's display copy. Results are in the manual screenshots and the report. The real sweep rate, the real raw level
range and the look on a real band are radio-day steps (`tools/radio_bench.py`).

## Random-RAM gate (2026-12-13)

`tools/gate_randomram.sh <dat> --seeds "1 2 3"`, slot B + marker, card = release 20261211-e207f6f SDCARD with the new
LAUNCH.APP and `scopeal=1`, `region=us`:

| Image | Instance | Result |
|---|---|---|
| 705J140, `--fw J140 --mainwait 2400`, `.dat` MD5 `66a091f7` (commit `cff848b` runtime) | 20 | seed 1, 2, 3, 0xFF: PASS |
| 705E140, `.dat` MD5 `bd3dbac3` | 21 | seed 1, 2, 3, 0xFF: PASS |
