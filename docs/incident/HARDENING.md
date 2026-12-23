# Hardening the B-ICAT runtime against uninitialised RAM

2026-12-06, branch `rewrite/harden`. Follows the unpublished incident analysis: the owner's IC-705
went black because B-ICAT's `.bss` was not in the image, nothing cleared it, and the TX hook ran from the 250 µs audio
tick on garbage. Fix `1c7955a` put `.bss` into `bicat.bin` as zeros. This page adds four more layers so that the same
class of bug cannot ship again, and records the proof for each one.

Facts about how another project avoids the problem come from [BI1BIF_LEARNINGS.md](BI1BIF_LEARNINGS.md) (their repository has
no licence: facts only, no code). Everything here is our own code.

## Summary

| # | Layer | Where | What it stops |
|---|---|---|---|
| 0 | `.bss` written into the blob as zeros (`1c7955a`) | `bicat/runtime/build.sh` | cold boot and warm restart: the loader writes the zeros on every boot |
| 1 | **Second clear in Icom's start-up table**, before the RTOS and any interrupt | `tools/make_image_own.py` | a blob that lost its `.bss` again (layer 0 broken) |
| 2 | **Ready gate on every hook**: nothing of B-ICAT runs until init has finished | `bicat/runtime/hook.S`, `audio.c`, `crash.c` | any state not yet defined when Icom first calls a hook (from an IRQ, the tick, a task) |
| 3 | **Link-time RAM rule** | `tools/check_ram_rule.py`, run by `build.sh` and `make_image_own.py` | new state placed where nothing defines it (a new NOBITS section, a hard-coded address in an unbacked gap) |
| 4 | **Dirty-RAM unit test** (Unicorn, ~2 s) | `tests/ramtest/ramtest.py`, run by `build.sh` | any of the above, by running Icom's own start-up code and our hooks on `0xA5` / random RAM |
| 5 | **Random-RAM release gate** on the emulator | `tools/gate_randomram.sh`, one line in `tools/mkrelease.sh` | whatever the host test cannot see: the real boot, slot B, standby, power-on, apps |

Runtime size: **88,732 of 89,088 bytes (356 free)**, +4 bytes over `1c7955a` (88,728). The gate and the init cost
448 bytes; building `cfg.c` as Thumb (cold code, once per card read) saved 444.

## 1. Icom's start-up table

Found in our decoded E140 (`build/E140/main.application.bin`, objdump, read only):

- Reset `0x20005060`: caches/MMU off in SCTLR, mode stacks (UND `0x20830e40`, ABT `0x20830d40`, FIQ/IRQ
  `0x20830c40`, SYS `0x20830b40`), three set-up calls (`0x2011c10c`, `0x20124f74`, `0x201256dc`), then
  `blx 0x200052a0` (`__main`). IRQ and FIQ stay masked throughout.
- `0x200052a0` sets SP `0x20830b40` and calls the walker at `0x200052c8` (Thumb). It loads the table start and end
  from the literals at **`0x200052e4` / `0x200052e8`** and, for each 16-byte entry `{src, dst, len, fn}`, calls
  `fn | 1` with `r0 = src, r1 = dst, r2 = len`. Then `blx 0x200052a8` goes on to the RTOS start.
- Routines: `0x200052ec` copies words, `0x200052fc` zeroes words (`while (len) { *dst++ = 0; len -= 4; }`: a length
  that is not a multiple of 4 never ends).
- Stock table at `0x2000530c`, 3 entries:

| src | dst | len | fn | |
|---|---|---|---|---|
| `0x20367e98` | `0x20380000` | `0x1f44` | copy | RW data |
| `0x20369ddc` | `0x20381f44` | `0x4aeefc` | zero | ZI to `0x20830e40` (includes the Tier-0 carve) |
| `0x2084c000` | `0x2084c000` | `0x1a7380` | zero | uncached ZI to `0x209f3380` |

The table **cannot grow in place**: code follows it at `0x2000533c`. `make_image_own.py` therefore moves it to
**`0x20369de0`**, in the zero fill between Icom's image end (`0x20369ddc`) and the blob (`0x2036a000`; nothing
references that fill, checked over the whole stock image), adds a fourth entry and re-points the two literals:

| src | dst | len | fn |
|---|---|---|---|
| 0 | `__bss_start__` (`0x2037d6a8`) | `__bss_end__ - __bss_start__` (`0x23f4`) | `0x200052fc` (Icom's zero routine) |

It costs no runtime space and no code of ours runs at start-up: the walker calls Icom's own routine. BI1BIF also
moved the table (to `0x2037fee0`, 7 entries with their own handlers); we use another place and only Icom's routine.

The builder checks every stock word it replaces (the two literals and the 48 table bytes), that the target area is
zero fill, that the `.bss` range is word aligned and inside the code gap, and that `bicat.bin` covers every ALLOC
section of `bicat.elf` with zero `.bss` bytes. `--elf` defaults to the `bicat.elf` next to `--blob`.
`bicat/make_image.py` (the older builder, still used by `tools/mkrelease.sh`) has a note and none of this.

So `.bss` is zero twice: in the image, and again by Icom's walker before the first interrupt.

## 2. Ready gate

`bicat/runtime/bicat_ready.h`: `BICAT_READY_MAGIC = 0xB1CA7000 | BICAT_RT_VERSION` (`0xB1CA7004`).
`bicat_ready` is a `.bss` word: zero in the image and cleared by the table entry.

`bicat_runtime_init()` (`audio.c`) runs once, from the first receive-audio block (Icom's audio task, RTOS and DSP up):
it clears `.bss` a third time (nothing of ours has run yet), hashes the Icom bindings (`bicat_bind_verify`, moved
here from the block handler), `dmb`, then writes the magic as its **last** store. If the word is ever lost after
that (`ctl.blocks != 0`), init does not run again and B-ICAT stays off: the radio keeps working as stock.

Every hook entry checks the word first; until it equals the magic, each runs only Icom's original path:

| Slot | Hook | Context | Not ready |
|---|---|---|---|
| `0x00` | RX audio | audio task | run init (once), then Icom's callee `0x2010fb38` |
| `0x10` | TX fetch | 250 µs tick | tail-call `0x201f5a00` |
| `0x14` | modulation source | task | Icom's `ldrb r0, [r0, r1]`; also only `bicat_tx_active == 1` counts once ready |
| `0x18` | AF gate | task | Icom's `ldrb r5, [r6, #0x2fc]`, flags kept |
| `0x1c` | mic block | 250 µs tick (SVC) | tail-call `0x200ff8b8` |
| `0x20` | QSO recorder start | task | Icom's `mov r3, #1` |
| `0x24` / `0x28` / `0x2c` | touch / key / key hold | panel task | tail-call `0x20108634` / `0x2007ef78` / `0x2007ee08` |
| `0x30` | CI-V NG | task | tail-call `0x2001afec` |
| `0x34` / `0x38` / `0x3c` | data abort / prefetch abort / undefined | ABT / UND | `bicat_fault_check` returns 0 at once: Icom's handler with all registers |
| `0x40` | IRQ (CPU sampler) | IRQ | straight to Icom's `0x200051c8`, flags kept |

Cost per call: 6 instructions in the assembly hooks (`NOT_READY`: load, load, three `eor`, `eors`) plus the branch,
one shared literal per pool; 5 in C. `bicat_tx_fill` also accepts only `bicat_tx_active == 1`.

## 3. Link-time RAM rule

`tools/check_ram_rule.py` passes only if every RAM address the runtime uses is

- in the loaded image (Icom's image, the zero fill, `bicat.bin` as written), or
- in a range the start-up table copies or zeroes (read from the table the walker will see), or
- in its `ALLOW` list, each with a reason: the app window `0x20831000-0x20849000` (the loader writes the image and
  zeroes the app's bss), Icom's MMU L2 table of the `0x208xxxxx` megabyte (`mod.c`), the RAM lower bound in the CI-V
  DEV range check.

It checks every ALLOC section of `bicat.elf` (so every own variable) and every absolute RAM address in the code:
literal-pool loads (ARM and Thumb) and `movw`/`movt` pairs from `objdump`, plus words in `.data`. The bind-table
addresses (`bicat/bind/bind_table.h`) are tagged in the report; the carve regions of `MEMORY_MOVES.md` all lie in
Icom's second ZI entry. `build.sh` runs it with `--table stock` (Icom's table only, as long as `mkrelease.sh` builds
with `make_image.py`); `make_image_own.py` runs it on the image it built (`--image`).

Current runtime: OK (366 addresses in the image, 63 zeroed, 10 copied, 3 app window, 3 Icom MMU, 2 range ends).

**Second rule (2026-12-07): the RAM must also be ours.** Defined is not enough: the decoder lines sat in RAM Icom
zeroes, so the rule above passed them, but that RAM is Icom's exception-mode stacks (section 7). The tool now also
reads the mode stacks from the reset code of the image it checks (`ldr r0, =top` / `msr CPSR_c, #mode` / `mov sp, r0`
/ `sub r0, r0, #0x100` up to the first `bl`; E140: UND `0x20830d40-0x20830e40`, ABT `-d40`, FIQ/IRQ `0x20830b40-0x20830c40`,
SYS down to Icom's old malloc pool end `0x20830a40`) and fails on

- any own section, `ALLOW` entry, fixed buffer or code address inside those stacks;
- a fixed buffer (`FIXED`: every `#define`d RAM buffer of the runtime with its size, the carve map) outside B-ICAT's
  areas (the Tier-0 carve `0x207f0000-0x20830a40`, the tail `0x20830e40-0x20831000` after Icom's zero fill, the app
  window, tier 2): everything else is Icom-owned; or two fixed buffers that overlap and can be in use together
  (`normal` / `hfA` alternatives may share);
- a code address inside those areas that falls in no fixed buffer (or at the end of one the code uses as a limit,
  `END_REFS`): a new fixed buffer has to be declared, with its size, before the build passes.

On the pre-fix build (`7e76dfe`) it reports `address 0x20830a40 used at 0x20377430, 0x20377ba8, 0x20377cfc, 0x20378e8c
lies in Icom's SYS exception stack 0x20830a40..0x20830b40`; declaring the old placement in `FIXED` reports the overlap
with all five stacks; leaving the new buffer out of `FIXED` reports `0x2082c200 ... in no FIXED buffer`.

## 4. Dirty-RAM unit test

`tests/ramtest/ramtest.py` (Unicorn 2; `pip install --user unicorn` after a container rebuild). For `0xA5`, random
seeds 1-3 and a "warm restart" fill (random, with a stale ready word = magic and `bicat_tx_active = 1` planted), on
the image as the loader leaves it:

1. runs **Icom's own walker** (`0x200052c8`) from the table its pointers name; then every `.bss` byte must be zero and
   `.data` and the control block must equal the image;
2. enters **every hook slot** as Icom would (registers, CPU mode, SPSR, return address): each must touch no B-ICAT
   state except reading the ready word and must reach Icom's original code with Icom's registers (and, where the
   hook promises it, the flags) intact;
3. runs the RX audio slot: init must store the ready word last with the magic, and the whole B-ICAT state must then
   equal what the same init leaves on all-zero RAM.

`--builder old` builds the image the pre-2026-12-06 way; `--image` takes a built `bicat_main.bin`. 1.5 s for all five
fills. `build.sh` runs it after the RAM rule and fails the build on a failure (without Unicorn it only warns).

## 5. Random-RAM release gate

`tools/gate_randomram.sh RELEASE_DIR | UPDATE.dat | FLASH.bin`: per run, a slot-B flash with the marker set over the
factory flash (as Icom's updater leaves the radio), RAM filled at reset (QEMU generic loader at `0x20000000`), the
radio held in standby, then powered on, then the main screen, SYSMON and one more app (NAVTEX, or another app on the
card). A run passes with the main screen up, B-ICAT's task running, both apps at `app_state` 2 with the right file,
no app fault or forced stop, and no PC sample in Icom's abort loop `0x20125798`. Runs: seeds 1, 2, 3 and all `0xFF`.

Emulator gap: the farm's power key does not wake the radio from standby, and its USB stops answering after a few
minutes of standby (`INTENB0` 0 after ~200 s). The gate therefore pulses the key at reset (the radio stays in
standby, power state 4, interrupts and ticks running on the dirty RAM), sets up the USB CDC link at once **without**
CI-V `18 01`, waits `--standby` seconds (default 60; ~3.5 min of standby in all), and powers on with `18 01` over
that link (verified: state 4 -> `FB` -> state 2).

`tools/mkrelease.sh` runs it as its last step (one line, documented in the script header). On failure the release
folder is renamed `<folder>.GATE_FAILED` and the script exits 1.

Boot key (default since 2026-12-08): the gate writes the file's bootstrap into block 0 as Icom's updater does (the
frozen boot-key block `6057284e...` or Icom's; anything else is refused) and boots without the key held, so every
gated release also checks the boot key's normal path on dirty RAM. First boot-key release through the gate:
`20261211-fd2cbb4` (branch `work/bootkeyon`), seeds 1-3 and `0xFF` passed (docs/rewrite/bootkey/DESIGN.md 5b);
after the next merge of main, `mkrelease.sh` itself: `20261211-844e36a`, all four passed. A
screen check that the loaded farm answers late (more than 120 s) is retried instead of ending the gate; the
main-screen limit and the abort-loop check still give the verdict.

## 6. Proof

All runs 2026-12-06. Builds and images stayed in the session scratch folder and `<work>/emufarm/gate/`
(firmware-derived, never committed).

### Host checks

| Build | RAM rule | Unit test |
|---|---|---|
| this branch (all layers) | OK (build, `--table stock`; image, `--image`) | **OK**: 5 fills, 13 hooks Icom-only before init, ready written last, state = reference |
| **old blob** `1c7955a^` (79,528 B, no `.bss`), old builder | **FAILED**: `.bss 0x2037d6a8..0x2037fa98 (9200 B, NOBITS) is neither image nor cleared at start-up; 127 objects there, e.g. ... bicat_tx_active ...` + 43 code addresses | **FAILED (75)**: `.bss` 2300/2300 words garbage after start-up; TX hook **CPU fault at `0x203735b4`** (the radio's faulting PC in `bicat_tx_fill`); every hook touches state; no ready word |

### Each protection on its own (scratch builds with the others reverted)

| Scratch build | RAM rule | Unit test | Shows |
|---|---|---|---|
| A: `.bss` **not** in the blob (objcopy and length check as before `1c7955a`), table entry + gate kept | OK with the builder's table; **FAILED** with Icom's table only | **OK** with `make_image_own` | the table entry alone clears `.bss` before any hook |
| B: table entry reverted (`--builder old`), `.bss` in blob + gate kept | OK | **OK** | the image zeros alone suffice |
| C: gate reverted (`NOT_READY` always "ready", C gates removed), `.bss` + table kept | OK (the rule is about where state lives, not when) | **FAILED (45)**: all 13 hooks touch B-ICAT state before init | the test sees a missing gate even on clean RAM |
| D: gate only (A's blob, old builder: no image zeros, no table entry) | FAILED | **FAILED (20)**: cold fills: hooks stay on Icom's path and init leaves the reference state, but `.bss` is garbage until then; warm-restart fill: the stale ready word lets every hook run, TX hook **faults** | the gate covers cold garbage; only a clear before interrupts covers a warm restart |

### Emulator (instance 17)

`tools/gate_randomram.sh <image>.dat --inst 17 --card releases/20261204-bbb1cc0/SDCARD` (the bbb1cc0 card: every
app). About 10 minutes per run with other instances busy; standby ~220-230 s before power-on in every run.

| Image | seed 1 | seed 2 | seed 3 | all `0xFF` | Gate |
|---|---|---|---|---|---|
| **this branch** (`make_image_own.py`, `.dat` md5 `aa94951884`) | pass: main screen 559 s, SYSMON + NAVTEX, 0 faults | pass (498 s) | pass | pass (548 s) | **PASSED** |
| **old blob** `1c7955a^`, old builder (md5 `c98027fb1c`) | **FROZEN**: every PC sample in Icom's abort loop `0x20125798` right after power-on | **FROZEN** | **FROZEN** | pass | **FAILED** |

In every passing run the power state read 4 (standby) twice before `18 01`, B-ICAT's task ran (id 24), both apps
reached `app_state` 2 and `app_faults` / `app_kills` stayed 0. The old blob behaves as in the incident analysis: random
RAM freezes it at power-on (black screen), the uniform `0xFF` fill boots (run 6 there), so the gate's random seeds
are what catch it. Figure: `hardening_gate_seed1_sysmon.png` (this branch, seed 1, SYSMON after the dirty boot).

## 7. Found, not fixed here

- **Fixed 2026-12-07 (branch `rewrite/digifix`): decoder lines overlapped Icom's exception stacks.** Now 8 x 64 B at
  `0x2082c200-0x2082c400` (carve, after the overlay buffer); the RAM rule refuses the old place (section 3,
  "Second rule"); proof in `docs/MEMORY_MOVES.md` / section 8. Original finding: `digi.c` kept its 16 x 64 B decoder lines at
  `0x20830a40-0x20830e40` ("carve", `MEMORY_MOVES.md` 2026-11-30). Icom's reset code puts its mode stacks exactly
  there: SYS top `0x20830b40`, IRQ/FIQ `0x20830c40`, ABT `0x20830d40`, UND `0x20830e40` (the old heap end
  `0x20830a40` is their bottom). Every lazy-VFP undefined-instruction trap pushes onto the UND stack (B-ICAT's own
  `FAULT_ENTRY` pushes 32 bytes, Icom's handler more), so decoder lines 14-15 can show stray bytes, and an abort
  writes into lines 8-11. The CPU never runs a handler and the decoder at once on these stacks, so the radio is not at
  risk, but the 1 KB should move (the free `0x20830e40-0x20831000` above the stacks holds only 448 B); that needs its
  own change and a `MEMORY_MOVES.md` row. The RAM rule cannot see this: the range is Icom's (zeroed) RAM.
- `tools/mkrelease.sh` still builds the image with `bicat/make_image.py`, so a release made today has layers 0, 2,
  3 and 5 but **not** the start-up table entry (layer 1). Switching the line to `tools/make_image_own.py` (a drop-in,
  already used by `mkrelease_prj.py`) is a one-line change in the shared script, left to the owner / the other
  session. After the switch, `build.sh` can run the rule with `--table builder`.
- The farm still cannot model a real DC-only wake by the power key (gap 7 of the analysis).

## 8. Decoder lines moved off Icom's exception stacks (2026-12-07, branch `rewrite/digifix`)

**Read from E140** (`build/E140/main.application.bin`, objdump, read only): reset `0x20005060` loads `0x20830e40`
(literal `0x200050d0`) and sets SP for UND (`msr CPSR_c, #0xdb`) `0x20830e40`, ABT (`0xd7`) `0x20830d40`, FIQ (`0xd1`)
and IRQ (`0xd2`, `sub r0, r0, #0`) both `0x20830c40`, SYS (`0xdf`) `0x20830b40`; `__main` (`0x200052a0`) sets SYS SP
`0x20830b40` again for the walker. Stacks of 256 B each: UND `0x20830d40-0x20830e40`, ABT `0x20830c40-0x20830d40`,
FIQ/IRQ `0x20830b40-0x20830c40`, SYS below `0x20830b40` (to Icom's old pool end `0x20830a40`). The UND handler
(`0x200050dc`) and the abort handlers (`0x20005150`, `0x20005188`) `srsdb` onto their own mode stack; the IRQ handler
(`0x200051c8`) `srsdb`s to SVC mode and runs there (the SVC stack is not set in the main image).

**Move:** `digi.c` lines 16 x 64 B at `0x20830a40` -> **8 x 64 B at `0x2082c200-0x2082c400`** (the 512 B between the
overlay buffer, 480 x 120 x 2 = 115,200 B from `0x20810000`, and the speaker ring; nothing referenced it). Neither the
208 B left past Icom's zero fill nor the 424 B left in the code gap holds 1 KB; the widest list view shows 6 lines, so 8
keep every visible line. Static asserts pin the place between the overlay end and the speaker ring and `NL >= 6`.
Runtime size unchanged, **88,664 of 89,088 B** (`bicat.bin` md5 `8ebfd6b545`).

| Check | Result |
|---|---|
| `bicat/runtime/build.sh` | RAM rule OK (now with the stack / FIXED checks), RAMTEST OK, CARDFULL PASS |
| `check_ram_rule.py` on the pre-fix build (`7e76dfe`, md5 `c6dba1a365`) | **FAILED**: `address 0x20830a40 used at 0x20377430, 0x20377ba8, 0x20377cfc, 0x20378e8c lies in Icom's SYS exception stack` |
| `check_ram_rule.py --image` on the `make_image_own.py` image (`.dat` md5 `98d4699115`) | OK |
| FT8 on emu18 (that image's flash), USB-D 14.074 MHz, `tests/golden/ft8/inputs/clean/clean_all_msgtypes_p20.wav` padded to 15.0 s and looped on the slot boundary | 22 decodes per slot (all 22 of `expected.json`); after two slots `nlines` = 44: all 8 ring lines are exact `expected.json` messages, printable, NUL-terminated; LIST view shows 6 clean lines (`digifix_ft8_44lines.png`) |
| Same run, the old place `0x20830a40-0x20830e40` (read with `peek`) | not zero: UND stack 20 bytes from `0x20830e14` (old line 15), SYS stack 39 bytes from `0x20830b00` (old line 3) - what the old lines were exposed to |
| `tools/gate_randomram.sh` on that `.dat`, emu17, card `releases/20261207-179ba86/SDCARD` | **PASSED**: seed 1 (main screen 559 s), seed 2 (430 s), seed 3 (584 s), all `0xFF` (708 s); every run SYSMON + NAVTEX running, task 24, 0 app faults, 0 forced stops |

## 9. Per firmware variant (2026-12-08, docs/J140.md)

All layers hold for 705J140 too, with that variant's addresses: the start-up table entry (Icom's J140 table has the
same destinations and lengths; RW source `0x20367b78`, image end `0x20369abc`; the moved table stays at
`0x20369de0`), the ready gate (same hook slots), the RAM rule (`check_ram_rule.py --fw J140`; the reset code and mode
stacks are identical), the dirty-RAM test (`ramtest.py --fw J140`: Icom's J140 walker, all 13 hooks reach J140's
continuations) and the random-RAM gate (`gate_randomram.sh` reads the variant from the `.dat`; abort loop J140
`0x201256b4`). Results: docs/J140.md section 6.
