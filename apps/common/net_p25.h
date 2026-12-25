/* net_p25.h - BillySpot's P25 gateway: a P25 reflector client (0xF0 poll / link, 0xF1 unlink, the voice record
 * sequence 0x62..0x73 and 0x80). Header-only, freestanding.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources: docs/research/billyspot_protocols.md section 3. The record ids and the LDU pacing are the owner's TH-D74
 * measurements; the record lengths, the IMBE offsets and the fixed bytes are marked "provenance?" there (P25_LAYOUT
 * below is the one table a capture corrects). Own code; no P25Gateway / P25Reflector code was read.
 *
 * Each record carries one IMBE frame as its 88 information bits (11 bytes); the unit (spot_net.h) carries an LDU's nine
 * of them (99 bytes), so the FEC is the core's job (vox_imbe.h), not the network's. */
#ifndef NET_P25_H
#define NET_P25_H
#include "spot_net.h"

#define P25_PORT   41000u
#define P25_POLL_LEN 11
static const struct sl_par P25_PAR = { 2000u, 5u, 60000u, 5000u };    /* P25_UNCONFIRMED timers                    */

/* P25_LAYOUT (provenance?): length and IMBE offset of the k-th record of an LDU */
static const uint8_t p25_rlen[9] = { 22, 14, 17, 17, 17, 17, 17, 17, 16 };
static const uint8_t p25_roff[9] = { 10, 1, 5, 5, 5, 5, 5, 5, 4 };
static const uint8_t p25_rhead[9] = { 0x02, 0x02, 0x0C, 0x0B, 0x12, 0x64, 0x00, 0x00, 0x80 };   /* record 1 bytes 1-9 */
static const uint8_t p25_rfix[2][3][3] = {                              /* records 6-8 bytes 1-3 (fixed, LDU1 / LDU2) */
    { { 0xF0, 0x9D, 0x6A }, { 0x19, 0xD4, 0x26 }, { 0xE0, 0xEB, 0x7B } },
    { { 0x80, 0x00, 0x00 }, { 0xAC, 0xB8, 0xA4 }, { 0x9B, 0xDC, 0x75 } } };   /* LDU2 record 6 = 0x70: ALGID, KID      */
#define P25_REC_END 0x80
#define P25_END_LEN 17

struct p25g {
    struct spot_link L;
    char call[11];
    char refl[11];
    /* receive: the LDU being assembled */
    uint8_t ldu[99]; uint16_t have; uint8_t cur;          /* cur: 0 none, 0x62 LDU1, 0x6B LDU2                         */
    uint32_t src, dst; uint8_t lcf, algid; uint16_t kid; uint8_t in_call; uint32_t rx_sid;
    uint32_t n_rec_in, n_rec_out, n_ldu_in, n_rec_lost;
};
static inline int p25g__ctl(const struct p25g *g, uint8_t tag, uint8_t *o) { o[0] = tag; sn_field(o + 1, g->call, 10, 1); return P25_POLL_LEN; }
static inline void p25g_init(struct p25g *g, const char *call)
{ sn_zero(g, (int)sizeof *g); sl_init(&g->L); int i = 0; for (; call[i] && i < 10; i++) g->call[i] = call[i]; g->call[i] = 0; g->algid = 0x80; }
static inline int p25g_start(struct p25g *g, uint32_t now, uint8_t *out) { sl_start(&g->L, now); g->L.n_tx++; return p25g__ctl(g, 0xF0, out); }

/* the LDU in g->ldu as a unit */
static inline void p25g__emit(struct p25g *g, struct spot_unit *u)
{
    sn_zero(u, (int)sizeof *u);
    u->mode = 2 /* DV_MODE_P25 */; u->type = SU_VOICE; u->seq = g->cur == 0x6B; u->sid = g->rx_sid;
    u->src = g->src; u->dst = g->dst; if (!u->seq) u->flags |= SUF_LC;
    if (g->algid != 0x80 || g->kid) u->flags |= SUF_ENC;
    u->lost = (uint16_t)(~g->have & 0x1FF); if (u->lost) { u->flags |= SUF_LOST; g->n_rec_lost += (uint32_t)__builtin_popcount(u->lost); }
    u->n = 99; sn_copy(u->d, g->ldu, 99);
    g->n_ldu_in++; g->cur = 0; g->have = 0;
}
static inline int p25g_rx(struct p25g *g, uint32_t now, const uint8_t *b, int n, uint8_t *out, struct spot_unit *u, int *got)
{
    struct spot_link *L = &g->L; (void)out; *got = 0; L->n_rx++;
    if (n < 1) { L->n_bad++; return 0; }
    uint8_t id = b[0];
    if (id == 0xF0 && n == P25_POLL_LEN) {
        sn_unfield(g->refl, b + 1, 10);
        if (L->st == SL_CONNECTING) sl_linked(L, now); else if (L->st == SL_LINKED) L->t_rx = now;
        return 0;
    }
    int k = id >= 0x62 && id <= 0x6A ? id - 0x62 : id >= 0x6B && id <= 0x73 ? id - 0x6B : -1;
    if (k >= 0 || id == P25_REC_END) {
        if (L->st == SL_CONNECTING) sl_linked(L, now);
        if (L->st != SL_LINKED) return 0;
        L->t_rx = now; g->n_rec_in++;
        if (id == P25_REC_END) {
            if (n != P25_END_LEN) { L->n_bad++; return 0; }
            if (g->cur && g->have) { p25g__emit(g, u); *got = 1; g->in_call = 0; return 0; }   /* the last LDU first:
                                                                                 the core gets the end on silence */
            sn_zero(u, (int)sizeof *u); u->mode = 2; u->type = SU_TERM; u->src = g->src; u->dst = g->dst; u->sid = g->rx_sid;
            g->in_call = 0; *got = 1; return 0;
        }
        if (n != p25_rlen[k]) { L->n_bad++; return 0; }
        uint8_t base = id >= 0x6B ? 0x6B : 0x62;
        if (k == 0 || g->cur != base) {
            if (g->cur && g->have) { p25g__emit(g, u); *got = 1; }   /* the previous LDU ends early (its records lost)  */
            g->cur = base; g->have = 0; sn_zero(g->ldu, 99);
            if (!g->in_call) { g->in_call = 1; g->rx_sid++; g->algid = 0x80; g->kid = 0; }
        }
        sn_copy(g->ldu + 11 * k, b + p25_roff[k], 11); g->have |= (uint16_t)(1u << k);
        if (base == 0x62 && k == 2) g->lcf = b[1];
        if (base == 0x62 && k == 3) g->dst = sn_get24(b + 1);
        if (base == 0x62 && k == 4) g->src = sn_get24(b + 1);
        if (base == 0x6B && k == 5) { g->algid = b[1]; g->kid = (uint16_t)(b[2] << 8 | b[3]); }
        if (k == 8 && !*got) { p25g__emit(g, u); *got = 1; }   /* (an early emit above leaves this one pending)  */
        return 0;
    }
    L->n_bad++;
    return 0;
}
static inline void p25g_rx_end(struct p25g *g) { g->in_call = 0; g->cur = 0; g->have = 0; }
static inline int p25g_tick(struct p25g *g, uint32_t now, uint8_t *out)
{
    switch (sl_tick(&g->L, &P25_PAR, now)) {
    case 1: case 2: g->L.n_tx++; return p25g__ctl(g, 0xF0, out);
    case 3: g->L.n_tx++; return p25g__ctl(g, 0xF1, out);
    default: return 0;
    }
}
static inline int p25g_stop(struct p25g *g, uint32_t now, uint8_t *out)
{
    struct spot_link *L = &g->L;
    if (L->st != SL_LINKED && L->st != SL_CONNECTING) { sl_to(L, SL_CLOSED, now); L->why = SL_WHY_USER; return 0; }
    sl_to(L, SL_CLOSING, now); L->why = SL_WHY_USER; L->tries = 1; L->t_sent = now; L->n_tx++;
    return p25g__ctl(g, 0xF1, out);
}
/* record idx (0..8) of an LDU unit, or the end record of a SU_TERM unit */
static inline int p25g_send(struct p25g *g, const struct spot_unit *u, int idx, uint8_t *out)
{
    if (g->L.st != SL_LINKED) return 0;
    if (u->type == SU_TERM) { if (idx) return 0; sn_zero(out, P25_END_LEN); out[0] = P25_REC_END; g->n_rec_out++; g->L.n_tx++; return P25_END_LEN; }
    if (idx > 8 || u->n != 99) return 0;
    int ldu2 = u->seq & 1, len = p25_rlen[idx];
    sn_zero(out, len); out[0] = (uint8_t)((ldu2 ? 0x6B : 0x62) + idx);
    if (idx == 0) sn_copy(out + 1, p25_rhead, 9);
    if (len == 14 || len == 17) out[len - 1] = 0x02;
    if (idx >= 5 && idx <= 7) sn_copy(out + 1, p25_rfix[ldu2][idx - 5], 3);
    if (!ldu2 && idx == 2) { out[1] = 0x00; out[2] = 0x00; }               /* LCF group voice, MFId standard       */
    if (!ldu2 && idx == 3) sn_be24(out + 1, u->dst);
    if (!ldu2 && idx == 4) sn_be24(out + 1, u->src);
    sn_copy(out + p25_roff[idx], u->d + 11 * idx, 11);
    g->n_rec_out++; g->L.n_tx++;
    return len;
}
#endif
