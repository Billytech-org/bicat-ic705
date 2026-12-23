# Boot key clean room: log

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

What the boot-key work read and ran, so that anyone can check that B-ICAT's recovery loader patch
(`bicat/bootkey/`) is our own work. The rule for this task: build only from our own disassembly of Icom's **stock**
loader, the Renesas RZ/A1H hardware manual and the IC-705 service manual. Behaviour facts about third-party loaders
are allowed only as they are written in our own docs. Nothing of sq6emm's AB17, BI1BIF or the bring-your-own-firmware
tree was opened.

## Session a4a45e82, boot-key agent, 2026-12-06 (worktree `wt/bootkey`, branch `rewrite/bootkey` from `14fef9f`)

### Read: our own documents

| What | Why | Notes |
|---|---|---|
| `docs/incident/RECOVERY_OPTIONS.md` | our disassembly of the stock loader: every input it reads (DSFR, P8_7 on the wake branch, SPIBSC status, the marker at `0x18BF0000`); the slot choice `0x200045f4` | the starting point of the design |
| `docs/incident/BI1BIF_LEARNINGS.md` section 4 and 5b | the AB17 behaviour **as written in our doc** (POWER held about 3 s at a cold start, structural slot check, loader writes the marker, per-release `Umax` makes the bootstrap change every release) and our own adoption conditions (freeze the bytes, install once) | facts only. The doc names hook addresses of AB17 (`0x18004944` redirect, code at `0x180049bc`, copy length `0xf00`, PMU cycle counter, LED port `0xFCFE3028`); see "Overlap with the doc" below |
| `docs/FIRMWARE_UPDATE_EMU.md` | how Icom's updater writes the bootstrap (64 KiB compare, erase + program only if different), slot targets, the marker | |
| `docs/rewrite/patcher/SPEC.md` | bootstrap layout (5.2), bootstrap section (8.4), tag rule (10.3) | |
| the unpublished incident analysis section 3, `docs/incident/RECOVERY_B_BUSPIRATE_JTAG.md` section 6 | how the crash was reproduced in the emulator (random-RAM file, slot-B flash) | to rerun the same crash with the boot key |
| `docs/rewrite/patcher/PIPELINE.md`, `docs/rewrite/LESSONS.md`, `docs/PROVENANCE.md` (structure), `docs/MEMORY_MOVES.md`, `docs/SIZE_AND_STORAGE.md` (heads) | house conventions; release reproduction table | |
| `tools/make_image_own.py`, `tools/mkpatch_own.py`, `tools/bicatpatch/*.py` (all), `tools/bicatpatch/go/*.go` (grep for the bootstrap section) | the tools that get the `--bootkey` switch | all ours |
| `tools/emu_local.py`, `emulator/usb-model/usbhost.py` (head), `emulator/live/PANEL.md` | how farm instances start, `QEMU_EXTRA`, the `pin` property | ours |

### Read: Icom's stock firmware (our own disassembly, read-only)

| What | Tool | Found |
|---|---|---|
| `build/E140/bootstrap.bin` `0x0-0x150` and `loader.bin` (= bootstrap `0x4000-0x49bc`, all of it) | `arm-none-eabi-objdump -b binary -marm` | bootstrap: clocks (FRQCR `0x7035`), SP `0x2084b000`, copy `0x9bc` bytes to `0x20004000`, jump `0x20004840`. Loader: MMU table (flash `0x18000000` 64 MB cacheable, executable), DSFR/wake branch (`0x20004848-0x20004910`), SPIBSC set-up, slot choice `0x200045f4` = compare 16 bytes at `0x18BF0000` with the text at `0x200047e8` through `0x200045b4`, then header + LZSS to `0x20005000`. The word `0x200047f8` (zero after the 16-byte text) is not referenced by any instruction |
| `build/E140/bootstrap.bin`, whole block | Python | `0xFF` everywhere except the code above, the tag at `0x4F00` and 4 bytes at `0x4FF0`; `0x5000-0xFFFF` free |
| `build/E140/main.application.bin` (stock 705E140 main) | `objdump`, literal scans | **Deep standby entry** `0x20078278` (DSSSR bits 13 = P3_9, 10 = P8_7; STBCR1 deep standby; `wfi`), called from the power-off path `0x200788c0`; the other power-off branch `0x20078864` ends in a **watchdog reset** `0x2007805c` (WTCSR/WTCNT/WRCSR writes). **Power state init** `0x2007bb10`: reads WRCSR (`0x2007bb54`, WOVF restores 4 bytes kept at `0x20004FF0`), DSFR bits 13/10/4/3 (clears them), and after a P8_7 wake tests **P10 bit 3** (`0x2007bc90`). Main calls the loader's RAM copy at `0x2000498c` (reads `0x20004F20`) from two sites and keeps data at `0x20004F20-0x20004FD3` and `0x20004FF0`. **Main finds its own slot from the marker**: `0x20104a40` compares `0x18BF0000` with the tag and stores `0x2038089d` (1 = marker not set); the updater uses it as the target (`0x2006e00c`), and the drawing code reads slot data through XIP with `+0x5F0000` when the flag is 0 (`0x201454f0`, `0x20145744`). The updater reads `0x4F10` bytes of the new file's bootstrap and compares 16 bytes with the tag (`0x2006de94`, `0x2006df50`): it tests the tag at `0x4F00`, not the loader's text. Main never touches the PMU (no `c9, c12/c13` access) |

### Read: hardware documents

| What | Found |
|---|---|
| IC-705 service manual (`manuals/ic-705_sm.pdf`), page 78 (front unit) | `[POWER]` S102 between **PWRK** and ground; Q81 driven by **PWRDS** lights DS81 "Power"; Q82 driven by STBYDS lights DS82 "Standby". `[XFC]` has its own line XFCK; all other front keys are resistor ladders on KI0-KI3 |
| same, page 86 (main unit 7/8) | XFCK and KI0-KI3 end at the sub-CPU (an MCU with STM32-style pin names such as PA13, PC15-OSC32_OUT), not at the RZ/A1H |
| same, page 80 (main unit 1/8) | PWRK, PWRDS, STBYDS, BATTDS, TDS, RDS, PHOTOL cross to the front unit connector |
| same, page 85 (main unit 6/8, CPU IC) | **PWRK -> ball U4 -> P8_7**, R834 47 kΩ pull-up to H3R3VM; **PWRDS -> ball AB5 -> P10_3**; STBYDS -> Y6 (P10_2) |
| Renesas R01UH0403EJ0700 (RZ/A1H hardware manual), Table 1.6 (324-pin BGA) | U4 = P8_7, AB5 = P10_3, W20 = P3_9, B16 = P1_7 |
| same, ch. 55 DSSSR / DSFR | DSFR bit 15 IOKEEP, bit 10 P8_7F (change on P8_7 cancelled deep standby), bit 13 P3_9F; DSFR is H'0000 after a power-on reset and keeps its flags after a pin/interrupt wake |
| same, ch. 12 WRCSR | bit 7 WOVF: set by a watchdog overflow, cleared only by writing 0 after reading 1; read with 8-bit accesses |
| same, ch. 6 FRQCR | IFC[9:8] = 00 -> CPU clock = PLL / 1 (the stock bootstrap writes `0x7035`) |
| same, ch. 54 register list | P8 `0xFCFE3020`, P10 `0xFCFE3028`, PPR8 `0xFCFE3220`, PM10 `0xFCFE3328`, PIBC8 `0xFCFE7020`, WRCSR `0xFCFE0004`, DSFR `0xFCFF1808` |
| ARMv7-A architecture (PMU, from general knowledge) | PMCR (E, D, DP), PMCNTENSET/CLR bit 31, PMCCNTR |

The service-manual pages and the hardware-manual pages were rendered or text-extracted locally (PyMuPDF); the
hardware manual is the copy downloaded earlier in this session's scratch folder.

### Read: emulator sources (ours)

`emufarm/qemu-machine/src/gpio.c` (P8_7 default high, the `pin` property, PPR read), `wdt.c` (WRCSR kept over a
watchdog reset), `rz_a1h.c` (the deep-standby register block `0xFCFF1800` is plain RAM, zero at power-on), QEMU
`target/arm/cpregs-pmu.c` (PMCCNTR = virtual ns at 1 GHz). No machine-model change was needed: the key is set with
the existing `pin` property while QEMU is held with `-S`, and a deep-standby wake is set up with QEMU's generic loader
writing DSFR at reset.

### Not opened

sq6emm's AB17 bytes, patches and notes; `<work>/icom-custom-firmware/`; anything named `bi1bif*` under
`research_thirdparty/`; `<work>/ic705-ic9700-ic905-bring-your-own-firmware/` (its `ic705_decode.py` is used
by `emu_local.py up --release`; this work used `--flash` with images made by our own `bicatpatch`, so it never ran).
No BI1BIF file of any kind. No web page.

### Ran

* `arm-none-eabi-objdump` on the stock bootstrap, loader and main image (above).
* Our toolchain on our source (`bicat/bootkey/bootkey.S`, Arm GNU Toolchain 13.3.Rel1).
* Farm instance 18 (`tools/emu_local.py`, flash images made from `build/E140/ic705_E140_flash.bin` and the incident's
  slot-B images with `bicat/bootkey/bootkey.py`); GDB stub reads. Images, RAM file and logs stayed in the session
  scratch folder (`scratchpad/bootkey/`), never in the repo.
* `tools/make_image_own.py`, `tools/mkpatch_own.py`, `python3 -m bicatpatch make/apply/verify` on runtimes rebuilt from
  `git archive bbb1cc0` and `git archive 14fef9f`.

### Overlap with the doc, and why the choices are ours

`BI1BIF_LEARNINGS.md` describes AB17 in some detail. Where this patch makes the same choice, the reason comes from
the hardware or the stock code, not from AB17:

| Point | AB17 (as our doc describes it) | This patch | Reason here |
|---|---|---|---|
| Key | POWER, `0xFCFE3220` bit 7 | POWER, P8_7 | service manual p. 78/85 + hardware manual Table 1.6: the only front key on a main-CPU port pin; the others (ladders KI0-KI3, XFCK) end at the sub-CPU (p. 86), which main firmware reads later over a serial link |
| Timer | PMU cycle counter | PMU cycle counter | the only timer that needs no module-standby or clock set-up; the stock code never uses the PMU |
| Feedback | toggles `0xFCFE3028`/`0xFCFE3328` | blinks P10_3 | service manual p. 78: P10_3 = PWRDS = the Power LED, which the stock wake branch also lights |
| Where the code runs | loader copy grown to `0xf00`, code at `0x180049bc` copied to RAM; slot-choice call at `0x18004944` redirected | copy length unchanged; code **in place in flash at `0x18008000`**; the **marker compare call `0x18004604`** inside the slot choice becomes `ldr pc` through the unused word `0x200047f8` | keeps the retention-RAM footprint exactly stock (main keeps data at `0x20004F20` and calls `0x2000498c`); a one-word hook needs no copy-length change |
| Cold-start test | DSFR wake flags and `0x20004f20` clear | the same two plus **WRCSR.WOVF clear** | stock main resets through the watchdog on some power-offs (`0x2007805c`), with POWER possibly still held |
| Slot check | P/U ranges with `Umax` = the release's U, plus an LZSS walk | frozen ranges (P in `[0x1000, 0x5EFFF8]`, U in `[0x1000, 0x800000]`) and "the last 32 stream bytes are programmed" | frozen bytes; the stream-end test catches a slot whose write was cut, which a walk does not |
| Marker | erased / programmed by the loader (64 KiB erase) | **never written**: one-boot override | the task prefers no flash writes; see DESIGN.md section 6 for what that costs |
| No key, marked slot bad | tries the other slot | stock behaviour (boots the marked slot) | normal boots must stay exactly stock |

No AB17 instruction, constant or layout was copied; the patch was written from the stock disassembly above.
