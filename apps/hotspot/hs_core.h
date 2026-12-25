/* hs_core.h - HOTSPOT.APP's engine: the M17 reflector link (m17ip.h), the stream receiver (m17rx.h) and our own
 * Codec 2 3200 decoder (own_c2dec.h) behind a small platform table, so the same code runs in the app (B-ICAT's UDP
 * socket and speaker) and in the host test (tests: apps/hotspot/test/hshost.c with POSIX sockets and a clocked
 * speaker). Listen only: there is no transmit path in here at all (no tx_begin, no mic), and no voice is ever sent
 * to the reflector; the only packets sent are LSTN / CONN, PONG and DISC.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources: see m17ip.h and m17rx.h (M17 specification Parts I and II), own_c2dec.h (Codec 2 Algorithm Description).
 *
 *   static struct hs H; hs_init(&H, &plat, "N0TEST", 'C', listen, prebuf_frames);
 *   hs_start(&H);  loop { hs_poll(&H); ... }   hs_stop(&H) (sends DISC, waits for its acknowledgement, <= 3.5 s)
 */
#ifndef HS_CORE_H
#define HS_CORE_H
#include <stdint.h>
#include "m17ip.h"
#include "m17rx.h"
#include "own_c2dec.h"

struct hs_plat {
    int      (*reopen)(void);                        /* close the socket (if open) and open it again: 0 or < 0     */
    int      (*send)(const uint8_t *b, int n);       /* one datagram: n or < 0                                      */
    int      (*recv)(uint8_t *b, int max);           /* one datagram: its length, 0 = none waiting, < 0 = error     */
    int      (*spk_room)(void);                      /* free speaker samples                                        */
    int      (*spk_write)(const int16_t *pcm, int n);
    void     (*log)(const char *line);               /* B-ICAT's daily log (decode_out)                             */
    uint32_t (*ms)(void);
    void     (*sleep)(uint32_t ms);
    int      (*stop)(void);                          /* 1 = give up waiting (the runtime asks the app to end)       */
};
#define HS_HEARD     6
#define HS_SPK_AHEAD (3 * 320)                       /* speaker samples kept queued ahead (120 ms); the rest waits  */
struct hs_heard { char call[11], dst[11]; uint32_t ms, t_end, frames, lost; uint8_t play, enc, dt; };
struct hs {
    const struct hs_plat *P;
    struct m17_link L;
    struct mrx R;
    struct c2dec D;
    int16_t pcm[320];
    int spk_cap, sock_ok, last_st;
    uint32_t n_rx, n_crc, n_stream, n_busy, n_other, n_net_err, t_err_log;
    struct hs_heard heard[HS_HEARD]; int n_heard;
    struct mrx_info pend; uint8_t pending;           /* a stream silence ended: logged when it cannot resume any more */
    char call[11];
};

static inline char *hs__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static inline char *hs__pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }

static inline int hs_init(struct hs *h, const struct hs_plat *P, const char *call, char module, int listen, int prebuf)
{
    uint8_t *z = (uint8_t *)h; for (unsigned i = 0; i < sizeof *h; i++) z[i] = 0;
    h->P = P; uint8_t c6[6];
    int i = 0; for (; call[i] && i < 10; i++) h->call[i] = call[i]; h->call[i] = 0;
    if (m17_call_ok(call) || m17_addr_encode(call, c6)) return -1;
    if (module >= 'a' && module <= 'z') module = (char)(module - 32);
    if (module < 'A' || module > 'Z') return -2;
    ml_init(&h->L, c6, module, listen);
    mrx_init(&h->R, prebuf);
    c2dec_init(&h->D, 3200);
    h->last_st = -1;
    return 0;
}
/* send what a link call handed back, opening a new socket first when the link asks for one */
static inline void hs__out(struct hs *h, uint8_t *b, int n)
{
    uint32_t now = h->P->ms();
    if (h->L.flags & ML_F_REOPEN) {
        h->L.flags &= (uint8_t)~ML_F_REOPEN;
        h->sock_ok = h->P->reopen() == 0;
        if (!h->sock_ok) { h->n_net_err++; ml_net_down(&h->L, now); return; }
    }
    if (n > 0 && h->sock_ok && h->P->send(b, n) < 0) { h->n_net_err++; ml_net_down(&h->L, now); h->L.flags |= ML_F_REOPEN; }
}
static inline void hs_start(struct hs *h) { uint8_t o[16]; int n = ml_start(&h->L, h->P->ms(), o); hs__out(h, o, n); }

static inline void hs__heard(struct hs *h, const struct mrx_info *i)
{
    for (int k = HS_HEARD - 1; k > 0; k--) h->heard[k] = h->heard[k - 1];
    struct hs_heard *e = &h->heard[0];
    const char *who = i->orig[0] ? i->orig : i->src;
    int k = 0;
    for (; who[k] && k < 10; k++) { e->call[k] = who[k]; }
    e->call[k] = 0;
    for (k = 0; i->dst[k] && k < 10; k++) { e->dst[k] = i->dst[k]; }
    e->dst[k] = 0;
    e->ms = mrx_ms(i); e->t_end = i->t1; e->frames = i->frames; e->lost = i->lost + i->skip;     /* not heard either way */
    e->play = i->play; e->enc = i->enc; e->dt = i->dt;
    if (h->n_heard < HS_HEARD) h->n_heard++;
    char t[96], *p = hs__ps(t, "M17 "); p = hs__ps(p, e->call[0] ? e->call : "?"); p = hs__ps(p, " -> "); p = hs__ps(p, e->dst[0] ? e->dst : "?");
    *p++ = ' '; p = hs__pu(p, e->ms / 1000u); *p++ = '.'; p = hs__pu(p, e->ms / 100u % 10u); p = hs__ps(p, " s");
    if (e->lost) { p = hs__ps(p, ", lost "); p = hs__pu(p, e->lost); }
    if (!e->play) p = hs__ps(p, e->enc ? ", encrypted: not played" : e->dt == M17_DT_VD ? ", voice+data: not played" : ", not voice");
    h->P->log(t);
}
static inline void hs__state_log(struct hs *h)
{
    if (h->L.st == h->last_st) return;
    int was = h->last_st; h->last_st = h->L.st;
    char t[64], *p = hs__ps(t, "link ");
    p = hs__ps(p, ml_state_name(h->L.st));
    if (h->L.st == ML_WAIT || h->L.st == ML_REFUSED) {
        static const char *const W[] = { "", " (no answer)", " (NACK: module refused)", " (lost: 30 s silence)", " (reflector disconnected)", "", " (network)" };
        p = hs__ps(p, W[h->L.why < 7 ? h->L.why : 0]);
    }
    if (h->L.st == ML_CONNECTING && was == ML_CONNECTING) return;
    if (h->L.st == ML_CONNECTING && (was == ML_WAIT)) { if (h->L.why == ML_WHY_NOANSWER || h->L.why == ML_WHY_NET) return; }
    h->P->log(t);
}
/* one pass: every datagram waiting, the link's timers, the speaker */
static inline void hs_poll(struct hs *h)
{
    uint8_t b[64], o[16]; int k, n;
    for (int guard = 0; guard < 64 && h->sock_ok; guard++) {
        uint8_t big[1500]; int r = h->P->recv(big, sizeof big);
        if (r == 0) break;
        uint32_t now = h->P->ms();
        if (r < 0) { h->n_net_err++; ml_net_down(&h->L, now); break; }
        h->n_rx++;
        int m = r <= (int)sizeof b ? r : (int)sizeof b;   /* nothing we know is longer than 54; a long one is BAD   */
        for (int i = 0; i < m; i++) b[i] = big[i];
        n = ml_rx(&h->L, now, b, r <= (int)sizeof b ? r : 0, o, &k);
        hs__out(h, o, n);
        if (k == M17K_STREAM && h->L.st == ML_LINKED) {
            struct m17_stream_pkt sp; int e = m17_stream_parse(b, r, &sp);
            if (e == -2) { h->n_crc++; continue; }
            if (e) continue;
            h->n_stream++;
            int was = h->R.active;
            int ev = mrx_put(&h->R, &sp, now);
            if (ev == MRX_NEW) {
                if (h->pending) { hs__heard(h, &h->pend); h->pending = 0; }                 /* it will not resume now   */
                if (was) hs__heard(h, &h->R.last);                                          /* another SID took over    */
                c2dec_init(&h->D, 3200);
            } else if (ev == MRX_RESUME) h->pending = 0;                                    /* one stream after all     */
            else if (ev == MRX_BUSY) h->n_busy++;
        } else if (k == M17K_PACKET || k == M17K_OTHER) h->n_other++;
    }
    if (h->pending && h->P->ms() - h->pend.t1 >= MRX_RESUME_MS) { hs__heard(h, &h->pend); h->pending = 0; }
    n = ml_tick(&h->L, h->P->ms(), o); hs__out(h, o, n);
    if (!h->sock_ok && (h->L.flags & ML_F_REOPEN)) hs__out(h, o, 0);
    hs__state_log(h);
    /* the speaker: keep HS_SPK_AHEAD queued; a stream we do not play is drained without sound */
    if (!h->spk_cap || h->P->spk_room() > h->spk_cap) h->spk_cap = h->P->spk_room();
    for (int guard = 0; guard < 32; guard++) {
        int play = h->R.active && h->R.cur.play;
        if (play && h->spk_cap - h->P->spk_room() >= HS_SPK_AHEAD) break;
        uint8_t pay[16]; int r = mrx_pop(&h->R, h->P->ms(), pay);
        if (r == MRX_P_WAIT) break;
        if (r == MRX_P_END) {
            if (h->R.last.ended == 2) { if (h->pending) hs__heard(h, &h->pend); h->pend = h->R.last; h->pending = 1; }
            else hs__heard(h, &h->R.last);
            break;
        }
        if (!play) continue;
        if (r == MRX_P_SILENCE) for (int i = 0; i < 320; i++) h->pcm[i] = 0;
        else { c2dec_frame(&h->D, pay, h->pcm); c2dec_frame(&h->D, pay + 8, h->pcm + 160); }
        if (r == MRX_P_CONCEAL) for (int i = 0; i < 320; i++) h->pcm[i] = (int16_t)(h->pcm[i] / 2);   /* fade the repeat */
        int off = 0;
        for (int t = 0; off < 320 && t < 3; t++) { int w = h->P->spk_write(h->pcm + off, 320 - off); if (w <= 0) break; off += w; }
    }
}
static inline int hs_rx_on(const struct hs *h) { return h->R.active; }
/* end: DISC until acknowledged (ml_tick resends), at most about 3.5 s */
static inline void hs_stop(struct hs *h)
{
    if (h->pending) { hs__heard(h, &h->pend); h->pending = 0; }
    if (h->R.active) { h->R.cur.ended = 3; hs__heard(h, &h->R.cur); h->R.active = 0; }   /* cut by the exit: logged too */
    uint8_t o[16]; int n = ml_stop(&h->L, h->P->ms(), o); hs__out(h, o, n);
    uint32_t t0 = h->P->ms(); int acked = 0;
    while (h->L.st == ML_CLOSING && h->P->ms() - t0 < 3500u) {
        uint8_t b[64]; int r = h->sock_ok ? h->P->recv(b, sizeof b) : -1, k;
        if (r < 0) break;
        if (r > 0) { n = ml_rx(&h->L, h->P->ms(), b, r <= (int)sizeof b ? r : 0, o, &k); acked = h->L.st == ML_CLOSED; continue; }
        n = ml_tick(&h->L, h->P->ms(), o); hs__out(h, o, n);
        h->P->sleep(20);
    }
    if (n >= 0) h->P->log(acked ? "link closed (DISC acknowledged)" : "link closed");
}
#endif
