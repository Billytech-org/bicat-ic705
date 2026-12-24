/* MAIL.APP: a Winlink session over telnet, driving apps/common/b2f.h with the mail store (apps/common/mailstore.h)
 * and the runtime's TCP client (struct wl_net: icap_net_* in mail.c, POSIX sockets in test/host_wl.c).
 *   wl_start()  snapshot of the outbox, connect (host:port from MAIL.CFG wlhost=)
 *   wl_step()   one receive (timeout ms) fed to the session; call until it returns 0 (over); 2 minutes without a byte
 *               from the server end the session
 * The password is not here: the b2f host's pr() is the only place that could use it (none in this build, see b2f.h).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef MAIL_WL_H
#define MAIL_WL_H
#include "b2f.h"
#include "mailstore.h"

#define WL_OUTMAX 32
#define WL_IDLE_MS 120000u
#define WL_E_NOSYS (-6)
#define WL_E_CONN (-11)
#define WL_E_TIMEOUT (-12)
struct wl_net {
    int (*open)(const char *host, uint32_t port, uint32_t flags, uint32_t timeout_ms);
    int (*send)(int h, const void *b, uint32_t n, uint32_t timeout_ms);
    int (*recv)(int h, void *b, uint32_t n, uint32_t timeout_ms);
    int (*close)(int h);
};
struct wl_run {
    struct b2f s; struct b2f_host H;
    struct ms_store *ms; const struct wl_net *net; int h;
    int oid[WL_OUTMAX], nout;
    uint32_t last_rx; int over, result;
    void (*log)(void *u, const char *line); void *logu;
    int (*pr)(void *u, const char *challenge, char out[9]);
    uint8_t rb[512];
};
static int wl__send(void *u, const void *b, int n) { struct wl_run *w = u; return w->net->send(w->h, b, (uint32_t)n, 5000) == n ? n : -1; }
static int wl__count(void *u) { return ((struct wl_run *)u)->nout; }
static int wl__get(void *u, int i, uint8_t *b, int max)
{
    struct wl_run *w = u; struct ms_ent *e = ms_get(w->ms, w->oid[i]); if (!e || (int)e->len > max) return -1;
    return ms_read(w->ms, w->oid[i], 0, b, (uint32_t)max) == (int)e->len ? (int)e->len : -1;
}
static void wl__sent(void *u, int i) { struct wl_run *w = u; struct ms_ent *e = ms_get(w->ms, w->oid[i]); if (e) ms_set(w->ms, w->oid[i], 'S', e->flags | MS_READ); }
static int wl__have(void *u, const char *mid) { return ms_has_mid(((struct wl_run *)u)->ms, mid); }
static int wl__store(void *u, const uint8_t *m, int n) { int r = ms_add(((struct wl_run *)u)->ms, 'I', 0, m, (uint32_t)n); return r < 0 ? r : 0; }
static void wl__log(void *u, const char *l) { struct wl_run *w = u; if (w->log) w->log(w->logu, l); }
static int wl__pr(void *u, const char *c, char o[9]) { struct wl_run *w = u; return w->pr ? w->pr(w->logu, c, o) : -1; }
/* 0 started, < 0 not (the reason is logged) */
static int wl_start(struct wl_run *w, struct ms_store *ms, const struct wl_net *net, const char *call, const char *hostport,
                    uint8_t *cbuf, uint32_t cmax, uint8_t *ubuf, uint32_t umax, struct lzh *lz, uint32_t now)
{
    w->ms = ms; w->net = net; w->over = 0; w->result = 0; w->h = -1; w->nout = 0;
    for (int i = 0; i < ms->n && w->nout < WL_OUTMAX; i++) if (ms->e[i].folder == 'O' && !(ms->e[i].flags & MS_DEL)) w->oid[w->nout++] = ms->e[i].id;
    w->H.send = wl__send; w->H.out_count = wl__count; w->H.out_get = wl__get; w->H.out_sent = wl__sent;
    w->H.have_mid = wl__have; w->H.store = wl__store; w->H.log = wl__log; w->H.pr = wl__pr;
    b2f_init(&w->s, &w->H, w, call, cbuf, cmax, ubuf, umax, lz);
    char host[48]; uint32_t port = 8772; int k = 0;
    for (; hostport[k] && hostport[k] != ':' && k < 47; k++) host[k] = hostport[k];
    host[k] = 0;
    if (hostport[k] == ':') { port = 0; for (k++; hostport[k] >= '0' && hostport[k] <= '9'; k++) port = port * 10 + (uint32_t)(hostport[k] - '0'); }
    if (!host[0] || !port || port > 65535) { wl__log(w, "wlhost= is not host:port"); w->over = 1; return w->result = -1; }
    wl__log(w, "connecting ...");
    int h = net->open(host, port, 0, 10000);
    if (h < 0) { wl__log(w, h == WL_E_NOSYS ? "no network service in this firmware" : h == -9 ? "no Wi-Fi: join a network in Icom's WLAN menu" :
                         h == -10 ? "server name not found" : "could not connect"); w->over = 1; return w->result = h; }
    w->h = h; w->last_rx = now; return 0;
}
/* 1 still running, 0 over (w->s.st B2S_DONE = success) */
static int wl_step(struct wl_run *w, uint32_t now, uint32_t timeout_ms)
{
    if (w->over) return 0;
    int n = w->net->recv(w->h, w->rb, sizeof w->rb, timeout_ms);
    if (n > 0) { w->last_rx = now; b2f_feed(&w->s, w->rb, n); }
    else if (n == 0 && !b2f_over(&w->s)) { b2f__fail(&w->s, "server closed the connection"); }
    else if (n < 0 && n != WL_E_TIMEOUT && !b2f_over(&w->s)) { b2f__fail(&w->s, "connection lost"); }
    if (!b2f_over(&w->s) && now - w->last_rx > WL_IDLE_MS) b2f__fail(&w->s, "no answer for 2 minutes");
    if (b2f_over(&w->s)) { w->net->close(w->h); w->h = -1; w->over = 1; w->result = w->s.st == B2S_DONE ? 0 : -1; return 0; }
    return 1;
}
static void wl_abort(struct wl_run *w) { if (!w->over) { if (w->h >= 0) w->net->close(w->h); w->h = -1; w->over = 1; w->result = -1; b2f__fail(&w->s, "stopped by the user"); } }
#endif
