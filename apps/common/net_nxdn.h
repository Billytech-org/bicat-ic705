/* net_nxdn.h - BillySpot's NXDN gateway: an NXDN reflector client (NXDNP poll / link with the talk group, NXDNU
 * unlink, NXDND data with the 33-byte network form). Header-only, freestanding.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources: docs/research/billyspot_protocols.md section 4 (xlxd and NXDNReflector READMEs for sizes and port; every
 * layout below is NXDN_UNCONFIRMED or "provenance?" there). Own code; no NXDNGateway / NXDNReflector code was read.
 *
 * NXDNP / NXDNU (17): tag 5 | call 10 | talk group 2.   NXDND (43): "NXDND" | source 2 | destination 2 | flags 1 |
 * the 33-byte form ([0] LICH, [1..4] SACCH 26 bits, [5..32] four 49-bit AMBE+2 parameter sets, no vocoder FEC).
 * BillySpot carries no AMBE+2 code (owner decision 1): the form's voice is handed to the core as it is. */
#ifndef NET_NXDN_H
#define NET_NXDN_H
#include "spot_net.h"

#define NXDN_PORT     41400u
#define NXDN_POLL_LEN 17
#define NXDN_DATA_LEN 43
#define NXDN_FL_GROUP 0x01u                 /* NXDN_UNCONFIRMED                                                    */
#define NXDN_FL_END   0x08u                 /* NXDN_UNCONFIRMED                                                    */
static const struct sl_par NXDN_PAR = { 2000u, 5u, 60000u, 5000u };

struct nxdng {
    struct spot_link L;
    char call[11]; uint16_t tg;
    uint8_t in_call; uint32_t rx_sid, tx_sid;
    uint32_t n_data_in, n_data_out;
};
static inline int nxdng__ctl(const struct nxdng *g, const char *tag, uint8_t *o)
{ int n = sn_put(o, tag); sn_field(o + n, g->call, 10, 1); o[15] = (uint8_t)(g->tg >> 8); o[16] = (uint8_t)g->tg; return NXDN_POLL_LEN; }
static inline void nxdng_init(struct nxdng *g, const char *call, uint16_t tg)
{ sn_zero(g, (int)sizeof *g); sl_init(&g->L); int i = 0; for (; call[i] && i < 10; i++) g->call[i] = call[i]; g->call[i] = 0; g->tg = tg; }
static inline int nxdng_start(struct nxdng *g, uint32_t now, uint8_t *out) { sl_start(&g->L, now); g->L.n_tx++; return nxdng__ctl(g, "NXDNP", out); }
static inline int nxdng_rx(struct nxdng *g, uint32_t now, const uint8_t *b, int n, uint8_t *out, struct spot_unit *u, int *got)
{
    struct spot_link *L = &g->L; (void)out; *got = 0; L->n_rx++;
    if (n == NXDN_POLL_LEN && sn_is(b, n, "NXDNP")) {
        if (L->st == SL_CONNECTING) sl_linked(L, now); else if (L->st == SL_LINKED) L->t_rx = now;
        return 0;
    }
    if (n >= 5 && sn_is(b, n, "NXDND")) {
        if (n != NXDN_DATA_LEN) { L->n_bad++; return 0; }
        if (L->st == SL_CONNECTING) sl_linked(L, now);
        if (L->st != SL_LINKED) return 0;
        L->t_rx = now; g->n_data_in++;
        sn_zero(u, (int)sizeof *u);
        u->mode = 3 /* DV_MODE_NXDN */;
        u->src = (uint32_t)(b[5] << 8 | b[6]); u->dst = (uint32_t)(b[7] << 8 | b[8]);
        if (!(b[9] & NXDN_FL_GROUP)) u->flags |= SUF_PRIV;
        if (!g->in_call) { g->in_call = 1; g->rx_sid++; }
        u->sid = g->rx_sid;
        u->type = (b[9] & NXDN_FL_END) ? SU_TERM : SU_VOICE;
        if (b[9] & NXDN_FL_END) g->in_call = 0;
        u->n = 33; sn_copy(u->d, b + 10, 33);
        *got = 1; return 0;
    }
    L->n_bad++;
    return 0;
}
static inline void nxdng_rx_end(struct nxdng *g) { g->in_call = 0; }
static inline int nxdng_tick(struct nxdng *g, uint32_t now, uint8_t *out)
{
    switch (sl_tick(&g->L, &NXDN_PAR, now)) {
    case 1: case 2: g->L.n_tx++; return nxdng__ctl(g, "NXDNP", out);
    case 3: g->L.n_tx++; return nxdng__ctl(g, "NXDNU", out);
    default: return 0;
    }
}
static inline int nxdng_stop(struct nxdng *g, uint32_t now, uint8_t *out)
{
    struct spot_link *L = &g->L;
    if (L->st != SL_LINKED && L->st != SL_CONNECTING) { sl_to(L, SL_CLOSED, now); L->why = SL_WHY_USER; return 0; }
    sl_to(L, SL_CLOSING, now); L->why = SL_WHY_USER; L->tries = 1; L->t_sent = now; L->n_tx++;
    return nxdng__ctl(g, "NXDNU", out);
}
static inline int nxdng_send(struct nxdng *g, const struct spot_unit *u, int idx, uint8_t *out)
{
    if (idx || g->L.st != SL_LINKED || u->n != 33) return 0;
    sn_put(out, "NXDND");
    out[5] = (uint8_t)(u->src >> 8); out[6] = (uint8_t)u->src; out[7] = (uint8_t)(u->dst >> 8); out[8] = (uint8_t)u->dst;
    out[9] = (uint8_t)(((u->flags & SUF_PRIV) ? 0 : NXDN_FL_GROUP) | (u->type == SU_TERM ? NXDN_FL_END : 0));
    sn_copy(out + 10, u->d, 33);
    g->n_data_out++; g->L.n_tx++;
    return NXDN_DATA_LEN;
}
#endif
