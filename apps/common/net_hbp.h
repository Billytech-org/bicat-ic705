/* net_hbp.h - BillySpot's DMR gateway: a Homebrew repeater protocol client in the MMDVM dialect, for BrandMeister,
 * TGIF, FreeDMR, DMR+ (with an options packet) and XLX (and any Homebrew master). Header-only, freestanding.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources: docs/research/billyspot_protocols.md section 1 (the DL5DI specification on the BrandMeister wiki; the
 * owner's DMRD measurements; fields marked there as unconfirmed are flagged HBP_UNCONFIRMED below). Own code; no
 * MMDVMHost / DMRGateway code was read. SHA-256: sha256.h (FIPS 180-4).
 *
 * Login: RPTL -> RPTACK+salt -> RPTK sha256(salt+password) -> RPTACK -> RPTC (302 B) -> RPTACK -> [RPTO -> RPTACK]
 * -> LINKED; RPTPING every 5 s, lost after 60 s without a reply; RPTCL at exit. MSTNAK on the key = password refused
 * (retry once a minute, REFUSED after three). DMRD 53 bytes both ways (55 accepted). */
#ifndef NET_HBP_H
#define NET_HBP_H
#include "spot_net.h"
#include "sha256.h"

#define HBP_PORT        62031u
#define HBP_DMRD_LEN    53
#define HBP_RPTC_LEN    302
#define HBP_SLOTS_DMO   '4'                 /* HBP_UNCONFIRMED: the "slots" byte of a simplex hotspot             */
static const struct sl_par HBP_PAR = { 3000u, 5u, 60000u, 5000u };

struct hbp_cfg {
    uint32_t id;                            /* repeater ID: dmrid x 100 + essid, or dmrid                          */
    const char *call;
    uint32_t rx_hz, tx_hz; int power, cc;
    const char *lat, *lon, *loc, *desc, *url, *sw, *pkg;
    int height;
    const char *options;                    /* "" = no RPTO                                                         */
    const char *password;                   /* owned by the app (BILLYSPT.KEY, wiped at exit); never logged         */
};
struct hbp {
    struct spot_link L;
    const struct hbp_cfg *c;
    uint8_t salt[4];
    uint32_t tx_sid; uint8_t tx_seq;        /* our transmission: stream ID and sequence                             */
    uint32_t n_dmrd_in, n_dmrd_out, n_short;
};

static inline int hbp__tag_id(uint8_t *o, const char *tag, uint32_t id) { int n = sn_put(o, tag); sn_be32(o + n, id); return n + 4; }
static inline int hbp_pkt_rptc(const struct hbp_cfg *c, uint8_t *o)
{
    uint8_t *p = o; p += hbp__tag_id(p, "RPTC", c->id);
    sn_field(p, c->call, 8, 1); p += 8;
    sn_dec(p, c->rx_hz, 9); p += 9; sn_dec(p, c->tx_hz, 9); p += 9;
    sn_dec(p, (uint32_t)(c->power < 0 ? 0 : c->power > 99 ? 99 : c->power), 2); p += 2;
    sn_dec(p, (uint32_t)(c->cc & 15), 2); p += 2;
    sn_field(p, c->lat, 8, 0); p += 8; sn_field(p, c->lon, 9, 0); p += 9;
    sn_dec(p, (uint32_t)(c->height < 0 ? 0 : c->height > 999 ? 999 : c->height), 3); p += 3;
    sn_field(p, c->loc, 20, 0); p += 20; sn_field(p, c->desc, 19, 0); p += 19;
    *p++ = HBP_SLOTS_DMO;
    sn_field(p, c->url, 124, 0); p += 124; sn_field(p, c->sw, 40, 0); p += 40; sn_field(p, c->pkg, 40, 0); p += 40;
    return (int)(p - o);
}
static inline int hbp_pkt_rptk(const struct hbp_cfg *c, const uint8_t *salt, uint8_t *o)
{
    int n = hbp__tag_id(o, "RPTK", c->id);
    struct sha256 s; sha256_init(&s); sha256_update(&s, salt, 4);
    int pl = 0; while (c->password && c->password[pl]) pl++;
    sha256_update(&s, c->password ? c->password : "", (uint32_t)pl);
    sha256_final(&s, o + n);
    sn_zero(&s, (int)sizeof s);             /* the hash state saw the password                                      */
    return n + 32;
}
static inline int hbp_pkt_rpto(const struct hbp_cfg *c, uint8_t *o)
{
    int n = hbp__tag_id(o, "RPTO", c->id);
    for (int i = 0; c->options[i] && n < SPOT_PKT_MAX - 1; i++) o[n++] = (uint8_t)c->options[i];
    return n;
}
/* the DMRD flags byte (MMDVM dialect, owner-measured) */
static inline uint8_t hbp_flags(int slot, int priv, int ftype, int seq_or_dt)
{ return (uint8_t)((slot == 2 ? 0x80 : 0) | (priv ? 0x40 : 0) | (ftype & 3) << 4 | (seq_or_dt & 15)); }

static inline void hbp_init(struct hbp *g, const struct hbp_cfg *c) { sn_zero(g, (int)sizeof *g); sl_init(&g->L); g->c = c; }
static inline int hbp_start(struct hbp *g, uint32_t now, uint8_t *out)
{ sl_start(&g->L, now); g->L.step = 0; g->L.n_tx++; return hbp__tag_id(out, "RPTL", g->c->id); }

static inline int hbp_rx(struct hbp *g, uint32_t now, const uint8_t *b, int n, uint8_t *out, struct spot_unit *u, int *got)
{
    struct spot_link *L = &g->L; *got = 0; L->n_rx++;
    if (n >= 4 && sn_is(b, n, "DMRD")) {
        if (L->st != SL_LINKED) return 0;
        L->t_rx = now;
        if (n != HBP_DMRD_LEN && n != HBP_DMRD_LEN + 2) { g->n_short++; L->n_bad++; return 0; }
        g->n_dmrd_in++;
        sn_zero(u, (int)sizeof *u);
        uint8_t f = b[15]; int ft = (f >> 4) & 3, sd = f & 15;
        u->mode = 1 /* DV_MODE_DMR */; u->seq = b[4]; u->src = sn_get24(b + 5); u->dst = sn_get24(b + 8);
        u->slot = (uint8_t)(f & 0x80 ? 2 : 1); u->sid = sn_get32(b + 16);
        if (f & 0x40) u->flags |= SUF_PRIV;
        if (ft == 2) { u->flags |= SUF_DATA; u->dt = (uint8_t)sd; u->type = sd == 2 ? SU_TERM : sd == 1 ? SU_HDR : SU_VOICE; }
        else { u->type = SU_VOICE; u->seq = (uint8_t)sd; if (ft == 1) u->flags |= SUF_SYNC; }
        u->n = 33; sn_copy(u->d, b + 20, 33);
        *got = 1; return 0;
    }
    if (n >= 11 && sn_is(b, n, "MSTPONG")) { if (L->st == SL_LINKED) L->t_rx = now; return 0; }
    if (n >= 6 && sn_is(b, n, "MSTNAK")) {
        if (L->st == SL_CONNECTING) { sl_refused(L, now, L->step == 1 ? SL_WHY_PASSWORD : SL_WHY_NAK); return 0; }
        if (L->st == SL_LINKED) { sl_wait(L, now, SL_WHY_NAK, SL_BACKOFF0_MS); return 0; }   /* the master forgot us */
        return 0;
    }
    if (n >= 5 && sn_is(b, n, "MSTCL")) { if (L->st == SL_LINKED || L->st == SL_CONNECTING) sl_wait(L, now, SL_WHY_CLOSED, SL_BACKOFF0_MS); return 0; }
    if (n >= 6 && sn_is(b, n, "RPTACK")) {
        if (L->st != SL_CONNECTING) return 0;
        L->t_sent = now; L->n_tx++;
        switch (L->step) {
        case 0: if (n < 10) { L->n_bad++; return 0; }
                sn_copy(g->salt, b + 6, 4); L->step = 1; return hbp_pkt_rptk(g->c, g->salt, out);
        case 1: L->step = 2; return hbp_pkt_rptc(g->c, out);
        case 2: if (g->c->options && g->c->options[0]) { L->step = 3; return hbp_pkt_rpto(g->c, out); }
                sl_linked(L, now); return 0;
        default: sl_linked(L, now); return 0;
        }
    }
    L->n_bad++;
    return 0;
}
static inline int hbp_tick(struct hbp *g, uint32_t now, uint8_t *out)
{
    switch (sl_tick(&g->L, &HBP_PAR, now)) {
    case 1: g->L.step = 0; g->L.n_tx++; return hbp__tag_id(out, "RPTL", g->c->id);    /* the login from the start  */
    case 2: g->L.n_tx++; return hbp__tag_id(out, "RPTPING", g->c->id);
    case 3: g->L.n_tx++; return hbp__tag_id(out, "RPTCL", g->c->id);
    default: return 0;
    }
}
static inline int hbp_stop(struct hbp *g, uint32_t now, uint8_t *out)
{
    struct spot_link *L = &g->L;
    if (L->st != SL_LINKED && L->st != SL_CONNECTING) { sl_to(L, SL_CLOSED, now); L->why = SL_WHY_USER; return 0; }
    sl_to(L, SL_CLOSING, now); L->why = SL_WHY_USER; L->tries = 1; L->t_sent = now; L->n_tx++;
    return hbp__tag_id(out, "RPTCL", g->c->id);
}
/* one DMRD for a unit going to the network (RF -> NET). A new stream ID starts the sequence at 0. */
static inline int hbp_send(struct hbp *g, const struct spot_unit *u, int idx, uint8_t *out)
{
    if (idx || g->L.st != SL_LINKED || u->n != 33) return 0;
    if (u->sid != g->tx_sid) { g->tx_sid = u->sid; g->tx_seq = 0; }
    int ft = (u->flags & SUF_DATA) ? 2 : (u->flags & SUF_SYNC) ? 1 : 0;
    int sd = (u->flags & SUF_DATA) ? u->dt : u->seq;
    out[0] = 'D'; out[1] = 'M'; out[2] = 'R'; out[3] = 'D'; out[4] = g->tx_seq++;
    sn_be24(out + 5, u->src); sn_be24(out + 8, u->dst); sn_be32(out + 11, g->c->id);
    out[15] = hbp_flags(u->slot, (u->flags & SUF_PRIV) != 0, ft, sd); sn_be32(out + 16, u->sid);
    sn_copy(out + 20, u->d, 33);
    g->n_dmrd_out++; g->L.n_tx++;
    return HBP_DMRD_LEN;
}
#endif
