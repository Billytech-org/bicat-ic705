/* a2rx_stub.c - a stub AMBE2RX module for testing FRANKEN-Verter's bring-your-own slot (apps/common/a2rx_abi.h). It
 * contains NO AMBE+2 code: fec72 copies the first 49 of the 72 bits and reports no errors, decode49 plays silence or a
 * 1 kHz tone. It proves the slot (load, ID check, reset, the two calls, the speaker path), nothing about speech.
 *
 *   host:  #define A2RX_STUB_HOST before #include "a2rx_stub.c" (test/fkhost.c, test/a2rx_harness.c): the export
 *          table is a2rx_stub_exports, and the counters in struct a2stub can be read from the state
 *   card:  sh test/build_a2stub.sh -> build/A2STUB_T.MOD (tone) and build/A2STUB_S.MOD (silence); copy one to the card
 *          as AMBE2RX.MOD (emulator slot test)
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdint.h>
#include "a2rx_abi.h"
#ifndef A2RX_STUB_TONE
#define A2RX_STUB_TONE 1
#endif

struct a2stub { uint32_t magic, phase, n_init, n_reset, n_fec, n_dec, n_raw49, n_bad; };
#define A2STUB_MAGIC 0x42545341u

static int st_init(void *mem, uint32_t size)
{
    struct a2stub *s = mem;
    if (!mem || size < sizeof *s) return -1;
    uint32_t n = s->magic == A2STUB_MAGIC ? s->n_init : 0;
    for (uint32_t i = 0; i < sizeof *s; i++) ((uint8_t *)mem)[i] = 0;
    s->magic = A2STUB_MAGIC; s->n_init = n + 1;
    return 0;
}
static void st_reset(void *st) { struct a2stub *s = st; if (s && s->magic == A2STUB_MAGIC) { s->n_reset++; s->phase = 0; } }
static int st_fec72(void *st, const uint8_t *air, uint8_t *b49, struct a2rx_err *e)
{
    struct a2stub *s = st;
    if (!s || s->magic != A2STUB_MAGIC || !air || !b49 || !e) return -1;
    for (int i = 0; i < 72; i++) if (air[i] > 1) { s->n_bad++; return -1; }   /* one bit per byte, 0 / 1 */
    for (int i = 0; i < 49; i++) b49[i] = air[i];
    e->c0 = e->c1 = e->total = 0; e->flags = A2RX_EF_FEC; s->n_fec++;
    return 0;
}
static int st_decode49(void *st, const uint8_t *b49, const struct a2rx_err *e, int16_t *pcm)
{
    static const int16_t sine8[8] = { 0, 5657, 8000, 5657, 0, -5657, -8000, -5657 };   /* 1 kHz at 8 kHz */
    struct a2stub *s = st;
    if (!s || s->magic != A2STUB_MAGIC || !b49 || !e || !pcm) return -1;
    for (int i = 0; i < 49; i++) if (b49[i] > 1) { s->n_bad++; return -1; }
    if (!(e->flags & A2RX_EF_FEC)) s->n_raw49++;
    s->n_dec++;
    for (int i = 0; i < 160; i++) pcm[i] = A2RX_STUB_TONE ? sine8[(s->phase + (uint32_t)i) & 7] : 0;
    s->phase += 160;
    return 160;
}

#ifdef A2RX_STUB_HOST
#define A2STUB_EXPORTS a2rx_stub_exports
#define A2STUB_SECTION
#else
#define A2STUB_EXPORTS mod_exports
#define A2STUB_SECTION __attribute__((section(".rodata.mod_exports"), used))
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
#endif
const struct a2rx_exports A2STUB_EXPORTS A2STUB_SECTION = {
    A2RX_MAGIC, A2RX_ABI, sizeof(struct a2rx_exports), sizeof(struct a2stub), A2RX_F_RXONLY, 0x00010000u,
    A2RX_STUB_TONE ? "A2RX stub 1.0 (tone)" : "A2RX stub 1.0 (silence)",
    st_init, st_reset, st_fec72, st_decode49, { 0, 0, 0, 0 }
};
