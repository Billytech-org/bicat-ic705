/* mailkiss.h - MAIL's KISS TNC over TCP (gap G53): PC programs (APRSIS32, Xastir, YAAC, Pat, Winlink Express, Dire
 * Wolf-style KISS clients) use the radio's packet modem through B-ICAT's server socket (API 34, runtime RA).
 * Header-only, freestanding; the network calls come in through struct mk_net (host tests: apps/mail/test/t_kiss.c).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources: apps/common/kiss.h (the KISS paper, K3MC / KA9Q 1987); docs/RUNTIME_RA.md (net_listen: one listening TCP
 * socket, handle 2; net_accept: a connection in one of the app's two slots).
 *
 *   kiss=1          MAIL listens on TCP kissport= (8001) while it runs; one PC at a time (a second one waits)
 *   frames heard    every frame MAIL's receiver decodes (AX.25, FX.25, IL2P, 1200 Bd or HF 300 Bd) goes to the PC as a
 *                   KISS data frame; MAIL's own work (MONITOR, mail, LINK, mailbox) goes on as before
 *   frames from PC  queued (4) and sent by MAIL only with kisstx=1 AND B-ICAT's transmit gates (tx=1, USB-D / FM-D,
 *                   DATA MOD = WLAN), each transmission through txguard.h (MAIL's 20 s limit, HALT on a touch / EXIT),
 *                   after the channel is clear (DCD) with the client's persistence / slot time (KISS P / SlotTime).
 *                   With kisstx=0 they are counted and dropped: a PC can never key the radio unless the owner said so.
 *   KISS commands   TXDELAY, P, SlotTime, TXtail, FullDuplex taken (full duplex ignored: MAIL always waits for a
 *                   clear channel); SetHardware, other ports and "return" ignored. */
#ifndef MAILKISS_H
#define MAILKISS_H
#include <stdint.h>
#include "kiss.h"

struct mk_net {
    int (*listen)(uint32_t port);                       /* handle >= 0 or an ICAP error                            */
    int (*accept)(int lh);                              /* a connection handle, or < 0 (none yet: ICAP_E_TIMEOUT)  */
    int (*send)(int h, const void *b, uint32_t n);      /* bytes sent or < 0                                       */
    int (*recv)(int h, void *b, uint32_t n);            /* bytes, 0 = closed, < 0 (ICAP_E_TIMEOUT = nothing yet)  */
    int (*close)(int h);
    uint32_t (*now)(void);                              /* ms                                                      */
};
#define MK_NQ   4                                       /* frames from the PC waiting for the channel              */
#define MK_OUT  2048                                    /* KISS bytes of heard frames waiting for the PC           */
#define MK_E_TIMEOUT (-12)
#define MK_E_NOSYS   (-6)
#define MK_E_NONET   (-9)
#define MK_E_INUSE   (-14)
struct mailkiss {
    const struct mk_net *N;
    uint32_t port; uint8_t on, txok;
    int lh, ch; uint32_t retry_at; int lerr;            /* listen handle, client handle, next listen try, last error */
    struct kiss_dec dec; struct kiss_par par;
    uint8_t q[MK_NQ][KISS_MAXF]; uint16_t ql[MK_NQ]; uint8_t qh, qn;
    uint8_t out[MK_OUT]; uint16_t no;
    uint32_t to_pc, from_pc, sent, dropped, clients;
};
static void mk_init(struct mailkiss *K, const struct mk_net *N, uint32_t port, int on, int txok, uint16_t txdelay_ms)
{
    uint8_t *z = (uint8_t *)K; for (unsigned i = 0; i < sizeof *K; i++) z[i] = 0;
    K->N = N; K->port = port ? port : 8001u; K->on = (uint8_t)(on != 0); K->txok = (uint8_t)(txok != 0);
    K->lh = -1; K->ch = -1; kiss_dec_init(&K->dec); kiss_par_default(&K->par, txdelay_ms);
}
static void mk_drop_client(struct mailkiss *K) { if (!K->N) return; if (K->ch >= 0) K->N->close(K->ch); K->ch = -1; K->no = 0; kiss_dec_init(&K->dec); }
static void mk_stop(struct mailkiss *K) { if (!K->N) return; mk_drop_client(K); if (K->lh >= 0) K->N->close(K->lh); K->lh = -1; }   /* N: 0 before mk_init */
/* a frame decoded on the air (no FCS) -> the PC */
static void mk_heard(struct mailkiss *K, const uint8_t *f, int n)
{
    if (!K->on || K->ch < 0) return;
    int r = kiss_encode(K->out + K->no, MK_OUT - K->no, 0x00, f, n);
    if (r < 0) { K->dropped++; return; }               /* the PC does not read: newest frames dropped            */
    K->no = (uint16_t)(K->no + r); K->to_pc++;
}
/* one decoded KISS frame from the PC */
static void mk__frame(struct mailkiss *K, const uint8_t *b, int n)
{
    const uint8_t *d = 0; int m = kiss_take(&K->par, b, n, &d);
    if (m <= 0) return;
    K->from_pc++;
    if (!K->txok || !kiss_ax25_ok(d, m) || K->qn == MK_NQ) { K->dropped++; return; }
    int i = (K->qh + K->qn) % MK_NQ; for (int k = 0; k < m; k++) K->q[i][k] = d[k];
    K->ql[i] = (uint16_t)m; K->qn++;
}
/* call often from the main loop: listen, accept, read the PC, write heard frames out */
static void mk_service(struct mailkiss *K)
{
    if (!K->on) return;
    uint32_t t = K->N->now();
    if (K->lh < 0) {
        if ((int32_t)(t - K->retry_at) < 0 || K->lerr == MK_E_NOSYS) return;
        int r = K->N->listen(K->port);
        if (r < 0) { K->lerr = r; K->retry_at = t + 5000u; return; }
        K->lh = r; K->lerr = 0;
    }
    if (K->ch < 0) {
        int a = K->N->accept(K->lh);
        if (a < 0) { if (a != MK_E_TIMEOUT && a != -8) { K->N->close(K->lh); K->lh = -1; K->lerr = a; K->retry_at = t + 5000u; } return; }
        K->ch = a; K->no = 0; K->clients++; kiss_dec_init(&K->dec);
    }
    uint8_t b[256];
    for (int loops = 0; loops < 4; loops++) {
        int r = K->N->recv(K->ch, b, sizeof b);
        if (r == 0 || (r < 0 && r != MK_E_TIMEOUT)) { mk_drop_client(K); return; }   /* closed / gone            */
        if (r < 0) break;
        for (int i = 0; i < r; i++) { int n = kiss_feed(&K->dec, b[i]); if (n) mk__frame(K, K->dec.buf, n); }
        if (r < (int)sizeof b) break;
    }
    if (K->no) {
        int s = K->N->send(K->ch, K->out, K->no);
        if (s < 0 && s != MK_E_TIMEOUT) { mk_drop_client(K); return; }
        if (s > 0) { for (int i = s; i < K->no; i++) K->out[i - s] = K->out[i]; K->no = (uint16_t)(K->no - s); }
    }
}
/* the next frame from the PC to send (0 = none); mk_sent after it went out */
static int mk_peek(const struct mailkiss *K, const uint8_t **f) { if (!K->qn) return 0; *f = K->q[K->qh]; return K->ql[K->qh]; }
static void mk_pop(struct mailkiss *K) { if (!K->qn) return; K->qh = (uint8_t)((K->qh + 1) % MK_NQ); K->qn--; K->sent++; }
/* channel access with the client's P / SlotTime: 1 = key now (rnd: a random byte) */
static int mk_persist(const struct mailkiss *K, uint8_t rnd) { return rnd <= K->par.p; }
/* status for the title / SETUP: "KISS 8001 PC", "KISS 8001 waiting", "KISS: needs runtime RA" ... */
static char *mk_status(const struct mailkiss *K, char *p)
{
    const char *s = !K->on ? "" : K->lerr == MK_E_NOSYS ? "KISS: needs B-ICAT API 34" : K->lerr == MK_E_NONET ? "KISS: no Wi-Fi"
                  : K->lerr == MK_E_INUSE ? "KISS: port in use" : K->lerr ? "KISS: listen failed" : 0;
    if (s) { while (*s) *p++ = *s++; *p = 0; return p; }
    if (!K->on) { *p = 0; return p; }
    const char *h = "KISS "; while (*h) *p++ = *h++;
    char t[8]; int n = 0; uint32_t v = K->port; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n];
    h = K->ch >= 0 ? (K->txok ? " PC" : " PC (RX only)") : " waiting"; while (*h) *p++ = *h++;
    *p = 0; return p;
}
#endif
