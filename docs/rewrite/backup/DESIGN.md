# BACKUP: the radio's own storage to the SD card

B-ICAT / BACKUP design, 2026-12-06. Branch `rewrite/backup` (own-code -PRJ line). Owner: Billy G. Alexander.

Goal: every owner makes a verified backup of the IC704 serial flash (16 MiB IS25LP128F) and of the settings EEPROM
from the running radio, onto the SD card, before any risky install. No clip, no PC tool on the radio side.
Nothing on the radio is ever written.

## 1. Where it lives, and why

**`BACKUP.APP`** (an app in MENU > HOMEBREW > UTILITIES) plus a small read-only runtime service, **API 29
`raw_read`** (`bicat/runtime/backup.c`, new file).

- The work that touches Icom's internals (the flash controller, the MMU entry, Icom's EEPROM request block, Icom's
  power state) lives in the runtime, next to the binding checks. `docs/APP_RULES.md`: apps never disable interrupts or
  touch peripherals, MMU or caches. So an app cannot do this itself; it needs the service.
- Everything else (SHA-256, the two passes, files, the manifest, the screen) is in the app. That keeps the runtime
  change small: the code gap had **360 bytes** free. The service is 649 bytes of Thumb code (with the path rule), plus
  two bind entries. To make room, `builtin.c` is now built Thumb (-1,032 bytes), and the mkdir fix saved 272 more. The
  gap now has **908 bytes** free (section 9).
- A built-in screen (the pop-up in `builtin.c`) was the other option. It is not possible without moving buffers out of
  the gap first, and it would put about 4 KB of cold code (SHA-256, UI, state machine) into the fullest memory region
  of the firmware. The app costs nothing until it runs: it uses the 96 KB app window and the app heap.
- Limit to state plainly: the feature exists only once B-ICAT is installed. It cannot protect the *first* install of
  B-ICAT on a stock radio. That needs the clip (`grab_ic704.py`) or a dedicated backup firmware, such as Curium-3391's
  for J140 (section 10). It does protect every later step: B-ICAT updates, the planned key-recovery loader (which
  rewrites the bootstrap, the riskiest write there is), and slot-flag work.

## 2. What is read, and how (read-only)

### 2a. IC704, the 16 MiB serial flash: the memory-mapped read window

Icom's main firmware reads the flash through SPIBSC0's external-address-space window at `0x18000000`. Its
opening-picture writer compares flash with `memcmp(ram, 0x18FC0000 + n, 0x10000)` (705E140 `FUN_200693b0`). The
emulator reports `CMNCR = 0x017F7320` (MD = 0, read mode) and `DRCMR = 0x00EB0000` (quad I/O read) during normal
running.

Icom leaves read mode only inside its own flash writer (our disassembly of 705E140):

| Step | Function | What it does |
|---|---|---|
| enter SPI mode | `FUN_200692f8` | IRQs off: `FUN_201251fc` remaps 64 sections from `0x18000000` with "SPI" attributes, flushes the caches and invalidates the TLB. IRQs on. Then `CMNCR` = `0x81FFF320` (MD = 1). |
| leave | `FUN_20068f50` | clears MD, reprograms DRCR / DRCMR / DRENR. Then, with IRQs off, `FUN_2012528c` restores the read attributes and invalidates the TLB. |
| attributes | `FUN_20124c54` | read mode `(1, 0x20201)`: AP2:AP = 1:11 (read-only), XN = 0. SPI mode `(0x10001, 1)`: AP = 00 (no access), XN = 1. |

So while Icom writes flash, a CPU read of `0x18xxxxxx` takes a permission fault. In normal running the
translation entry for `0x18000000` reads `0x1808DC06` (section, AP = 11, TEX 101, B = 1: cacheable, read-only).

**The guard** (`flash_piece` in `backup.c`). The service copies 1 KiB at a time. For each piece, with IRQs
**disabled**, it checks two things: the L1 entry for `0x18000000` is a readable section at its own address
(`(d & 0xFFF00C03) == 0x18000C02`), and `CMNCR.MD == 0`. Only then does it copy the piece. Afterwards it enables
IRQs again if they were on before. On one core, nothing can switch the controller or the mapping while IRQs are off.
Both of Icom's transitions change the mapping with IRQs off, and the "leave" path clears MD before it restores the
mapping, so the half-configured window always fails the check. If the check fails, the piece waits 10 ms and is tried again. After
about 2 s the service returns `ICAP_E_BUSY`. The longest IRQ-off window is one 1 KiB copy, a few tens of µs on the
radio. The 250 µs audio tick is not missed.

When Icom writes flash in normal use: the opening picture (SET > Display > Opening Message / Picture; region
`0xFC0000-0xFFFFFF`, `FUN_200693b0` / `FUN_2006978c`), and the SD firmware updater (`FUN_2006dab0`). Neither runs
while BACKUP holds the screen. Either way, the guard would make the backup wait, not crash.

Caches: the window is cacheable. Icom cleans and invalidates the data caches on its way *into* SPI mode, so no stale
line survives a write. Our reads never write the region, so no line is ever dirty.

### 2b. The settings EEPROM: Icom's own request block

Hardware (IC-705 service manual, `research_notes/.../service_alignment_storage.md`): two GT24C1024 (2 x 128 KiB,
IC705 and IC706) on RIIC0. Icom's firmware sees one **logical 256 KiB space**:

- `FUN_2005c32c` maps a logical address L to the device address: `(L & 0x3F) + ((L >> 6) & 1) * 0x20000 + (L >> 7) * 0x40`.
  Consecutive 64-byte stripes alternate between the two chips, and bit 17 selects the chip (I2C 0x50/0x51 or
  0x52/0x53, because A16 is in the device address). The emulator models them as four 64 KiB devices at 0x50-0x53
  (`emulator/patches/17`, `21`).
- Icom reads through two paths: `FUN_2005e3d8` (GPIO bit-bang, 65 callers, used by the settings code) and
  `FUN_2005e698` (RIIC0 hardware, ISR-driven). Writes go through `FUN_2005e464`, which marks a 5-tick busy entry per
  chip in `0x20380910`. The hardware driver keeps its state in `0x20399f24` **without a lock**. Calling it from
  another task could interleave with a transfer of Icom's own. **We do not call it.**
- Icom's main loop (`FUN_200d4f00`) calls `FUN_2005e8cc` once per pass. That function serves a request block at
  **`0x20399f78`**: `{u8 state (1 = read, 2 = write), u32 addr, u32 buf, u32 len}`. For state 1 it runs
  `FUN_2005e3d8(addr, buf, len)` and then clears the state. Only `FUN_2005e8cc` and the RIIC init (which zeroes
  it) refer to the block.

**The service** (`BICAT_RAW_EEPROM`) waits until the block is idle. It writes addr, buffer and length, issues a DSB,
sets state = **1**, and polls (5 ms sleeps) until Icom's main task clears the state. Icom's own task therefore does
the read, serialised with every EEPROM access it makes. State 2 (write) is never posted: the source contains no
store of 2 to the block (`apps/backup/test/test_static.py` checks this; `test_path.py` tests the file rule of
section 3). Requests are at most 4 KiB. BACKUP uses 1 KiB, so each main-loop pass is held up only briefly. The binding group `EE` hashes `FUN_2005e8cc`. A different
firmware means `ICAP_E_NOSYS`.

**EEPROM.BIN is the logical image** (256 KiB, the address space Icom's code uses). `verify_backup.py --split` writes
the two physical chip images (`EE_CHIP0.BIN` = I2C 0x50/0x51, even stripes; `EE_CHIP1.BIN` = 0x52/0x53) for a clip
programmer.

**A blank read is caught.** If EEPROM.BIN comes out as one repeated byte, the read path returned nothing. The
manifest then says `result=FLASH_ONLY: EEPROM read as all 0x..`, the screen shows FLASH ONLY in orange, and
`verify_backup.py` reports `EEPROM RESULT: NOT USABLE` (the flash result does not depend on it). **This is what the
emulator gives:** Icom's read path bit-bangs the RIIC0 pins (P1_0 / P1_1 in port mode, `FUN_2005e2dc` /
`FUN_2005d0d0` read SDA from PPR1 bit 1). The emulator models only the RIIC0 peripheral with its at24c devices, not
I2C on GPIO, so the bit-bang reads 0x00. The at24c files in the same run hold 11 794 programmed bytes. On the radio
this is Icom's normal settings read (65 callers). **The EEPROM content is therefore a radio check**, and the
emulator proves only the mechanics.

The EEPROM is live: Icom stores settings when they change. Each 32 KiB chunk is read twice (pass 1, then pass 2
compared with the file). If pass 2 differs, the whole EEPROM pair of passes is repeated, up to 3 attempts, and the
manifest records the attempts. BACKUP holds the full screen, so nobody turns a knob during the copy in normal use.

### 2c. Power

`BICAT_RAW_POWER` returns Icom's own readings, unconverted. The battery path is `FUN_2000c330`, 10 mV units, bound
as `PWR`. The DC-in sense is the raw value at `0x203e1d30 + 0xA2`. The source and the low flag come from
`0x2038715c`: `+0x34 == 2` means battery, `+7 == 5` means DC, and `+0x1A` is Icom's low-voltage flag, which Icom
sets below 6.83 V and clears above 7.78 V (`FUN_2000d448`). BACKUP converts DC with Icom's constants from
`FUN_2000c940`. It **refuses** when Icom's low flag is set, when the battery is below **7.20 V**, when DC is below
**10.50 V**, or when the source is unknown. It checks again before the EEPROM. A power failure cannot hurt the
radio (nothing is written to it). It would leave a backup without `result=GOOD`, and a FAT directory entry that
Icom's file system had not flushed yet.

Emulator: source = battery, 8.30 V (`FUN_2000c330`), DC raw `0x228`. **Radio check pending:** confirm the source
byte and the voltage against Icom's own battery icon / Vd meter.

## 3. Files on the card

```
\IC-705\BACKUP\INDEX.TXT                       one line per run: date, folder, GOOD / FAILED: reason
\IC-705\BACKUP\<YYYYMMDD>_<unit>[_n]\
    FLASH.BIN     16 777 216  IC704 as read (bootstrap, slot A, slot B, marker sector, resources, opening picture)
    EEPROM.BIN       262 144  settings EEPROM, Icom's logical layout
    SHA256.TXT                "<sha256>  FLASH.BIN" / "<sha256>  EEPROM.BIN" (sha256sum -c works), GOOD runs only
    MANIFEST.TXT              key=value, CRLF (below)
```

`<unit>` is a 4-hex-digit fingerprint: SHA-256 of EEPROM logical `0x3FF00-0x3FFFF`, the per-unit touch
calibration area. It is **not** a serial number. No firmware or RAM location of the serial number was found in this
work. `_2` .. `_9` are added when the same unit is backed up again on the same day.

MANIFEST.TXT keys: `format=1`, `tool`, `runtime_api`, `firmware` (ICAP `fw_build`), `date` (radio clock), `unit`,
`folder`, `power`, `slot_marker` (the 16 bytes at `0xBF0000`, hex, plus its meaning), `running_slot` (B if the
marker is `SX4075 V0.10-000`, A if it is erased, per `docs/rewrite/patcher/SPEC.md` 5.4), and then for `flash.` and
`eeprom.`: `file`, `size`, `sha256` (pass 1), `pass2_sha256`, `pass2=identical|DIFFERENT`, `pass2_diff_bytes`,
`attempts`, `ms` (pass 1, pass 2; B-ICAT's audio-clock milliseconds: real time on the radio, far slower than wall time in the
emulator). After those come `eeprom.layout`, `radio_storage_writes=0`, `total_ms`, and
`result=GOOD`, `result=FLASH_ONLY: <reason>` (flash good, EEPROM read blank) or `result=FAILED: <reason>`. A run that failed still writes its manifest (if the card allows it), so
a half-written folder can never pass for a backup.

The runtime's file rule (API 29, `rt_backup_path`): `icap_open("BACKUP\\<folder>\\<file>")` opens below
`\IC-705\BACKUP\`. One or two levels are allowed, segments are 1-15 characters, and read, write and append all
work. BACKUP first appends to `BACKUP\INDEX.TXT`, so that `BACKUP` exists before it writes the run folder.
`sd_create` makes one folder level.

**Folder creation fix (sd.c, gen_bind.py).** B-ICAT's `sd_mkdir` was bound to `FUN_201f28f0`. That is FS request
**0x0E**, which sets an existing entry's attributes from a directory-entry block. It returns 0 for an existing folder
and -5 for a missing one, so B-ICAT never created a folder (`LOGS\` in BICAT.md, and `BACKUP\` here). The first
emulator run failed with "cannot write \IC-705\BACKUP". Icom's own folder set-up (`FUN_200669c4` -> `FUN_200664b8`)
uses **FS request 1**, `FUN_201f2450(path, 0, zeroed 36-byte context)`. The binding now points there and
`mkdir_icom` is three lines (`sd.o` -272 bytes). Two more faults on the same path, both found with GDB: an open in a
missing folder returns **-5**, not -8, so `sd_create` never even tried to make the folder (now: any open failure tries
mkdir once, as `sd_append` already did); and the retry after mkdir used flags `0x8401`, which lack O_CREAT, so it
failed with -5 again (now the same `0x8601` create flags as the first open). Proof: GDB on emulator 19 redirected the old call to request 1 live. It
returned 0, and the following open and seek returned 0. The rebuilt runtime then made `BACKUP\` and the run folder
by itself (section 7).

## 4. The two passes

| Pass | What happens |
|---|---|
| 1 | read 32 KiB (flash: one service call; EEPROM: 32 requests of 1 KiB), SHA-256, write to the card. The slot-marker bytes are kept. A short write means the card is full or failed: stop with "card full? (needs 17 MiB free)". |
| 2 | read the radio again, SHA-256 of the fresh read, read the same 32 KiB back **from the card**, compare byte for byte. Any difference is counted and the first offset is recorded. |

So pass 2 checks two things at once: that the second read of the chip equals the first, and that the card holds what
was sent. Flash: any difference fails the backup ("second read differs"). EEPROM: repeat as in 2b. After every chunk the app sleeps 1 ms, so B-ICAT's own task (same priority) keeps running. EXIT / CANCEL stops
after the current chunk (result FAILED: cancelled). A full card gives a clean FAILED: there is no delete service (ICAP
`remove` is not offered), so the app empties FLASH.BIN and EEPROM.BIN by opening them for writing again (truncate),
which gives the space back. Only then does it write the FAILED manifest. Other failures keep their files for
diagnosis, under a FAILED manifest.

## 5. PC side: `tools/verify_backup.py`

Run `verify_backup.py FOLDER --dat 705E140.dat` (or `--dats DIR`) and read the PASS/FAIL list in its docstring.
The checks are: the manifest is GOOD and identical in both passes; sizes and SHA-256 match the manifest and
SHA256.TXT; the image is not blank; the reset vectors are at 0; the marker sector is the tag + 0xFF or erased, and
agrees with `running_slot`; both slots decode (our own `tools/bicatpatch` LZSS) and show their version strings; the
running slot contains a B-ICAT runtime (`BCAT` at `0x2036a008`); **`flash[0:0x600000]` equals the decoded official
body, so the bootstrap and slot A are factory ("code region matches 705E140.dat")**; and the resources equal the
.dat. The EEPROM SUM8 records at logical `0x3FB47` / `0x3FB51` (Icom's own check, `FUN_2005e518`) are WARN-only.
`RESULT: GOOD DUMP - keep it` appears only when all of the flash checks pass and the code region matches. The EEPROM
checks (manifest GOOD, pass 2 identical, size, SHA-256, not one repeated byte; SUM8 as INFO / WARN) get their own
`EEPROM RESULT: GOOD | NOT USABLE` line and do not change the flash result. restore_slot_a's gate is about IC704 only.
Exit code 0 = both good, 3 = flash GOOD DUMP but EEPROM not usable, 1 = not trustworthy.

### Hand-off to `restore_slot_a.py` (owned by another session; read, not edited)

`restore_slot_a.py` looks in its `--out` folder (default `~/ic704_backup`) for the newest `2*` sub-folder whose
`report.txt` contains `RESULT: GOOD DUMP` **and** `code region matches 705E140.dat`, and which has at least two
`ic704_read*.bin`. The first two must be identical 16 MiB files. It then makes its own offline check (the dump's
`0xBF0000` sector must be the flag + 0xFF) and its live checks against the chip.

```
python3 tools/verify_backup.py  E:\IC-705\BACKUP\20261206_A1B2  --dat 705E140.dat  --gate-out %USERPROFILE%\ic704_backup
python   restore_slot_a.py  --out %USERPROFILE%\ic704_backup        (as before)
```

On the laptop, copy `verify_backup.py` together with the `tools/bicatpatch/` package (it imports our own container
and LZSS code from its own folder) next to `restore_slot_a.py`.

`--gate-out` writes `<out>/<yyyymmdd_hhmmss>_sdbackup/` with `ic704_read1.bin`, `ic704_read2.bin` (both are FLASH.BIN)
and `report.txt` (the full verifier output, with an explanation at the top). It does this only for a GOOD DUMP.
**Read 2 is the same file. The independent second read was made on the radio (pass 2) and is recorded in the
manifest.** That is a different kind of evidence from the clip's two reads over the wire, and the report says so.

What the gate means for an SD backup: restore_slot_a only proceeds if the dump's flag sector is set and equals the
live chip. That holds for a backup made while B-ICAT runs from slot B with the flag set, and nothing changed it
since. A backup from a radio that boots slot A (flag erased) passes as GOOD DUMP, but restore_slot_a stops with
"flag already erased", which is correct for that tool.

## 6. User flow (manual: `docs/manual/BICAT_USER_MANUAL.md` 3r)

MENU > HOMEBREW > UTILITIES > BACKUP. The intro screen shows what will be copied, the space needed and the power
reading. START runs four phases (1/4 reading flash, 2/4 checking flash, 3/4 reading EEPROM, 4/4 checking EEPROM) with
a progress bar, the elapsed time and CANCEL. The result screen shows GOOD with the folder, the first SHA-256 bytes and
the marker and running slot, or FAILED with the reason. BACK returns to the intro, EXIT leaves.
Without `t2exec=1` the app runs in the 480 x 120 panel with the same content (`view.h`).
Since API 30 (card-full protection, `docs/CARD_FULL.md`) START first checks the statistics block and refuses with
"card full: needs 17 MiB, N MiB usable" when less than 17 MiB is free above B-ICAT's reserve; a refusal during the
run says "card full" (`ICAP_E_FULL`). The empty-on-failure path stays. BACKUP.APP changed for this (emulator 17 run).

## 7. Emulator proof (instance 19, random RAM)

**Setup.** The B-ICAT image built from this branch (runtime blob SHA-256 `b9d722e2...`) sits **in slot B with the
marker set**, as Icom's updater places it (`0x600000`, flag at `0xBF0000`). Slot A and the bootstrap are factory
705E140. RAM is filled with random bytes before reset (seed 19, 10 MiB at `0x20000000`, `-device loader`, the method
of the unpublished incident analysis). The card is a 128 MiB image holding the 20261204 release card, this
branch's LAUNCH.APP and BACKUP.APP, and a 96 MiB filler file. About 25 MiB is free: one backup fits and a second does
not. The card has no BACKUP folder. Driver: tap MENU > HOMEBREW > UTILITIES > BACKUP > START, wait for the result,
BACK, START again, EXIT. Check: `apps/backup/test/emu_check.py 19 <scratch>`.

**Results (definitive run, 2026-12-06 22:03-22:25, binaries as committed: runtime `b9d722e2...`, BACKUP.APP
`0d7c4dde...`, LAUNCH.APP `6fbd0de9...`):**

| Check | Result |
|---|---|
| boot with random RAM, slot B | main screen, all 12 binding groups verified (`bind_ok = 0xFFF`, `EE` and `PWR` included) |
| folders on a fresh card | `\IC-705\BACKUP\` and `20261207_5341\` both created by the runtime (the mkdir fix) |
| backup 1 | completed; FLASH.BIN pass 2 **identical**; EEPROM pass 2 identical; result `FLASH_ONLY` (below) |
| **FLASH.BIN vs the emulator's flash image** | **byte for byte equal**: SHA-256 `87c85c26f4fc8b23...0898` both (the image holds Icom's firmware: hashes only, nothing committed) |
| `verify_backup.py --dat 705E140.dat` | 21 PASS. Code region (bootstrap + slot A) = official body, resources = official, slot A stock, slot B holds B-ICAT, marker set, running slot B: **`RESULT: GOOD DUMP`**; `EEPROM RESULT: NOT USABLE` (below) |
| restore_slot_a.py gate | its own `find_good_backup()` (run unchanged from the file) accepts the `--gate-out` export; the dump's flag sector is `SX4075 V0.10-000` + 0xFF, as its offline check wants |
| backup 2 on the nearly full card | `BACKUP FAILED: card full? (needs 17 MiB free)`, partial files emptied (0 bytes), `MANIFEST.TXT` says FAILED, INDEX.TXT line written. Before the emptying was added (run "p"), the full card made Icom's GPS logger stop with its own "SD card full" pop-up. |
| radio afterwards | app faults 0, B-ICAT heartbeat advancing, PC samples spread over Icom's tasks (no abort loop `0x20125798`), CI-V `03` reads 14.100 MHz, `05` sets 14.071 MHz (FB), `03` reads it back; main screen shows 14.071.00 (`img/06_after.png`) |
| EEPROM content | **not provable in the emulator**: EEPROM.BIN is all 0x00 because the emulator does not model Icom's bit-banged read (section 2b); the at24c files hold 11 794 programmed bytes. BACKUP detected it and said `FLASH ONLY` instead of GOOD |

Earlier runs of the same day found the three `sd.c` faults (section 3) and the stale-manifest fields of a failed run.
GDB on the emulator's stub (port 14719) printed the FS results and tested each fix live before the rebuild.

Screenshots (emulator, 480 x 272): `img/01_utilities.png` (the BACKUP tile), `img/02_intro.png`,
`img/03_running.png`, `img/04_result.png`, `img/05_card_full.png`, `img/06_after.png`.

## 8. Timing

Host wall clock, from the START tap to the result screen (the poll has a 10 s step):

| Run | Backup 1 (GOOD) | Backup 2 (card full) |
|---|---:|---:|
| p | 300 s | 31 s |
| q | 224 s | 31 s |
| z (definitive) | 213 s | 20 s |

In run z, FLASH.BIN (16 MiB) was fully written after ~84 s. By ~170 s the flash check had finished and the first
EEPROM chunk was on the card. The EEPROM took the rest. The manifest's `ms` fields are B-ICAT's audio-clock milliseconds. In the emulator under this load that clock
ran ~25x slower than wall time (9.6 s reported), so the emulator's own numbers say nothing about the radio.

**The radio, estimated** (no measurement yet; the real numbers come from the radio test):

| Step | Estimate |
|---|---|
| flash pass 1: 16 MiB memory-mapped quad read (~0.6 s), SHA-256 in C on the 400 MHz Cortex-A9 (~1 s), SD write through Icom's FS (2-5 MB/s, card dependent: 3-8 s) | 5-10 s |
| flash pass 2: read again (~0.6 s), SHA-256 (~1 s), read the file back (2-3 s), compare | 4-5 s |
| EEPROM, each pass: 256 requests of 1 KiB, one per pass of Icom's main loop (~10-15 ms each) plus the bit-banged I2C transfer (no delay loops in `FUN_2005d0d0`) | 4-6 s |
| 1 ms yields, screen updates | ~1 s |
| **total** | **about 20-30 s; up to a minute with a slow card** |

## 9. Size and memory

| Item | Before | After |
|---|---:|---:|
| runtime blob (code gap `0x2036a000-0x2037fc00`, 89 088 B) | 88 728 B (360 free) | 88 180 B (**908 free**) |
| `backup.c` (Thumb -Os: `rt_raw_read` 472 B, `rt_backup_path` 152 B) | - | 649 B |
| `builtin.c` built Thumb instead of ARM (no source change) | 5 692 B | 4 660 B |
| `sd.c` (`mkdir_icom`: FS request 1 instead of a directory scan + request 0x0E) | 2 260 B | 1 988 B |
| bind table | 30 entries | 32 entries (`ee_req_serve`, `batt_10mv`; `sd_mkdir` re-pointed). 32 is the limit: `ctl.bind_bad` is a bit mask, now asserted in `gen_bind.py` |
| `BACKUP.APP` | - | image 23.8 KB + bss 64.9 KB (2 x 32 KiB buffers) = 90.2 KB of the 96 KB big-stack window; stack 20 KB from the app heap |
| `LAUNCH.APP` | 13 056 B | 13 104 B (+1 catalogue entry) |

Memory moves: none. No buffer moved. The buffers are the app's own bss in the app window, which belongs to the
running app.

## 10. Facts from Curium-3391's backup firmware (MIT; read, not run, not copied)

Clone: `<work>/research_thirdparty/curium_backup` (commit `3c443f5`). Used for **facts only**. None of its
code, structure or file names is in this branch. Our addresses are E140 and come from our own disassembly. Theirs are
J140.

| Fact (theirs, J140) | Our use (E140, own analysis) |
|---|---|
| IC704 read through "direct memory-mapped SPIBSC0 XIP read (0x18000000..0x18FFFFFF)" (`docs_technical/ARCHITECTURE_AND_SAFETY.md` 1) | same window. Our guard (MMU entry + CMNCR.MD, IRQs off) is our own, from Icom's `FUN_200692f8` / `FUN_20068f50`. Theirs runs inside the Firmware Update menu, where Icom's flash code is idle. |
| two GT24C1024 EEPROMs, "even / odd 64-byte stripes", 128 KiB each; logical image 256 KiB (README, `tools/reconstruct_eeprom.py` docstring) | the same mapping, read from Icom's `FUN_2005c32c` |
| J140 RIIC0 read `0x2005BCB4`; RAM `0x20399F24` (RIIC0 state) and `0x20399F78` (EEPROM mailbox) (`PORTING_TO_OTHER_REGIONS.md` 2) | same RAM addresses in E140. **We do not call the RIIC0 routine** (it has no lock). We post to the request block that Icom's main task serves (`FUN_2005e8cc`). |
| "Phase 1F SUM8" anchors at logical 0x3FB47 / 0x3FB51 | Icom's `FUN_2005e518` does exactly this check: verify_backup WARN |
| "T28 background EEPROM commit suppression" via `fw_update_in_progress` | not needed: our reads run inside Icom's own task, serialised with its writes |
| TX inhibit flags `0x203806F5/F6` | not used. BACKUP never transmits, and B-ICAT's TX gate is closed while no TX app runs |
| dual-pass SHA-256 per chip; one-shot trigger; sync + unmount + watchdog reboot | our pass 2 also compares the card's copy byte for byte. There is no trigger or reboot: the radio keeps running. |
| WLAN SPI flash (4 MiB, CC3120) and IC553 DSP/FPGA flash (2 MiB) also dumped | **not in this version** (section 11) |
| hardware-verified on JP J140 only; E140 "not yet supported" | this work is E140, emulator only |

## 11. Left to do

- **Radio test** (bench, DC + charged battery): run BACKUP, then `verify_backup.py` against 705E140.dat. Time it.
  Check that the power source and voltage match the radio's own display, and that the IRQ-off copy causes no audio
  click (listen while it reads flash).
- WLAN flash (CC3120, 4 MiB) and IC553 (2 MiB) are not copied. Both need Icom's RSPI routines with the other
  processors held in reset (Curium does this with a reboot afterwards). They are not needed for slot or bootloader
  recovery, which is what this feature is for.
- Serial number: not found. The folder uses a fingerprint.
- `\IC-705\BACKUP\` could also be made by the SD writer (`tools/mkcard.py`), as `LOGS` is.
- A `BACKUP.BIC` tile icon (the launcher shows the monogram "BA").
- ICAP `remove` is not offered: a FAILED run leaves its (emptied, after a full card) files and its manifest. A later
  API could offer delete for the BACKUP folder only.
- A FAILED run that stops before flash offset `0xBF0000` writes `slot_marker=000...0 (UNEXPECTED)` and
  `running_slot=unknown` into its manifest. That is harmless (the result says FAILED), but "not reached" would be
  clearer. Left as is so that the committed binary stays the one proven on the emulator.
- Panel mode (no `t2exec=1`): in the 480 x 120 panel the fourth text line touches the progress bar while running.
  Cosmetic, not yet fixed, so that the committed BACKUP.APP stays the binary proven on the emulator.
- The mkdir fix also lets B-ICAT create `Apps\LOGS\` itself. The `logs_dir` fallback (BICAT.md, API 13) can be
  re-tested on a card without the folder.
