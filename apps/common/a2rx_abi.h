/* a2rx_abi.h - the bring-your-own AMBE+2 receive slot of FRANKEN-Verter 2: the export table of an optional card module
 * AMBE2RX.MOD, its check, and the error counts handed between its two steps. Receive only: the ABI has no encoder entry,
 * and FRANKEN never loads the module on a transmit path. The release carries no such module and no AMBE+2 code; the
 * user supplies the decoder, and its licence is the user's responsibility. Reference: docs/AMBE2_BYO_MODULE.md.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources (own): bicat/runtime/mod.c (x_mod_load: what a module is, the region, the export pointer), apps/common/mod.ld,
 * apps/common/dv_vocoder.h (the voice frames FRANKEN's receiver hands over), apps/common/voxown_mod.h (the pattern of an
 * export table with magic, ABI and state size). Header-only, no libc.
 *
 * Calls, all on FRANKEN's stack (at most A2RX_STACK bytes), never re-entered:
 *   init(mem, size)            once after the load; mem = the region after the module's bss (size >= state_size +
 *                              A2RX_APPMEM: FRANKEN keeps its audio frame there, the module must not write past state_size)
 *   reset(state)               at the start of every call (state = mem)
 *   fec72(state, air, b49, e)  one 72-bit frame as it sits on air (one bit per byte, 0 / 1) -> 49 parameter bits and
 *                              the errors its FEC corrected; returns e->total (>= 0), < 0 only for a bad argument
 *   decode49(state, b49, e, pcm)  49 parameter bits + the error counts -> 160 samples, 8 kHz, signed 16 bit; returns
 *                              160, < 0 on failure (FRANKEN turns the module off after A2RX_MAXFAIL failures in a row)
 * DMR, NXDN and YSF V/D mode 1 frames go through fec72 then decode49; YSF V/D mode 2 carries the 49 bits already
 * corrected by Yaesu's own channel coding and goes to decode49 directly, with e = { 0, 0, 0, 0 } (no FEC counts). */
#ifndef A2RX_ABI_H
#define A2RX_ABI_H
#include <stdint.h>

#define A2RX_NAME     "AMBE2RX.MOD"
#define A2RX_MAGIC    0x58523241u     /* "A2RX" in memory                                                          */
#define A2RX_ABI      1u
#define A2RX_F_RXONLY 1u              /* flags: must be set; every other bit must be 0                             */
#define A2RX_STACK    8192u           /* most stack one call may use                                               */
#define A2RX_MAXFAIL  3
#define A2RX_APPMEM   512u            /* FRANKEN keeps its audio frame after the state: state_size + this must fit  */

#define A2RX_EF_FEC   1u              /* a2rx_err.flags: c0 / c1 are FEC counts of this frame (fec72 set them)      */
struct a2rx_err { int16_t c0, c1, total; uint16_t flags; };   /* c0: first code word, c1: the other protected bits */

struct a2rx_exports {
    uint32_t magic, abi, size;        /* A2RX_MAGIC, A2RX_ABI, sizeof(struct a2rx_exports)                         */
    uint32_t state_size;              /* bytes the module needs at mem                                             */
    uint32_t flags;                   /* A2RX_F_RXONLY                                                             */
    uint32_t version;                 /* the module's own version, e.g. 0x00010000 = 1.0                           */
    const char *id;                   /* printable ASCII, 1 to 31 characters: shown in FRANKEN's log line           */
    int  (*init)(void *mem, uint32_t size);
    void (*reset)(void *state);
    int  (*fec72)(void *state, const uint8_t *air72, uint8_t *bits49, struct a2rx_err *e);
    int  (*decode49)(void *state, const uint8_t *bits49, const struct a2rx_err *e, int16_t *pcm160);
    uint32_t reserved[4];             /* 0                                                                         */
};

/* 0 = usable; else which check failed (FRANKEN prints the number): 1 magic, 2 ABI, 3 size, 4 flags, 5 state does not
 * fit (with A2RX_APPMEM), 6 an entry missing, 7 id, 8 reserved not 0 */
static inline int a2rx_check(const struct a2rx_exports *x, uint32_t memsz)
{
    if (x->magic != A2RX_MAGIC) return 1;
    if (x->abi != A2RX_ABI) return 2;
    if (x->size != sizeof *x) return 3;
    if (x->flags != A2RX_F_RXONLY) return 4;
    if (x->state_size > memsz || memsz - x->state_size < A2RX_APPMEM) return 5;
    if (!x->init || !x->reset || !x->fec72 || !x->decode49) return 6;
    int n = 0;
    if (x->id) while (n < 32 && x->id[n] >= 32 && x->id[n] < 127) n++;
    if (!x->id || n < 1 || n > 31 || x->id[n]) return 7;
    return x->reserved[0] | x->reserved[1] | x->reserved[2] | x->reserved[3] ? 8 : 0;
}
#endif
