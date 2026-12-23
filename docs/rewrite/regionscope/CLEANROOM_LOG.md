# Region band plans (J140) and scope auto-level: clean-room log

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

What the build side read and ran for `docs/rewrite/regionscope/SPEC.md`, so that anyone can check that the region
band plans and the scope auto-level in B-ICAT are our own work. The rule for this task: build only from the spec,
our own documents and our own disassembly of Icom's **stock** 705E140 / 705J140 1.40 main images. Nothing of the
third-party IC-705 main-CPU firmware project (github.com/Dfinitski/...), any BI1BIF tree, the
bring-your-own-firmware tree (`<work>/ic705-ic9700-ic905-bring-your-own-firmware`) or any other
firmware-mod source was opened. Our own docs that describe BI1BIF (`docs/COMPETITIVE_BI1BIF.md`,
`docs/BENCH_1V1_BI1BIF.md`) were not opened either: nothing in this task needed them.

## Session a4a45e82, build-side agent, 2026-12-11 (worktree `wt/regionscope`, branch `work/regionscope` from `dae3755`)

### Read: our own documents

| What | Why | Notes |
|---|---|---|
| `docs/rewrite/regionscope/SPEC.md` | the task: goals, UI, facts to verify, acceptance | written by the lead from the third party's *documents*; every address in it treated as unverified |
| `docs/rewrite/LESSONS.md`, `LESSONS_LEARNED.md` (grep: bss, random RAM, farm, J140) | house rules: uninitialised `.bss` incident, random-RAM gate, farm habits, ctl at `0x2036a080`, API numbering on merge | |
| `docs/BICAT.md`, `bicat/runtime/bicat_ctl.h`, `bicat/sdk/bicat.h` (API list) | ctl layout (ends `+0x404`), API 32, hooks | |
| `docs/SCOPE_AND_OVERLAY.md` 1-5 | our sweep pipeline notes (`FUN_200ea874`, `0x203e1bb8`, `0x203ec308`, `0x203ff000`) | reconciled with the converter below |
| `docs/J140.md`, `docs/EMU_FARM.md` (farm, J140, EEPROM) | variants, `fwaddr.py`, J140 on the farm (`qemu-system-arm-subJ`, `--mainwait 2400`) | |
| `docs/GENERAL_COVERAGE.md`, `docs/TRANSMITTER_LIMITS.md` | our earlier E140 notes on the RX / TX list builders (`FUN_200984dc`, `FUN_20098714`, `0x203dabd8`, `0x203dac4c`, option bytes `0x203804c2..c4`) | starting point for part A |
| `docs/rewrite/bootkey/CLEANROOM_LOG.md` | this log's format | |
| `tools/make_image_own.py`, `bicat/runtime/hook.S`, `build.sh`, `bicat.ld`, `cfg.c`, `task.c`, `rxwide.c`, `apps/autoset/autoset.c`, `apps/launch/launch.c` (settings rows) | where hooks, settings and the settings form live | all ours |
| `tools/gate_randomram.sh`, `tools/emu_local.py` (usage, `release_flash`), `emulator/live/mkflash.py` | how to boot our own J140 / E140 images on the farm | ours |

### Read: Icom's stock firmware (our own disassembly, read-only)

Images: `build/E140/main.application.bin` (MD5 `62fbe39f...`) and `build/J140/main.application.bin` (MD5
`c8202dfa...`), both decoded from Icom's official files by our own `tools/bicatpatch`. Tools: `arm-none-eabi-objdump
-D -b binary -marm --adjust-vma=0x20005000`, small Python readers for words / tables (session scratchpad), and a
Ghidra 12.2 headless import of each image (raw binary, ARM:LE:32:v7, base `0x20005000`, no auto-analysis) with our
own script `DecompList.java` (decompile the functions at listed addresses). Findings with addresses: `DESIGN.md`.

| Step | What was looked at | Found (details in DESIGN.md) |
|---|---|---|
| A1 region number | E `0x20098408` and its callers; J `0x200984a0` (objdump, Ghidra) | E: option byte `0x203804c2` bits 1..4 through map `0x2030091c` (`00 01 02 02 03 04 ...`); J: `mov r0,#0; bx lr`; J callers keep r1-r3 across the call |
| A2 list builders | E `0x20098c10` (`0x200984dc` RX, `0x20098714` TX, `0x20098aec` intersect); J `0x20098b50` (`0x20098544`, `0x20098770`, `0x20098a2c`) (Ghidra) | RX list `0x203dabd8` (count `0x203804c0`), TX list `0x203dac4c` (no count, `0xffffffff` end, 0x74-byte copy); option bits used; J builder has no 68 MHz drop; J TX builder widens pairs when c3 bit 0 is clear and appends 2 pairs from RAM `0x203e1db0` |
| A3 per-region tables | pointer tables E RX `0x203008f4` / TX `0x20300908`, J RX `0x20300830` / TX `0x20300844`; list dumps (Python) | J TX regions 1..4 point at empty lists; RX tables equal; E TX region 1 contains 68-74.8 MHz |
| A4 option word | E/J callers of `0x203804c2` (Ghidra), J `0x200990e4`, `0x20098424`, `0x200983c0`, `0x20098434` | read from the settings EEPROM at start, written back when it differs: never called by B-ICAT |
| A5 auto repeater | J `0x2000a67c` / `0x2000a68c` / `0x2000a69c` / `0x2000a8f4` / `0x2000aa34` / `0x2007b0b8`; E `0x2000a5a8` (Ghidra, objdump) | RAM table `0x203870c8` (120 B); factory tables J `0x202d7b4a` (Japan) / `0x202d7ad2` (others) = E `0x202d7c2a` / `0x202d7bb2`; apply needs option c3 bit 6 and setting `+0x52`; Japan table reloaded and written at every start on a region-0 radio |
| A6 duplex offsets | J `0x20099578`, `0x200996f4` and the 11 callers of the copy (objdump, Ghidra); RAM `0x203ebae2` | table J `0x20300aec` = E `0x20300c10` (3 x u32 per region); four copies in the VFO block at `+0xe8`, `+0xf4`, `+0x1e7`, `+0x1f3`; the copy is EEPROM-backed (the triple found in the farm's settings image) |
| A7 TX band edges over CI-V | J `0x20026658` / `0x20026674` (CI-V 1E 00 / 1E 01) | read the TX list `0x203dac4c`: Icom's own report of the TX edges, used for the emulator check |
| B1 sweep converter | E `0x201203b4`, caller `0x20120470` (call `0x201204a8`); J `0x201202d0`, `0x2012038c` (`0x201203c4`) (objdump) | no arguments; REF u16 `0x203e1b30+0x86`, offset REF/5 - 80; raw `0x20498f04` (238 words, bits 8..16 / 17..25), output 475 bytes 0..160 at `0x204992bc`; caller runs when `0x20380bac` [0], [1] = 1 and [6] = 4, clears them and counts in `0x20499498+0x36` |
| B2 REF setter | E `0x20023910` (CI-V 27 19) | REF 0..400 (0.5 dB steps) |

### Ran

| What | Result |
|---|---|
| farm 20 (J140), 21 (E140): our baseline B-ICAT images; option bytes and region poked in RAM, `tools/emu_gdbcall.py` calling the list builders | J with region 1 (USA list from E without 68-74.8 MHz) gives RX / TX lists byte-identical to E with option bits `f1 0f c1`; same for region 2 (`e9 0f c1`) |
| farm 20 / 22 / 23 / 24 (J140, our A image with `region=us` / `eu` / `jp`, baseline image `jp`), 21 (E140) | see DESIGN.md A8 |
| `tests/regionscope/run.sh`, `tests/scopeal/run.sh` | pass |
| Python model of quantile estimators under FT8 coverage (session scratchpad `est.py`) | every quantile / segment estimator biased about +2.4 dB at 38 % coverage: led to the histogram-mode design (DESIGN.md B3) |

Not opened at any time: the third-party firmware-mod sources, BI1BIF trees, the bring-your-own-firmware tree. The spec's
reported addresses were each found again in the stock images above; where they differ, DESIGN.md says so.
