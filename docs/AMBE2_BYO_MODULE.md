# AMBE+2 receive: bring your own decoder module

FRANKEN-Verter 2 (from version 2.4) receives DMR, NXDN and YSF DN calls and shows who is calling, but billytech.org
and this repository supply **no AMBE+2 decoder**. To hear the voice of those calls, you supply one: a card module
named `AMBE2RX.MOD` that follows the interface on this page. You are responsible for where your decoder comes from and
for its licence, and for any patent rights that may apply to AMBE+2 where you live.

Without the module nothing changes: the caller, the talk group or destination, the name from your contact file and the
country are shown and logged; the details line says `no voice`, and the log says once per call
`AMBE+2 voice: no decoder module (bring your own)`.

The interface is receive only. It has no encoder entry, and FRANKEN-Verter never loads the module when it transmits.

## What FRANKEN-Verter does with the module

| Step | When | What |
|---|---|---|
| look for it | at start | `voice: VOXIMBE.MOD, AMBE2RX.MOD` in the log when the file is in `\IC-705\Apps\` |
| load and check | the first AMBE+2 voice frame of a call, when the main voice module (`VOXIMBE.MOD`) has no AMBE+2 | B-ICAT's module loader (header, CRC, relocations), then the export table check below; the log shows the module's id (`voice: <id>`) or `AMBE2RX.MOD refused N` |
| decode | every voice frame of a call that is not encrypted | `reset` at the start of each call, `fec72` + `decode49` per 20 ms frame, the 160 samples to the speaker |
| swap back | a P25 or M17 call | B-ICAT holds one module at a time: FRANKEN-Verter loads `VOXIMBE.MOD` again (the first frames after a swap are not played) |
| turn off | 3 failed calls in a row | `AMBE2RX.MOD failed: no voice`; the module is not used again until FRANKEN-Verter restarts |

Encrypted calls never reach the module. B-ICAT needs `t2exec=1` in `BICAT.CFG` for any voice module (the module
region), as for `VOXIMBE.MOD`.

## The interface (ABI 1)

The header is [`apps/common/a2rx_abi.h`](../apps/common/a2rx_abi.h). A module is a B-ICAT code module whose entry is
this export table:

```c
#define A2RX_MAGIC    0x58523241u     /* "A2RX" in memory */
#define A2RX_ABI      1u
#define A2RX_F_RXONLY 1u
#define A2RX_APPMEM   512u
#define A2RX_EF_FEC   1u
struct a2rx_err { int16_t c0, c1, total; uint16_t flags; };
struct a2rx_exports {
    uint32_t magic, abi, size;        /* A2RX_MAGIC, A2RX_ABI, sizeof(struct a2rx_exports) = 60 */
    uint32_t state_size;              /* bytes the module needs at mem */
    uint32_t flags;                   /* A2RX_F_RXONLY, nothing else */
    uint32_t version;                 /* your version, 0x00010000 = 1.0 */
    const char *id;                   /* printable ASCII, 1 to 31 characters */
    int  (*init)(void *mem, uint32_t size);
    void (*reset)(void *state);
    int  (*fec72)(void *state, const uint8_t *air72, uint8_t *bits49, struct a2rx_err *e);
    int  (*decode49)(void *state, const uint8_t *bits49, const struct a2rx_err *e, int16_t *pcm160);
    uint32_t reserved[4];             /* 0 */
};
```

| Entry | Called | Must |
|---|---|---|
| `init(mem, size)` | once after each load | set up the state at `mem` (`size` = what the region has after your module's bss, at least `state_size + A2RX_APPMEM`); 0 = ready, anything else = refused |
| `reset(state)` | at the start of every call | forget the previous call (a fresh call should decode the same way each time) |
| `fec72(state, air72, bits49, e)` | per 72-bit frame (DMR, NXDN, YSF V/D mode 1) | the frame's own error correction: 72 air bits in, 49 parameter bits out (0 / 1, one per byte), `e->c0` / `e->c1` = errors corrected in the first code word / the rest of the protected bits, `e->total` = their sum, `e->flags` = `A2RX_EF_FEC` (bits 8-15 are yours); return `e->total`, or < 0 only for a bad argument (a null pointer) |
| `decode49(state, bits49, e, pcm160)` | per frame, after `fec72`; directly for YSF V/D mode 2 | 160 samples at 8 kHz, signed 16 bit; use `e` for your repeat / mute rules (`e` is what `fec72` filled, unchanged; for YSF V/D mode 2 it is all 0, `flags` 0: no counts); return 160, < 0 on failure |

`fec72` and `decode49` are separate because YSF V/D mode 2 carries the 49 bits already corrected by Yaesu's own
channel coding: FRANKEN-Verter hands those straight to `decode49`.

The checks FRANKEN-Verter makes (`a2rx_check`, the number in `AMBE2RX.MOD refused N`):

| N | Check |
|---|---|
| 1 | `magic` = `A2RX_MAGIC` |
| 2 | `abi` = 1 |
| 3 | `size` = 60 |
| 4 | `flags` = `A2RX_F_RXONLY` exactly (a module that says anything else is refused) |
| 5 | `state_size + A2RX_APPMEM` fits the memory after the module |
| 6 | `init`, `reset`, `fec72`, `decode49` all present |
| 7 | `id`: 1 to 31 printable characters, NUL-ended |
| 8 | `reserved` all 0 |
| 9 | `init` returned non-zero |
| negative | the module loader refused the file (B-ICAT error code: -3 card / CRC, -1 not a module, -5 no module region: `t2exec=1`) |

## Frame bit order per mode

Bits are one per byte (0 or 1) in the order they are transmitted, most significant bit first. A 72-bit frame is passed
exactly as it sits on air after the protocol's own processing (frame position, de-interleaving and descrambling of the
protocol layer); the frame's own interleaving, scrambling and error correction are the module's job in `fec72`.

| Mode | Frames | Where the bits come from |
|---|---|---|
| DMR (ETSI TS 102 361-1) | 3 per voice burst | burst bits 0-71 (frame 1), 72-107 followed by 156-191 (frame 2, around the sync / EMB), 192-263 (frame 3) |
| NXDN (NXDN TS 1-A), 4800 bit/s EHR | 4 per frame (2 per half), or 2 when FACCH1 steals a half | after the frame's PN9 descrambling, frame bits 96-167, 168-239, 240-311, 312-383 |
| YSF DN, V/D mode 1 | 5 per frame, 72 bits | the voice half of each of the 5 blocks: frame bits 240 + 144 k + 72 ... + 143, k = 0..4 |
| YSF DN, V/D mode 2 | 5 per frame, 49 bits (to `decode49`) | Yaesu's voice channel: bits 0-26 sent three times, bits 27-48 once, whitened and interleaved (26 x 4); FRANKEN-Verter undoes all of that (soft majority vote) and hands over the 49 bits |

D-STAR (AMBE, not AMBE+2) goes to the radio's own DV mode, P25 phase 1 (IMBE) and M17 (Codec 2) to `VOXIMBE.MOD`:
neither uses this slot.

## Memory and time

| Item | Limit |
|---|---|
| region | B-ICAT's module region, 248 KB (253 952 B) for image + bss + `state_size` + 512 B for FRANKEN's audio frame (`tools/a2rx_modcheck.py` adds it up) |
| state | inside `state_size` only: nothing may be written past it (the harness checks a guard area) |
| stack | at most 8 KB per call (`A2RX_STACK`); the calls run on FRANKEN-Verter's stack |
| time | a frame is 20 ms of speech; FRANKEN-Verter's receiver runs in the same task, so a decode that takes much over 10 ms on the Cortex-A9 will lose frames |
| no C library | no `malloc`, no files, no printing, no threads: everything comes from `mem`. A static buffer lands in your bss (counts against the region). Floating point is fine (hard float, NEON) |
| calls | never at the same time, never from an interrupt; `init` again after every load (the full screen, SETUP and ABOUT, takes the region, so the module is loaded again afterwards) |

## Building a module with our SDK

Use the Arm GNU toolchain 13.3 (`arm-none-eabi-gcc`), our link script and packer, then check the result:

```sh
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -Os -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors -I apps/common"
arm-none-eabi-gcc $CF -nostdlib -T apps/common/mod.ld -Wl,--emit-relocs -Wl,--pic-veneer -Wl,--no-dynamic-linker \
    my_decoder.c -lgcc -o build/a2rx.elf
python3 tools/mkmod_own.py build/a2rx.elf build/AMBE2RX.MOD --name AMBE2RX
python3 tools/a2rx_modcheck.py build/AMBE2RX.MOD
```

Your source defines the table once, placed first by `mod.ld`:

```c
#include "a2rx_abi.h"
const struct a2rx_exports mod_exports __attribute__((section(".rodata.mod_exports"), used)) = {
    A2RX_MAGIC, A2RX_ABI, sizeof(struct a2rx_exports), sizeof(struct my_state), A2RX_F_RXONLY, 0x00010000u,
    "my decoder 1.0", my_init, my_reset, my_fec72, my_decode49, { 0, 0, 0, 0 }
};
```

The compiler may call `memcpy` / `memset` for structure copies: define them in your module (see
`apps/franken2/test/a2rx_stub.c`). Constructors are not run. `tools/a2rx_modcheck.py` runs the module loader's checks
(`tools/mkmod_own.py check`, what B-ICAT itself tests) and then the export-table checks above, read from the file.

A worked example that builds this way is the stub, `sh apps/franken2/test/build_a2stub.sh`: it plays a tone or
silence and contains no AMBE+2 code; it is for testing the slot only.

Copy the result to the card as `\IC-705\Apps\AMBE2RX.MOD` and set `t2exec=1` in `BICAT.CFG`.

## Test harness on a PC

`apps/franken2/test/a2rx_harness.c` builds your module's source for the PC and runs it the way FRANKEN-Verter does:

```sh
gcc -O2 -fno-tree-loop-distribute-patterns -I apps/common apps/franken2/test/a2rx_harness.c my_decoder.c -lm -o a2rx_harness
./a2rx_harness                    # contract checks with generated frames
./a2rx_harness IN.wav OUT.wav     # + FRANKEN-Verter's receiver over a recording, the speech to OUT.wav
```

The contract checks: the table check, `init`, 1000 random frames through `fec72` + `decode49` (return values, 0 / 1
bits, `e.total`, exactly 160 samples), the YSF V/D mode 2 path without counts, null pointers refused, nothing written
past `state_size`, and (reported, not required) whether a `reset` gives the same samples for the same frames.

With a recording (`IN.wav`: mono 16-bit, 24 kHz or 8 kHz, the FM-D receiver audio as FRANKEN-Verter hears it) the
harness runs FRANKEN-Verter's own receiver (`apps/common/dv_rx.h`), resets your module at each call and writes the
decoded speech of every DMR, NXDN and YSF DN call to `OUT.wav` (8 kHz mono). The stub shows the expected output:

```sh
gcc -O2 -fno-tree-loop-distribute-patterns -I apps/common apps/franken2/test/a2rx_harness.c \
    -DA2RX_STUB_HOST -DA2RX_EXPORTS=a2rx_stub_exports apps/franken2/test/a2rx_stub.c -lm -o a2rx_harness_stub
```

`-DA2RX_EXPORTS=name` names your table when it is not `mod_exports`.
