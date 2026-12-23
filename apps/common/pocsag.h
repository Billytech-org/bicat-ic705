/* POCSAG pager decoder for B-ICAT apps (house style: no libc, no malloc). FM-demodulated audio in (the radio's FM
 * audio at 24 kHz), messages out. Our code, after ITU-R M.584 (POCSAG):
 *   NRZ FSK, 512 / 1200 / 2400 Bd (all three decoded side by side, either polarity); preamble 1010...; batches of a
 *   sync codeword 0x7CD215D8 + 8 frames x 2 codewords; codeword = 21 data bits + BCH(31,21) (x^10+x^9+x^8+x^6+x^5+
 *   x^3+1) + even parity; 1 and 2 bit errors corrected. Address codeword: bit 31 = 0, 18 address bits, 2 function
 *   bits, RIC = address << 3 | frame. Message codewords: bit 31 = 1, 20 data bits; numeric = 4-bit BCD (bit-reversed,
 *   "0123456789*U -)("), alphanumeric = 7-bit ASCII LSB first. Idle 0x7A89C197.
 * Bit timing: per rate a DPLL on the slicer's transitions. Function 3 = alphanumeric, 0 = numeric (the common use);
 * 1 / 2 with message words: whichever reading looks like text.
 *   struct pocsag P; pocsag_init(&P, rate, cb, ctx); pocsag_feed(&P, s, n);   cb(ctx, baud, ric, func, text)
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef APP_POCSAG_H
#define APP_POCSAG_H
#include <stdint.h>

#define PG_SYNC 0x7CD215D8u
#define PG_IDLE 0x7A89C197u
#define PG_TXT  80
typedef void (*pocsag_fn)(void *ctx, int baud, uint32_t ric, int func, const char *text);
struct pg_dec {                                   /* one per bit rate                                              */
    int baud; float spb, ph; int last; uint32_t sr; int state, cw, bits, inv;
    uint32_t ric; int func, have, nmsg; uint32_t msg[64]; int frame; int errs;
};
struct pocsag {
    int rate; float dc, lp, acc, hpf, hi, lo; struct pg_dec d[3];   /* hpf: the radio audio's high-pass corner, Hz (undone) */
    pocsag_fn cb; void *ctx; uint32_t msgs, cws, fixed;
};
static int pg__par(uint32_t v) { v ^= v >> 16; v ^= v >> 8; v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return (int)(v & 1u); }
/* BCH syndrome of the 31 bits above the parity bit: 0 = valid */
static uint32_t pg__syn(uint32_t cw)
{
    uint32_t r = cw >> 1;                                  /* 31 bits: 21 data + 10 check                         */
    for (int i = 30; i >= 10; i--) if (r >> i & 1u) r ^= 0x769u << (i - 10);
    return r & 0x3ffu;
}
/* corrected codeword (*nfix = bits corrected), or 0xffffffff if more than 2 bits are wrong */
static uint32_t pg__fix(struct pocsag *p, uint32_t cw, int *nfix)
{
    *nfix = 0;
    if (!pg__syn(cw)) return (cw & ~1u) | (uint32_t)pg__par(cw & ~1u);
    *nfix = 1;
    for (int i = 1; i < 32; i++) { uint32_t c = cw ^ (1u << i); if (!pg__syn(c)) { p->fixed++; return (c & ~1u) | (uint32_t)pg__par(c & ~1u); } }
    *nfix = 2;
    for (int i = 1; i < 32; i++) for (int j = i + 1; j < 32; j++) { uint32_t c = cw ^ (1u << i) ^ (1u << j); if (!pg__syn(c)) { p->fixed++; return (c & ~1u) | (uint32_t)pg__par(c & ~1u); } }
    return 0xffffffffu;
}
static int pg__near(uint32_t a, uint32_t b) { uint32_t x = a ^ b; int n = 0; while (x) { n++; x &= x - 1; } return n; }
static void pg__flush(struct pocsag *p, struct pg_dec *d)    /* a message ended: decode and report it            */
{
    if (!d->have) return;
    char num[PG_TXT + 1], alp[PG_TXT + 1]; int nn = 0, na = 0, printable = 0;
    static const char DIG[] = "0123456789*U -)(";
    uint32_t acc = 0; int ab = 0;
    for (int k = 0; k < d->nmsg; k++) {
        uint32_t data = d->msg[k] >> 11 & 0xfffffu;          /* 20 bits, first sent = bit 19                     */
        for (int i = 0; i < 5; i++) {                       /* numeric: 4-bit groups, each sent LSB first        */
            uint32_t g = data >> (16 - 4 * i) & 15u, r = (g & 1u) << 3 | (g & 2u) << 1 | (g & 4u) >> 1 | (g & 8u) >> 3;
            if (nn < PG_TXT) num[nn++] = DIG[r];
        }
        for (int i = 19; i >= 0; i--) {                     /* alphanumeric: 7-bit characters, LSB first          */
            acc |= (data >> i & 1u) << ab;
            if (++ab == 7) { char c = (char)acc; if (c && na < PG_TXT) { alp[na++] = (c >= 32 && c < 127) || c == '\n' ? c : '.'; if (c >= 32 && c < 127) printable++; } acc = 0; ab = 0; }
        }
    }
    num[nn] = 0; alp[na] = 0;
    while (nn > 0 && num[nn - 1] == ' ') num[--nn] = 0;
    int alpha = d->func == 3 || (d->func != 0 && na > 0 && printable * 10 >= na * 9);
    p->msgs++;
    if (p->cb) p->cb(p->ctx, d->baud, d->ric, d->func, d->nmsg == 0 ? "(tone only)" : alpha ? alp : num);
    d->have = 0; d->nmsg = 0;
}
static void pg__codeword(struct pocsag *p, struct pg_dec *d, uint32_t cw)
{
    p->cws++;
    if (pg__near(cw, PG_IDLE) <= 2) { pg__flush(p, d); return; }
    int nf; uint32_t c = pg__fix(p, cw, &nf);
    if (c == 0xffffffffu) { d->errs++; return; }
    if (!(c >> 31)) {                                      /* address                                           */
        if (nf > 1) { d->errs++; pg__flush(p, d); return; }   /* a 2-bit "fix" of noise invents pagers: not for addresses */
        pg__flush(p, d);
        d->ric = (c >> 13 & 0x3ffffu) << 3 | (uint32_t)d->frame; d->func = (int)(c >> 11 & 3u); d->have = 1; d->nmsg = 0;
    } else if (d->have && d->nmsg < 64) d->msg[d->nmsg++] = c;
}
static void pg__bit(struct pocsag *p, struct pg_dec *d, int b)
{
    d->sr = d->sr << 1 | (uint32_t)b;
    if (d->state == 0) {                                   /* hunting for the sync word (either polarity)       */
        if (pg__near(d->sr, PG_SYNC) <= 2) { d->state = 1; d->inv = 0; d->cw = 0; d->bits = 0; d->errs = 0; }
        else if (pg__near(~d->sr, PG_SYNC) <= 2) { d->state = 1; d->inv = 1; d->cw = 0; d->bits = 0; d->errs = 0; }
        return;
    }
    if (++d->bits < 32) return;
    d->bits = 0;
    uint32_t w = d->inv ? ~d->sr : d->sr;
    if (d->cw == 16) {                                     /* a batch is over: the next sync, or the end         */
        d->cw = 0;
        if (pg__near(w, PG_SYNC) > 4 || d->errs > 8) { pg__flush(p, d); d->state = 0; }
        return;
    }
    d->frame = d->cw / 2;
    pg__codeword(p, d, w);
    d->cw++;
}
static void pocsag_init(struct pocsag *p, int rate, pocsag_fn cb, void *ctx)
{
    uint8_t *z = (uint8_t *)p; for (uint32_t i = 0; i < sizeof *p; i++) z[i] = 0;
    static const int B[3] = { 512, 1200, 2400 };
    p->rate = rate; p->cb = cb; p->ctx = ctx; p->hpf = 300.f;
    for (int i = 0; i < 3; i++) { p->d[i].baud = B[i]; p->d[i].spb = (float)rate / B[i]; }
}
static void pocsag_feed(struct pocsag *p, const int16_t *s, int n)
{
    for (int k = 0; k < n; k++) {
        /* the radio's audio high-pass (about 300 Hz) makes long runs of equal bits droop toward zero: undo it with the
         * inverse of a first-order high-pass, x + wc * integral(x) (leaky, so no drift) */
        float x = (float)s[k];
        p->acc = p->acc * 0.999f + x;
        float y = x + p->hpf * 6.2831853f / (float)p->rate * p->acc;
        p->lp += (y - p->lp) * 0.35f;                       /* light low-pass against hiss                         */
        /* slice at the middle of the envelope (peaks decay toward the middle): follows the slow wander the inverse
         * filter leaves, which a DC average cannot */
        float mid = 0.5f * (p->hi + p->lo);
        if (p->lp > p->hi) p->hi = p->lp; else p->hi += (mid - p->hi) * 0.0015f;
        if (p->lp < p->lo) p->lo = p->lp; else p->lo += (mid - p->lo) * 0.0015f;
        int v = p->lp > 0.5f * (p->hi + p->lo);
        for (int i = 0; i < 3; i++) {
            struct pg_dec *d = &p->d[i];
            if (v != d->last) {                            /* a transition: pull the bit clock toward mid-bit     */
                float e = d->ph - d->spb * 0.5f;
                d->ph -= e * 0.3f;
                d->last = v;
            }
            d->ph += 1.f;
            if (d->ph >= d->spb) { d->ph -= d->spb; pg__bit(p, d, v); }
        }
    }
}
/* flush messages still open (no more audio) */
static void pocsag_end(struct pocsag *p) { for (int i = 0; i < 3; i++) pg__flush(p, &p->d[i]); }
#endif
