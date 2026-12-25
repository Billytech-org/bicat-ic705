/* spot_net.h - BillySpot's network side, the parts every gateway shares: the call unit that passes between a gateway
 * and the core (spot_core.h), and the client link state machine (connect, keep-alive, lost link, back-off, close).
 * Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. The state machine is HOTSPOT's m17ip.h link (M17 Internet Interface) made protocol-neutral; the timer
 * values per protocol are in each gateway (docs/research/billyspot_protocols.md).
 *
 * A gateway (net_hbp.h, net_ysf.h, net_p25.h, net_nxdn.h, net_m17.h) has the same five calls; each may hand back one
 * datagram to send (its length, 0 = nothing) in out (SPOT_PKT_MAX bytes):
 *   X_start(g, now, out)               begin linking
 *   X_rx(g, now, b, n, out, u, *got)    a datagram from the server; *got = 1 when it carried a call unit (u filled)
 *   X_tick(g, now, out)                timers: retries, keep-alive, lost link, back-off
 *   X_stop(g, now, out)                the protocol's goodbye
 *   X_send(g, u, idx, out)             datagram idx of a unit (P25: nine records per LDU); 0 = no more
 * When SL_F_REOPEN is set in L.flags the caller opens a new socket before sending (a lost link may mean a new address). */
#ifndef SPOT_NET_H
#define SPOT_NET_H
#include <stdint.h>

#define SPOT_PKT_MAX 320                    /* the longest datagram we build: RPTC 302                              */

/* ---------------------------------------------------------------- the call unit (mode-neutral) */
enum { SU_NONE = 0, SU_HDR, SU_VOICE, SU_TERM };
#define SUF_PRIV   0x01u                     /* DMR private call / NXDN individual                                   */
#define SUF_ENC    0x02u                     /* encrypted: shown, never transmitted on RF                            */
#define SUF_SYNC   0x04u                     /* DMR: the voice burst carries sync (A)                                */
#define SUF_DATA   0x08u                     /* DMR: a data burst (dt = data type)                                    */
#define SUF_LC     0x10u                     /* P25 LDU1: src / dst valid                                             */
#define SUF_LOST   0x20u                     /* some of the unit's payload was lost on the network (zeros in its place)*/
#define SUF_VW     0x40u                     /* YSF: voice frame in V/D mode 2 = DN (clear: VW / other)               */
struct spot_unit {
    uint8_t mode, type, seq, flags;          /* mode = DV_MODE_*; seq: DMR A-F 0-5, P25 0 LDU1 / 1 LDU2, YSF / M17 FN  */
    uint8_t slot, dt;                        /* DMR slot 1 / 2, data type                                             */
    uint16_t lost;                           /* P25: bit i = IMBE frame i missing                                     */
    uint32_t src, dst, sid;                  /* numeric IDs (DMR, P25, NXDN), stream ID                               */
    char scall[11], dcall[11];               /* YSF / M17 calls, trimmed                                               */
    uint16_t n; uint8_t d[120];              /* DMR 33 (burst); YSF 120 (air frame); P25 99 (9 x 11 IMBE info);
                                              * NXDN 33 (network form); M17 44 (LSD 28 + payload 16)                  */
};

/* ---------------------------------------------------------------- the link */
enum { SL_IDLE, SL_CONNECTING, SL_LINKED, SL_WAIT, SL_REFUSED, SL_CLOSING, SL_CLOSED };
enum { SL_WHY_NONE, SL_WHY_NOANSWER, SL_WHY_NAK, SL_WHY_LOST, SL_WHY_CLOSED, SL_WHY_USER, SL_WHY_NET, SL_WHY_PASSWORD };
#define SL_F_REOPEN 0x1u
struct sl_par { uint32_t retry_ms, tries, dead_ms, ka_ms; };     /* per protocol                                     */
#define SL_BACKOFF0_MS    10000u
#define SL_BACKOFF_MAX_MS 60000u
#define SL_PASSWORD_MS    60000u            /* a refused password: not faster than once a minute (design 8.5)       */
#define SL_PASSWORD_TRIES 3                 /* then REFUSED: the user fixes the key file                            */
struct spot_link {
    uint8_t st, why, tries, flags, step, nak;
    uint32_t t_state, t_sent, t_rx, t_ka, backoff;
    uint32_t n_links, n_lost, n_bad, n_ka, n_rx, n_tx;
};
static inline void sl_to(struct spot_link *l, int st, uint32_t now) { l->st = (uint8_t)st; l->t_state = now; l->tries = 0; l->step = 0; }
static inline void sl_init(struct spot_link *l)
{ uint8_t *p = (uint8_t *)l; for (unsigned i = 0; i < sizeof *l; i++) p[i] = 0; l->backoff = SL_BACKOFF0_MS; }
static inline void sl_start(struct spot_link *l, uint32_t now)
{ sl_to(l, SL_CONNECTING, now); l->why = SL_WHY_NONE; l->backoff = SL_BACKOFF0_MS; l->flags |= SL_F_REOPEN; l->tries = 1; l->t_sent = now; }
static inline void sl_linked(struct spot_link *l, uint32_t now)
{ sl_to(l, SL_LINKED, now); l->t_rx = l->t_ka = now; l->n_links++; l->backoff = SL_BACKOFF0_MS; l->nak = 0; }
static inline void sl_wait(struct spot_link *l, uint32_t now, int why, uint32_t ms)
{ if (l->st == SL_LINKED) l->n_lost++; sl_to(l, SL_WAIT, now); l->why = (uint8_t)why; l->backoff = ms; }
/* a refused login: back off a minute, REFUSED after SL_PASSWORD_TRIES */
static inline void sl_refused(struct spot_link *l, uint32_t now, int why)
{
    if (++l->nak >= SL_PASSWORD_TRIES || why == SL_WHY_NAK) { sl_to(l, SL_REFUSED, now); l->why = (uint8_t)why; return; }
    sl_wait(l, now, why, SL_PASSWORD_MS);
}
/* the generic timers; returns 1 when the gateway should send its connect packet again now (CONNECTING retry or WAIT
 * over), 2 when a keep-alive is due, 3 when a CLOSING goodbye should be repeated, 0 nothing */
static inline int sl_tick(struct spot_link *l, const struct sl_par *p, uint32_t now)
{
    switch (l->st) {
    case SL_CONNECTING:
        if (now - l->t_sent < p->retry_ms) return 0;
        if (l->tries < p->tries) { l->tries++; l->t_sent = now; l->step = 0; return 1; }
        { uint32_t b = l->backoff; sl_to(l, SL_WAIT, now); l->why = SL_WHY_NOANSWER; l->backoff = b; }
        return 0;
    case SL_LINKED:
        if (now - l->t_rx >= p->dead_ms) { sl_wait(l, now, SL_WHY_LOST, 5000u); return 0; }
        if (now - l->t_ka >= p->ka_ms) { l->t_ka = now; l->n_ka++; return 2; }
        return 0;
    case SL_WAIT:
        if (now - l->t_state < l->backoff) return 0;
        {   int noans = l->why == SL_WHY_NOANSWER; uint32_t next = noans ? l->backoff * 2u : SL_BACKOFF0_MS;
            if (next > SL_BACKOFF_MAX_MS) next = SL_BACKOFF_MAX_MS;
            uint8_t why = l->why;
            sl_to(l, SL_CONNECTING, now); l->why = why; l->flags |= SL_F_REOPEN; l->tries = 1; l->t_sent = now;
            l->backoff = next; return 1; }
    case SL_CLOSING:
        if (now - l->t_sent < 1000u) return 0;
        if (l->tries >= 2) { sl_to(l, SL_CLOSED, now); return 0; }
        l->tries++; l->t_sent = now; return 3;
    default:
        return 0;
    }
}
/* the socket failed (no WLAN, DNS, a send error): wait and try again like a lost link */
static inline void sl_net_down(struct spot_link *l, uint32_t now)
{
    if (l->st == SL_CLOSING) { sl_to(l, SL_CLOSED, now); return; }
    if (l->st == SL_REFUSED || l->st == SL_CLOSED || l->st == SL_IDLE) return;
    sl_wait(l, now, SL_WHY_NET, SL_BACKOFF0_MS);
}
static inline const char *sl_state_name(int st)
{
    static const char *const N[] = { "IDLE", "LINKING", "LINKED", "WAITING", "REFUSED", "CLOSING", "CLOSED" };
    return st >= 0 && st <= SL_CLOSED ? N[st] : "?";
}
static inline const char *sl_why_name(int why)
{
    static const char *const W[] = { "", "no answer", "refused (NAK)", "lost", "server closed", "closed", "network", "refused: password" };
    return why >= 0 && why <= SL_WHY_PASSWORD ? W[why] : "";
}

/* ---------------------------------------------------------------- byte helpers */
static inline void sn_be32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16); b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v; }
static inline uint32_t sn_get32(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static inline void sn_be24(uint8_t *b, uint32_t v) { b[0] = (uint8_t)(v >> 16); b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)v; }
static inline uint32_t sn_get24(const uint8_t *b) { return (uint32_t)b[0] << 16 | (uint32_t)b[1] << 8 | b[2]; }
static inline int sn_is(const uint8_t *b, int n, const char *tag)
{ int i = 0; for (; tag[i]; i++) if (i >= n || b[i] != (uint8_t)tag[i]) return 0; return 1; }
static inline int sn_put(uint8_t *o, const char *s) { int i = 0; for (; s[i]; i++) o[i] = (uint8_t)s[i]; return i; }
/* a text into a fixed field of w bytes, space padded (upper case when up) */
static inline void sn_field(uint8_t *o, const char *s, int w, int up)
{
    int i = 0;
    for (; i < w && s && s[i]; i++) { char c = s[i]; if (up && c >= 'a' && c <= 'z') c = (char)(c - 32); o[i] = (uint8_t)c; }
    for (; i < w; i++) o[i] = ' ';
}
/* a fixed field back to text without its padding */
static inline void sn_unfield(char *d, const uint8_t *s, int w)
{
    int n = 0; for (; n < w && s[n] && s[n] >= 32 && s[n] < 127; n++) d[n] = (char)s[n];
    while (n && d[n - 1] == ' ') n--;
    d[n] = 0;
}
static inline void sn_copy(uint8_t *d, const uint8_t *s, int n) { for (int i = 0; i < n; i++) d[i] = s[i]; }
static inline void sn_zero(void *p, int n) { uint8_t *d = (uint8_t *)p; for (int i = 0; i < n; i++) d[i] = 0; }
/* unsigned decimal, right-aligned in w characters with leading zeros (RPTC numbers) */
static inline void sn_dec(uint8_t *o, uint32_t v, int w) { for (int i = w - 1; i >= 0; i--) { o[i] = (uint8_t)('0' + v % 10u); v /= 10u; } }
#endif
