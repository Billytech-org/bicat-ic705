/* spot_core.h - BillySpot's engine: the call bus between one network gateway and FRANKEN's RF engine, the floor (one
 * call at a time, RF first, hang times), every transmit gate and user limit, the network-jitter -> air-timing pacer,
 * the CW ID, the heard list. Behind a platform table, so the app (billyspot.c) and the host tests run the same code.
 * Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Design: docs/superpowers/specs/2026-12-25-billyspot-design.md sections 2.2, 2.5, 8, with the owner's 2026-12-25
 * decisions: every RF limit is a user setting (power cap, satellite guard + own refused ranges, CW ID interval,
 * attended / unattended, time-out); the RF side is chosen as "705 only" (default: BillySpot never keys and forwards
 * nothing from RF), "bridge to handheld", or custom (handheld TX = network -> RF, handheld RX = RF -> network).
 * No AMBE+2 code: DMR / YSF DN bits are moved and re-framed, never decoded; NXDN's network form has no vocoder FEC, so
 * NXDN RF -> network needs the bring-your-own AMBE2RX.MOD's fec72 (plat.fec72) and network -> RF is not possible.
 * Sources: the frame layers dv_tx.h / dv_rx.h (FRANKEN, own), vox_imbe.h (IMBE frame FEC, US 5,517,511), the gateways
 * net_*.h (docs/research/billyspot_protocols.md), txguard.h (every key-up goes through tg_begin). Morse timing:
 * ITU-R M.1677-1 (dot 1, dash 3, gaps 1 / 3 / 7 units; PARIS = 50 units). */
#ifndef SPOT_CORE_H
#define SPOT_CORE_H
#include <stdint.h>
#include "dv_rx.h"
#include "vox_imbe.h"
#include "txguard.h"
#include "net_hbp.h"
#include "net_ysf.h"
#include "net_p25.h"
#include "net_nxdn.h"
#include "net_m17.h"

#if defined(__arm__)
#define SP_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define SP_FN static __attribute__((unused))
#endif

/* ---------------------------------------------------------------- settings (BILLYSPT.CFG, already range-checked) */
enum { SP_RF_705 = 0, SP_RF_BRIDGE = 1, SP_RF_CUSTOM = 2 };
#define SP_NBAND 4
struct spot_set {
    int mode;                                /* DV_MODE_DMR .. DV_MODE_M17 (the active profile's)                    */
    int rfmode, hhtx, hhrx, rfshow;          /* RF side: 705 only / bridge / custom (+ the two toggles)              */
    int rftx_on;                             /* the arming switch: network -> RF also needs it (class auto)          */
    uint32_t rf_hz; int txtrim;              /* hotspot frequency (simplex), Hz; 0 = not set                          */
    char call[11]; uint32_t dmrid, nxdnid, p25id;
    int cc, slot, nac, ran, dgid, can, dmrbs; uint32_t tg;
    int selfonly; uint32_t allow[8]; int nallow;
    /* the user's limits (each one a choice; 0 = off where off is offered) */
    int pwrcap;                              /* % of RF POWER, 0 off                                                  */
    int satguard; uint32_t band_lo[SP_NBAND], band_hi[SP_NBAND]; int nband;   /* refused ranges, kHz             */
    int cwid_min, cwid_wpm; char cwid_txt[17];
    int attended, presmin, idlemin;          /* attended: presence window; unattended: inactivity time-out (minutes) */
    int tot_s, txmax_s, callsph, netrun;
    int netjit_ms, txhang_ms, rfhang_ms, nethang_ms;
    int hear;                                /* 0 off, 1 on (network and RF calls to the vocoder sink)               */
};

/* ---------------------------------------------------------------- the platform */
struct spot_radio { uint32_t freq_hz; int fmd, ptt, other_tx; int power_pct; };   /* power_pct -1 = unknown      */
struct spot_plat {
    int  (*reopen)(void);
    int  (*send)(const uint8_t *b, int n);
    int  (*recv)(uint8_t *b, int max);
    const struct tg_ops *tx;                 /* txguard.h ops (gate, set_rate, begin, write, end, ticks, sleep, stop, poll) */
    int  (*radio)(struct spot_radio *r);
    int  (*heartbeat)(void);                 /* 1 = the runtime's transmit heartbeat (release RB) is present         */
    void (*log)(const char *line);
    uint32_t (*ms)(void);
    void (*voice)(void *ctx, int dir, int mode, int codec, const uint8_t *bits, int nbits);   /* local hear         */
    int  (*fec72)(void *ctx, const uint8_t *air72, uint8_t *b49);    /* AMBE2RX.MOD's fec72, or 0 (absent)          */
    void (*air)(void *ctx, const struct dv_txframe *f);              /* optional: every frame put on the air (tests) */
    void *ctx;
};

/* ---------------------------------------------------------------- gates (the first closed one is shown and logged) */
enum { SG_OK = 0, SG_705ONLY, SG_RFTXON, SG_BICAT, SG_CALL, SG_ID, SG_NOFREQ, SG_BAND, SG_OFFFREQ, SG_PWR_UNKNOWN,
       SG_POWER, SG_NEEDRB, SG_PRESENCE, SG_IDLE, SG_BUDGET_H, SG_BUDGET_RUN, SG_PTT, SG_FLOOR, SG_ENC, SG_NOFEC, SG_N };
SP_FN const char *sg_why(int g)
{
    static const char *const W[SG_N] = { "ready", "705 only: handheld TX is off", "RF transmit off (rftx_on=0)",
        "B-ICAT refuses (tx=1, FM-D, DATA MOD=WLAN)", "no valid call sign", "no ID for this mode",
        "no hotspot frequency set", "frequency in a refused segment", "radio not on the hotspot frequency in FM-D",
        "RF POWER unknown: confirm the power cap", "RF POWER above the cap", "unattended needs runtime RB (heartbeat)",
        "paused: no one present (attended)", "paused: no handheld heard (time-out)", "hourly call budget used",
        "too many network calls in a row", "PTT or another transmitter", "the handheld is talking", "encrypted: not relayed",
        "NXDN network to RF needs a 49->72 FEC encoder" };
    return g >= 0 && g < SG_N ? W[g] : "?";
}
/* the effective RF directions (the "705 only" default has both off) */
static inline int spot_rf_tx(const struct spot_set *c) { return c->rfmode == SP_RF_BRIDGE || (c->rfmode == SP_RF_CUSTOM && c->hhtx); }
static inline int spot_rf_rx(const struct spot_set *c) { return c->rfmode == SP_RF_BRIDGE || (c->rfmode == SP_RF_CUSTOM && c->hhrx); }
/* does the app need FRANKEN's receiver at all (RF -> network, presence for network -> RF, or the RF display) */
static inline int spot_rf_listen(const struct spot_set *c) { return spot_rf_rx(c) || spot_rf_tx(c) || c->rfshow; }

/* ---------------------------------------------------------------- the floor and the heard list */
enum { FL_IDLE = 0, FL_RFNET, FL_RFHANG, FL_NETRF, FL_TXHANG, FL_NETHANG };
enum { HD_RFNET = 1, HD_NETRF, HD_NET, HD_RF };
#define SP_HEARD 20
struct spot_heard { uint8_t dir, mode, why, enc; uint32_t src, dst, ms, t_end; char scall[11], dcall[11]; };
#define SP_Q 48
struct spot_call {                           /* one call in progress, either direction                                */
    uint8_t active, mode, dir, enc, ended, tot, why, logged;
    uint32_t src, dst, sid; char scall[11], dcall[11];
    uint32_t t0, t_last, frames, lost;
};
struct spot {
    const struct spot_plat *P;
    const struct spot_set *c;
    union { struct hbp h; struct ysfg y; struct p25g p; struct nxdng x; struct m17g m; } g;
    struct spot_link *L;
    struct hbp_cfg hc;
    int floor; uint32_t t_floor;
    /* network call and its jitter queue */
    struct spot_call net; struct spot_unit q[SP_Q]; int qh, qn; uint32_t net_ended_at;
    /* RF call */
    struct spot_call rf; uint32_t rf_sid; uint8_t rf_seq, rf_p25n, rf_m17n, rf_nxn; struct spot_unit ru;
    uint8_t rf_lsd[28]; int rf_lsd_ok; uint8_t rf_nx49[4][49];
    /* transmit */
    struct tg T; struct dv_tx X; struct dv_mod M; struct dv_txframe F; int keyed, repeat; uint32_t t_key, t_lastframe;
    int16_t blk[480]; int nblk; uint32_t sent_frames, underruns;
    struct spot_unit last; int have_last;
    uint8_t last_u[9][11];                   /* P25: the last good IMBE frames (repeat for a lost one)              */
    /* presence, budgets, ID */
    uint32_t t_presence, t_rf_last, t_last_id; int tx_since_id; uint32_t key_t[64]; int nkey, run;
    int pwr_ack; int last_gate; uint32_t n_refused[SG_N];
    /* counters, heard */
    uint32_t n_net_units, n_rf_units, n_keyups, n_cwid, n_tot, n_sel_refused, n_enc;
    struct spot_heard heard[SP_HEARD]; int n_heard;
    int sock_ok;
};

static inline char *sp__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static inline char *sp__pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static inline void sp__cpy(char *d, const char *s, int n) { int i = 0; for (; i < n - 1 && s && s[i]; i++) d[i] = s[i]; d[i] = 0; }
static inline int sp__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static const char *const SP_MODE[7] = { "-", "DMR", "P25", "NXDN", "YSF", "M17", "D-STAR" };

/* ---------------------------------------------------------------- gateway dispatch */
SP_FN int sp__gw_rx(struct spot *s, uint32_t now, const uint8_t *b, int n, uint8_t *o, struct spot_unit *u, int *got)
{
    switch (s->c->mode) {
    case DV_MODE_DMR: return hbp_rx(&s->g.h, now, b, n, o, u, got);
    case DV_MODE_YSF: return ysfg_rx(&s->g.y, now, b, n, o, u, got);
    case DV_MODE_P25: return p25g_rx(&s->g.p, now, b, n, o, u, got);
    case DV_MODE_NXDN: return nxdng_rx(&s->g.x, now, b, n, o, u, got);
    default: return m17g_rx(&s->g.m, now, b, n, o, u, got);
    }
}
SP_FN int sp__gw_tick(struct spot *s, uint32_t now, uint8_t *o)
{
    switch (s->c->mode) {
    case DV_MODE_DMR: return hbp_tick(&s->g.h, now, o);
    case DV_MODE_YSF: return ysfg_tick(&s->g.y, now, o);
    case DV_MODE_P25: return p25g_tick(&s->g.p, now, o);
    case DV_MODE_NXDN: return nxdng_tick(&s->g.x, now, o);
    default: return m17g_tick(&s->g.m, now, o);
    }
}
SP_FN int sp__gw_send(struct spot *s, const struct spot_unit *u, int idx, uint8_t *o)
{
    switch (s->c->mode) {
    case DV_MODE_DMR: return hbp_send(&s->g.h, u, idx, o);
    case DV_MODE_YSF: return ysfg_send(&s->g.y, u, idx, o);
    case DV_MODE_P25: return p25g_send(&s->g.p, u, idx, o);
    case DV_MODE_NXDN: return nxdng_send(&s->g.x, u, idx, o);
    default: return m17g_send(&s->g.m, u, idx, o);
    }
}
SP_FN void sp__out(struct spot *s, const uint8_t *b, int n)
{
    if (s->L->flags & SL_F_REOPEN) {
        s->L->flags &= (uint8_t)~SL_F_REOPEN;
        s->sock_ok = s->P->reopen() == 0;
        if (!s->sock_ok) { if (s->c->mode == DV_MODE_M17) m17g_net_down(&s->g.m, s->P->ms()); else sl_net_down(s->L, s->P->ms()); return; }
    }
    if (n > 0 && s->sock_ok && s->P->send(b, n) < 0) {
        if (s->c->mode == DV_MODE_M17) m17g_net_down(&s->g.m, s->P->ms()); else sl_net_down(s->L, s->P->ms());
        s->L->flags |= SL_F_REOPEN;
    }
}

/* ---------------------------------------------------------------- start / stop.  hp: the DMR login (call, frequencies,
 * password ...): the app fills it; id = dmrid x 100 + essid or dmrid. Returns 0, or -1 (the mode cannot start: the
 * log line says why). */
SP_FN int spot_init(struct spot *s, const struct spot_plat *P, const struct spot_set *c, const struct hbp_cfg *hp,
                    char m17_module, int m17_listen)
{
    uint8_t *z = (uint8_t *)s; for (unsigned i = 0; i < sizeof *s; i++) z[i] = 0;
    s->P = P; s->c = c; s->last_gate = -1;
    uint32_t now = P->ms(); s->t_presence = s->t_rf_last = now;   /* starting the app is the operator at the radio */
    switch (c->mode) {
    case DV_MODE_DMR:
        if (!hp || !hp->id) { P->log("DMR: no DMR ID (dmrid): not linking"); return -1; }
        s->hc = *hp; hbp_init(&s->g.h, &s->hc); s->L = &s->g.h.L; break;
    case DV_MODE_YSF: ysfg_init(&s->g.y, c->call); s->L = &s->g.y.L; break;
    case DV_MODE_P25: p25g_init(&s->g.p, c->call); s->L = &s->g.p.L; break;
    case DV_MODE_NXDN:
        if (!c->nxdnid) { P->log("NXDN: no NXDN ID (nxdnid): not linking (an unset ID is refused silently by the network)"); return -1; }
        nxdng_init(&s->g.x, c->call, (uint16_t)c->tg); s->L = &s->g.x.L; break;
    case DV_MODE_M17:
        if (m17g_init(&s->g.m, c->call, m17_module, m17_listen)) { P->log("M17: call sign or module refused: not linking"); return -1; }
        s->L = &s->g.m.L; break;
    default: P->log("mode not supported"); return -1;
    }
    return 0;
}
SP_FN void spot_start(struct spot *s)
{
    uint8_t o[SPOT_PKT_MAX]; uint32_t now = s->P->ms(); int n;
    switch (s->c->mode) {
    case DV_MODE_DMR: n = hbp_start(&s->g.h, now, o); break;
    case DV_MODE_YSF: n = ysfg_start(&s->g.y, now, o); break;
    case DV_MODE_P25: n = p25g_start(&s->g.p, now, o); break;
    case DV_MODE_NXDN: n = nxdng_start(&s->g.x, now, o); break;
    default: n = m17g_start(&s->g.m, now, o); break;
    }
    sp__out(s, o, n);
}

/* ---------------------------------------------------------------- heard list and log */
SP_FN void sp__heard(struct spot *s, const struct spot_call *k, int dir)
{
    for (int i = SP_HEARD - 1; i > 0; i--) s->heard[i] = s->heard[i - 1];
    struct spot_heard *e = &s->heard[0];
    e->dir = (uint8_t)dir; e->mode = k->mode; e->why = k->why; e->enc = k->enc; e->src = k->src; e->dst = k->dst;
    e->ms = k->t_last - k->t0; e->t_end = k->t_last; sp__cpy(e->scall, k->scall, 11); sp__cpy(e->dcall, k->dcall, 11);
    if (s->n_heard < SP_HEARD) s->n_heard++;
    char t[112], *p = sp__ps(t, SP_MODE[k->mode < 7 ? k->mode : 0]);
    static const char *const D[5] = { "", " RF>NET ", " NET>RF ", " NET ", " RF " };
    p = sp__ps(p, D[dir]);
    if (k->scall[0]) p = sp__ps(p, k->scall); else p = sp__pu(p, k->src);
    p = sp__ps(p, " -> ");
    if (k->dcall[0]) p = sp__ps(p, k->dcall); else p = sp__pu(p, k->dst);
    *p++ = ' '; p = sp__pu(p, e->ms / 1000u); *p++ = '.'; p = sp__pu(p, e->ms / 100u % 10u); p = sp__ps(p, " s");
    if (k->lost) { p = sp__ps(p, ", lost "); p = sp__pu(p, k->lost); }
    if (k->tot) p = sp__ps(p, ", TOT");
    if (k->why) { p = sp__ps(p, ", not sent: "); p = sp__ps(p, sg_why(k->why)); }
    s->P->log(t);
}

/* ---------------------------------------------------------------- the gate chain (design 8.1, owner decisions) */
SP_FN int sp__band_ok(const struct spot_set *c, uint32_t hz)
{
    uint32_t k = hz / 1000u;
    if (c->satguard && ((k >= 145800u && k <= 146000u) || (k >= 435000u && k <= 438000u))) return 0;
    for (int i = 0; i < c->nband && i < SP_NBAND; i++) if (k >= c->band_lo[i] && k <= c->band_hi[i]) return 0;
    return 1;
}
SP_FN int sp__id_ok(const struct spot_set *c)
{
    switch (c->mode) {
    case DV_MODE_DMR: return c->dmrid >= 1000000u && c->dmrid <= 9999999u && c->dmrid != 1234567u;
    case DV_MODE_NXDN: return c->nxdnid >= 1u && c->nxdnid <= 65519u;
    case DV_MODE_P25: return c->p25id >= 1u || c->dmrid >= 1000000u;
    default: return 1;
    }
}
static inline int sp__call_ok(const char *c)
{
    int L = 0, D = 0, n = 0;
    for (; c[n]; n++) { if (c[n] >= 'A' && c[n] <= 'Z') L = 1; else if (c[n] >= '0' && c[n] <= '9') D = 1; }
    return n >= 3 && L && D && !sp__eq(c, "N0CALL");
}
/* every gate that does not depend on the call; 0 = all open. The B-ICAT gate is asked only when every own gate is
 * open (it is the platform's probe; nothing is keyed by asking). */
SP_FN int spot_gate(struct spot *s, uint32_t now)
{
    const struct spot_set *c = s->c;
    if (!spot_rf_tx(c)) return SG_705ONLY;                 /* "705 only": nothing below is even asked            */
    if (!c->rftx_on) return SG_RFTXON;
    if (!sp__call_ok(c->call)) return SG_CALL;
    if (!sp__id_ok(c)) return SG_ID;
    if (!c->rf_hz) return SG_NOFREQ;
    uint32_t want = (uint32_t)((int32_t)c->rf_hz + c->txtrim);
    if (!sp__band_ok(c, want)) return SG_BAND;
    struct spot_radio r; r.freq_hz = 0; r.fmd = 0; r.ptt = 0; r.other_tx = 0; r.power_pct = -1;
    if (s->P->radio(&r) != 0) return SG_OFFFREQ;
    if (!r.fmd || r.freq_hz != want) return SG_OFFFREQ;
    if (c->pwrcap) {
        if (r.power_pct < 0) { if (!s->pwr_ack) return SG_PWR_UNKNOWN; }
        else if (r.power_pct > c->pwrcap) return SG_POWER;
    }
    if (c->attended) { if (now - s->t_presence > (uint32_t)c->presmin * 60000u) return SG_PRESENCE; }
    else {
        if (!s->P->heartbeat || !s->P->heartbeat()) return SG_NEEDRB;
        if (now - s->t_rf_last > (uint32_t)c->idlemin * 60000u) return SG_IDLE;
    }
    if (c->callsph) {
        int k = 0; for (int i = 0; i < s->nkey; i++) if (now - s->key_t[i] < 3600000u) k++;
        if (k >= c->callsph) return SG_BUDGET_H;
    }
    if (c->netrun && s->run >= c->netrun) return SG_BUDGET_RUN;
    if (r.ptt || r.other_tx) return SG_PTT;
    if (s->floor == FL_RFNET) return SG_FLOOR;
    int g = s->P->tx->gate ? s->P->tx->gate() : -1;
    if (g > 0) return SG_BICAT;
    return SG_OK;
}
/* the operator touched the radio (a touch on the panel, a key): presence for attended operation */
static inline void spot_touch(struct spot *s) { s->t_presence = s->P->ms(); }
/* the user confirmed on screen that RF POWER is at or below the cap (used while the power reading is unknown) */
static inline void spot_power_ack(struct spot *s, int on) { s->pwr_ack = on != 0; }

/* ---------------------------------------------------------------- the transmitter (everything through txguard.h) */
static void sp__smp(void *ctx, int16_t v);
SP_FN int sp__flush(struct spot *s)
{
    int r = 0;
    if (s->nblk && s->keyed) { r = tg_write(&s->T, s->blk, s->nblk); if (r < 0) s->keyed = 0; }
    s->nblk = 0; return r;
}
static void sp__smp(void *ctx, int16_t v) { struct spot *s = (struct spot *)ctx; s->blk[s->nblk++] = v; if (s->nblk == 480) sp__flush(s); }
/* ms of audio queued ahead of the radio */
static inline uint32_t sp__ahead(const struct spot *s, uint32_t now)
{
    uint32_t sent = (now - s->T.t0) * s->T.spms, w = s->T.written + (uint32_t)s->nblk;
    return w > sent ? (w - sent) / s->T.spms : 0;
}
SP_FN void sp__frame(struct spot *s, const struct dv_txframe *f)
{
    if (s->P->air) s->P->air(s->P->ctx, f);
    dv_mod_txframe(&s->M, f); s->sent_frames++; s->t_lastframe = s->P->ms();
    sp__flush(s);
}
SP_FN void sp__silence_ms(struct spot *s, uint32_t ms) { for (uint32_t i = 0; i < ms * 24u; i++) sp__smp(s, 0); sp__flush(s); }
SP_FN void sp__unkey(struct spot *s)
{
    if (!s->keyed && !s->T.on) return;
    sp__flush(s); tg_end(&s->T); s->keyed = 0;
}
/* key up (the gate chain first). Returns SG_OK or the closed gate. */
SP_FN int sp__key(struct spot *s, uint32_t now)
{
    int g = spot_gate(s, now);
    if (g) return g;
    uint32_t mx = (uint32_t)(s->c->txmax_s > 0 ? s->c->txmax_s : 120) * 1000u;
    int r = tg_begin(&s->T, s->P->tx, 24000, mx, 400);
    if (r < 0) return SG_BICAT;
    s->keyed = 1; s->t_key = now; s->n_keyups++; s->tx_since_id = 1;
    if (s->nkey < 64) s->key_t[s->nkey++] = now; else { for (int i = 1; i < 64; i++) s->key_t[i - 1] = s->key_t[i]; s->key_t[63] = now; }
    dv_mod_init(&s->M, s->c->mode, sp__smp, s); s->nblk = 0;
    sp__silence_ms(s, 10);                               /* the transmitter settles on a carrier                   */
    return SG_OK;
}

/* ---------------------------------------------------------------- CW ID (MCW: an 800 Hz tone in the FM-D audio) */
static const char sp_morse[36][6] = { ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..",
    "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..",
    "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----." };
SP_FN void sp__tone(struct spot *s, uint32_t ms, int on)
{
    static int ph; uint32_t n = ms * 24u;                /* 800 Hz at 24 kHz: 30 samples a cycle; 5 ms ramps          */
    static const int16_t sn[30] = { 0, 1253, 2493, 3708, 4885, 6012, 7077, 8069, 8978, 9796, 10514, 11126, 11624, 12004, 12261,
                                    12393, 12398, 12276, 12030, 11662, 11177, 10580, 9879, 9081, 8195, 7231, 6200, 5114, 3985, 2825 };
    for (uint32_t i = 0; i < n; i++) {
        int v = 0;
        if (on) {
            int a = (int)(i < 120 ? i : n - i < 120 ? n - i : 120);
            int k = ph % 30, x = k < 15 ? sn[k * 2] : -sn[(k - 15) * 2];
            v = x * a / 120 / 3;                         /* about a third of full scale                              */
        }
        ph++; sp__smp(s, (int16_t)v);
    }
    sp__flush(s);
}
SP_FN void sp__cwid(struct spot *s)
{
    const char *t = s->c->cwid_txt[0] ? s->c->cwid_txt : s->c->call;
    uint32_t u = 1200u / (uint32_t)(s->c->cwid_wpm > 4 ? s->c->cwid_wpm : 20);
    sp__tone(s, 100, 0);
    for (int i = 0; t[i] && s->keyed; i++) {
        char ch = t[i]; const char *m = 0;
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
        if (ch >= 'A' && ch <= 'Z') m = sp_morse[ch - 'A']; else if (ch >= '0' && ch <= '9') m = sp_morse[26 + ch - '0'];
        else if (ch == '/') m = "-..-.";
        if (!m) { sp__tone(s, 4 * u, 0); continue; }
        for (int k = 0; m[k]; k++) { sp__tone(s, m[k] == '-' ? 3 * u : u, 1); sp__tone(s, u, 0); }
        sp__tone(s, 2 * u, 0);
    }
    s->n_cwid++; s->tx_since_id = 0; s->t_last_id = s->P->ms();
    s->P->log("CW ID sent");
}
static inline int sp__id_due(const struct spot *s, uint32_t now)
{ return s->c->cwid_min && s->tx_since_id && (!s->t_last_id || now - s->t_last_id >= (uint32_t)s->c->cwid_min * 60000u); }

/* ---------------------------------------------------------------- network unit -> air frame */
static inline void sp__bytes_bits(uint8_t *bits, const uint8_t *by, int n) { dv_bytes_to_bits(bits, by, n); }
/* DMR: the three AMBE+2 frames (216 bits, as they sit in the burst) moved to a new burst: no decoding */
SP_FN void sp__dmr_ambe(const uint8_t *burst33, uint8_t *a216)
{
    uint8_t b[264]; dv_bytes_to_bits(b, burst33, 33);
    for (int i = 0; i < 108; i++) { a216[i] = b[i]; a216[108 + i] = b[156 + i]; }
}
SP_FN void sp__p25_vc(struct spot *s, const struct spot_unit *u, uint8_t *v1296)
{
    for (int k = 0; k < 9; k++) {
        uint8_t b88[88]; uint16_t w[8];
        if (!((u->lost >> k) & 1)) sn_copy(s->last_u[k], u->d + 11 * k, 11);
        else if (k) sn_copy(s->last_u[k], s->last_u[k - 1], 11);        /* a lost frame repeats the one before       */
        dv_bytes_to_bits(b88, s->last_u[k], 11); vimbe_bits_to_u(b88, w); vimbe_encode_air(w, v1296 + 144 * k);
    }
}
/* the call setup for the network call now on the floor */
SP_FN void sp__begin_air(struct spot *s, const struct spot_unit *u)
{
    const struct spot_set *c = s->c; struct dv_tx *t = &s->X;
    switch (c->mode) {
    case DV_MODE_DMR: dv_tx_dmr_begin(t, c->cc, s->net.src, s->net.dst); if (u->flags & SUF_PRIV) dv_tx_dmr_private(t); break;
    case DV_MODE_P25: dv_tx_p25_begin(t, c->nac, s->net.src, s->net.dst); break;
    case DV_MODE_YSF: dv_tx_ysf_begin(t, s->net.scall[0] ? s->net.scall : c->call, s->net.dcall[0] ? s->net.dcall : "ALL"); t->dgid = c->dgid; break;
    default:
        dv_tx_m17_begin(t, c->call, "ALL", c->can);
        if (u->n == 44) {                                   /* the network's LSD with our channel access number      */
            sn_copy(t->lsf, u->d, 28);
            uint16_t ty = (uint16_t)((t->lsf[12] << 8 | t->lsf[13]) & ~(15u << 7)); ty = (uint16_t)(ty | (uint16_t)((c->can & 15) << 7));
            t->lsf[12] = (uint8_t)(ty >> 8); t->lsf[13] = (uint8_t)ty;
            uint16_t cr = m17_crc(t->lsf, 28); t->lsf[28] = (uint8_t)(cr >> 8); t->lsf[29] = (uint8_t)cr;
        }
        break;
    }
    for (int i = 0; s->keyed && dv_tx_setup(t, i, &s->F); i++) sp__frame(s, &s->F);
}
/* one voice unit on the air; returns 1 if a frame went out */
SP_FN int sp__voice_air(struct spot *s, const struct spot_unit *u)
{
    struct dv_tx *t = &s->X; uint8_t v[1296];
    switch (s->c->mode) {
    case DV_MODE_DMR:
        if (u->flags & SUF_DATA) return 0;                  /* headers / terminators: ours, from the call's IDs       */
        sp__dmr_ambe(u->d, v); dv_tx_dmr_voice(t, v, &s->F); break;
    case DV_MODE_P25: { const uint8_t *vc[9]; sp__p25_vc(s, u, v); for (int k = 0; k < 9; k++) vc[k] = v + 144 * k; dv_tx_p25_ldu(t, vc, &s->F); break; }
    case DV_MODE_YSF: {
        uint8_t *b = s->F.bits; float sf[200]; uint8_t f4[4]; float met;
        sp__bytes_bits(b, u->d, 120);
        for (int i = 0; i < 200; i++) sf[i] = b[40 + i] ? 1.f : -1.f;
        if (ysf_fich_decode(sf, f4, &met) != 0) return 0;
        if ((f4[0] >> 6) != YSF_FI_COMM) return 0;          /* the network's header / terminator: ours instead        */
        f4[0] &= 0xFC; f4[1] &= 0x3F;                         /* BN 0, BT 0 (FRANKEN 2.2's measured rule)              */
        f4[3] = (uint8_t)((f4[3] & 0x80) | (s->c->dgid & 0x7F));
        ysf_fich_encode(f4, b);
        s->F.mode = DV_MODE_YSF; s->F.type = DV_TXF_VOICE; s->F.nbits = 960; s->F.seq = (uint8_t)((f4[1] >> 3) & 7); t->n++;
        break; }
    case DV_MODE_M17: dv_tx_m17_stream(t, u->n == 44 ? u->d + 28 : 0, 0, &s->F); break;
    default: return 0;
    }
    sp__frame(s, &s->F); return 1;
}
/* fill one frame time on an underrun: M17 sends Codec 2 silence, every other mode repeats the last voice unit (at most
 * three times: BillySpot has no AMBE+2 encoder to make silence with) */
SP_FN int sp__fill(struct spot *s)
{
    if (s->c->mode == DV_MODE_M17) { dv_tx_m17_stream(&s->X, 0, 0, &s->F); sp__frame(s, &s->F); s->underruns++; return 1; }
    if (!s->have_last || s->repeat >= 3) return 0;
    s->repeat++; s->underruns++;
    return sp__voice_air(s, &s->last);
}
static inline uint32_t sp__frame_ms(int mode) { return mode == DV_MODE_DMR ? 60u : mode == DV_MODE_P25 ? 180u : mode == DV_MODE_NXDN ? 80u : mode == DV_MODE_YSF ? 100u : 40u; }

/* ---------------------------------------------------------------- the network call: arrival, end, floor */
SP_FN void sp__net_end(struct spot *s, uint32_t now)
{
    if (!s->net.active) return;
    s->net.active = 0; s->net.t_last = now;
    sp__heard(s, &s->net, s->net.dir);
    switch (s->c->mode) { case DV_MODE_YSF: ysfg_rx_end(&s->g.y); break; case DV_MODE_P25: p25g_rx_end(&s->g.p); break;
                          case DV_MODE_NXDN: nxdng_rx_end(&s->g.x); break; default: break; }
}
SP_FN void sp__release(struct spot *s, uint32_t now)
{
    if (s->keyed) { for (int i = 0; s->keyed && dv_tx_release(&s->X, i, &s->F); i++) sp__frame(s, &s->F); dv_mod_flush(&s->M); sp__flush(s); }
    s->floor = FL_TXHANG; s->t_floor = now; s->qn = 0; s->have_last = 0;
}
SP_FN void sp__local(struct spot *s, int dir, const struct spot_unit *u)     /* hear on the 705 (vocoder sink)       */
{
    if (!s->c->hear || !s->P->voice || (u->flags & SUF_ENC)) return;
    uint8_t v[1296], *b = v;
    switch (u->mode) {
    case DV_MODE_DMR: if (u->flags & SUF_DATA) return; sp__dmr_ambe(u->d, v); s->P->voice(s->P->ctx, dir, u->mode, DV_VC_AMBE2_72, v, 216); break;
    case DV_MODE_P25: sp__p25_vc(s, u, v); s->P->voice(s->P->ctx, dir, u->mode, DV_VC_IMBE_144, v, 1296); break;
    case DV_MODE_M17: if (u->n != 44 || u->dt != 2) return;      /* Codec 2: 8 packed bytes per 20 ms (dv_vocoder.h) */
                      s->P->voice(s->P->ctx, dir, u->mode, DV_VC_C2_3200, u->d + 28, 64); s->P->voice(s->P->ctx, dir, u->mode, DV_VC_C2_3200, u->d + 36, 64); break;
    case DV_MODE_NXDN: { uint8_t fb[224]; dv_bytes_to_bits(fb, u->d + 5, 28);
                      for (int k = 0; k < 4; k++) s->P->voice(s->P->ctx, dir, u->mode, DV_VC_AMBE2_49, fb + 49 * k, 49);
                      break; }
    case DV_MODE_YSF: { float sf[960]; uint8_t f4[4]; float met; dv_bytes_to_bits(b, u->d, 120);
                      for (int i = 0; i < 960; i++) sf[i] = b[i] ? 1.f : -1.f;
                      if (ysf_fich_decode(sf + 40, f4, &met) != 0 || (f4[0] >> 6) != YSF_FI_COMM || (f4[2] & 3) != YSF_DT_VD2) return;
                      for (int k = 0; k < 5; k++) { uint8_t a[49]; ysf_vd2_voice_decode(sf, k, a); s->P->voice(s->P->ctx, dir, u->mode, DV_VC_AMBE2_49, a, 49); }
                      break; }
    default: break;
    }
}
SP_FN void sp__net_unit(struct spot *s, struct spot_unit *u, uint32_t now)
{
    s->n_net_units++;
    if (u->mode != s->c->mode) return;
    int same = s->net.active && s->net.sid == u->sid && (u->mode == DV_MODE_YSF || u->mode == DV_MODE_M17 || s->net.src == u->src || !u->src);
    if (!same) {
        if (s->net.active) sp__net_end(s, now);
        if (u->type == SU_TERM) return;                     /* the end of a call we never saw                         */
        struct spot_call *k = &s->net; uint8_t *z = (uint8_t *)k; for (unsigned i = 0; i < sizeof *k; i++) z[i] = 0;
        k->active = 1; k->mode = u->mode; k->sid = u->sid; k->src = u->src; k->dst = u->dst; k->t0 = k->t_last = now;
        sp__cpy(k->scall, u->scall, 11); sp__cpy(k->dcall, u->dcall, 11); k->enc = (u->flags & SUF_ENC) != 0;
        k->dir = HD_NET;
        if (s->floor == FL_NETRF) sp__release(s, now);   /* another call took over: the old one ends properly      */
        s->qh = s->qn = 0; s->repeat = 0; s->have_last = 0;
    }
    struct spot_call *k = &s->net;
    k->t_last = now; k->frames++; if (u->flags & SUF_LOST) k->lost++;
    if ((u->flags & SUF_ENC) && !k->enc) { k->enc = 1; s->n_enc++; }
    if (u->src && !k->src) k->src = u->src;
    if ((u->flags & SUF_LC) && u->src) { k->src = u->src; k->dst = u->dst; }
    sp__local(s, HD_NET, u);
    if (u->type == SU_TERM) { k->ended = 1; s->net_ended_at = now; }
    if (k->tot) return;                                     /* cut by the time-out: the rest is dropped               */
    if (s->qn < SP_Q && (u->type != SU_TERM || u->mode == DV_MODE_M17)) {
        int i = (s->qh + s->qn) % SP_Q; s->q[i] = *u; s->qn++;
    }
}

/* ---------------------------------------------------------------- RF side: FRANKEN's receiver hands its frames here */
SP_FN int sp__allowed(const struct spot *s, uint32_t src, const char *scall)
{
    const struct spot_set *c = s->c;
    if (!c->selfonly) return 1;
    if (scall && scall[0]) {                                /* YSF / M17: the base call (before - or /)               */
        int i = 0; for (; c->call[i] && scall[i] && c->call[i] == scall[i]; i++) {}
        if (!c->call[i] && (!scall[i] || scall[i] == '-' || scall[i] == '/' || scall[i] == ' ')) return 1;
        return 0;
    }
    uint32_t me = c->mode == DV_MODE_NXDN ? c->nxdnid : c->mode == DV_MODE_P25 ? (c->p25id ? c->p25id : c->dmrid) : c->dmrid;
    if (src && src == me) return 1;
    for (int i = 0; i < c->nallow && i < 8; i++) if (c->allow[i] && c->allow[i] == src) return 1;
    return 0;
}
static inline uint32_t sp__rand(struct spot *s) { s->rf_sid = s->rf_sid * 1664525u + 1013904223u + s->P->ms(); return s->rf_sid; }
/* a handheld call from RF begins (ID known); returns 1 when it goes to the network */
SP_FN int sp__rf_begin(struct spot *s, uint32_t src, uint32_t dst, const char *scall, const char *dcall, uint32_t now)
{
    struct spot_call *k = &s->rf;
    if (k->active) return k->why == 0;
    uint8_t *z = (uint8_t *)k; for (unsigned i = 0; i < sizeof *k; i++) z[i] = 0;
    k->active = 1; k->mode = (uint8_t)s->c->mode; k->src = src; k->dst = dst; k->t0 = k->t_last = now; k->sid = sp__rand(s);
    sp__cpy(k->scall, scall, 11); sp__cpy(k->dcall, dcall, 11);
    s->rf_seq = 0; s->rf_p25n = 0; s->rf_m17n = 0; s->rf_nxn = 0;
    int ok = sp__allowed(s, src, scall);
    if (ok) { s->t_presence = s->t_rf_last = now; s->run = 0; }   /* the operator at the handheld                     */
    if (!spot_rf_rx(s->c)) { k->dir = HD_RF; return 0; }       /* handheld RX off: shown (rfshow), not forwarded       */
    if (!ok) { k->why = SG_FLOOR; k->dir = HD_RF; s->n_sel_refused++; s->P->log("RF call not allowed (SelfOnly): not forwarded"); return 0; }
    if (s->c->mode == DV_MODE_NXDN && !s->P->fec72) { k->why = SG_NOFEC; k->dir = HD_RF; return 0; }
    if (s->c->mode == DV_MODE_M17 && s->g.m.M.listen) { k->dir = HD_RF; return 0; }
    k->dir = HD_RFNET;
    if (s->floor == FL_NETRF || s->floor == FL_TXHANG) {}     /* cannot happen: the radio was transmitting           */
    s->floor = FL_RFNET; s->t_floor = now;
    return 1;
}
SP_FN void sp__rf_send(struct spot *s, struct spot_unit *u)
{
    uint8_t o[SPOT_PKT_MAX];
    if (!s->rf.active || s->rf.dir != HD_RFNET || s->rf.tot) return;
    u->sid = s->rf.sid; u->src = u->src ? u->src : s->rf.src; u->dst = u->dst ? u->dst : s->rf.dst;
    for (int i = 0;; i++) { int n = sp__gw_send(s, u, i, o); if (n <= 0) break; sp__out(s, o, n); }
    s->n_rf_units++;
}
/* the network gets a proper end of the over, once (the terminator from RF, or ours) */
SP_FN void sp__rf_term(struct spot *s)
{
    struct spot_call *k = &s->rf;
    if (k->active && k->dir == HD_RFNET && !k->tot && !k->ended) {
        struct spot_unit *u = &s->ru; sn_zero(u, (int)sizeof *u); u->mode = k->mode; u->type = SU_TERM; u->slot = (uint8_t)s->c->slot;
        switch (k->mode) {
        case DV_MODE_DMR: { struct dmr_lc l = { 0, 0, 0, 0, k->dst, k->src }; uint8_t b[264];
                            dmr_build_lc(b, &l, s->c->cc, DMR_DT_TERM_LC, DMR_SYNC_MS_DATA); dv_bits_to_bytes(u->d, b, 264);
                            u->n = 33; u->flags = SUF_DATA; u->dt = 2; break; }
        case DV_MODE_M17: if (s->rf_lsd_ok) { u->n = 44; sn_copy(u->d, s->rf_lsd, 28); for (int i = 0; i < 16; i++) u->d[28 + i] = dv_m17_c2_silence[i & 7]; } break;
        case DV_MODE_YSF: break;                              /* the RF terminator frame already went (FI = 2)         */
        default: break;
        }
        if (k->mode != DV_MODE_YSF && (k->mode != DV_MODE_M17 || u->n)) sp__rf_send(s, u);
    }
    k->ended = 1;
}
SP_FN void sp__rf_end(struct spot *s, uint32_t now)
{
    struct spot_call *k = &s->rf;
    if (!k->active) return;
    sp__rf_term(s);
    k->active = 0; k->t_last = now;
    sp__heard(s, k, k->dir);
    if (s->floor == FL_RFNET) { s->floor = FL_RFHANG; s->t_floor = now; }
    s->rf_lsd_ok = 0;
}
/* FRANKEN's dv_rx frame sink (the app forwards dv_sink.frame here) */
SP_FN void spot_rf_frame(struct spot *s, const struct dv_frame *f)
{
    uint32_t now = s->P->ms();
    if (f->bad || f->mode != s->c->mode || s->keyed) return;
    struct spot_unit *u = &s->ru;
    switch (f->mode) {
    case DV_MODE_DMR: {
        int term = f->ftype == DV_FT_DMR_DATA && f->dt == DMR_DT_TERM_LC;
        if ((f->has & DV_F_LC) && !(term && !s->rf.active)) sp__rf_begin(s, f->src, f->dst, 0, 0, now);   /* a repeated
                                                                       terminator never starts a call              */
        if (!s->rf.active) return;
        s->rf.t_last = now; s->rf.frames++;
        sn_zero(u, (int)sizeof *u); u->mode = DV_MODE_DMR; u->slot = (uint8_t)s->c->slot; dv_bits_to_bytes(u->d, f->air, 264); u->n = 33;
        if (f->flco == 3) u->flags |= SUF_PRIV;
        if (f->ftype == DV_FT_DMR_DATA) {
            u->flags |= SUF_DATA; u->dt = (uint8_t)f->dt;
            if (f->dt == DMR_DT_TERM_LC) { u->type = SU_TERM; sp__rf_send(s, u); s->rf.ended = 1; sp__rf_end(s, now); return; }
            u->type = SU_HDR;
        } else { u->type = SU_VOICE; u->seq = (uint8_t)(f->seq % 6); if (u->seq == 0) u->flags |= SUF_SYNC; }
        sp__rf_send(s, u); return; }
    case DV_MODE_YSF: {
        if ((f->has & DV_F_CALLS) && !(f->fi == YSF_FI_TERM && !s->rf.active)) sp__rf_begin(s, 0, 0, f->src_call, f->dst_call, now);
        if (!s->rf.active) return;
        s->rf.t_last = now; s->rf.frames++;
        sn_zero(u, (int)sizeof *u); u->mode = DV_MODE_YSF; dv_bits_to_bytes(u->d, f->air, 960); u->n = 120;
        sp__cpy(u->scall, s->rf.scall, 11); sp__cpy(u->dcall, s->rf.dcall, 11);
        u->type = f->fi == YSF_FI_TERM ? SU_TERM : f->fi == YSF_FI_HEADER ? SU_HDR : SU_VOICE;
        sp__rf_send(s, u);
        if (u->type == SU_TERM) { s->rf.ended = 1; sp__rf_end(s, now); }
        return; }
    case DV_MODE_P25:
        if (f->has & DV_F_LC) sp__rf_begin(s, f->src, f->dst, 0, 0, now);
        if (!s->rf.active) return;
        s->rf.t_last = now;
        if (f->ftype == DV_FT_P25_TDU || f->ftype == DV_FT_P25_TDULC) { sp__rf_end(s, now); return; }
        if (f->ftype == DV_FT_P25_LDU1 || f->ftype == DV_FT_P25_LDU2) {
            sn_zero(u, (int)sizeof *u); u->mode = DV_MODE_P25; u->type = SU_VOICE; u->seq = f->ftype == DV_FT_P25_LDU2; u->n = 99;
            if ((f->has & DV_F_ENC) && f->enc) u->flags |= SUF_ENC;
            s->rf_p25n = 1;                                   /* the nine voice frames follow in spot_rf_voice          */
        }
        return;
    case DV_MODE_M17:
        if (f->ftype == DV_FT_M17_LSF) {
            sp__rf_begin(s, 0, 0, f->src_call, f->dst_call, now);
            uint8_t a[6]; sn_zero(s->rf_lsd, 28); m17_call_encode(f->dst_call, a); sn_copy(s->rf_lsd, a, 6);
            m17_call_encode(f->src_call, a); sn_copy(s->rf_lsd + 6, a, 6);
            s->rf_lsd[12] = (uint8_t)(f->m17type >> 8); s->rf_lsd[13] = (uint8_t)f->m17type; s->rf_lsd_ok = 1;
            return;
        }
        if (!s->rf.active || !s->rf_lsd_ok) return;
        s->rf.t_last = now; s->rf.frames++;
        sn_zero(u, (int)sizeof *u); u->mode = DV_MODE_M17; u->n = 44; sn_copy(u->d, s->rf_lsd, 28);
        u->type = f->last ? SU_TERM : SU_VOICE; u->seq = (uint8_t)f->fn; s->rf_m17n = 1;
        return;                                               /* the payload follows in spot_rf_voice                   */
    case DV_MODE_NXDN:
        if (f->has & DV_F_VCALL) sp__rf_begin(s, f->src, f->dst, 0, 0, now);
        if (!s->rf.active) return;
        s->rf.t_last = now; s->rf.frames++;
        return;
    default: return;
    }
}
/* FRANKEN's dv_rx voice sink (the app forwards dv_voice_sink.frame here, and to the vocoder for local hear) */
SP_FN void spot_rf_voice(struct spot *s, int mode, const uint8_t *bits, int nbits)
{
    uint32_t now = s->P->ms(); struct spot_unit *u = &s->ru;
    if (!s->rf.active || s->keyed) return;
    if (mode == DV_MODE_P25 && s->rf_p25n && nbits == 144) {
        uint16_t w[8]; int e[7]; uint8_t b88[88];
        vimbe_decode_air(bits, w, e); vimbe_u_to_bits(w, b88);
        dv_bits_to_bytes(u->d + 11 * (s->rf_p25n - 1), b88, 88);
        if (++s->rf_p25n > 9) { s->rf_p25n = 0; s->rf.frames++; sp__rf_send(s, u); }
        return;
    }
    if (mode == DV_MODE_M17 && s->rf_m17n && nbits == 64) {
        sn_copy(u->d + 28 + 8 * (s->rf_m17n - 1), bits, 8);         /* Codec 2: 8 packed bytes (dv_vocoder.h)      */
        if (++s->rf_m17n > 2) { s->rf_m17n = 0; int last = u->type == SU_TERM; sp__rf_send(s, u); if (last) { s->rf.ended = 1; sp__rf_end(s, now); } }
        return;
    }
    if (mode == DV_MODE_NXDN && nbits == 72 && s->rf.dir == HD_RFNET && s->P->fec72) {
        s->P->fec72(s->P->ctx, bits, s->rf_nx49[s->rf_nxn & 3]);
        if (++s->rf_nxn == 4) {
            s->rf_nxn = 0; sn_zero(u, (int)sizeof *u); u->mode = DV_MODE_NXDN; u->type = SU_VOICE; u->n = 33;
            u->d[0] = (uint8_t)(NXDN_RFCT_RDCH << 6 | NXDN_USC_SACCH_SS << 4 | NXDN_STEAL_NONE << 2 | NXDN_DIR_INBOUND << 1);
            u->d[0] |= (uint8_t)dv_parity32((uint32_t)u->d[0] >> 4);
            uint8_t msg[9], mb[72], info[26]; struct nxdn_l3 m = { NXDN_MT_VCALL, 0, 1, 0, s->rf.src, s->rf.dst, 0 };
            nxdn_l3_put(msg, 9, &m); dv_bytes_to_bits(mb, msg, 9); nxdn_sacch_sf(info, s->c->ran, mb, s->rf_seq & 3); s->rf_seq++;
            uint8_t bb[224]; for (int i = 0; i < 224; i++) bb[i] = 0;
            for (int k = 0; k < 4; k++) for (int i = 0; i < 49; i++) bb[49 * k + i] = s->rf_nx49[k][i];
            uint8_t sb[32]; for (int i = 0; i < 32; i++) sb[i] = i < 26 ? info[i] : 0;
            dv_bits_to_bytes(u->d + 1, sb, 32); dv_bits_to_bytes(u->d + 5, bb, 224);
            sp__rf_send(s, u);
        }
    }
}
/* the receiver ended the call (dv_sink.call_end) */
SP_FN void spot_rf_call_end(struct spot *s) { sp__rf_end(s, s->P->ms()); }

/* ---------------------------------------------------------------- the main pass */
SP_FN void sp__try_netrf(struct spot *s, uint32_t now)
{
    const struct spot_set *c = s->c; struct spot_call *k = &s->net;
    if (!s->qn || !k->active) return;
    if (k->why || k->tot || k->logged || s->floor == FL_NETRF) return;   /* logged: this call is (was) on the air  */                            /* this call was refused once: shown and logged          */
    if (s->floor == FL_RFNET) { k->why = SG_FLOOR; s->n_refused[SG_FLOOR]++; return; }
    if (s->floor == FL_RFHANG && now - s->t_floor < (uint32_t)c->rfhang_ms && k->dst != s->rf.dst) return;   /* room for the reply */
    if (k->enc) { k->why = SG_ENC; s->n_refused[SG_ENC]++; return; }
    if (c->mode == DV_MODE_NXDN && spot_rf_tx(c)) { k->why = SG_NOFEC; s->n_refused[SG_NOFEC]++; return; }
    uint32_t have = (uint32_t)s->qn * sp__frame_ms(c->mode);
    if (have < (uint32_t)c->netjit_ms && !k->ended) return; /* the jitter buffer fills first                           */
    int g;
    if (s->keyed) { g = spot_gate(s, now); if (g == SG_BICAT) g = SG_OK; }   /* TX hang: re-checked, no new key-up */
    else g = sp__key(s, now);
    if (g && s->keyed) { sp__unkey(s); s->floor = FL_NETHANG; s->t_floor = now; }
    if (g) {
        k->why = (uint8_t)g; s->n_refused[g]++;
        if (g != SG_705ONLY && g != s->last_gate) { char t[80], *p = sp__ps(t, "NO TX: "); sp__ps(p, sg_why(g)); s->P->log(t); }
        s->last_gate = g; return;
    }
    s->last_gate = SG_OK;
    k->dir = HD_NETRF; k->logged = 1; s->floor = FL_NETRF; s->t_floor = now; s->run++;
    sp__begin_air(s, &s->q[s->qh]);
}
SP_FN void sp__pace(struct spot *s, uint32_t now)
{
    if (s->floor != FL_NETRF) return;
    if (!s->keyed) { s->floor = FL_IDLE; return; }          /* txguard ended it (txmax, HALT, the runtime)          */
    if (now - s->t_key >= (uint32_t)s->c->tot_s * 1000u && s->net.active) {
        s->net.tot = 1; s->n_tot++; s->P->log("NET>RF time-out: call cut"); sp__release(s, now); return;
    }
    uint32_t fm = sp__frame_ms(s->c->mode);
    for (int guard = 0; guard < 8 && s->keyed && sp__ahead(s, now) + fm < 390u; guard++) {
        if (s->qn) {
            struct spot_unit *u = &s->q[s->qh]; s->qh = (s->qh + 1) % SP_Q; s->qn--;
            if (sp__voice_air(s, u)) { s->last = *u; s->have_last = 1; s->repeat = 0; }
            continue;
        }
        if (s->net.ended || !s->net.active || now - s->net.t_last >= 1500u) { sp__release(s, now); return; }
        if (sp__ahead(s, now) > fm) break;                 /* audio still queued: wait for the network           */
        if (!sp__fill(s)) { sp__release(s, now); return; }    /* an AMBE+2 gap: end with a proper terminator           */
    }
}
SP_FN void spot_poll(struct spot *s)
{
    uint8_t b[SPOT_PKT_MAX], o[SPOT_PKT_MAX]; struct spot_unit u; int got;
    for (int guard = 0; guard < 64 && s->sock_ok; guard++) {
        int r = s->P->recv(b, sizeof b);
        if (r == 0) break;
        uint32_t now = s->P->ms();
        if (r < 0) { if (s->c->mode == DV_MODE_M17) m17g_net_down(&s->g.m, now); else sl_net_down(s->L, now); break; }
        int n = sp__gw_rx(s, now, b, r, o, &u, &got);
        sp__out(s, o, n);
        if (got) sp__net_unit(s, &u, now);
    }
    uint32_t now = s->P->ms();
    int n = sp__gw_tick(s, now, o); sp__out(s, o, n);
    if (!s->sock_ok && (s->L->flags & SL_F_REOPEN)) sp__out(s, o, 0);
    /* a network call that went silent */
    if (s->net.active && now - s->net.t_last >= 1500u) { if (s->floor != FL_NETRF) { s->qn = 0; } sp__net_end(s, now); if (s->floor != FL_NETRF && s->floor != FL_TXHANG) { s->floor = FL_NETHANG; s->t_floor = now; } }
    if (s->rf.active && now - s->rf.t_last >= 1500u) sp__rf_end(s, now);
    if (s->rf.active && s->rf.dir == HD_RFNET && !s->rf.tot && now - s->rf.t0 >= (uint32_t)s->c->tot_s * 1000u) {
        s->n_tot++; s->P->log("RF>NET time-out: the rest of the over is not forwarded");
        sp__rf_term(s); s->rf.tot = 1;
    }
    sp__try_netrf(s, now);
    sp__pace(s, now);
    /* hang times; the CW ID at the end of a transmission when it is due */
    if (s->floor == FL_TXHANG) {
        if (now - s->t_floor >= (uint32_t)s->c->txhang_ms) {
            if (s->keyed && sp__id_due(s, now)) sp__cwid(s);
            sp__unkey(s); s->floor = FL_NETHANG; s->t_floor = now;
            if (s->net.active && s->net.ended) sp__net_end(s, now);   /* a cut call stays until it goes silent    */
        } else if (s->keyed && sp__ahead(s, now) < 100u) sp__silence_ms(s, 40);   /* carrier held                       */
    }
    if ((s->floor == FL_RFHANG && now - s->t_floor >= (uint32_t)s->c->rfhang_ms) ||
        (s->floor == FL_NETHANG && now - s->t_floor >= (uint32_t)s->c->nethang_ms)) s->floor = FL_IDLE;
    if (s->floor == FL_NETHANG || s->floor == FL_IDLE) {
        /* a CW ID owed after a transmission that ended without one (the next call never came) */
        if (s->tx_since_id && !s->keyed && sp__id_due(s, now) && spot_gate(s, now) == SG_OK && s->c->cwid_min) {
            if (sp__key(s, now) == SG_OK) { sp__cwid(s); sp__unkey(s); }
        }
    }
    if (s->net.ended && !s->net.active) s->net.ended = 0;
}
/* HALT: a touch on the state box, EXIT, PTT: transmission ends at once (release frames unless exiting) */
SP_FN void spot_halt(struct spot *s, int with_release)
{
    uint32_t now = s->P->ms();
    if (s->keyed && with_release) sp__release(s, now);
    sp__unkey(s);
    if (s->floor == FL_NETRF || s->floor == FL_TXHANG) { s->floor = FL_NETHANG; s->t_floor = now; }
    if (s->net.active) { s->net.tot = 1; }
}
/* the protocol's goodbye; the caller waits for the link to close (it polls) */
SP_FN void spot_stop(struct spot *s)
{
    uint8_t o[SPOT_PKT_MAX]; uint32_t now = s->P->ms(); int n;
    spot_halt(s, 0);
    if (s->rf.active) sp__rf_end(s, now);
    if (s->net.active) sp__net_end(s, now);
    switch (s->c->mode) {
    case DV_MODE_DMR: n = hbp_stop(&s->g.h, now, o); break;
    case DV_MODE_YSF: n = ysfg_stop(&s->g.y, now, o); break;
    case DV_MODE_P25: n = p25g_stop(&s->g.p, now, o); break;
    case DV_MODE_NXDN: n = nxdng_stop(&s->g.x, now, o); break;
    default: n = m17g_stop(&s->g.m, now, o); break;
    }
    sp__out(s, o, n);
}
static inline int spot_state(const struct spot *s) { return s->L ? s->L->st : SL_IDLE; }
#endif
