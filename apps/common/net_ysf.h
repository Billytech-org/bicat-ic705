/* net_ysf.h - BillySpot's YSF gateway: a YSF reflector client (YSFP poll / link, YSFU unlink, YSFD data with the
 * whole 120-byte air frame). Header-only, freestanding.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources: docs/research/billyspot_protocols.md section 2 (reflector README and registry descriptions, an MIT
 * reimplementation's README for sizes, the owner's TH-D74 finding that YSFD carries the air frame). Fields marked
 * YSF_UNCONFIRMED wait for a capture. Own code; no YSFGateway / YSFReflector code was read.
 *
 * YSFD (155): "YSFD" 4 | gateway call 10 | source call 10 | destination call 10 | byte 34 | air frame 120.
 * Byte 34 (YSF_UNCONFIRMED): bits 7-1 frame counter, bit 0 end of transmission. */
#ifndef NET_YSF_H
#define NET_YSF_H
#include "spot_net.h"

#define YSF_PORT     42000u
#define YSF_POLL_LEN 14
#define YSF_DATA_LEN 155
static const struct sl_par YSF_PAR = { 2000u, 5u, 60000u, 5000u };   /* dead 60 s: YSF_UNCONFIRMED              */

struct ysfg {
    struct spot_link L;
    char call[11];
    char refl[11];                          /* the reflector's name from its poll answer                            */
    uint32_t rx_sid, tx_sid; uint8_t rx_fn, tx_fn, rx_active;
    uint32_t n_data_in, n_data_out;
};
static inline int ysfg__ctl(const struct ysfg *g, const char *tag, uint8_t *o) { int n = sn_put(o, tag); sn_field(o + n, g->call, 10, 1); return n + 10; }
static inline void ysfg_init(struct ysfg *g, const char *call)
{ sn_zero(g, (int)sizeof *g); sl_init(&g->L); int i = 0; for (; call[i] && i < 10; i++) g->call[i] = call[i]; g->call[i] = 0; }
static inline int ysfg_start(struct ysfg *g, uint32_t now, uint8_t *out) { sl_start(&g->L, now); g->L.n_tx++; return ysfg__ctl(g, "YSFP", out); }
static inline int ysfg_rx(struct ysfg *g, uint32_t now, const uint8_t *b, int n, uint8_t *out, struct spot_unit *u, int *got)
{
    struct spot_link *L = &g->L; (void)out; *got = 0; L->n_rx++;
    if (n == YSF_POLL_LEN && sn_is(b, n, "YSFP")) {
        sn_unfield(g->refl, b + 4, 10);
        if (L->st == SL_CONNECTING) sl_linked(L, now); else if (L->st == SL_LINKED) L->t_rx = now;
        return 0;
    }
    if (n >= 4 && sn_is(b, n, "YSFD")) {
        if (n != YSF_DATA_LEN) { L->n_bad++; return 0; }
        if (L->st == SL_CONNECTING) sl_linked(L, now);          /* data before the poll answer: the reflector has us */
        if (L->st != SL_LINKED) return 0;
        L->t_rx = now; g->n_data_in++;
        sn_zero(u, (int)sizeof *u);
        u->mode = 4 /* DV_MODE_YSF */;
        sn_unfield(u->scall, b + 14, 10); sn_unfield(u->dcall, b + 24, 10);
        u->seq = (uint8_t)(b[34] >> 1);
        if (!g->rx_active) { g->rx_active = 1; g->rx_sid++; }
        u->sid = g->rx_sid;
        u->type = (b[34] & 1) ? SU_TERM : SU_VOICE;
        if (b[34] & 1) g->rx_active = 0;
        u->n = 120; sn_copy(u->d, b + 35, 120);
        *got = 1; return 0;
    }
    if (n >= 4 && sn_is(b, n, "YSFS")) { if (L->st == SL_LINKED) L->t_rx = now; return 0; }
    L->n_bad++;
    return 0;
}
/* the core says a network call ended without its end flag (silence): the next frame starts a new stream ID */
static inline void ysfg_rx_end(struct ysfg *g) { g->rx_active = 0; }
static inline int ysfg_tick(struct ysfg *g, uint32_t now, uint8_t *out)
{
    switch (sl_tick(&g->L, &YSF_PAR, now)) {
    case 1: case 2: g->L.n_tx++; return ysfg__ctl(g, "YSFP", out);
    case 3: g->L.n_tx++; return ysfg__ctl(g, "YSFU", out);
    default: return 0;
    }
}
static inline int ysfg_stop(struct ysfg *g, uint32_t now, uint8_t *out)
{
    struct spot_link *L = &g->L;
    if (L->st != SL_LINKED && L->st != SL_CONNECTING) { sl_to(L, SL_CLOSED, now); L->why = SL_WHY_USER; return 0; }
    sl_to(L, SL_CLOSING, now); L->why = SL_WHY_USER; L->tries = 1; L->t_sent = now; L->n_tx++;
    return ysfg__ctl(g, "YSFU", out);
}
/* YSFD for an air frame from RF (u->d = 120 bytes); type SU_TERM sets the end bit */
static inline int ysfg_send(struct ysfg *g, const struct spot_unit *u, int idx, uint8_t *out)
{
    if (idx || g->L.st != SL_LINKED || u->n != 120) return 0;
    if (u->sid != g->tx_sid) { g->tx_sid = u->sid; g->tx_fn = 0; }
    int n = sn_put(out, "YSFD");
    sn_field(out + 4, g->call, 10, 1); sn_field(out + 14, u->scall[0] ? u->scall : g->call, 10, 1);
    sn_field(out + 24, u->dcall[0] ? u->dcall : "ALL", 10, 1);
    out[34] = (uint8_t)((g->tx_fn++ & 0x7F) << 1 | (u->type == SU_TERM ? 1 : 0));
    sn_copy(out + 35, u->d, 120); (void)n;
    g->n_data_out++; g->L.n_tx++;
    return YSF_DATA_LEN;
}
#endif
