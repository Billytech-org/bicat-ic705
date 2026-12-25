/* net_m17.h - BillySpot's M17 gateway: HOTSPOT's reflector link (m17ip.h, M17 Internet Interface Part II) behind the
 * gateway calls of spot_net.h, and the 54-byte stream packet as a call unit. BillySpot connects with CONN (it relays
 * the handheld into the reflector); listen=1 in the profile keeps LSTN (then nothing goes from RF to the reflector).
 * Header-only, freestanding.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources: m17ip.h (M17 specification Parts I and II). Own code.
 * The link states and reasons of m17ip.h are in the same order as spot_net.h's (SL_* = ML_*), so the core reads
 * g->L like any other gateway's. */
#ifndef NET_M17_H
#define NET_M17_H
#include "spot_net.h"
#include "m17ip.h"

struct m17g {
    struct spot_link L;                     /* a mirror of M for the core and the screen (state, reason, counters)  */
    struct m17_link M;
    uint32_t tx_sid; uint16_t tx_fn;
    uint32_t n_stream_in, n_stream_out, n_crc;
};
static inline void m17g__sync(struct m17g *g)
{
    g->L.st = g->M.st; g->L.why = g->M.why; g->L.t_state = g->M.t_state; g->L.backoff = g->M.backoff; g->L.tries = g->M.tries;
    g->L.n_links = g->M.n_links; g->L.n_lost = g->M.n_lost; g->L.n_ka = g->M.n_ping;
    if (g->M.flags & ML_F_REOPEN) { g->M.flags &= (uint8_t)~ML_F_REOPEN; g->L.flags |= SL_F_REOPEN; }
}
/* -1 when the call cannot be an M17 address, -2 a module outside A-Z */
static inline int m17g_init(struct m17g *g, const char *call, char module, int listen)
{
    sn_zero(g, (int)sizeof *g); sl_init(&g->L);
    uint8_t c6[6];
    if (m17_call_ok(call) || m17_addr_encode(call, c6)) return -1;
    if (module >= 'a' && module <= 'z') module = (char)(module - 32);
    if (module < 'A' || module > 'Z') return -2;
    ml_init(&g->M, c6, module, listen);
    return 0;
}
static inline int m17g_start(struct m17g *g, uint32_t now, uint8_t *out) { int n = ml_start(&g->M, now, out); m17g__sync(g); g->L.n_tx++; return n; }
static inline int m17g_rx(struct m17g *g, uint32_t now, const uint8_t *b, int n, uint8_t *out, struct spot_unit *u, int *got)
{
    int k, r = ml_rx(&g->M, now, b, n <= 64 ? n : 0, out, &k); *got = 0; g->L.n_rx++;
    m17g__sync(g); if (r > 0) g->L.n_tx++;
    if (k == M17K_STREAM && g->M.st == ML_LINKED) {
        struct m17_stream_pkt sp; int e = m17_stream_parse(b, n, &sp);
        if (e == -2) { g->n_crc++; g->L.n_bad++; return r; }
        if (e) return r;
        g->n_stream_in++;
        sn_zero(u, (int)sizeof *u);
        u->mode = 5 /* DV_MODE_M17 */; u->sid = sp.sid; u->seq = (uint8_t)sp.fn;
        u->type = (sp.fn & 0x8000u) ? SU_TERM : SU_VOICE;
        if (m17_type_enc(sp.lsd)) u->flags |= SUF_ENC;
        m17_addr_decode(sp.lsd, u->dcall); m17_addr_decode(sp.lsd + 6, u->scall);
        u->n = 44; sn_copy(u->d, sp.lsd, 28); sn_copy(u->d + 28, sp.pay, 16);
        u->dt = (uint8_t)m17_type_dt(sp.lsd);
        *got = 1;
    } else if (k == M17K_BAD) g->L.n_bad++;
    return r;
}
static inline int m17g_tick(struct m17g *g, uint32_t now, uint8_t *out) { int n = ml_tick(&g->M, now, out); m17g__sync(g); if (n > 0) g->L.n_tx++; return n; }
static inline int m17g_stop(struct m17g *g, uint32_t now, uint8_t *out) { int n = ml_stop(&g->M, now, out); m17g__sync(g); if (n > 0) g->L.n_tx++; return n; }
static inline void m17g_net_down(struct m17g *g, uint32_t now) { ml_net_down(&g->M, now); m17g__sync(g); }
/* one stream packet: u->d = LSD 28 + payload 16 (the core fills the LSD from the RF call), seq = FN */
static inline int m17g_send(struct m17g *g, const struct spot_unit *u, int idx, uint8_t *out)
{
    if (idx || g->M.st != ML_LINKED || g->M.listen || u->n != 44) return 0;
    struct m17_stream_pkt sp;
    if (u->sid != g->tx_sid) { g->tx_sid = u->sid; g->tx_fn = 0; }
    sp.sid = (uint16_t)u->sid; sn_copy(sp.lsd, u->d, 28); sn_copy(sp.pay, u->d + 28, 16);
    sp.fn = (uint16_t)((g->tx_fn++ & 0x7FFFu) | (u->type == SU_TERM ? 0x8000u : 0));
    g->n_stream_out++; g->L.n_tx++;
    return m17_stream_build(&sp, out);
}
#endif
