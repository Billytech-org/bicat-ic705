/* MAIL.APP v2: the answering personal mailbox (PMS), design docs/superpowers/specs/2026-12-24-eight-features-design.md
 * section 5 v2 (owner decision D5). Header-only, freestanding; the host test is apps/mail/test/t_pms.c.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. The link is apps/common/ax25.h (AX.25 v2.2, TAPR) unchanged, in its AX25_ANSWER_ACCEPT mode; the command
 * set is the convention BBS users expect (L, R n, S, K n, B, ?), written here from that convention, not from any code.
 *
 * Who it answers: only a connect (SABM) to MYCALL-<pmsssid>, and only while pms_arm(p, 1) holds. MAIL arms it when
 * pmstx=1, the call sign is set, the radio is in FM-D, no other link or Winlink session runs, and B-ICAT's own gate
 * says the radio may transmit (probe BICAT_F_TX_MODES: tx=1, DATA MOD = WLAN, Icom's TX permit; apps/common/txguard.h).
 * Disarmed, a SABM gets nothing at all (the frame goes back to MAIL, which stores it as "connect attempt", as v1).
 * The mailbox never digipeats and never connects out.
 *
 * What a caller may see (privacy): only mail that is theirs - messages they left (inbox, From: their call) and messages
 * the owner left for them (outbox, To: their call; reading one moves it to SENT: delivered). Never the owner's other mail.
 *   L          list those messages            R n    read one              K n    kill one they left
 *   S [CALL]   leave a message for the owner (CALL, if given, must be the owner's call): Subject, then the text,
 *              ended by a line /EX or Ctrl-Z. At most PMS_PER_SENDER messages per caller, PMS_BODYMAX bytes each
 *   B          bye (the mailbox disconnects)  ?, H   help
 * Idle: no text from the caller for PMS_IDLE_MS (3 minutes) ends the session. T1 grows with the caller's digipeaters
 * (t1 x (2 x digis + 1), the usual FRACK rule), T3 / N2 / k / paclen are MAIL.CFG's. Every session goes to the daily log
 * (LOGS\YYMMDD.TXT): connect, each command, stored / read / killed ids, the end and why. Message text is never logged. */
#ifndef MAIL_PMS_H
#define MAIL_PMS_H
#include "ax25.h"
#include "mailstore.h"
#include "b2f.h"

#define PMS_VERSION    "1.1"
#define PMS_PER_SENDER 20
#define PMS_BODYMAX    2048
#define PMS_IDLE_MS    180000u
#define PMS_OBUF       2048
#define PMS_WBUF       (PMS_BODYMAX + 512)
enum { PMS_IDLE = 0, PMS_CMD, PMS_SUBJ, PMS_BODY };

struct pms_cb {
    void (*log)(void *u, const char *line);                    /* the daily log (icap_decode_out)                 */
    void (*stamp)(void *u, char mid[13], char date[20]);       /* a new Mid and "YYYY/MM/DD HH:MM"                 */
    void *u;
};
struct pms {
    struct ax25_link *L;                    /* the link (MAIL shares one with LINK: they never run together)        */
    struct ms_store *ms; const struct pms_cb *cb;
    char owner[8], name[12], peer[12], pbase[8];
    int st, armed, want_disc, ncmd, nstored, nread; const char *bye;
    uint32_t last_rx, t1_base;
    char line[128]; int ln;
    char subj[64];
    char body[PMS_BODYMAX + 1]; int bn, over;
    char ob[PMS_OBUF]; int on, op;          /* text waiting for the link's send queue (FIFO)                        */
    int deliver_id;                         /* outbox message moved to SENT once its text is queued                 */
    char *w; int wn;                        /* work buffer (>= PMS_WBUF): a message read from / built for the store  */
};

static int pms__len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static char *pms__s(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pms__u(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static int pms__up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static void pms__base(char *o, const char *call)               /* "n0abc-3" -> "N0ABC"                            */
{
    int i = 0; while (call[i] && call[i] != '-' && i < 7) { o[i] = (char)pms__up(call[i]); i++; }
    o[i] = 0;
}
static int pms__same_base(const char *a, const char *b) { char x[8], y[8]; pms__base(x, a); pms__base(y, b); const char *p = x, *q = y; while (*p && *p == *q) { p++; q++; } return *p == *q && x[0]; }
static void pms__log(struct pms *p, const char *what, const char *arg)
{
    char t[96], *q = pms__s(t, "PMS "); q = pms__s(q, p->peer[0] ? p->peer : "?"); *q++ = ' '; q = pms__s(q, what);
    if (arg) { *q++ = ' '; int i = 0; while (arg[i] && q < t + 94) *q++ = arg[i++]; *q = 0; }
    if (p->cb && p->cb->log) p->cb->log(p->cb->u, t);
}
/* ---------------------------------------------------------------- output (CR line ends; FIFO into the link) */
static void pms__pump(struct pms *p)
{
    if (p->op >= p->on) { p->on = p->op = 0; return; }
    int k = ax25_send(p->L, (const uint8_t *)p->ob + p->op, p->on - p->op); p->op += k;
    if (p->op >= p->on) {
        p->on = p->op = 0;
        if (p->deliver_id) { struct ms_ent *e = ms_get(p->ms, p->deliver_id); if (e) ms_set(p->ms, e->id, 'S', e->flags | MS_READ); p->deliver_id = 0; }
    }
}
static void pms__outn(struct pms *p, const char *s, int n)
{
    if (p->op && p->on + n > PMS_OBUF) { for (int i = p->op; i < p->on; i++) p->ob[i - p->op] = p->ob[i]; p->on -= p->op; p->op = 0; }
    for (int i = 0; i < n && p->on < PMS_OBUF; i++) { char c = s[i]; if (c == '\n') { if (i && s[i - 1] == '\r') continue; c = '\r'; } p->ob[p->on++] = c; }
    pms__pump(p);
}
static void pms__out(struct pms *p, const char *s) { pms__outn(p, s, pms__len(s)); }
static void pms__prompt(struct pms *p) { char t[16], *q = pms__s(t, p->name); pms__s(q, ">\r"); pms__out(p, t); }

/* ---------------------------------------------------------------- what the caller may see */
static int pms__hdr_to(struct pms *p, const struct ms_ent *e, char *to, int max)   /* the first To: of a message */
{
    int n = ms_read(p->ms, e->id, 0, (uint8_t *)p->w, 600); if (n <= 0) { to[0] = 0; return 0; }
    return b2f_hdr(p->w, n, "To", to, max);
}
/* 1 they left it (may kill), 2 left for them, 0 not theirs */
static int pms__mine(struct pms *p, const struct ms_ent *e)
{
    if (e->flags & MS_DEL) return 0;
    if (e->folder == 'I' && (e->flags & MS_PKT) && !(e->flags & MS_HEARD) && pms__same_base(e->from, p->pbase)) return 1;
    if (e->folder == 'O') { char to[24]; if (pms__hdr_to(p, e, to, sizeof to)) { for (int i = 0; to[i]; i++) if (to[i] == '@') return 0; if (pms__same_base(to, p->pbase)) return 2; } }
    return 0;
}
static int pms__count_from(struct pms *p)
{
    int k = 0; for (int i = 0; i < p->ms->n; i++) { const struct ms_ent *e = &p->ms->e[i]; if (e->folder == 'I' && !(e->flags & MS_DEL) && (e->flags & MS_PKT) && !(e->flags & MS_HEARD) && pms__same_base(e->from, p->pbase)) k++; }
    return k;
}
static int pms__count_for(struct pms *p)
{
    int k = 0; for (int i = 0; i < p->ms->n; i++) if (p->ms->e[i].folder == 'O' && pms__mine(p, &p->ms->e[i]) == 2) k++;
    return k;
}

/* ---------------------------------------------------------------- the session */
static void pms__banner(struct pms *p)
{
    char t[160], *q = pms__s(t, "[BICAT-" PMS_VERSION "-PMS]\r"); q = pms__s(q, p->owner); q = pms__s(q, " personal mailbox (B-ICAT MAIL)\r");
    int fr = pms__count_for(p), mine = pms__count_from(p), room = PMS_PER_SENDER - mine; if (room < 0) room = 0;
    if (p->ms->n >= MS_MAX) room = 0;
    q = pms__s(q, "Hello "); q = pms__s(q, p->peer); q = pms__s(q, ". "); q = pms__u(q, (uint32_t)fr); q = pms__s(q, fr == 1 ? " message for you, " : " messages for you, ");
    q = pms__u(q, (uint32_t)mine); q = pms__s(q, " from you, room for "); q = pms__u(q, (uint32_t)room); pms__s(q, " more. ? = help\r");
    pms__out(p, t); pms__prompt(p);
}
static void pms__start(struct pms *p, uint32_t now)
{
    ax25_fmt(p->peer, &p->L->peer); pms__base(p->pbase, p->peer);
    p->st = PMS_CMD; p->ln = 0; p->on = p->op = 0; p->deliver_id = 0; p->want_disc = 0; p->bye = 0; p->ncmd = p->nstored = p->nread = 0;
    p->last_rx = now;
    p->L->t1_ms = p->t1_base * (uint32_t)(2 * p->L->npath + 1);
    pms__log(p, "connected", p->L->npath ? "(via digipeaters)" : 0);
    pms__banner(p);
}
static void pms__end(struct pms *p, const char *why)
{
    if (p->st == PMS_IDLE) return;
    char t[48], *q = pms__s(t, why); q = pms__s(q, ", "); q = pms__u(q, (uint32_t)p->ncmd); pms__s(q, " commands");
    pms__log(p, "disconnected:", t);
    p->st = PMS_IDLE; p->on = p->op = 0; p->deliver_id = 0; p->want_disc = 0;
}
static void pms__list(struct pms *p)
{
    int k = 0; char t[96];
    for (int i = 0; i < p->ms->n && k < 40; i++) {
        const struct ms_ent *e = &p->ms->e[i]; int m = pms__mine(p, e); if (!m) continue;
        if (!k++) pms__out(p, "Msg#  Date         From        Subject\r");
        char *q = pms__u(t, e->id); while (q < t + 6) *q++ = ' ';
        int j = 0; while (e->date[j] && j < 11) *q++ = e->date[j++];
        while (q < t + 19) *q++ = ' ';
        j = 0; const char *f = m == 2 ? p->owner : e->from; while (f[j] && j < 10) *q++ = f[j++];
        while (q < t + 31) *q++ = ' ';
        j = 0; while (e->subj[j] && j < 23) *q++ = e->subj[j++];
        *q++ = '\r'; *q = 0; pms__out(p, t);
    }
    if (!k) pms__out(p, "No messages for you or from you.\r");
    pms__log(p, "L", 0);
}
static int pms__arg(const char *s) { while (*s == ' ') s++; int v = 0, d = 0; while (*s >= '0' && *s <= '9' && d < 6) { v = v * 10 + (*s++ - '0'); d++; } while (*s == ' ') s++; return d && !*s ? v : -1; }
static void pms__read(struct pms *p, int id)
{
    struct ms_ent *e = ms_get(p->ms, id); int m = e ? pms__mine(p, e) : 0;
    if (!m) { pms__out(p, "No such message for you.\r"); return; }
    if (p->on) { pms__out(p, "*** wait for the end of the text\r"); return; }
    int n = ms_read(p->ms, id, 0, (uint8_t *)p->w, (uint32_t)p->wn); if (n <= 0) { pms__out(p, "*** card error\r"); return; }
    char v[64], t[96], *q; int bo = 0, bl = 0;
    q = pms__s(t, "Msg "); q = pms__u(q, (uint32_t)id); pms__s(q, "\r"); pms__out(p, t);
    static const char *const H[4] = { "From", "To", "Date", "Subject" };
    for (int i = 0; i < 4; i++) if (b2f_hdr(p->w, n, H[i], v, sizeof v)) { q = pms__s(t, H[i]); q = pms__s(q, ": "); q = pms__s(q, v); pms__s(q, "\r"); pms__out(p, t); }
    pms__out(p, "\r");
    if (b2f_body(p->w, n, &bo, &bl) == 0) pms__outn(p, p->w + bo, bl);
    if ((uint32_t)n < e->len) pms__out(p, "\r*** (cut: too long for the mailbox)");
    pms__out(p, "\r*** end\r");
    { char a[8]; pms__u(a, (uint32_t)id); pms__log(p, m == 2 ? "read (delivered)" : "read", a); }
    p->nread++;
    if (m == 2) { if (p->on) p->deliver_id = id; else ms_set(p->ms, id, 'S', e->flags | MS_READ); }
}
static void pms__kill(struct pms *p, int id)
{
    struct ms_ent *e = ms_get(p->ms, id);
    if (!e || pms__mine(p, e) != 1) { pms__out(p, "You can kill only messages you left.\r"); return; }
    if (ms_set(p->ms, id, e->folder, e->flags | MS_DEL) < 0) { pms__out(p, "*** card error\r"); return; }
    char a[8]; pms__u(a, (uint32_t)id); pms__log(p, "killed", a);
    char t[32], *q = pms__s(t, "Msg "); q = pms__u(q, (uint32_t)id); pms__s(q, " killed.\r"); pms__out(p, t);
}
static void pms__store(struct pms *p)
{
    if (p->over) { pms__out(p, "*** message too long (2 KB at most): not stored\r"); pms__log(p, "message too long, not stored", 0); return; }
    char mid[13], date[20]; p->cb->stamp(p->cb->u, mid, date);
    char to[12]; pms__s(to, p->owner);
    int n = b2f_msg_build(p->w, p->wn, mid, date, p->peer, to, p->subj[0] ? p->subj : "(no subject)", p->peer, p->body, p->bn);
    int id = n > 0 ? ms_add(p->ms, 'I', MS_PKT, (const uint8_t *)p->w, (uint32_t)n) : -1;
    if (id <= 0) { pms__out(p, "*** mailbox full: not stored\r"); pms__log(p, "store failed (card or index full)", 0); return; }
    char t[48], *q = pms__s(t, "Message stored as "); q = pms__u(q, (uint32_t)id); pms__s(q, ". Thank you.\r"); pms__out(p, t);
    char a[8]; pms__u(a, (uint32_t)id); pms__log(p, "stored", a); p->nstored++;
}
static void pms__cmd(struct pms *p, char *l)
{
    while (*l == ' ') l++;
    int c = pms__up(l[0]); char *a = l[0] ? l + 1 : l;
    if (!c) { pms__prompt(p); return; }
    p->ncmd++;
    if (c == '?' || (c == 'H' && !a[0])) {
        pms__out(p, "L list   R n read   S send to "); pms__out(p, p->owner);
        pms__out(p, "   K n kill your own   B bye\rThe text of S ends with /EX or Ctrl-Z. 2 KB per message.\r");
    } else if (c == 'L' && (!a[0] || a[0] == ' ')) pms__list(p);
    else if (c == 'R' && pms__arg(a) > 0) pms__read(p, pms__arg(a));
    else if (c == 'K' && pms__arg(a) > 0) pms__kill(p, pms__arg(a));
    else if (c == 'B' && (!a[0] || pms__up(a[0]) == 'Y' || a[0] == ' ')) {
        pms__out(p, "73 de "); pms__out(p, p->owner); pms__out(p, "\r"); p->want_disc = 1; p->bye = "bye"; pms__log(p, "B", 0); return;
    } else if (c == 'S' && (!a[0] || a[0] == ' ' || (pms__up(a[0]) == 'P' && (!a[1] || a[1] == ' ')))) {
        if (pms__up(a[0]) == 'P') a++;
        while (*a == ' ') a++;
        if (*a && !pms__same_base(a, p->owner)) { pms__out(p, "No forwarding: this mailbox takes mail for "); pms__out(p, p->owner); pms__out(p, " only.\r"); }
        else if (pms__count_from(p) >= PMS_PER_SENDER) pms__out(p, "*** you have 20 messages here already: kill some first\r");
        else if (p->ms->n >= MS_MAX) pms__out(p, "*** mailbox full\r");
        else if (p->on) pms__out(p, "*** wait for the end of the text\r");
        else { p->st = PMS_SUBJ; p->subj[0] = 0; p->bn = 0; p->over = 0; pms__out(p, "Subject:\r"); return; }
    } else pms__out(p, "Unknown command. ? = help\r");
    pms__prompt(p);
}
static void pms__line(struct pms *p, char *l, int ctrlz)
{
    if (p->st == PMS_CMD) { pms__cmd(p, l); return; }
    if (p->st == PMS_SUBJ) {
        int i = 0; while (l[i] && i < (int)sizeof p->subj - 1) { p->subj[i] = l[i]; i++; } p->subj[i] = 0;
        p->st = PMS_BODY; pms__out(p, "Enter the text. End with /EX or Ctrl-Z:\r"); return;
    }
    /* body */
    int ex = (l[0] == '/' && pms__up(l[1]) == 'E' && pms__up(l[2]) == 'X' && !l[3]);
    if (!ex) {
        int n = pms__len(l);
        if (p->bn + n + 2 > PMS_BODYMAX) p->over = 1;
        else { for (int i = 0; i < n; i++) p->body[p->bn++] = l[i]; if (!ctrlz || n) { p->body[p->bn++] = '\r'; p->body[p->bn++] = '\n'; } }
    }
    if (ex || ctrlz) { pms__store(p); p->st = PMS_CMD; pms__prompt(p); }
}
static void pms__data(void *u, const uint8_t *d, int n)
{
    struct pms *p = u;
    if (p->st == PMS_IDLE) return;
    for (int i = 0; i < n; i++) {
        int c = d[i];
        if (c == '\n' && i && d[i - 1] == '\r') continue;
        if (c == '\r' || c == '\n' || c == 0x1a) { p->line[p->ln] = 0; pms__line(p, p->line, c == 0x1a); p->ln = 0; continue; }
        if (c == 8 || c == 127) { if (p->ln) p->ln--; continue; }
        if (c < ' ' || c > '~') continue;
        if (p->ln < (int)sizeof p->line - 1) p->line[p->ln++] = (char)c;
    }
}
static void pms__event(void *u, int ev)
{
    struct pms *p = u;
    if (ev == AXE_CONNECTED || ev == AXE_RESET) { if (ev == AXE_RESET) pms__log(p, "link reset", 0); pms__start(p, p->last_rx); }
    else if (ev == AXE_DISCONNECTED) pms__end(p, "disconnected");
    else if (ev == AXE_TIMEOUT) pms__end(p, "no answer (N2 retries)");
}

/* ---------------------------------------------------------------- the interface MAIL uses */
/* L: the link the mailbox runs on (initialised here with me = MYCALL with the mailbox SSID); w / wn: a work buffer of
 * at least PMS_WBUF bytes (MAIL lends its reader's); owner: MYCALL as set (its base call is used) */
static void pms_init(struct pms *p, struct ax25_link *L, char *w, int wn, const struct ax25_addr *me, const char *owner,
                     struct ms_store *ms, const struct pms_cb *cb)
{
    uint8_t *z = (uint8_t *)p; for (unsigned i = 0; i < sizeof *p; i++) z[i] = 0;
    p->L = L; p->w = w; p->wn = wn;
    ax25_link_init(p->L, me, pms__data, pms__event, p);
    p->ms = ms; p->cb = cb; pms__base(p->owner, owner); ax25_fmt(p->name, me); p->t1_base = p->L->t1_ms;
}
static void pms_config(struct pms *p, uint32_t t1_ms, int n2, int paclen, int k)
{ p->t1_base = t1_ms; p->L->t1_ms = t1_ms; p->L->n2 = n2; p->L->paclen = paclen; p->L->k = k; }
/* armed: answers a connect now. Disarming never cuts a running session (its next transmission is refused instead) */
static void pms_arm(struct pms *p, int armed)
{
    p->armed = armed && p->L;                                   /* not initialised yet (no link): never armed      */
    if (p->L) p->L->answer = p->armed ? AX25_ANSWER_ACCEPT : AX25_ANSWER_SILENT;
}
static int pms_busy(const struct pms *p) { return p->L && ax25_busy(p->L); }
/* a frame heard on the channel: 1 = the mailbox took it (MAIL then does not store it as mail) */
static int pms_rx(struct pms *p, const struct ax25_frame *f, uint32_t now)
{
    if (!p->L || (!ax25_busy(p->L) && !p->armed)) return 0;
    if (f->kind == AX_U && f->type == AX_SABM && !ax25_busy(p->L)) p->last_rx = now;
    int took = ax25_rx(p->L, f, now);
    if (took && f->kind == AX_I && ax25_for_link(p->L, f)) p->last_rx = now;
    return took;
}
/* timers, the idle limit, the queued text, the end after B */
static void pms_tick(struct pms *p, uint32_t now)
{
    if (!p->L) return;
    ax25_tick(p->L, now);
    if (p->st == PMS_IDLE) return;
    pms__pump(p);
    if (!p->want_disc && now - p->last_rx > PMS_IDLE_MS && (p->L->state == AXS_CONN || p->L->state == AXS_RECOV)) {
        pms__out(p, "*** idle for 3 minutes: 73\r"); p->want_disc = 1; p->bye = "idle timeout"; pms__log(p, "idle timeout", 0);
    }
    if (p->want_disc && !p->on && ax25_idle(p->L) && (p->L->state == AXS_CONN || p->L->state == AXS_RECOV)) {
        ax25_disconnect(p->L, now); pms__end(p, p->bye ? p->bye : "bye");
    }
}
/* B-ICAT refused the transmission (a gate closed after the connect): drop the session without a bit on the air */
static void pms_tx_refused(struct pms *p, int gate)
{
    char a[8]; pms__u(a, (uint32_t)gate);
    if (!p->L) return;
    pms__log(p, "transmit refused, gate", a);
    p->L->need_u = 0; p->L->need_s = 0; p->L->need_enq = 0;
    if (ax25_busy(p->L)) ax25__down(p->L, AXE_DISCONNECTED);
    pms__end(p, "transmit refused");
}
#endif
