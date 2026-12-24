/* AX.25 v2.2 link layer for MAIL.APP, written from "AX.25 Link Access Protocol for Amateur Packet Radio, Version 2.2"
 * (TAPR, 1998, revised 2017): address field (section 3.12), control field formats (4.2, modulo 8 only), the frame
 * types (4.3), command / response bits (6.1.2), and the data-link state machine of its SDL (appendix C4: states
 * Disconnected, Awaiting Connection, Awaiting Release, Connected, Timer Recovery; T1, T3, N2, k, the V(S) / V(R) / V(A)
 * variables, REJ recovery, enquiry with the P bit).
 *   Frames:   ax25_parse() splits a received frame (without its FCS); ax25_build() makes one.
 *   Calls:    ax25_call() "N0TEST-5" -> address; ax25_fmt() back.
 *   Link:     struct ax25_link, one connection to one peer. ax25_rx() takes every frame heard; ax25_out() gives the
 *             next frame to send (lazy: the caller asks when the channel is clear, so acknowledgements carry the newest
 *             N(R)); ax25_sent() after the transmission ends (T1 runs from there); ax25_tick() runs the timers.
 * Not implemented (not needed by v1): modulo 128 / SABME (refused with DM, so the peer falls back to SABM), SREJ, XID,
 * segmentation, digipeating. The link never answers on its own unless its mode says so (AX25_ANSWER_*): v1 MAIL keeps
 * AX25_ANSWER_SILENT, so a connect request to us transmits nothing.
 * Header-only, freestanding, no libc. SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef APP_AX25_H
#define APP_AX25_H
#include <stdint.h>

#define AX25_MAXDIGI 8
#define AX25_MAXINFO 256
#define AX25_MAXFRAME (7 * (2 + AX25_MAXDIGI) + 2 + AX25_MAXINFO)

struct ax25_addr { char call[7]; uint8_t ssid; uint8_t bit7; };   /* bit7: C bit (dst / src) or H bit (digipeater) */

/* ---- control field (modulo 8) */
enum { AX_I = 0, AX_S = 1, AX_U = 3 };
#define AX_RR    0x01
#define AX_RNR   0x05
#define AX_REJ   0x09
#define AX_SREJ  0x0d
#define AX_SABM  0x2f
#define AX_SABME 0x6f
#define AX_DISC  0x43
#define AX_DM    0x0f
#define AX_UA    0x63
#define AX_FRMR  0x87
#define AX_UI    0x03
#define AX_XID   0xaf
#define AX_TEST  0xe3
#define AX_PF    0x10
#define AX_PID_NONE 0xf0

struct ax25_frame {
    struct ax25_addr dst, src, digi[AX25_MAXDIGI]; int ndigi;
    int cmd;                 /* 1 command, 0 response, -1 old version (both C bits equal)                         */
    uint8_t ctl; int kind;   /* AX_I / AX_S / AX_U                                                                */
    int type;                /* S: AX_RR..AX_SREJ; U: the control byte without P/F; I: 0                           */
    int pf, ns, nr;
    int pid;                 /* -1 none                                                                           */
    const uint8_t *info; int ilen;
};

static int ax25__upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
/* "CALL" or "CALL-SS" (SSID 0-15) -> address; 0 if not a valid AX.25 call (1-6 of A-Z 0-9) */
static int ax25_call(struct ax25_addr *a, const char *s)
{
    int i = 0; for (; s[i] && s[i] != '-' && s[i] != '*'; i++) {
        int c = ax25__upper(s[i]); if (i >= 6 || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        a->call[i] = (char)c;
    }
    if (!i) return 0;
    for (int k = i; k < 7; k++) a->call[k] = 0;
    int ss = 0;
    if (s[i] == '-') { i++; if (!s[i]) return 0; for (int d = 0; s[i] >= '0' && s[i] <= '9'; i++, d++) { if (d > 1) return 0; ss = ss * 10 + s[i] - '0'; } }
    if (ss > 15 || (s[i] && !(s[i] == '*' && !s[i + 1]))) return 0;
    a->ssid = (uint8_t)ss; a->bit7 = s[i] == '*';
    return 1;
}
static char *ax25_fmt(char *o, const struct ax25_addr *a)    /* "CALL" / "CALL-SS"; returns the end */
{
    for (int i = 0; i < 6 && a->call[i]; i++) *o++ = a->call[i];
    if (a->ssid) { *o++ = '-'; if (a->ssid >= 10) *o++ = '1'; *o++ = (char)('0' + a->ssid % 10); }
    *o = 0; return o;
}
static int ax25_same(const struct ax25_addr *a, const struct ax25_addr *b)   /* call and SSID */
{
    for (int i = 0; i < 6; i++) if (a->call[i] != b->call[i]) return 0;
    return a->ssid == b->ssid;
}
static int ax25_same_call(const struct ax25_addr *a, const struct ax25_addr *b) { struct ax25_addr x = *a; x.ssid = b->ssid; return ax25_same(&x, b); }

static int ax25__get(const uint8_t *p, struct ax25_addr *a)
{
    int k = 0;
    for (int i = 0; i < 6; i++) {
        if (p[i] & 1) return 0;
        int c = p[i] >> 1;
        if (c == ' ') { for (int j = i + 1; j < 6; j++) if ((p[j] >> 1) != ' ') return 0; break; }
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        a->call[k++] = (char)c;
    }
    if (!k) return 0;
    for (; k < 7; k++) a->call[k] = 0;
    a->ssid = (uint8_t)((p[6] >> 1) & 15); a->bit7 = (uint8_t)(p[6] >> 7);
    return 1;
}
/* 1 = a valid frame (fields in o; info points into f); 0 = not AX.25 */
static int ax25_parse(const uint8_t *f, int n, struct ax25_frame *o)
{
    if (n < 15) return 0;
    if (!ax25__get(f, &o->dst) || (f[6] & 1) || !ax25__get(f + 7, &o->src)) return 0;
    int a = 14; o->ndigi = 0;
    if (!(f[13] & 1)) {
        for (;;) {
            if (o->ndigi >= AX25_MAXDIGI || a + 7 > n) return 0;
            if (!ax25__get(f + a, &o->digi[o->ndigi++])) return 0;
            a += 7; if (f[a - 1] & 1) break;
        }
    }
    if (a >= n) return 0;
    o->cmd = o->dst.bit7 == o->src.bit7 ? -1 : o->dst.bit7;
    uint8_t c = f[a++]; o->ctl = c; o->pid = -1; o->info = f + a; o->ilen = 0; o->ns = o->nr = 0;
    o->pf = (c & AX_PF) != 0;
    if (!(c & 1)) { o->kind = AX_I; o->type = 0; o->ns = (c >> 1) & 7; o->nr = c >> 5; }
    else if ((c & 3) == 1) { o->kind = AX_S; o->type = c & 0x0f; o->nr = c >> 5; }
    else { o->kind = AX_U; o->type = c & ~AX_PF; }
    if (o->kind == AX_I || (o->kind == AX_U && o->type == AX_UI)) {
        if (a >= n) return o->kind == AX_U ? (o->ilen = 0, 1) : 0;
        o->pid = f[a++];
    }
    o->info = f + a; o->ilen = n - a;
    if (o->ilen > AX25_MAXINFO) return 0;
    if (o->kind == AX_S && o->ilen) return 0;
    return 1;
}
static void ax25__put(uint8_t *p, const struct ax25_addr *a, int bit7, int last)
{
    for (int i = 0; i < 6; i++) p[i] = (uint8_t)((a->call[i] ? a->call[i] : ' ') << 1);
    p[6] = (uint8_t)(0x60 | (a->ssid & 15) << 1 | (bit7 ? 0x80 : 0) | (last ? 1 : 0));
}
/* frame without FCS; cmd: 1 command (C bit in dst), 0 response (C bit in src); pid < 0: none; returns length or -1 */
static int ax25_build(uint8_t *o, int max, const struct ax25_addr *dst, const struct ax25_addr *src,
                      const struct ax25_addr *digi, int nd, int cmd, uint8_t ctl, int pid, const uint8_t *info, int il)
{
    int n = 14 + 7 * nd + 1 + (pid >= 0) + il;
    if (nd > AX25_MAXDIGI || il > AX25_MAXINFO || n > max) return -1;
    ax25__put(o, dst, cmd, 0); ax25__put(o + 7, src, !cmd, nd == 0);
    for (int i = 0; i < nd; i++) ax25__put(o + 14 + 7 * i, &digi[i], digi[i].bit7, i == nd - 1);
    int k = 14 + 7 * nd; o[k++] = ctl; if (pid >= 0) o[k++] = (uint8_t)pid;
    for (int i = 0; i < il; i++) o[k++] = info[i];
    return k;
}
/* "N0TEST-1 > N0BBS via WIDE1* : I1,2 P" style text of a frame header (o: at least 120 bytes) */
static char *ax25_describe(char *o, const struct ax25_frame *f)
{
    char *p = ax25_fmt(o, &f->src); *p++ = '>'; p = ax25_fmt(p, &f->dst);
    for (int i = 0; i < f->ndigi; i++) { *p++ = ','; p = ax25_fmt(p, &f->digi[i]); if (f->digi[i].bit7) *p++ = '*'; }
    *p++ = ' ';
    const char *nm = 0;
    if (f->kind == AX_I) { *p++ = 'I'; *p++ = (char)('0' + f->ns); *p++ = ','; *p++ = (char)('0' + f->nr); }
    else if (f->kind == AX_S) { nm = f->type == AX_RR ? "RR" : f->type == AX_RNR ? "RNR" : f->type == AX_REJ ? "REJ" : "SREJ"; while (*nm) *p++ = *nm++; *p++ = (char)('0' + f->nr); }
    else { nm = f->type == AX_UI ? "UI" : f->type == AX_SABM ? "SABM" : f->type == AX_SABME ? "SABME" : f->type == AX_DISC ? "DISC" : f->type == AX_DM ? "DM"
                : f->type == AX_UA ? "UA" : f->type == AX_FRMR ? "FRMR" : f->type == AX_XID ? "XID" : f->type == AX_TEST ? "TEST" : "U?"; while (*nm) *p++ = *nm++; }
    if (f->pf) { *p++ = ' '; *p++ = f->cmd == 0 ? 'F' : 'P'; }
    *p = 0; return p;
}

/* ---------------------------------------------------------------- the data link (one connection) */
enum { AXS_DISC = 0, AXS_AWAIT_CONN, AXS_AWAIT_REL, AXS_CONN, AXS_RECOV };
enum { AX25_ANSWER_SILENT = 0, AX25_ANSWER_DM, AX25_ANSWER_ACCEPT };   /* what an unasked-for SABM gets              */
enum { AXE_CONNECTED = 1, AXE_DISCONNECTED, AXE_REFUSED, AXE_TIMEOUT, AXE_RESET, AXE_RETRY };   /* events             */
#define AX25_SENDQ 2048                    /* bytes waiting to be sent                                              */
#define AX25_PACLEN_MAX 256

typedef void (*ax25_data_fn)(void *u, const uint8_t *p, int n);
typedef void (*ax25_event_fn)(void *u, int ev);

struct ax25_link {
    struct ax25_addr me, peer, path[AX25_MAXDIGI]; int npath;    /* path: as we send it (the digis toward the peer)   */
    int state, answer;
    uint8_t vs, vr, va, vtop;               /* V(S), V(R), V(A); vtop: one past the newest I-frame in sent[]          */
    int rc, peer_busy, rej_sent;
    uint32_t t1_at, t3_at; uint8_t t1_on, t3_on;
    uint32_t t1_ms, t3_ms; int n2, k, paclen;
    /* pending output (lazy) */
    uint8_t need_u, need_u_pf, need_s, need_s_f, need_enq;      /* need_u: AX_SABM / AX_DISC / AX_UA / AX_DM; need_s: AX_RR / AX_REJ */
    uint8_t sent_len[8]; uint8_t sent[8][AX25_PACLEN_MAX];       /* I-frames sent and not acknowledged, by N(S)     */
    uint8_t q[AX25_SENDQ]; int qn;                               /* data not yet in an I-frame                      */
    ax25_data_fn on_data; ax25_event_fn on_event; void *u;
    uint32_t frames_out, retries;
};

static void ax25_link_init(struct ax25_link *l, const struct ax25_addr *me, ax25_data_fn d, ax25_event_fn e, void *u)
{
    uint8_t *z = (uint8_t *)l; for (unsigned i = 0; i < sizeof *l; i++) z[i] = 0;
    l->me = *me; l->on_data = d; l->on_event = e; l->u = u;
    l->t1_ms = 4000; l->t3_ms = 180000; l->n2 = 10; l->k = 4; l->paclen = 128; l->answer = AX25_ANSWER_SILENT;
}
static void ax25__ev(struct ax25_link *l, int ev) { if (l->on_event) l->on_event(l->u, ev); }
static void ax25__clear(struct ax25_link *l)
{
    l->vs = l->vr = l->va = l->vtop = 0; l->peer_busy = l->rej_sent = 0; l->need_s = l->need_enq = 0;
}
static void ax25__t1(struct ax25_link *l, uint32_t now) { l->t1_on = 1; l->t1_at = now + l->t1_ms; }
static void ax25__t3(struct ax25_link *l, uint32_t now) { l->t3_on = 1; l->t3_at = now + l->t3_ms; }
static void ax25__down(struct ax25_link *l, int ev)
{
    l->state = AXS_DISC; l->t1_on = l->t3_on = 0; l->qn = 0; ax25__clear(l); ax25__ev(l, ev);
}
/* start a connection to peer via path ("" or "DIGI1,DIGI2"); 0, or -1 (busy, bad call or path) */
static int ax25_connect(struct ax25_link *l, const char *peer, const char *path, uint32_t now)
{
    if (l->state != AXS_DISC || !ax25_call(&l->peer, peer)) return -1;
    l->peer.bit7 = 0; l->npath = 0;
    char b[12]; int k = 0;
    for (const char *p = path; ; p++) {
        if (*p == ',' || *p == ' ' || !*p) {
            if (k) { b[k] = 0; if (l->npath >= AX25_MAXDIGI || !ax25_call(&l->path[l->npath], b)) return -1; l->path[l->npath++].bit7 = 0; k = 0; }
            if (!*p) break;
        } else if (k < 11) b[k++] = *p; else return -1;
    }
    ax25__clear(l); l->qn = 0; l->rc = 0;
    l->state = AXS_AWAIT_CONN; l->need_u = AX_SABM; l->need_u_pf = 1; ax25__t1(l, now);
    return 0;
}
static void ax25_disconnect(struct ax25_link *l, uint32_t now)
{
    if (l->state == AXS_CONN || l->state == AXS_RECOV) {
        l->qn = 0; l->rc = 0; l->t3_on = 0; l->need_u = AX_DISC; l->need_u_pf = 1; l->need_s = 0; l->need_enq = 0;
        l->state = AXS_AWAIT_REL; ax25__t1(l, now);
    } else if (l->state == AXS_AWAIT_CONN) { l->need_u = 0; ax25__down(l, AXE_DISCONNECTED); }
}
/* queue data for the peer: the bytes taken (less than n when the queue is full) */
static int ax25_send(struct ax25_link *l, const uint8_t *p, int n)
{
    if (l->state != AXS_CONN && l->state != AXS_RECOV) return 0;
    int k = 0; while (k < n && l->qn < AX25_SENDQ) l->q[l->qn++] = p[k++];
    return k;
}
/* N(R) is valid from V(A) to the newest frame sent: after a REJ or an enquiry V(S) may sit below frames already sent
 * once, and a late acknowledgement of those is valid (it also spares their second sending) */
static int ax25__nr_ok(const struct ax25_link *l, int nr) { return ((nr - l->va) & 7) <= ((l->vtop - l->va) & 7); }
static void ax25__va(struct ax25_link *l, int nr)
{
    l->va = (uint8_t)nr;
    if (((l->vs - l->va) & 7) > ((l->vtop - l->va) & 7)) l->vs = l->va;   /* V(S) was behind: skip what is acked */
}
static void ax25__acked(struct ax25_link *l, int nr, uint32_t now)   /* "check I-frames acknowledged" */
{
    if (l->peer_busy) { ax25__va(l, nr); return; }
    if (nr == l->vtop) { ax25__va(l, nr); l->t1_on = 0; ax25__t3(l, now); }
    else if (nr != l->va) { ax25__va(l, nr); ax25__t1(l, now); }
}
static void ax25__reestablish(struct ax25_link *l, uint32_t now)
{
    ax25__clear(l); l->rc = 0; l->t3_on = 0; l->need_u = AX_SABM; l->need_u_pf = 1; l->state = AXS_AWAIT_CONN; ax25__t1(l, now);
    ax25__ev(l, AXE_RESET);
}
/* is this frame for this link (from the peer to us)? */
static int ax25_for_link(const struct ax25_link *l, const struct ax25_frame *f)
{
    if (!ax25_same(&f->dst, &l->me)) return 0;
    for (int i = 0; i < f->ndigi; i++) if (!f->digi[i].bit7) return 0;      /* still on its way through a digipeater */
    return l->state == AXS_DISC || ax25_same(&f->src, &l->peer);
}
/* a frame addressed to us; returns 1 when the link took it */
static int ax25_rx(struct ax25_link *l, const struct ax25_frame *f, uint32_t now)
{
    if (!ax25_for_link(l, f)) return 0;
    int U = f->kind == AX_U ? f->type : -1, cmd = f->cmd != 0;
    switch (l->state) {
    case AXS_DISC:
        if (l->answer == AX25_ANSWER_SILENT) return 0;                      /* v1: never transmit unasked; the caller keeps the frame */
        if (U == AX_SABM && l->answer == AX25_ANSWER_ACCEPT) {
            l->peer = f->src; l->peer.bit7 = 0; l->npath = f->ndigi;
            for (int i = 0; i < f->ndigi; i++) { l->path[i] = f->digi[f->ndigi - 1 - i]; l->path[i].bit7 = 0; }
            ax25__clear(l); l->qn = 0; l->need_u = AX_UA; l->need_u_pf = (uint8_t)f->pf; l->state = AXS_CONN; ax25__t3(l, now);
            ax25__ev(l, AXE_CONNECTED);
        } else if (U != AX_UA && U != AX_DM && cmd && (f->pf || U == AX_SABM || U == AX_SABME || U == AX_DISC)) {
            l->peer = f->src; l->peer.bit7 = 0; l->npath = f->ndigi;
            for (int i = 0; i < f->ndigi; i++) { l->path[i] = f->digi[f->ndigi - 1 - i]; l->path[i].bit7 = 0; }
            l->need_u = AX_DM; l->need_u_pf = (uint8_t)f->pf;
        }
        return 1;
    case AXS_AWAIT_CONN:
        if (U == AX_UA && f->pf) { l->t1_on = 0; ax25__clear(l); l->rc = 0; l->state = AXS_CONN; ax25__t3(l, now); ax25__ev(l, AXE_CONNECTED); }
        else if (U == AX_DM && f->pf) { l->need_u = 0; ax25__down(l, AXE_REFUSED); }
        else if (U == AX_SABM) { l->need_u = AX_UA; l->need_u_pf = (uint8_t)f->pf; }   /* both called: answer, keep waiting */
        else if (U == AX_DISC) { l->need_u = AX_DM; l->need_u_pf = (uint8_t)f->pf; }
        return 1;
    case AXS_AWAIT_REL:
        if ((U == AX_UA || U == AX_DM) && f->pf) { l->need_u = 0; ax25__down(l, AXE_DISCONNECTED); }
        else if (U == AX_SABM || U == AX_DISC) { l->need_u = AX_DM; l->need_u_pf = (uint8_t)f->pf; }
        return 1;
    }
    /* connected or timer recovery */
    if (U == AX_SABM) {                                     /* reset by the peer (or our UA was lost): the queue goes only */
        int lose = l->vs != l->va;                           /* when frames were outstanding (SDL: V(S) != V(A))           */
        ax25__clear(l); if (lose) l->qn = 0;
        l->need_u = AX_UA; l->need_u_pf = (uint8_t)f->pf; l->t1_on = 0; l->state = AXS_CONN; ax25__t3(l, now);
        if (lose) ax25__ev(l, AXE_RESET);
        return 1;
    }
    if (U == AX_SABME) { ax25__down(l, AXE_DISCONNECTED); l->need_u = AX_DM; l->need_u_pf = (uint8_t)f->pf; return 1; }
    if (U == AX_DISC) { ax25__down(l, AXE_DISCONNECTED); l->need_u = AX_UA; l->need_u_pf = (uint8_t)f->pf; return 1; }
    if (U == AX_DM) { ax25__down(l, AXE_DISCONNECTED); return 1; }
    if (U == AX_FRMR) { ax25__reestablish(l, now); return 1; }
    if (f->kind == AX_U) return 1;                                           /* UA, UI, XID, TEST: nothing to do  */
    if (!ax25__nr_ok(l, f->nr)) { ax25__reestablish(l, now); return 1; }   /* N(R) error recovery               */
    int recov = l->state == AXS_RECOV;
    if (f->kind == AX_S) {
        l->peer_busy = f->type == AX_RNR;
        if (cmd && f->pf) { l->need_s = AX_RR; l->need_s_f = 1; }          /* enquiry: answer RR with F         */
        if (recov) {
            if (!cmd && f->pf) {                                              /* the answer to our enquiry         */
                l->t1_on = 0; ax25__va(l, f->nr);
                if (l->vtop == l->va) { l->vs = l->va; ax25__t3(l, now); l->rc = 0; }
                else { l->vs = l->va; ax25__t1(l, now); }                       /* retransmit from N(R)              */
                l->state = AXS_CONN;
            } else ax25__va(l, f->nr);
        } else if (f->type == AX_REJ) {
            l->va = l->vs = (uint8_t)f->nr; l->t1_on = 0; l->retries++;     /* resend from N(R): T1 starts with it */
            if (l->vs == l->vtop) ax25__t3(l, now);
        } else ax25__acked(l, f->nr, now);
        return 1;
    }
    /* I-frame (a command) */
    if (recov) ax25__va(l, f->nr); else ax25__acked(l, f->nr, now);
    if (f->ns == l->vr) {
        l->vr = (uint8_t)((l->vr + 1) & 7); l->rej_sent = 0;
        if (l->on_data && f->ilen) l->on_data(l->u, f->info, f->ilen);
        if (l->need_s != AX_REJ || !l->need_s_f) { l->need_s = AX_RR; l->need_s_f = l->need_s_f | (uint8_t)f->pf; }
    } else if (!l->rej_sent) { l->need_s = AX_REJ; l->need_s_f = (uint8_t)f->pf; l->rej_sent = 1; }
    else if (f->pf) { l->need_s = AX_RR; l->need_s_f = 1; }
    return 1;
}
static void ax25_tick(struct ax25_link *l, uint32_t now)
{
    if (l->t1_on && (int32_t)(now - l->t1_at) >= 0) {
        l->t1_on = 0;
        switch (l->state) {
        case AXS_AWAIT_CONN:
            if (l->rc >= l->n2) { l->need_u = 0; ax25__down(l, AXE_TIMEOUT); }
            else { l->rc++; l->retries++; l->need_u = AX_SABM; l->need_u_pf = 1; ax25__t1(l, now); ax25__ev(l, AXE_RETRY); }
            break;
        case AXS_AWAIT_REL:
            if (l->rc >= l->n2) { l->need_u = 0; ax25__down(l, AXE_DISCONNECTED); }
            else { l->rc++; l->retries++; l->need_u = AX_DISC; l->need_u_pf = 1; ax25__t1(l, now); }
            break;
        case AXS_CONN:
            l->rc = 1; l->need_enq = 1; l->state = AXS_RECOV; ax25__t1(l, now); l->retries++; break;
        case AXS_RECOV:
            if (l->rc >= l->n2) { l->need_u = AX_DM; l->need_u_pf = 0; ax25__down(l, AXE_TIMEOUT); }
            else { l->rc++; l->retries++; l->need_enq = 1; ax25__t1(l, now); ax25__ev(l, AXE_RETRY); }
            break;
        }
    }
    if (l->t3_on && (int32_t)(now - l->t3_at) >= 0 && l->state == AXS_CONN) {
        l->t3_on = 0; l->rc = 0; l->need_enq = 1; l->state = AXS_RECOV; ax25__t1(l, now);
    }
}
/* the next frame to send (into o, without FCS), 0 when there is none */
static int ax25_out(struct ax25_link *l, uint8_t *o, int max, uint32_t now)
{
    const struct ax25_addr *P = &l->peer;
    if (l->need_u) {
        int u = l->need_u, cmd = u == AX_SABM || u == AX_DISC; l->need_u = 0;
        l->frames_out++;
        return ax25_build(o, max, P, &l->me, l->path, l->npath, cmd, (uint8_t)(u | (l->need_u_pf ? AX_PF : 0)), -1, 0, 0);
    }
    if (l->state != AXS_CONN && l->state != AXS_RECOV) { l->need_s = l->need_enq = 0; return 0; }
    if (l->need_s && (l->need_s_f || l->need_s == AX_REJ)) {           /* a response that must go now            */
        int s = l->need_s, fb = l->need_s_f; l->need_s = 0; l->need_s_f = 0; l->frames_out++;
        return ax25_build(o, max, P, &l->me, l->path, l->npath, 0, (uint8_t)(s | (fb ? AX_PF : 0) | l->vr << 5), -1, 0, 0);
    }
    if (l->need_enq) {                                                   /* enquiry: RR command with P            */
        l->need_enq = 0; l->frames_out++; (void)now;
        return ax25_build(o, max, P, &l->me, l->path, l->npath, 1, (uint8_t)(AX_RR | AX_PF | l->vr << 5), -1, 0, 0);
    }
    if (l->state == AXS_CONN && !l->peer_busy && ((l->vs - l->va) & 7) < l->k) {
        int len;
        if (l->vs != l->vtop) len = l->sent_len[l->vs];                  /* retransmission                        */
        else if (l->qn) {
            len = l->qn < l->paclen ? l->qn : l->paclen; if (len > AX25_PACLEN_MAX) len = AX25_PACLEN_MAX;
            for (int i = 0; i < len; i++) l->sent[l->vs][i] = l->q[i];
            for (int i = len; i < l->qn; i++) l->q[i - len] = l->q[i];
            l->qn -= len; l->sent_len[l->vs] = (uint8_t)(len - 1); len = l->sent_len[l->vs];
            l->vtop = (uint8_t)((l->vtop + 1) & 7);
        } else len = -1;
        if (len >= 0) {
            int ns = l->vs, n = len + 1;
            l->vs = (uint8_t)((l->vs + 1) & 7); l->need_s = 0; l->frames_out++;
            if (!l->t1_on) { l->t3_on = 0; ax25__t1(l, now); }
            return ax25_build(o, max, P, &l->me, l->path, l->npath, 1, (uint8_t)(ns << 1 | l->vr << 5), AX_PID_NONE, l->sent[ns], n);
        }
    }
    if (l->need_s) {                                                     /* plain acknowledgement                 */
        int s = l->need_s; l->need_s = 0; l->frames_out++;
        return ax25_build(o, max, P, &l->me, l->path, l->npath, 0, (uint8_t)(s | l->vr << 5), -1, 0, 0);
    }
    return 0;
}
/* the transmission carrying the frames from ax25_out ended: T1 counts from now */
static void ax25_sent(struct ax25_link *l, uint32_t now) { if (l->t1_on) ax25__t1(l, now); }
static int ax25_busy(const struct ax25_link *l) { return l->state != AXS_DISC; }
/* something to send now (the caller then waits for a clear channel and calls ax25_out until it gives 0) */
static int ax25_pending(const struct ax25_link *l)
{
    if (l->need_u) return 1;
    if (l->state != AXS_CONN && l->state != AXS_RECOV) return 0;
    if (l->need_s || l->need_enq) return 1;
    return l->state == AXS_CONN && !l->peer_busy && ((l->vs - l->va) & 7) < l->k && (l->vs != l->vtop || l->qn);
}
static int ax25_idle(const struct ax25_link *l) { return l->qn == 0 && l->va == l->vs && l->vtop == l->vs; }
#endif
