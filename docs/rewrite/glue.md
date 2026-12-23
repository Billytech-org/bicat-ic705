# Own app glue: app header, start stub, link script, packer

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Wave 1 of `docs/REWRITE_PLAN.md`: the four small pieces every `.APP` was built with came from sq6emm's icap-sdk
(`icap.h`, `tools/icap_start.S`, `tools/app.ld`, `tools/mkapp.py`; `bicat/sdk/icap.h` is an identical copy compiled
into the runtime). They are replaced by our own files, written from our own loader and service table:

| New file | Replaces | What it is |
|---|---|---|
| `apps/common/app_api.h` | `icap.h` (apps and, through `bicat.h`, the runtime) | `.APP` header struct, service table (ABI 3, 144 bytes), the three structs it fills, return codes, open modes, app-side wrappers, the shared `icap__svc` pointer |
| `apps/common/app_start.S` | `icap_start.S` | the entry at image offset 0: one VFP instruction, then a tail branch to `app_main` |
| `apps/common/app.ld` | `app.ld` | one image linked at 0: entry, text, rodata, data, then bss (8-byte end) |
| `tools/mkapp_own.py` | `mkapp.py` | ELF -> `.APP` packer (header, image, R_ARM_ABS32 list, CRC-32) and `check` (loader.c's checks on any `.APP`) |

`bicat/sdk/bicat.h` picks the base table: `-DBICAT_OWN_API` (or `app_api.h` included first) -> `app_api.h`,
otherwise the legacy `icap.h`, so apps that are not moved yet (FT4, BBIT, BEAST, CWDX, ...) still build unchanged.
`apps/common/tone.h` and `txmem.h` include `bicat.h` instead of `icap.h` (one switch point).

## The interface (the spec)

All numbers come from our own code: `bicat/runtime/loader.c` (reads the header), `mod.c` (same header for modules),
`digi.c` (the 32-byte extension), `svc.c` (fills the table), and their compiled form. Field **order and offsets** are
not visible in the C source (designated initialisers, `h.field` accesses), so they were measured:

- **Service table:** the 78 words of `bicat_svc_table` in `bicat/runtime/bicat.elf` (as built from `svc.c`), each
  matched to the `svc.c` function symbol or constant it holds. Words 0-35 are the base table, 36 = 'BCAT', 37 = API 28.
- **Header:** `loader.o` reads 64 bytes to the stack and tests each field at a fixed offset (`ldr/ldrh [sp, #off]`);
  `sd_read_all(..., 32)` for the extension when `hdr_size == 96`.
- **Structs:** the stores in `s_mem_info`, `s_radio_state`, `s_clock_now` (`svc.o`).
- **Codes:** the immediate of every error return in `svc.o` (`mvn r0, #k` = -(k+1)), and `s_f_open`'s mode test.
- **Semantics:** the C of `loader.c` / `svc.c` (what is checked, relocated, zeroed, how the entry is called).

### .APP file

```
offset  size  field        value / rule (loader.c)
     0     4  magic        0x50414349 ("ICAP")
     4     2  abi_version  <= 3
     6     2  hdr_size     64, or 96 with the extension
     8     4  models       bit 0 = IC-705 (required)
    12     4  (0)          not read
    16     4  load_size    image bytes, multiple of 4
    20     4  bss_size     zeroed after the image
    24     4  entry_off    < load_size (0 with app.ld)
    28     4  reloc_count  u32 image offsets after the image
    32     4  stack_size   <= 16 KB: classic stack 0x20845000, window 80 KB; <= 64 KB: carved, window 96 KB
    36     4  crc32        CRC-32 (zlib / IEEE) over image + relocation table
    40    16  name         15 characters + NUL
    56     4  flags        bit 0 split image (refused), bit 31 code module (refused by the app loader)
    60     4  (0)          not read
[64    32  extension     only with hdr_size 96: ext[0..4] = decoder mode name, read by digi.c]
 then  load_size bytes image, then reloc_count x u32 offsets of R_ARM_ABS32 words (word += 0x20831000)
```

Loader rules the packer enforces at build time: every offset 4-aligned inside the image, every relocated word's
link-time value <= image + bss (else "bad relocation" on the radio), image + bss inside the window, relocation table
<= 32 KB (96 KB heap - 64 KB largest stack). 2026-12-20: the loader reads the relocation table into the bottom of
the app heap (0x207f8000, zeroed before the app starts), no longer into the window's top; until then image +
relocation table also had to fit the window. File format unchanged.

### Service table (r0 at the entry)

| Offset | Entry | | Offset | Entry |
|---|---|---|---|---|
| 0 | abi_version (3) | | 72 | heap_base |
| 4 | radio_id (0x705) | | 76 | heap_size |
| 8 | fw_build | | 80 | clock_now(struct icap_time *) |
| 12 | size (bytes, with extensions) | | 84 | audio_read(int16_t *, int) |
| 16 | print(const char *) | | 88 | audio_rate() |
| 20 | set_line(int, const char *) | | 92 | decode_out(const char *) |
| 24 | clear() | | 96 | tx_begin() |
| 28 | f_open(name, mode) | | 100 | tx_audio_write(const int16_t *, int) |
| 32 | f_read(fd, buf, len) | | 104 | tx_end() |
| 36 | f_write(fd, buf, len) | | 108-128 | net_status, net_open, net_send, net_recv, net_close, net_error |
| 40 | f_close(fd) | | 132 | popup(text) |
| 44 | sleep_ms(ms) | | 136 | remove(name, flags) |
| 48 | yield() | | 140 | mode(buf, max) |
| 52 | tick_ms() | | 144 | B-ICAT: magic 'BCAT', api_version, probe, ... (`bicat.h`) |
| 56 | mem_info(struct icap_meminfo *) | | | |
| 60 | radio_state(struct icap_radio *) | | | |
| 64 | should_stop() | | | |
| 68 | task_id() | | | |

Structs: `icap_meminfo` = 8 words (app_base, app_limit, image_end, bss_end, stack_lo, stack_hi, free_lo, free_hi);
`icap_radio` = freq_hz, sub_freq_hz, u8 mode, u8 is_tx, u8 reserved[2] (B-ICAT: reserved[0] = PTT source bits);
`icap_time` = u16 year, u8 mon, day, hour, min, sec, wday.
Codes: ARG -1, NOFD -2, IO -3, NAME -4, PERM -5, NOSYS -6, OVERRUN -7, BUSY -8, NONET -9. Open modes READ 0, WRITE 1
(B-ICAT adds APPEND 0x40). Every offset is a `_Static_assert` in `app_api.h`.

Identifiers (`struct icap_svc`, `icap_open`, `ICAP_E_NOSYS`, ...) are the names our runtime and apps already use for
this interface (the names in `svc.c`, `loader.c`, `bicat.h` and the app sources); keeping them keeps every app source
and the runtime unchanged, and ICAP apps stay source-compatible.

### Start stub

`loader.c` creates the app task with `app_trampoline`, which calls `entry(svc)` and ends the app when it returns.
RTX starts that task with the FPU off; Icom's undefined-instruction handler switches VFP on lazily for a VFP
instruction but hangs on a NEON one first (LESSONS_LEARNED 2026-11-25), and the hard-float apps' compiled code may use
NEON for struct copies. So the stub's first instruction is `vmrs r1, fpscr` (a VFP access, harmless result), then
`b app_main` keeps r0 (svc) and lr (back to the trampoline). `app_main` must be ARM: an ARM `b` to Thumb makes ld add
an absolute veneer that `--emit-relocs` does not list (LESSONS_LEARNED 2026-11-30), so the packer refuses any
`*_from_arm` / `*_from_thumb` / `*_veneer` symbol.

### `icap__svc`

The wrappers read the table through one global pointer that `icap_use(svc)` sets. `app_api.h` defines it as a weak,
zero-initialised object: every file may define it, the linker keeps one, and no extra `.c` file or `-fcommon` is
needed. The runtime (which includes the header through `bicat.h`) has always carried such a 4-byte object in its
bss; with an `extern` declaration instead, `bicat.bin` moved by 4-8 bytes in 188 places, with the weak definition it
is bit-identical (measured on the runtime's symbol table, `nm`: `V icap__svc`).

### Link script

Linked at 0, `ENTRY(_app_entry)`, the stub's section first (entry_off 0), then `.text`, `.rodata`, `.data`
(4-aligned), then `.bss` ending on an 8-byte boundary (`mem_info` free_lo starts there; AAPCS stack/heap granularity).
`.ARM.exidx` / `.ARM.extab` (no unwinding in apps), `.comment`, `.note*` are discarded. Build with
`-fno-pic -mword-relocations` (no MOVW/MOVT absolute pairs: the loader rebases whole words only) and
`-Wl,--emit-relocs`.

### Packer (`tools/mkapp_own.py`)

Own ELF32 reader (System V gABI ch. 4). Image = the ALLOC/PROGBITS sections at their link addresses, padded to 4;
bss = ALLOC/NOBITS after it. Relocations: R_ARM_ABS32 and R_ARM_TARGET1 -> the offset list (sorted, unique);
place-relative types (CALL, JUMP24, PC24, REL32, PREL31, THM_CALL, THM_JUMP*, MOVW/MOVT_PREL, ...) need nothing;
anything absolute the loader cannot rebase (MOVW/MOVT_ABS, ABS16/12/8) or unknown stops the build with the place
(symbol + offset). Relocation type numbers: ARM IHI 0044 (ELF for the Arm Architecture) section 5.6. CRC: zlib's
CRC-32, the same polynomial and bit order as `bicat_crc32` in `loader.c`. Same command line as the old tool
(`--name --models --stack --abi`, plus `--mode`), so `build.sh` lines change only in the path.
`mkapp_own.py check FILE...` applies `loader.c`'s checks to finished files (header, model, ABI, window, length, CRC,
every relocation inside the image and pointing into the app).

## Results

### Byte-for-byte against today's files

Reference: the seven `.APP` files of release `20261204-bbb1cc0` (`SDCARD/IC-705/Apps`), identical to the main
checkout's builds of the same commit. Built here with the new glue in a copy of the tree **with `bicat/sdk/icap.h`
deleted** and no icap-sdk path:

| App | Today | Own glue | Result |
|---|---|---|---|
| SYSMON | 24 696 B, crc 56f7d142 | 24 696 B, crc 56f7d142 | **identical file** |
| LAUNCH | 13 056 B, crc 47bbf150 | 13 056 B, crc 47bbf150 | **identical file** |
| NIXIE | image 21 576, 202 relocs | image 21 560, 203 relocs | app code 16 B smaller |
| SSTV | image 33 240, 330 relocs | image 32 968, 328 relocs | 272 B smaller |
| HELL | image 24 168 | image 24 064 | 104 B smaller |
| WEFAX | image 18 472 | image 18 392 | 80 B smaller |
| POCSAG | image 15 212, 104 relocs | image 15 084, 98 relocs | 128 B smaller |

Two whole files identical (header, entry stub, section layout, every relocation, CRC) prove the format, the stub and
the link layout. In the other five, header fields other than `load_size` / `reloc_count` / `crc32` are identical
(bss included). The size differences sit only in functions that call `icap_decode_out`, `icap_clock_now`,
`icap_audio_read` (symbol sizes, `nm -S`; POCSAG `on_msg`, WEFAX `on_line`, both `app_main`): the old header's
bodies for those wrappers are evidently longer than a plain table call. They were not studied (clean room). Ours
call the table entry directly, which is correct on B-ICAT: the runtime always offers the full ABI 3 table (size 312)
and the loader refuses apps that ask for more (`abi_version > 3`), and `svc.c` itself handles NULL / bad arguments.

`mkapp_own.py check` passes on all seven new files and on all 20 `.APP` files of the release (ours and the
third-party decoders), which also checks the checker.

### Runtime

`bicat/runtime/build.sh` now passes `-DBICAT_OWN_API`: `bicat.bin` is **bit-identical** (79 528 B, md5
d9c565c202552503b3999585d9dad586) to the icap.h build and to the main checkout's build, also with `bicat/sdk/icap.h`
deleted. So the runtime no longer compiles any third-party header.

### Emulator (instance 11)

Card: release `20261204-bbb1cc0` `SDCARD` with the seven new `.APP` files swapped in, release firmware, instance 11.
State read from `bicat_ctl` (at `0x2036a080`; `docs/BICAT.md` still says 0x2036a040): `app_state` +0x174 (2 running,
3 ended normally, 4 failed), `app_file` +0x2fc, fault record +0x388..+0x398 (`app_faults`).

| App | How started | Seen running | EXIT | Fault record |
|---|---|---|---|---|
| LAUNCH | MENU > HOMEBREW | tile grid (`launch_run.png`) | - | 0 |
| NIXIE | LAUNCH tile (`app_start`) | radio clock on the tubes (`nixie_run.png`) | back to HOMEBREW, LAUNCH restarted (`nixie_after_exit.png`) | 0 |
| SYSMON | CI-V 12 23 | full screen, stack 992 B / 20 KB, app window 26 / 96 KB (`sysmon_run.png`) | state 3 | 0 |
| HELL | CI-V 12 23 | screen + ABOUT with QR (`hell_run.png`, `hell_about.png`) | state 3 (`hell_after_exit.png`) | 0 |
| POCSAG | CI-V 12 23, 439.9875 FM, `pg.wav` looped | 16 pages, 512 / 1200 / 2400 Bd, 12 corrected (`pocsag_run.png`); `decode_out` lines "POCSAG pages: N" in `LOGS/261205.TXT` | state 3 | 0 |
| SSTV | CI-V 12 23, 14.230 USB, `sstv_r36.wav` | "Received Robot 36, saved SRX001.BMP", colour bars (`sstv_rx_robot36.png`) | state 3 | 0 |
| WEFAX | CI-V 12 23, 8.6801 USB, `wefax24.wav` | phasing, then "chart done: 84 lines -> FAX001.BMP" (`wefax_rx.png`), the same line in `LOGS/261205.TXT` | state 3 | 0 |

`app_faults` stayed 0 for the whole session (about an hour, nine app starts). This covers the code paths that differ
from today's build (`decode_out`, `clock_now`, `audio_read` wrappers), file create / write (SRX001.BMP, FAX001.BMP),
`app_start`, full screen, input, ABOUT. Not exercised: transmit (HELL / SSTV SEND; `tx=0` on the card).
Screenshots: `docs/rewrite/glue_shots/`.

## Sizes

| App | image | bss | image + bss / window | relocs | stack |
|---|---|---|---|---|---|
| SYSMON | 23 760 | 3 432 | 27 192 / 98 304 | 218 | 20 480 |
| NIXIE | 21 560 | 5 520 | 27 080 / 98 304 | 203 | 20 480 |
| SSTV | 32 968 | 43 504 | 76 472 / 98 304 | 328 | 20 480 |
| HELL | 24 064 | 44 736 | 68 800 / 98 304 | 266 | 20 480 |
| WEFAX | 18 392 | 23 192 | 41 584 / 98 304 | 161 | 20 480 |
| POCSAG | 15 084 | 6 924 | 22 008 / 98 304 | 98 | 20 480 |
| LAUNCH | 12 040 | 10 568 | 22 608 / 98 304 | 238 | 20 480 |

The glue itself: stub 8 bytes (2 instructions), `icap__svc` 4 bytes of bss, wrappers inline. RAM unchanged (bss equal
to today's in all seven). No buffer or code moves (nothing for `MEMORY_MOVES.md`).

## Clean-room notes

- **Not opened:** `<work>/icap-sdk/` (any file), `bicat/sdk/icap.h`, `tools/mkmod.py` (derived from
  mkapp.py), the old `icap_start.o` objects and app `.elf` files left in the main checkout (they contain the old
  stub). No disassembly of any old `.APP` image.
- **Read:** our own code and docs (`loader.c`, `mod.c`, `digi.c`, `svc.c`, `bicat.h`, the seven apps, `BICAT.md`,
  `FIRMWARE_API.md`, `APP_RULES.md`, `LESSONS_LEARNED.md`), the compiled runtime (`bicat.elf`, `loader.o`, `svc.o`:
  our code, built by `bicat/runtime/build.sh`), the seven release `.APP` headers (64 bytes each, data) and the
  byte-level comparison results.
- **Learned from outputs, not code:** the bss end on 8 bytes (all reference `image + bss` are multiples of 8), the
  weak `icap__svc` object (runtime symbol table), and that some old wrappers are longer (function sizes only).
- **Seen in passing:** `docs/provenance.json` / `PROVENANCE.md` quote the first comment line of the old stub ("enable
  VFP/NEON lazily the stock way ...") and the old link script ("one image linked at 0, relocated by the loader
  (R_ARM_ABS32 only)"); both facts were already in our own `LESSONS_LEARNED.md` / `loader.c`.
- **Incident:** one recursive `grep -l` over the worktree (looking for own files that name header fields) also scanned
  `bicat/sdk/icap.h` and `tools/mkmod.py` as files; only their names were printed, no content. Later searches used
  explicit lists of own files.
- The legacy runtime build (icap.h, unchanged `build.sh`) was run once as the bit-identity reference; the old app
  glue was never built or run here.

## Not done / follow-ups

- Other apps on the old glue: AUDMON, BBIT, BEAST, CWDX, CWDXSET, FT4, FREEDV, FRANKEN, NAVTEX, JS8, Q65 and the test
  apps. Their own parts can switch the same way (`-DBICAT_OWN_API -I../common`, `app_start.S`, `app.ld`,
  `mkapp_own.py`); the third-party ones go with their rewrites. When none is left, `bicat.h` can drop the `icap.h`
  branch and `bicat/sdk/icap.h` can go.
- `--mode`: only what B-ICAT reads (ext[0..4], the decoder mode name). ICAP's other extension fields (more modes,
  `:usbd` / `:keep`) are not known from our code and are not written.
- `tools/mkmod.py` (derived) is not replaced here; the module format is the same header with flags bit 31 and typed
  relocations (`mod.c`), a separate small task.
- `provenance.json` / `PROVENANCE.md`: new files are own; the lead updates the inventory at merge.
