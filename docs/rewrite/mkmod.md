# Own module packer: `tools/mkmod_own.py`, `apps/common/mod.ld`

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

`tools/mkmod.py` packs B-ICAT code modules (`.MOD`: the vocoders VOCDEC, AMBE2*, IMBE*, C2ENC). Its header says it is
based on sq6emm's `mkapp.py` (MIT), so `provenance.json` marks it derived. It is replaced by our own packer, written
from our own module loader. As with the app glue (`glue.md`), the format was taken from our code and our build, and
`mkmod.py` was used only as a black box that produced reference files.

| New file | What it is |
|---|---|
| `tools/mkmod_own.py` | ELF -> `.MOD` packer (header, image, typed relocation list, CRC-32) and `check FILE...` (mod.c's checks, with the `mod_load` code each failure gives) |
| `apps/common/mod.ld` | link script for own modules: image at 0, export table as the ELF entry (first in `.rodata`), bss last, ends on 8 |
| `tests/mkmod/run.sh`, `relocate.py`, `modtest_*` | host test: pack, rebase as mod.c does, compare with the same objects linked at 0x20870000; refusals; damaged files |
| `tests/mkmod/build_app.sh`, `modtest_app.c` | emulator test: `MODTEST.APP` loads `MODTEST.MOD` and runs its self-test; `MODT16.APP` shows the -8 |

A module has **no start stub**: `mod.c` calls nothing. It returns `image + entry_off` as a pointer to the module's
export table, a data object the app reads.

## The format (from `bicat/runtime/mod.c`)

Sources: `mod.c` (`x_mod_load`, `thm_movt_get/put`), `loader.c` (`bicat_crc32`), `app_api.h` (`struct
icap_header`), `svc.c` (`x_mod_load` wrapper), `bicat.h` (`bicat_mod_load`), `BICAT.md` "Code modules",
`SIZE_AND_STORAGE.md` 4b, `LESSONS_LEARNED.md` 2026-11-25 (veneers).

```
offset  size  field        mod.c                                           mkmod_own.py writes
     0     4  magic        must be 0x50414349 ("ICAP")                     same
     4     2  abi_version  not read                                        3   (--abi)
     6     2  hdr_size     must be 64 (no 96-byte extension)               64
     8     4  models       not read                                        1   (--models)
    12     4  -            not read                                        0
    16     4  load_size    multiple of 4; image read to 0x20870000         image bytes
    20     4  bss_size     load + bss <= 0x3e000 (248 KB); zeroed          bss end - image
    24     4  entry_off    < load_size; exports = 0x20870000 + entry_off   ELF entry (the export table)
    28     4  reloc_count  load + 4 x count <= 0x3e000                      count
    32     4  stack_size   not read                                        0   (--stack)
    36     4  crc32        zlib CRC-32 over image + relocation list         same
    40    16  name         15 bytes copied to ctl.mod_name                 --name, NUL-padded
    56     4  flags        bit 31 (MODF_TYPED) required                    0x80000000
    60     4  -            not read                                        0
then load_size bytes image (linked at 0), then reloc_count x u32
```

Relocation word: bits 0-29 = image offset (`off + 4 <= load_size`, alignment not checked by mod.c), bits 30-31 =
type:

| Type | mod.c action | ELF relocation (ARM IHI 0044) |
|---|---|---|
| 0 | `*(u32 *)(base + off) += 0x20870000` | R_ARM_ABS32, R_ARM_TARGET1 |
| 1 | Thumb MOVT.W: imm16 (i:imm4:imm3:imm8) `+= 0x2087` | R_ARM_THM_MOVT_ABS |
| 2 | ARM MOVT: imm16 (imm4:imm12) `+= 0x2087` | R_ARM_MOVT_ABS |
| 3 | refused (ICAP_E_ARG) | - |
| none | the low half of a 64 KB-aligned base is 0 | R_ARM_MOVW_ABS_NC, R_ARM_THM_MOVW_ABS_NC |

The relocation list is read to the top of the region (`0x208ae000 - 4 x count`) and applied in any order. The bss
is zeroed after relocation, so it may overlap the list's scratch. The app's own memory starts at the next 64-byte
line after the bss end (`mem`, `mem_size`). The CRC covers image + list exactly as `bicat_crc32` computes it (the
zlib / IEEE polynomial, reflected).

### Packer rules (`mkmod_own.py`)

- Own ELF32 reader (System V gABI ch. 4). Image = the ALLOC/PROGBITS sections at their link addresses, padded to 4.
  Bss = ALLOC/NOBITS after the image, its end rounded to 4. Linked at 0, or the packer stops.
- Every relocation in an ALLOC section is classified. Place-relative types (CALL, JUMP24, THM_CALL, THM_JUMP*, PREL31,
  REL32, MOVW/MOVT_PREL, ...) need nothing. ABS32 / TARGET1 -> type 0, THM_MOVT_ABS -> 1, MOVT_ABS -> 2, MOVW_ABS_NC
  -> none. For MOVW/MOVT the instruction encoding is verified (ARM ARM A8.8.106 / A8.8.105, encodings T3 / T1 and
  A2 / A1). ABS16 / ABS12 / ABS8, RELA and unknown types stop the build with symbol + offset.
- Relocations against an **absolute symbol** (`--defsym`, firmware addresses) are not listed: their linked value is
  final. A place-relative branch to an absolute or undefined symbol is **refused**: it would break when the module
  moves. Unlike `loader.c` for apps, `mod.c` does not test an ABS32 word's value, and S + addend past the module (for
  example `&a[N]` one past an array) is rebased correctly, so the packer accepts it. `check` gives it as a warning.
- **Linker veneers**: a `*_from_arm` / `*_from_thumb` / `*_veneer` symbol whose code is an absolute veneer
  (`ldr pc, [pc, #-4]; .word`, Thumb-2 `ldr.w pc, [pc, #imm]`, Thumb `bx pc` + ARM form) is refused, because
  `--emit-relocs` lists no relocation for its literal (LESSONS_LEARNED 2026-11-25). Link with `-Wl,--pic-veneer`.
- The list is written as **ascending u32 words**: all type-0 entries by offset, then type 1, then type 2. `mod.c`
  does not care about order; this order is what makes the output byte-identical to today's files (measured, see
  below).
- Command line as before: `mkmod_own.py module.elf OUT.MOD --name NAME` (`--abi`, `--models`, `--stack` fill the
  unread fields; defaults 3 / 1 / 0 as in every reference file).

### `mkmod_own.py check FILE...`

Runs `x_mod_load`'s file checks in its order and names the code `mod_load` would return: header (ARG), sizes and
region (ARG), file length (IO, the short read), CRC (IO), each relocation inside the image and of type 0-2 (ARG). Then
it runs checks mod.c does not make (the module would load but run wrongly): ABS32 offsets 4-aligned, every type-1
entry a Thumb MOVT.W, every type-2 entry an ARM MOVT. Warnings cover an ABS32 value or MOVT half past the module
(fine if it is S + addend), a list that is not ascending, and bytes after the list. Exit status 1 if any file
would not load or is wrong.

### Link script (`apps/common/mod.ld`)

Linked at 0, `ENTRY(mod_exports)` (override with `-Wl,--entry=NAME`), `.text`, then `.rodata` with
`KEEP(*(.rodata.mod_exports))` first, then `.data`, then `.bss` ending on 8. `.ARM.exidx/extab`, `.comment`,
`.note*` are discarded. Link `-nostdlib -T mod.ld -Wl,--emit-relocs -Wl,--pic-veneer`, compile `-fno-pic`.
`-mword-relocations` is optional: MOVW/MOVT pairs are rebased. The vocoder modules keep their own `apps/vocoder/mod.ld`
(not opened here). `mod.ld` is for our own modules (the own vocoder `vox_*` modules, FRANKEN per-mode modules).

## `mod_load` error codes (every path)

`bicat_mod_load(name, &exports, &mem, &mem_size)` -> `bicat.h` inline -> `svc.c x_mod_load` -> `mod.c x_mod_load`.

| Code | Where | When |
|---|---|---|
| 0 | mod.c | loaded: `exports` = 0x20870000 + entry_off, `mem` = bss end rounded up to 64 B, `mem_size` = up to 0x208ae000; `ctl.mod_state` 2, `mod_size` = image + bss, `mod_name` = header name |
| **-6 ICAP_E_NOSYS** | bicat.h | the runtime's table has no `mod_load` (B-ICAT API < 3, or plain ICAP) |
| **-1 ICAP_E_ARG** | svc.c | `name`, `exports`, `mem` or `mem_size` is NULL |
| **-8 ICAP_E_BUSY** | mod.c, 1st test | `ctl.heap_t2`: **the calling app's heap is the module region.** loader.c gives the 248 KB tier-2 region as heap to every app with ICAP's classic stack (`--stack` <= 16384) when `t2exec=1`, the full screen is not open, and not in the hfview=A decoder case. Such an app can never load a module. |
| **-5 ICAP_E_PERM** | mod.c | `ctl.mod_t2exec` = 0: BICAT.CFG has no `t2exec=1` |
| **-8 ICAP_E_BUSY** | mod.c | `ctl.scr_on`: the full screen (`bicat_screen_open`) is using the region right now |
| **-6 ICAP_E_NOSYS** | mod.c | `t2_make_exec` failed: MMU not as probed (SCTLR.M off, L1 entry for 0x208xxxxx not the L2 table 0x2084a400, or a tier-2 page not `va|0x133`); the region is not remapped |
| **-3 ICAP_E_IO** | mod.c | `\IC-705\Apps\NAME` does not open (no card, no file; the name is cut after 12 characters) |
| **-3 ICAP_E_IO** | mod.c | header read short |
| **-1 ICAP_E_ARG** | mod.c | magic not "ICAP", `hdr_size` != 64, or flags bit 31 clear (an `.APP`, or an old untyped module) |
| **-1 ICAP_E_ARG** | mod.c | `load_size` not a multiple of 4, `entry_off >= load_size`, image + bss > 248 KB, or image + list > 248 KB |
| **-3 ICAP_E_IO** | mod.c | image or relocation list read short (file truncated); **from here on the old module is gone** (`mod_state` 1) |
| **-3 ICAP_E_IO** | mod.c | **CRC mismatch** (not ARG: a damaged file reads as an I/O problem) |
| **-1 ICAP_E_ARG** | mod.c | a relocation with `off + 4 > load_size` or type 3; the image is partly relocated, unusable |

On any error from the `sd_open` step on, `ctl.mod_state` = 3 (failed); a NOSYS / PERM / BUSY answer leaves it
unchanged. A header-check failure sets state 3 although the previous module's bytes are still intact. `mod.c`
returns no -2, -4, -7 or -9.

**The -8 seen by another agent**: with `t2exec=1` the cause is almost certainly an app built with `--stack 16384` or
less. Reproduced on emulator 15: the same code as `MODTEST.APP` (20 KB stack, loads) packed as `MODT16.APP` with a
16 KB stack answers `mod_load -8`, `ctl.heap_t2` (+0x2f4) = 1, and `ctl.mod_state` / `mod_name[0]` cleared by the
loader. Fix: ask for a stack above 16 KB (e.g. `--stack 20480`). The app then gets the 96 KB window and the carve
heap, and the region stays free for modules. The other -8 is an open full screen: close it, load, and never
keep a module across `screen_open`. `bicat.h`'s comment on `mod_load` names only PERM / IO / ARG and should list
BUSY and NOSYS too (runtime file, left to the lead: comment only).

## Results

### Byte for byte (acceptance 1)

`apps/vocoder/build.sh` (and `build_mbelib.sh`, which packs nothing) are the only build scripts that call
`mkmod.py` (`grep -l`). They were run unchanged as black boxes in a copy of this worktree
(`<work>/wt/mkmod_ref`, removed afterwards) with `MBE=/tmp/fclone/third_party/mbelib-neo
MBEB=/tmp/fclone/build/mbe-arm` (an existing ARM-configured build directory). Run 1: `tools/mkmod.py` replaced by a
shim that logged its arguments and input ELF and then ran the real `mkmod.py` -> reference files. Run 2:
`tools/mkmod.py` replaced by `exec mkmod_own.py "$@"` -> the build itself packed with the new tool.

| Module | Size | Image + bss (of 248 KB) | Exports | Relocs (ABS32 / Thumb MOVT) | CRC | Result |
|---|---|---|---|---|---|---|
| AMBE2 | 152 248 | 151 304 + 23 688 = 174 992 | 0x1ba98 | 220 (188 / 32) | ac7bd65b | **identical** |
| AMBE2D | 126 712 | 125 928 + 23 688 = 149 616 | 0x15958 | 180 (151 / 29) | 1056ed7b | **identical** |
| AMBE2E | 103 060 | 102 348 + 23 676 = 126 024 | 0x14980 | 162 (144 / 18) | 32b36e57 | **identical** |
| IMBE | 159 392 | 158 592 + 5 552 = 164 144 | 0x16d48 | 184 (161 / 23) | 137616a5 | **identical** |
| IMBED | 145 728 | 145 016 + 5 552 = 150 568 | 0x13888 | 162 (140 / 22) | bcc3da7f | **identical** |
| IMBEE | 117 416 | 116 788 + 5 548 = 122 336 | 0x11770 | 141 (127 / 14) | 421d2c04 | **identical** |
| VOCDEC | 179 340 | 178 440 + 34 504 = 212 944 | 0x17c58 | 209 (180 / 29) | d7e1003b | **identical** |
| C2ENC | 8 532 | 8 420 + 20 = 8 440 | 0x1ff4 | 12 (12 / 0) | 19b6e247 | **identical** |

All eight are identical in both runs. The six that ship are also md5-identical to release `20261204-bbb1cc0`
(`SDCARD/IC-705/Apps`). The first try sorted the list by offset alone: same set of words, same image, only the order
(and so the CRC) differed. The references turned out to be in ascending u32 order (type in the top bits). Order is
not read by mod.c; ascending u32 was adopted. No ARM MOVT appears in any vocoder module (they are Thumb).

`mkmod_own.py check` passes on these eight and on all **79 `.MOD` files in `<work>/releases/*`**.

### Host test (`tests/mkmod/run.sh`: PASS)

The test module (Thumb C without `-mword-relocations`, ARM C, ARM asm with an explicit MOVW/MOVT pair and a `b` to
Thumb code, an absolute `--defsym` symbol) is linked twice with `mod.ld`: at 0, packed and rebased by `relocate.py`
(`mod.c`'s relocation code in Python), and at 0x20870000. The two images are **byte-identical** (380 B, relocations 9
ABS32 / 5 Thumb MOVT / 1 ARM MOVT), so all three types, MOVW passthrough, the absolute symbol and the PIC veneer are
right. Refused as required: the absolute veneer (`__mt_thumb_twice_from_arm`, without `--pic-veneer`) and a
`b.w` to a `--defsym` address. `check` answers correctly for a CRC error (IO), a non-module (ARG), a bss too big (ARG), a type-3
entry (ARG), an entry outside the image (ARG), a truncated file (IO) and an unaligned ABS32 (lint).

### Emulator (instance 15, acceptance 3)

Card: release `20261204-bbb1cc0` `SDCARD` (FRANKEN.APP v0.22, `FRNK.CFG voice=1`, BICAT.CFG `t2exec=1`, `tx=0`), all
six `.MOD` replaced by the files the build packed through `mkmod_own.py`, plus `MODTEST.MOD`, `MODTEST.APP` and
`MODT16.APP`. `bicat_ctl` at 0x2036a080: `mod_state` +0x25c, `mod_size` +0x260, `mod_name` +0x264, `heap_t2`
+0x2f4, `app_state` +0x174, fault record +0x388.

| Step | Result |
|---|---|
| `launch 15 MODTEST` | log: `MODTEST: mod_load 0 exports 20870138 mem 20870180+253568 magic ok selftest 0`. Self-test 0 = all seven relocation checks passed on the real loader. Export table in RAM: magic, `add` 0x20870001 / `name` 0x2087001d / `selftest` 0x20870031 (Thumb), `arm_sum` 0x208700c0 (ARM), `counter` 0x2087017c (holds 5 after `add(5)`), `marker` 0x2036a080 (absolute, not rebased). `mod_state` 2, `mod_size` 0x180, name MODTEST (`mkmod_shots/shot_modtest.png`) |
| `launch 15 MODT16` | `MODTEST: mod_load -8`, `heap_t2` = 1 (the -8 reproduced) |
| FRANKEN, 444.925 MHz DUP+, `dmr_clean.wav` (24 kHz golden, main checkout `tests/golden/franken/inputs/24k/`) | log `voice: VOCDEC loaded (all four modes, no swapping)`; `mod_state` 2, `mod_size` 0x33fd0 = 212 944 (= VOCDEC image + bss), name VOCDEC; IDs `9990001 > TG 777`, `9990002 > ID 9990001`, `9990003 > TG 9`, 83 frame lines, FER 0.0 % (`frk_01_dmr.png`) |
| decoded voice (`rec`, speaker = R slot this run) | speech in exactly the three voice calls: 2.2 s (A, 6 superframes), 1.4 s (B, 4), 1.1 s (D, 3), silent during data call C and the gaps; 91 voiced 40 ms frames, pitch median 216 Hz; harmonics and formants in the spectrogram (`emu_dmr_voice.png`). The energy above 4 kHz is the 8 kHz speaker signal held over 6 samples on the 48 kHz link (runs of 1 + 5 samples), not the module |
| EXIT | `app_state` 3 (ended normally), fault record +0x388..+0x39c all zero, VOCDEC still loaded (`frk_02_exit.png`) |

Log: `mkmod_shots/emu_log_261206.txt`. Instance 15 is down.

## Sizes

The packer adds nothing to any binary: the files are identical. Module sizes are in the table above (VOCDEC
212 944 B of the 248 KB region, 40 960 B left for its `mem`). Runtime, apps and RAM are unchanged. Nothing for
`MEMORY_MOVES.md`.

## Clean-room notes

- **Not opened:** `tools/mkmod.py` (run only, through a shim, from a copy), `apps/vocoder/` (build scripts run, no
  file read; the ELF / .MOD outputs were read as data), `apps/franken-verter/`, `<work>/icap-sdk/`, the
  mbelib-neo trees (their paths passed to the build only). No disassembly of any vocoder module or ELF: the packer
  reads only section headers, symbol names / values and relocation records, and the absolute-veneer test looks at
  at most 8 bytes of linker-generated stub at each `*_from_*` symbol (the vocoder ELFs have 0-3 such veneers each,
  all position-independent: none was refused).
- **Read:** `mod.c`, `loader.c`, `svc.c`, `bicat.h`, `bicat_ctl.h`, `cfg.c` (one line), `app_api.h`, our own
  `mkapp_own.py`, `app.ld`, `app_start.S`, `apps/sysmon` and `apps/pocsag` build scripts, `BICAT.md`,
  `SIZE_AND_STORAGE.md`, `LESSONS_LEARNED.md`, `EMU_FARM.md`, `glue.md`, `franken.md` (emulator section),
  `tests/golden/franken/README.md`, `docs/manual/tour.txt` (FRANKEN lines), `REWRITE_PLAN.md`, the brief.
- **Learned from outputs, not code:** the command line (`ELF OUT --name NAME`, from the shim's log), the unread
  header fields' values (3 / 1 / 0 / 0, from the reference headers), and the ascending-u32 order of the list (from
  comparing the reference lists with ours). `mkmod.py`'s stdout printed a relocation-type histogram per module
  (black-box output: it shows the vocoders use ABS32, THM_MOVW/MOVT, CALL, JUMP24, THM_CALL, THM_JUMP24).
- **Seen in passing:** `provenance.json` quotes the first line of `apps/vocoder/mod.ld` ("B-ICAT code module: one image
  linked at 0, relocated by the loader (R_ARM_ABS32 only). Entry = export table.") and notes "9 identical lines"
  for `mkmod.py`. The facts in that line are in `mod.c` / `BICAT.md` already. The compiler's warnings during the black-box build printed two function
  signatures from `apps/common/c2dec.h` / `c2enc.h` (unused `c2dec_1300`, `c2enc_1300`). Nothing of either was used.
- **Incident:** one `grep -- --stack` with the glob `<work>/wt/vocoder/apps/*/build.sh` (looking for
  own apps with a 16 KB stack, for the -8 note) also matched `apps/franken-verter/build.sh` in that worktree and
  printed its packing line (`mkapp.py ... --stack 40960 ... --mode FRNK`). It is a build command, not code. It only
  confirmed what the emulator showed (FRANKEN is a big-stack app, so no heap_t2).
- `grep -l mkmod` over build scripts (as the task asked) printed file names only.

## Not done / follow-ups (lead)

- Point `apps/vocoder/build.sh` at `../../tools/mkmod_own.py` (one path; same arguments). I may not open that file.
  Then `tools/mkrepos.sh` line 167 (copies `mkmod.py` into the SDK repo) and `tools/mkrepo_franken.sh` line 29
  (rewrites the path), then delete `tools/mkmod.py`.
- Comments that still name `tools/mkmod.py`: `bicat/runtime/mod.c` line 1, `bicat/sdk/bicat.h` `mod_load`,
  `BICAT.md`, `SIZE_AND_STORAGE.md` 4b. They were left alone: runtime sources stay bit-for-bit, and the lead edits
  the docs at merge. Add BUSY / NOSYS to the `bicat.h` comment.
- The vocoder modules could move to `apps/common/mod.ld`. That needs their export symbol's name (in their sources) or
  `-Wl,--entry=`. Not done: off limits here.
