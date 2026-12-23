# B-ICAT boot key: hold POWER at a cold power-on to boot the other slot

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Status: built, frozen and tested in the emulator (2026-12-06, farm instance 18; through Icom's updater 2026-12-08
and 2026-12-11, section 5b). **On by default since 2026-12-08**
(owner: "We want to test our A/B switch; it should be on by default, for both build lines"; for 705E140 and 705J140
alike: J140's bootstrap is identical, docs/J140.md): every tool adds it
unless `--no-bootkey`, and both release scripts (`tools/mkrelease.sh`, `tools/mkrelease_prj.py`) always do and stop
without it. Tested end to end through Icom's own SD-card updater on the farm (section 5b). Not on any radio yet.
Clean-room record: [CLEANROOM_LOG.md](CLEANROOM_LOG.md).

## 1. What it does, in one paragraph

Remove DC and the battery. Hold POWER. Connect DC (or put the battery in) and keep holding. After about 2.5 s the
Power LED blinks fast: release POWER. The radio boots the **other** A/B slot than the slot marker names, for this
boot only. With the owner's black-screened radio (slot B = B-ICAT `bbb1cc0`, marker set), that is factory 1.40 in
slot A: main screen, and from there Icom's own SD-card updater can reinstall. If the other slot does not look
bootable, the LED blinks slowly instead and the marked slot boots as usual. Without the key, and on every wake from
deep standby, the loader behaves exactly as Icom's.

## 2. Which key, and why

| Front key | Wiring (IC-705 service manual) | Readable by the loader? |
|---|---|---|
| **POWER** | S102 pulls **PWRK** to ground; R834 47 kΩ pull-up to H3R3VM; PWRK = RZ/A1H ball **U4 = P8_7** (p. 78, 85; hardware manual Table 1.6) | **yes**: a plain port input; the stock loader already reads it on its wake branch |
| XFC | XFCK to the sub-CPU (p. 78, 86) | no: the sub-CPU's key state reaches the main CPU later, over a serial link run by Icom's main firmware |
| all others | resistor ladders KI0-KI3 to the sub-CPU (p. 78, 86); UP/DN/V/M on main-CPU ADC ladders | no / not without ADC set-up |

So POWER is the only key the loader can read at that point, and it needs no set-up beyond the pin's input buffer.
Active low: pressed = 0. The Power LED (DS81) is driven by **PWRDS = ball AB5 = P10_3** through Q81 (p. 78, 85),
active high; the stock wake branch lights it the same way, so it is the natural feedback.

## 3. The patch

Two words of Icom's loader change, and 560 bytes of our code go into free bootstrap flash. The loader still copies
`0x9bc` bytes to `0x20004000`, so retention RAM is used exactly as before (Icom's main firmware keeps data at
`0x20004F20-0x20004FD3` and `0x20004FF0`, and calls the loader's RAM copy at `0x2000498c`).

| Bootstrap offset | Stock | Ours | Effect |
|---|---|---|---|
| `0x4604` (RAM `0x20004604`) | `bl 0x200045b4` (the marker compare inside the slot choice `0x200045f4`) | `ldr pc, [pc, #0x1ec]` (`E59FF1EC`) | jump through the word at `0x200047f8` |
| `0x47f8` (RAM `0x200047f8`) | `0x00000000` (pad after the 16-byte text at `0x200047e8`; no instruction reads it) | `0x18008000` | the entry of our code |
| `0x8000-0x822f` (XIP `0x18008000`) | `0xFF` (free) | `bicat/bootkey/bootkey.S`, 560 bytes | runs in place from flash |

In all, **567 bytes** of the 64 KiB block differ from Icom's (the hook word at `0x47f8` shares its first byte with the
stock zero). The A/B tag at `0x4F00` and the vectors are untouched (SPEC 10.3), and Icom's updater checks the tag at
`0x4F00`, not the loader's text (it reads `0x4F10` bytes of the new bootstrap, `0x2006de94`).

Our code is entered with the stock arguments of the compare (`r0` = `0x18bf0000`, `r1` = the tag text, `r2` = 16),
calls the stock compare itself, and returns to `0x20004608` with `r0` = 0 for slot B or non-zero for slot A. The stock
code then loads the header and decompresses as always.

```
bootkey_entry:                     (bicat/bootkey/bootkey.S has the instructions)
  r4 = stock_compare(marker, tag, 16)            0 = marker names B
  if WRCSR.WOVF or DSFR[14:0] or [0x20004F20]:   watchdog reset or deep-standby wake
      return r4                                  -> exactly the stock choice
  PIBC8 |= bit 7;  4096-pass delay loop          input buffer of P8_7 on (no timer used yet)
  if P8_7 == 1:  PIBC8 = entry value; return r4  POWER not down: normal boot
  start the PMU cycle counter
  while P8_7 == 0 and cycles < 1e9: ;            2.5 s at 400 MHz
  if released early: restore PMU, PIBC8; return r4
  other = (r4 == 0) ? slot A : slot B
  if slot_sane(other): r4 = !r4, half = 0.1 s    fast blink: switching
  else:                half = 0.5 s              slow blink: other slot not bootable, staying
  Power LED (P10_3) blinks until POWER is released (8 s at most)
  P10_3, PM10_3, PMU, PIBC8 back to their entry values; return r4
```

`slot_sane(base)`: packed length P in `[0x1000, 0x5EFFF8]` (the slot is `0x5F0000` bytes), image length U in
`[0x1000, 0x800000]` (`0x20005000 + U` stays below the loader's stack at `0x2084b000`), and the last 32 bytes of the
stream (`base + 8 + P - 32 ..`) are not all `0xFF`. Icom's updater writes a slot from its start, so a programmed
stream end means the stream was written to the end; an empty slot (a factory radio's slot B is all `0xFF`) fails the
first test. All limits are fixed numbers, not values of any release.

### Why each condition

| Condition | Reason |
|---|---|
| Only after the stock compare, only on a cold start | the deep-standby wake branch (DSFR bit 10 = P8_7F, hardware manual ch. 55) uses POWER for Icom's own "hold to switch on" (it lights P10_3 if POWER is still down after `0x4e000` polls, and main firmware checks that bit, `0x2007bc90`). It must not change, so any DSFR flag means "not ours" |
| WRCSR.WOVF clear | some of Icom's power-off paths end in a **watchdog reset** (`0x2007805c`, called from `0x200788b8`); a user who holds POWER to switch off may still hold it when the loader runs. WOVF is set by that reset and cleared by main (`0x2007c22c`); a real power-on reset leaves it 0 |
| Down at the first look | a normal boot costs a few register reads and a ~20 µs loop; it never waits and never touches the PMU, so a cycle counter that does not run on some chip cannot hang a normal boot |
| Held for 2.5 s, continuously | no accidental trigger from a short press; any release = normal boot |
| Other slot sane | holding POWER on a factory radio (slot B empty) or after a cut update must not boot garbage |
| Restores P10_3, PM10_3, PIBC8, PMCR, PMCNTENSET | everything Icom's code sees afterwards is as on entry (the counter value itself is left; neither Icom's loader nor main uses the PMU) |

**Timer.** The ARMv7 PMU cycle counter: no clock or module-standby set-up, nothing else uses it. The CPU clock is
the PLL output / 1 after the stock bootstrap's `FRQCR = 0x7035` (hardware manual ch. 6, IFC = 00), 400 MHz on this
board, so `1e9` cycles = 2.5 s. `PMCR.DP` is cleared so the counter runs even where event counting is prohibited.
If it still did not run, the hold would last until POWER is released and the boot would continue normally (no hang).

## 4. Frozen bytes

The patched block depends only on the stock 1.40 bootstrap (checked by MD5) and our code; nothing in it depends on
the image size or any release. **MD5 of the patched block: `6057284ea9d7959f78a21f358e1a6db5`** (stock
`9f97d0004c205a5d5bb247578098e153`).

- `bicat/bootkey/bootkey.py` holds the assembled code as `CODE_HEX` (our bytes) with its MD5, the two hook words with
  the stock words they replace, and `PATCHED_MD5`. `patch_bootstrap()` refuses any input but the stock block, refuses
  if a hook site or the code area is not as expected, and refuses if the result is not `PATCHED_MD5`.
- `bicat/bootkey/build.sh` (or `bootkey.py build`) re-assembles `bootkey.S` with the pinned Arm GNU Toolchain 13.3
  and refuses unless the bytes equal `CODE_HEX`. So a source edit cannot slip into a release: changing the boot key
  means changing `CODE_HEX` and `PATCHED_MD5` on purpose, and every radio then gets one more bootstrap write.
- `tests/bootkey/test_bootkey.py` checks all of that, that every literal in the code is a fixed hardware or loader
  address, slot constant or time, and that the patch section is the same for two different images.

**The switch** (default **on** everywhere since 2026-12-08; `--bootkey` is still accepted and does nothing):

| Tool | Default | Off | Effect |
|---|---|---|---|
| `tools/make_image_own.py OUTDIR` | boot-key block in the `.dat` and emulator flash | `--no-bootkey` | prints `bootstrap: B-ICAT boot key (frozen), md5 6057284e...`; the block is checked against `PATCHED_MD5` before anything is written |
| `tools/mkpatch_own.py RELEASE` | the patch's `bootstrap` section (SPEC 8.4) | `--no-bootkey` | 3 ops, 567 bytes, all ours; refuses unless the section's `output_md5` is `PATCHED_MD5`; Python and Go apply checks pass |
| `python3 -m bicatpatch make ...` | same section | `--no-bootkey`, or `--bootstrap FILE` for another block | refuses (`BOOTSTRAP_INVALID`) if `bicat/bootkey` is missing |
| Go `bicatpatch make ...` (`tools/bicatpatch/go`, the binaries in every -PRJ release) | same section, byte-identical JSON to the Python `make` | `--no-bootkey`, or `--bootstrap FILE` | the frozen values are a copy in `bootkey.go`; `tests/bootkey` checks the copy against `bootkey.py` and that both `make`s write the same bytes (since 2026-12-11) |
| Browser installer (`installer/`, `tools/mkinstaller.py`) | shows the boot-block warning when the release's patch has the section | | `bicatpatch.js` applies the section like Python and Go; `mkinstaller.py` refuses a patch without the frozen section unless `--no-bootkey` (since 2026-12-11) |
| `tools/mkrelease.sh` (original line) | always | none | stops unless the `.dat`'s bootstrap MD5 is `PATCHED_MD5`; line in `BUILD.TXT`; install sheet section 3 (power warning) and 3a (the key) |
| `tools/mkrelease_prj.py` (-PRJ line) | always | none | stops unless the patch's bootstrap section gives `PATCHED_MD5`; line in `BUILD.TXT`; README: the key and the warning |
| `tools/mkrepos.sh` (original line's public repo) | | | refuses a patch JSON without the boot-key section (make it with `mkpatch_own.py`) |
| `tools/gate_randomram.sh` | writes the file's bootstrap into block 0 as the updater does | | accepts only the frozen block or Icom's |
| `tools/verify_ic704_dump.py`, `tools/verify_backup.py` | GOOD DUMP with Icom's **or** the frozen boot-key block | | the result names which |
| `bicat/bootkey/bootkey.py dat 705E140.dat OUT.dat` | | | "factory + boot key": the official file with only the bootstrap replaced; Icom's own packed stream kept; the way back to factory that keeps the key (section 7) |

**Proof: two releases built with `--bootkey`** (runtimes rebuilt from `git archive bbb1cc0` and `git archive 14fef9f`;
scratch only):

| | Release 1 (`bbb1cc0` runtime) | Release 2 (`14fef9f` runtime) |
|---|---|---|
| main image MD5 | `25273c8cdede0d3a99187737723c95b9` | `dbf3697f1a8ed79e4ce5d42a30f7c50b` |
| `.dat` MD5 | `efa123ea9dc780f9499c25ddd1373d64` | `85081639f7e964e346103f8e7f797da8` |
| bootstrap block in the `.dat` | `6057284ea9d7959f78a21f358e1a6db5` | `6057284ea9d7959f78a21f358e1a6db5` |
| patch `bootstrap` section | 3 ops (`0x4604` 4 B, `0x47f9` 3 B, `0x8000` 560 B) | **identical** (also identical from `bicatpatch make --bootkey`) |

Icom's updater compares the new file's bootstrap with flash in one 64 KiB chunk and erases + programs only if they
differ (`FUN_20069af0`, [../../FIRMWARE_UPDATE_EMU.md](../../FIRMWARE_UPDATE_EMU.md)). Body chunk `0x000000` of
release 1 and release 2 is **equal**, so after the first install every later B-ICAT release leaves the bootstrap
alone. A stock-bootstrap build differs from both (the one write of the first install). Without `--bootkey` the tools
are unchanged: the `bbb1cc0` rebuild still gives release 20261204a's `5d617c6b5ab2b60e463a06aa7a92f98b` and a patch
JSON byte-identical to `release/patches/705E140_bicat_20261204a.json`; `tests/bicatpatch` passes (13 tests, release
round trips byte-identical).

## 5. Emulator results (farm instance 18)

Machine: `emufarm/qemu-machine` with its flash model running the real stock bootstrap and loader. **No machine-model
change was needed.** POWER held at power-on: QEMU started with `-S` and a second QMP socket, `qom-set /machine/gpio
pin 8.7=0` (P8_7 low = POWER pressed; the model's idle level is high, as the pull-up), then `cont`; `8.7=1` releases.
Deep-standby wake: QEMU's generic loader presets DSFR = `0x8400` (IOKEEP + P8_7F) at reset (the block is plain RAM in
the model). Random RAM: the incident's `ram_rand.bin` (seed 705) through `-device loader` at `0x20000000`. Flash: the
stock emulator flash (factory 1.40 in slot A, slot B empty) and the incident's slot-B images (`bbb1cc0` = the
crashing release; the `.bss`-fixed build), each with the boot-key block from `bootkey.py` written over block 0, or
with Icom's for the controls. All runs used the final frozen block (`6057284e...`). The running image is identified by the word at `0x2010026c` (Icom `eb03d5e3`, B-ICAT
`eb09a767` = its TX hook) and by B-ICAT's status strip. Driver and logs: session scratch (`scratchpad/bootkey/run.py`).

| Run | Bootstrap | Flash / RAM | Start | Power LED (P10_3) while POWER held | Booted | Marker after |
|---|---|---|---|---|---|---|
| t3 | boot key | slot B = B-ICAT, marker **B** | cold, no key | off | **B-ICAT** (slot B) | B |
| t9 | Icom | same | cold, no key | off | B-ICAT (slot B) | B |
| t4 | boot key | slot B = B-ICAT, marker **erased** | cold, no key | off | **factory** (slot A) | erased |
| t10 | Icom | same | cold, no key | off | factory (slot A) | erased |
| t1 | boot key | marker **B** | cold, POWER held | fast blink after the hold | **factory (slot A)** | B (unchanged) |
| t2 | boot key | marker **erased** | cold, POWER held | fast blink | **B-ICAT (slot B)** | erased (unchanged) |
| t11 | boot key | slot B = `bbb1cc0`, marker B, **random RAM** | cold, no key (`BOOT1`) | off | **black**: 10/10 PC samples in Icom's abort loop `0x20125798`, 0 lit pixels (the incident) | B |
| **t5** | boot key | same crashing image and RAM | cold, **POWER held** | fast blink | **factory 1.40 main screen** (slot A, B-ICAT not loaded) | B |
| t6 | boot key | factory flash, slot B **empty**, marker erased | cold, POWER held | **slow** blink (5x the fast period): other slot refused | factory (slot A) | erased |
| t7 | boot key | marker B | **deep-standby wake** (DSFR `0x8400`), POWER held 150 s | lit steadily by **Icom's** wake branch | B-ICAT (slot B): no switch | B |
| t8 | Icom | same | same | lit steadily by Icom's wake branch | B-ICAT (slot B) | B |

Timing in the emulator: the hold took 54-58 s of wall time (`1e9` cycles = 1 s of QEMU virtual time; the guest runs
the MMIO poll loop at a few percent of real time). Fast half-period 1.6 s wall, slow 7.7-8 s wall (ratio 5, as coded).
On the radio: 2.5 s, 0.1 s and 0.5 s. Boot-to-main-screen times (316-453 s, 566 s for t7 with 150 s of key hold)
follow the farm's load, not the loader: the loader's own cost without the key is a few register reads and a
4096-pass loop (about 20 µs on the radio).

**Register check with GDB** (hardware breakpoints at the entry `0x18008000` and the return `0x20004608`):

| Run | At entry | At return |
|---|---|---|
| t3 (no key) | PIBC8 `0000`, P10 `0000`, PM10 `ffff`, DSFR `0000`, wake byte `00`, sp `2084afe8`, r5-r11 `0`, lr `20004948` | **r0 = 0** (slot B); PIBC8, P10, PM10, sp, r4-r11, lr **as on entry** |
| t1 (key held) | the same | **r0 = 1** (slot A); PIBC8, P10, PM10, sp, r4-r11, lr **as on entry** (LED off, P10_3 back to input) |
| t7 (wake) | PIBC8 `0080`, P10 `0008`, PM10 `fff7` (Icom's wake branch has enabled the key buffer and lit the LED), DSFR `0400`, wake byte `01` | **r0 = 0** (marker); PIBC8, P10, PM10 untouched (still Icom's values) |

<img src="img/bootkey_emu_contact.png" alt="Eight emulator screens: crash image black without the key, factory with POWER held; marker B gives B-ICAT, with POWER factory; marker erased gives factory, with POWER B-ICAT; empty slot B with POWER stays factory; deep-standby wake with POWER stays B-ICAT" width="760">

Single screens: `img/emu_t*.png` (t8-t10 are the Icom-bootstrap controls).

## 5b. Through Icom's own SD-card updater (farm, 2026-12-08 and 2026-12-11)

`tools/emu_fwupdate_farm.py` runs Icom's updater on a farm instance with the radio's flash model (IS25LP128, every
erase and page program logged with host and emulated time, `RZA1H_DEBUG=spibsc,wdt`), walks the radio's own menus
and stands in for the emulator gaps 1-3 of [../../FIRMWARE_UPDATE_EMU.md](../../FIRMWARE_UPDATE_EMU.md); the boot
runs use a driver that holds POWER (P8_7) from the first instruction and names the running image from RAM. Files
(firmware-derived) and logs: `<work>/emufarm/bootkeyon/`. `R1`, `R2` = two B-ICAT builds with the key,
`F` = "factory + boot key" (`bootkey.py dat`), `crash` = the incident's `bbb1cc0` with the key.

| Run | Start (block 0 / slot A / slot B / marker) | Action | Flash operations | Result |
|---|---|---|---|---|
| **1. first install** (`a_run3.log`) | Icom `9f97d000` / factory / empty / erased | install `R1_bootkey.dat` | block 0: **1 erase (64K at 0) + 16 page programs**, 165 µs emulated, nothing in between; slot B 89 erases + 22,661 pages; marker 1 + 1 | block 0 = **`6057284e`**; slot B equals the directly built image; marker B |
| **2. no key** (`runs/v2_nokey.log`) | `6057284e` / factory / R1 / B | cold boot | none | **B-ICAT** from slot B (TX hook `eb09a767` at `0x2010026c`, main screen) |
| 2a. key held (`runs/b1_key.log`) | same | cold boot, POWER held | none | fast blink, **factory 1.40** from slot A |
| 3a. crash, no key (`runs/d1_crash_nokey_ram.log`) | `6057284e` / factory / crash / B, random RAM | cold boot | none | black: 10/10 PC samples in Icom's abort loop `0x20125798` (the incident) |
| **3. rescue** (`runs/v3_rescue_key_ram.log`) | same, random RAM | cold boot, POWER held | none | fast blink (half-period 1.6 s wall), **factory 1.40 main screen**, Icom's word at `0x2010026c` |
| 3b. rescue update (`d_run.log`) | same, after the key boot | install `F_bootkey.dat` from factory | **none** in 600 s after "done" | block 0 equal (skipped), slot A = the target (marker B makes it "inactive") equal (skipped); the final marker write did not run: emulator gap 3, see below |
| **4. second install** (`chain27.log`, `s_shots/`) | `6057284e` / factory / R1 / B | install `R2_bootkey.dat` from R1 | block 0: **0 erases, 0 programs**; the first operation is `erase 64K at 0x010000`; slot A 32 erases + 8,171 pages (only the 64 KiB chunks that differ from factory); marker 1 erase | block 0 still `6057284e` (skipped: equal); marker erased = slot A; trace live (804 WDT lines, 8,204 operations) |
| 4a. after it (`runs/v5_afterR2_*.log`) | `6057284e` / R2 / R1 / erased | cold boot, no key / POWER held | none | no key: **R2 from slot A**; POWER held: fast blink, **R1 from slot B** (both B-ICAT's word at `0x2010026c`; RAM against the images: 28 differing 64-byte rows for the expected build, 36 for the other) |

**Random-RAM release gate on a boot-key release** (`tools/mkrelease.sh` at `fd2cbb4` = this branch after merging
main; `.dat` MD5 `1ede510478...`, block 0 `6057284e...`; the same output MD5 as the -PRJ line's patch from the
exported tree): seeds 1, 2, 3 and all `0xFF` **PASSED** in one run on emu27 (main screen 648-700 s, SYSMON + NAVTEX,
0 faults). The gate boots with the key not held, so this is the boot key's normal path under dirty RAM. Two earlier
runs were cut by a farm command timeout (not a verdict; fixed in the gate, docs/rewrite/LESSONS.md 2026-12-11). After merging
main again (J140 variant, `844e36a`), `tools/mkrelease.sh` ran end to end with its own gate: release
`20261211-844e36a`, seeds 1-3 and `0xFF` **PASSED** (main screen 649-683 s).

**The second install skips block 0, and that is correct.** Icom's updater reads the new file's 64 KiB bootstrap,
compares it with flash and erases + programs only if they differ (`FUN_20069af0`). Every boot-key file carries the
same block (`R1`, `R2`, `F` and the crash file all give `6057284e...` from `bicatpatch`), and after the first install
block 0 holds it, so there is nothing to write: before = after = `6057284ea9d7959f78a21f358e1a6db5`. Run 1 is the
control that the updater does write the block when it differs. The window of section 7 therefore opens once per
radio, as designed. (The rescue update of 3b also shows 0 operations, but that run's trace had no line at all, so it
is not evidence on its own; run 4's trace is.) The B-ICAT-to-B-ICAT update also shows what FIRMWARE_UPDATE_EMU.md ("Which slot gets
what") predicts: it goes to slot A and overwrites factory there, and only the 64 KiB chunks that differ are written.
After it the key switches between the two B-ICAT builds (4a).

**Emulator gap 3 and the rescue.** When no slot byte changes, Icom's updater writes the marker only after phase 5,
which the emulator's dialog task never reaches (the laptop rig had to apply that marker by hand too). So 3b cannot
show the last step of the recovery procedure (marker erased = slot A). By the decompiled updater the marker is
written for the target slot also when nothing else changed; that is the one rescue step left for the bench. If it
did not happen, the radio would simply boot the broken slot again and the key would still bring factory back.

## 6. One boot only: what that means in practice

The boot key never writes flash. That keeps the loader simple and removes any brick risk at boot, but Icom's main
firmware does not know which slot the loader really used:

1. **Main finds "its" slot from the marker, not from where it was loaded.** `0x20104a40` compares `0x18BF0000` with
   the tag and sets `0x2038089d`. The SD updater writes to the slot this flag calls inactive (`0x2006e00c`), and the
   drawing code reads slot-resident data through XIP from the slot it calls active (`0x201454f0`, `0x20145744`, `+0x5F0000`).
   - With the override, the updater's target is **the slot we are running from**. That is harmless (the running
     image is in RAM), and with the official `705E140.dat` (or the "factory + boot key" file) it is exactly what we
     want: slot A already holds factory 1.40, every chunk compares equal, and only the marker is rewritten (erased =
     slot A). The broken slot B is left as it is.
   - The slot-resident data comes from the *other* slot. B-ICAT keeps Icom's fixed region (`[0x262000, 0x600000)` of
     the body) unchanged, so for factory-vs-B-ICAT it is byte-identical and nothing shows. If one slot ever held a
     different Icom release (1.41), a one-boot override could show wrong graphics.
2. **A wake from deep standby runs the loader again.** Main enters deep standby on some power-offs (`0x20078278`,
   DSSSR P8_7 / P3_9), and the next POWER press restarts at the loader, which reads the marker again. So the override
   is lost at the first power-off through deep standby. With DC connected, the emulator's cold standby stays in
   Icom's standby state (`0x2038040a` = 4) and powers on from there without the loader (incident analysis run 3), so
   on DC the first POWER press after the key boot should not go through the loader. That is the one point to confirm
   on the bench.

**Recovery procedure for a radio that boots a crashing slot** (with the boot key installed):

1. Card out. Remove DC **and** the battery.
2. Hold POWER, connect **DC**, keep holding. After about 2.5 s the Power LED blinks fast (5 Hz). Release.
   (Slow blink, 1 Hz = the other slot is not bootable; the marked slot boots.)
3. The radio is in standby on the other slot (factory). Press POWER once: factory main screen (no HOMEBREW).
4. Spare card with only `\IC-705\705E140_bootkey.dat` (the "factory + boot key" file) or the official `705E140.dat`.
   MENU > SET > SD Card > Firmware Update. Settings backup YES.
5. Slot A compares equal: only the marker is rewritten (erased = slot A). Restart: factory 1.40, now from the marker.
   (Emulator: both equal blocks were skipped; the marker write itself is behind emulator gap 3, section 5b.)
   With the official `705E140.dat` the updater also rewrites the bootstrap back to Icom's (one more bootstrap write,
   and the key is gone); the "factory + boot key" file avoids both.
6. Later, install a fixed B-ICAT (built with `--bootkey`) the normal way: it goes to slot B over the broken one.

A sticky variant (the loader rewrites the marker, as Icom's updater does) would fix points 1 and 2, at the price of
SPI flash erase/program code in the loader. The marker sector holds nothing else (flash `0xBF0000-0xBFFFFF` is all
`0xFF` in the stock image apart from the 16 marker bytes), and a cut during that write leaves the marker erased
(slot A), so it is not a brick risk. It is not built: the task prefers a loader that never writes flash, and the
procedure above reaches the updater. If the bench shows that step 3 goes through deep standby, build it then, as a
second frozen version (one more bootstrap write).

## 7. Installing it: the risk and the bench procedure

**What is at risk.** The bootstrap block is single-copy. The first install of a boot-key file on a radio with
Icom's bootstrap makes the updater erase flash block 0 (64 KiB, command `D8`) and program it again. This is the
first thing "Updating MAIN CPU firmware" does, before the slot and the marker. Measured in the emulator through
Icom's own updater (section 5b): one 64 KiB erase, then **16** page programs (Icom's updater skips pages that are
all `0xFF`: Icom's 13 non-blank pages plus our 3 at `0x8000-0x82FF`), nothing else in between, and 166 µs of CPU
time from the erase command to the last page (emulated clock). On the radio the chip's own busy time dominates
(IS25LP128 datasheet, ISSI Rev. D 2014-10-03, 9.5 AC characteristics: 64 KB block erase 0.3 s typical / 1.5 s
maximum, page program 0.2 ms / 1.0 ms): **about 0.3 s, at most about 1.5 s** (0.30 + 0.003 + 0.0002 s typical,
1.5 + 0.016 + 0.0002 s maximum). The radio's part is the IS25LP128**F**; its table was not reachable, so the
warning texts say "at most about 1.5 s" from the older sheet. **If power is lost in that window the radio has no boot code**: black screen, no LED, and only a flash
programmer brings it back (the IC704 clip on the radio's flash, [../../incident/RECOVERY_A_CLIP_RESET.md](../../incident/RECOVERY_A_CLIP_RESET.md);
JTAG does not answer on this radio). A cut later in the update is harmless: the bootstrap is already written, the
marker still names the old slot, and the half-written slot fails `slot_sane`.

The same window opens every time the block changes: installing any `.dat` with Icom's bootstrap (Icom's own
`705E140.dat` or a B-ICAT build without `--bootkey`) writes the stock block back (and removes the key); installing a
`--bootkey` file after that writes ours again. **Frozen bytes make it one write for the life of the radio**, as long
as every later file carries the same block.

**Making the window as safe as possible**

1. Install it **once**, and only with the frozen block. Every release carries it (default since 2026-12-08;
   `tools/mkrelease.sh` and `tools/mkrelease_prj.py` stop without it), and the way back to factory is the
   "factory + boot key" file, not Icom's.
2. Install it on its own, from a radio that runs factory 1.40 from slot A: the **"factory + boot key" `.dat` first**.
   The updater writes the bootstrap (the window), then copies factory 1.40 into slot B and sets the marker. Nothing
   else changes, and the key can be tested with two good factory slots before any B-ICAT build is involved.
3. Stable power: the bench mains supply at 13.8 V **and** a charged BP-272 in the radio (check first, with the radio
   idle, that pulling DC leaves it running on the battery). No USB power, no power bank, no cable moves.
4. Good card, card left in, nobody touches the radio until it restarts.

**Bench procedure**

1. **Backups first.** Full IC704 read of the 16 MiB flash, twice, compared, and checked with
   `tools/verify_ic704_dump.py --dat 705E140.dat` (`RESULT: GOOD DUMP`). EEPROM backup ("Grab EEPROM",
   `grab_ic704.py`). Settings backup to SD. Keep the clip set up and a block-0 image ready to write back
   (`bootkey.py bootstrap 705E140.dat block0_bootkey.bin`, or the stock block from the dump).
2. Radio on factory 1.40 from slot A (marker erased). Check MENU > SET > Others > Information > Version = 1.40.
3. Card with `\IC-705\705E140_bootkey.dat` (`bicat/bootkey/bootkey.py dat`). Firmware Update. Expect "Checking the
   file", "Updating MAIN CPU firmware", restart. The radio now runs factory 1.40 from slot B.
4. **Test the key:** remove DC and battery; hold POWER; connect DC; the Power LED blinks fast after about 2.5 s;
   release; press POWER: factory screen (slot A). Remove power; connect DC without the key; POWER: factory (slot B).
   If the LED never blinks, the key did nothing (the boot went on normally): note it and stop.
5. Optional, with the clip: read block 0 and compare its MD5 with `6057284ea9d7959f78a21f358e1a6db5`.
6. Then install B-ICAT built with `--bootkey` the normal way: the bootstrap now compares equal and is skipped.

## 8. Recommendation

**Decided (owner, 2026-12-08): on by default in both build lines.** Every B-ICAT release now carries the frozen
block, so the recommendation is about how to take it onto a radio, not whether:

1. **The first boot-key install is the one risky moment, about 0.3 s (at most about 1.5 s) at the start of
   "Updating MAIN CPU firmware".** Do it at the bench, with the flash dumped and verified (section 7, step 1; the dump
   checkers now accept either boot block), on mains **and** battery. Best as its own step: the "factory + boot key"
   file from factory 1.40 in slot A (section 7, procedure step 3), then test the key with two factory slots, then
   B-ICAT. Every later B-ICAT release skips the block (measured, section 5b).
2. **Keep the block frozen.** Any change to `bootkey.S` is a new `PATCHED_MD5` and one more boot-block write on every
   radio; the release scripts refuse anything but the frozen block, so such a change can only be made on purpose.
3. **Going back to factory: the "factory + boot key" file, not Icom's.** Icom's `705E140.dat` writes Icom's block
   back (key gone, measured in 5b), and the next B-ICAT install opens the window again.
4. **Open until the bench:** that the PMU cycle counter runs at the expected rate on the real CPU (if not, the key
   simply does nothing), the deep-standby point of section 6, and the marker write of the rescue update (5b, gap 3).
   The first two are checked by step 4 of the bench procedure before anyone relies on the key; the third the first
   time the rescue is done on the radio.

The case for it is unchanged: a slot that decodes and then crashes (the 2026-12-06 incident) cannot be caught by
any loader check, and the key turns it from opening the radio into a 3-second key press plus Icom's own updater. The
patch never writes flash and leaves the normal and the wake boot exactly as Icom's (5, 5b), so it cannot make a
working radio worse except through the one install write.

## 9. Files

| File | What |
|---|---|
| `bicat/bootkey/bootkey.S`, `bootkey.ld` | the code (ARM, linked at `0x18008000`) |
| `bicat/bootkey/bootkey.py` | frozen bytes, hook sites, `patch_bootstrap`, `factory_dat`; command line `build` / `check` / `bootstrap` / `dat` |
| `bicat/bootkey/build.sh` | assemble and check against the frozen bytes (and the patched MD5 with the official file) |
| `tests/bootkey/test_bootkey.py` | 8 tests (4 need the official `.dat`) |
| `tools/make_image_own.py`, `tools/mkpatch_own.py`, `tools/bicatpatch/__main__.py`, `tools/bicatpatch/makepatch.py` | boot key by default, `--no-bootkey`; `make_patch(bootstrap=...)` writes the SPEC 8.4 section |
| `tools/mkrelease.sh`, `tools/mkrelease_prj.py`, `tools/mkrepos.sh` | always the key; stop without the frozen block |
| `tools/emu_fwupdate_farm.py`, `tools/emu_local.py up --save-flash` | Icom's SD-card updater on the farm (section 5b) |
