/* Winlink B2F client session (the calling side) for MAIL.APP, written from the published texts only:
 *   - "Open B2F: Winlink Message Structure and B2 Forwarding Protocol" (Winlink Development Team, rev. 2018, from the
 *     winlink.org developer page): the message structure (Mid / Date / Type / From / To / Cc / Subject / Mbo / Body /
 *     File, a blank line, the body, CR LF), the FC proposal "FC <type> <id> <u-size> <c-size>", the ;PQ / ;PR comments;
 *   - "Winlink Data Flow and Data Packaging" (WDT, 2017): the session order (SID, ;PQ challenge, ;PR answer, then B2F),
 *     the compressed image with its CRC in front, the data blocks (SOH header, STX blocks of 250, EOT checksum);
 *   - the F6FBB forwarding protocol pages (f6fbb.org protocole.html, FBB doc 1999): proposal blocks of up to five
 *     ending in "F> HH" (HH the proposal's checksum in hex), the FS answers (+ - = and Y N L H R E !offset Aoffset),
 *     FF, FQ, the binary header (SOH, length, title NUL offset NUL), STX blocks (length 0 = 256), EOT + the two's
 *     complement of the byte sum; version 1's CRC16 + length in front of the compressed file;
 *   - "AirMail Telnet Access to Winlink" (winlink.org/node/160): TCP port 8772, the common telnet passcode CMSTELNET.
 * The proposal checksum is the FBB data-block rule applied to the proposal text: the two's complement of the sum of
 * every byte of the FC lines, each with its CR. The published pages say only "checksum of the whole proposal": to be
 * confirmed on the first exchange with the CMS (docs/RADIO_TODO.md).
 * Secure login: the published texts say the client "hashes the challenge number with the user's password" and answers
 * ";PR: nnnnnnnn". They do not give the construction, so it is not implemented here: the host's pr() callback makes the
 * answer, and MAIL.APP has none until the Winlink Development Team supplies the description (owner decision D13). A
 * ;PQ without an answer ends the session before anything is sent.
 * The account password never passes through this module: only pr() sees it, and only its 8-digit answer is sent.
 * Header-only, freestanding. SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef APP_B2F_H
#define APP_B2F_H
#include <stdint.h>
#include "lzhuf.h"

#ifndef B2F_SID
#define B2F_SID "[BICAT-1.0-B2FHM$]"       /* program name pending the Winlink Development Team (D13)               */
#endif
#define B2F_MAXP 5                          /* proposals per block                                                  */
#define B2F_BLOCK 250                       /* STX block length (Winlink data-flow document)                        */

/* ---------------------------------------------------------------- the message structure */
static char *b2f__s(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *b2f__u(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static int b2f__ieq(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) { int x = a[i], y = b[i]; if (x >= 'a' && x <= 'z') x -= 32; if (y >= 'a' && y <= 'z') y -= 32; if (x != y) return 0; } return 1; }
static int b2f__len(const char *s) { int n = 0; while (s[n]) n++; return n; }
/* a message: header + blank line + body + CR LF. to: one or more addresses separated by ';'. Returns its length, or
 * -1 when it does not fit in max. date "YYYY/MM/DD HH:MM" (UTC). */
static int b2f_msg_build(char *o, int max, const char *mid, const char *date, const char *from, const char *to,
                         const char *subj, const char *mbo, const char *body, int blen)
{
    int need = 120 + b2f__len(mid) + b2f__len(from) + 2 * b2f__len(to) + b2f__len(subj) + b2f__len(mbo) + blen;
    if (need > max) return -1;
    char *p = o;
    p = b2f__s(p, "Mid: "); p = b2f__s(p, mid); p = b2f__s(p, "\r\nDate: "); p = b2f__s(p, date);
    p = b2f__s(p, "\r\nType: Private\r\nFrom: "); p = b2f__s(p, from);
    for (const char *t = to; *t; ) {
        while (*t == ';' || *t == ' ') t++;
        if (!*t) break;
        p = b2f__s(p, "\r\nTo: "); while (*t && *t != ';') *p++ = *t++;
        while (p[-1] == ' ') p--;
    }
    p = b2f__s(p, "\r\nSubject: "); p = b2f__s(p, subj); p = b2f__s(p, "\r\nMbo: "); p = b2f__s(p, mbo);
    p = b2f__s(p, "\r\nBody: "); p = b2f__u(p, (uint32_t)blen); p = b2f__s(p, "\r\n\r\n");
    for (int i = 0; i < blen; i++) *p++ = body[i];
    p = b2f__s(p, "\r\n");
    return (int)(p - o);
}
/* value of header field name ("Subject") into out (max with NUL); 1 found, 0 not */
static int b2f_hdr(const char *m, int n, const char *name, char *out, int max)
{
    int nl = b2f__len(name);
    for (int i = 0; i < n; ) {
        int j = i; while (j < n && m[j] != '\r' && m[j] != '\n') j++;
        if (j == i) break;
        if (j - i > nl && m[i + nl] == ':' && b2f__ieq(m + i, name, nl)) {
            int a = i + nl + 1; while (a < j && m[a] == ' ') a++;
            int k = 0; while (a < j && k < max - 1) out[k++] = m[a++]; out[k] = 0; return 1;
        }
        i = j; if (i < n && m[i] == '\r') i++; if (i < n && m[i] == '\n') i++;
    }
    if (max) out[0] = 0;
    return 0;
}
/* where the body starts and its length (Body: field, kept inside the message); 0 ok, -1 not a B2F message */
static int b2f_body(const char *m, int n, int *off, int *len)
{
    char v[12]; if (!b2f_hdr(m, n, "Body", v, sizeof v)) return -1;
    int L = 0; for (int i = 0; v[i]; i++) { if (v[i] < '0' || v[i] > '9') return -1; L = L * 10 + v[i] - '0'; }
    for (int i = 0; i + 3 < n; i++) if (m[i] == '\r' && m[i + 1] == '\n' && m[i + 2] == '\r' && m[i + 3] == '\n') {
        int b = i + 4; if (b + L > n) L = n - b;
        *off = b; *len = L; return 0;
    }
    return -1;
}
/* a message identifier: 12 characters of A-Z 0-9 from a seed (the caller mixes in time and a counter) */
static void b2f_mid(char out[13], uint32_t seed)
{
    uint32_t x = seed ^ 0x9e3779b9u;
    for (int i = 0; i < 12; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; out[i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"[x % 36u]; }
    out[12] = 0;
}

/* ---------------------------------------------------------------- proposals and answers */
static uint8_t b2f__sum(const char *s, int n, uint8_t acc) { for (int i = 0; i < n; i++) acc = (uint8_t)(acc + (uint8_t)s[i]); return acc; }
/* "FC EM <mid> <usize> <csize>\r"; returns its length */
static int b2f_fc_line(char *o, const char *mid, uint32_t us, uint32_t cs)
{
    char *p = b2f__s(o, "FC EM "); p = b2f__s(p, mid); *p++ = ' '; p = b2f__u(p, us); *p++ = ' '; p = b2f__u(p, cs); *p++ = '\r';
    return (int)(p - o);
}
static int b2f_fend_line(char *o, uint8_t sum)              /* "F> HH\r" for the FC lines' byte sum */
{
    uint8_t c = (uint8_t)-sum; o[0] = 'F'; o[1] = '>'; o[2] = ' '; o[3] = "0123456789ABCDEF"[c >> 4]; o[4] = "0123456789ABCDEF"[c & 15]; o[5] = '\r';
    return 6;
}
struct b2f_prop { char type[3]; char mid[13]; uint32_t us, cs; char ans; uint32_t off; int idx; };
static int b2f__num(const char **pp, uint32_t *v)
{ const char *p = *pp; uint32_t x = 0; int k = 0; while (*p >= '0' && *p <= '9' && k < 10) { x = x * 10 + (uint32_t)(*p++ - '0'); k++; } if (!k) return 0; *v = x; *pp = p; return 1; }
/* a received "FC EM id us cs [...]" line (no CR): 1 parsed, 0 not */
static int b2f_fc_parse(const char *l, struct b2f_prop *p)
{
    if (l[0] != 'F' || l[1] != 'C' || l[2] != ' ') return 0;
    l += 3; int k = 0; while (*l && *l != ' ' && k < 2) p->type[k++] = *l++; p->type[k] = 0;
    if (*l++ != ' ' || !k) return 0;
    k = 0; while (*l && *l != ' ' && k < 12) p->mid[k++] = *l++; p->mid[k] = 0;
    if (*l++ != ' ' || !k) return 0;
    if (!b2f__num(&l, &p->us) || *l++ != ' ' || !b2f__num(&l, &p->cs)) return 0;
    p->ans = 0; p->off = 0; p->idx = -1;
    return 1;
}
/* the answers of an "FS ..." line to n proposals: p[i].ans = '+' (accepted, from p[i].off) / '-' / '=' / 'H' / 'R' /
 * 'E'. 0 ok, -1 not as many answers as proposals */
static int b2f_fs_parse(const char *l, struct b2f_prop *p, int n)
{
    if (l[0] != 'F' || l[1] != 'S' || l[2] != ' ') return -1;
    l += 3; int i = 0;
    for (; *l && i < n; i++) {
        char c = *l++;
        if (c == '+' || c == 'Y') { p[i].ans = '+'; p[i].off = 0; }
        else if (c == '-' || c == 'N') p[i].ans = '-';
        else if (c == '=' || c == 'L') p[i].ans = '=';
        else if (c == 'H' || c == 'R' || c == 'E') p[i].ans = c;
        else if (c == '!' || c == 'A') { uint32_t o; if (!b2f__num(&l, &o)) return -1; p[i].ans = '+'; p[i].off = o; }
        else return -1;
    }
    while (*l == ' ') l++;
    return i == n && !*l ? 0 : -1;
}

/* ---------------------------------------------------------------- the session */
struct b2f_host {
    int  (*send)(void *u, const void *b, int n);                 /* bytes to the server; < 0 = connection gone        */
    int  (*out_count)(void *u);                                  /* messages waiting in the outbox                    */
    int  (*out_get)(void *u, int i, uint8_t *buf, int max);      /* the i-th one (B2F text): its length or < 0        */
    void (*out_sent)(void *u, int i);                            /* the server took the i-th one                      */
    int  (*have_mid)(void *u, const char *mid);                  /* already in the store                               */
    int  (*store)(void *u, const uint8_t *m, int n);             /* a received message: 0 kept, < 0 not (card full)   */
    void (*log)(void *u, const char *line);                      /* progress lines for the screen (no secrets)        */
    int  (*pr)(void *u, const char *challenge, char out[9]);     /* secure-login answer: 0, or < 0 none (see above)    */
};
enum { B2S_LOGIN = 0, B2S_HELLO, B2S_WAIT_FS, B2S_THEIR_TURN, B2S_RX_HDR, B2S_RX_DATA, B2S_DONE, B2S_FAIL };
struct b2f {
    const struct b2f_host *h; void *u;
    int st; char call[12]; char line[300]; int ll;
    char chal[16]; int sid_ok, login_step;
    struct b2f_prop pin[B2F_MAXP]; int npin, irx; uint8_t psum;
    struct b2f_prop pout[B2F_MAXP]; int npout, out_next, proposed_any;
    /* binary receive */
    int bst; int blen, bk; uint8_t bsum; uint32_t cn;
    uint8_t *cbuf, *ubuf; uint32_t cmax, umax; struct lzh *lz;
    /* results */
    int rx_props, rx_ok, rx_defer, tx_props, tx_ok, crc_bad; char err[64];
};
static void b2f__log(struct b2f *s, const char *a, const char *b)
{
    char t[96]; char *p = t; int k = 0; while (*a && k < 60) { *p++ = *a++; k++; } if (b) while (*b && k < 90) { *p++ = *b++; k++; } *p = 0;
    if (s->h->log) s->h->log(s->u, t);
}
static void b2f__fail(struct b2f *s, const char *why)
{
    int k = 0; while (why[k] && k < 63) { s->err[k] = why[k]; k++; } s->err[k] = 0;
    s->st = B2S_FAIL; b2f__log(s, "stopped: ", why);
}
static int b2f__tx(struct b2f *s, const void *b, int n) { if (s->h->send(s->u, b, n) < 0) { b2f__fail(s, "connection lost"); return -1; } return 0; }
static int b2f__txs(struct b2f *s, const char *t) { return b2f__tx(s, t, b2f__len(t)); }
/* cbuf / ubuf: the compressed and the plain message buffers (the largest message either way); lz: the coder state */
static void b2f_init(struct b2f *s, const struct b2f_host *h, void *u, const char *call,
                     uint8_t *cbuf, uint32_t cmax, uint8_t *ubuf, uint32_t umax, struct lzh *lz)
{
    uint8_t *z = (uint8_t *)s; for (unsigned i = 0; i < sizeof *s; i++) z[i] = 0;
    s->h = h; s->u = u; s->cbuf = cbuf; s->cmax = cmax; s->ubuf = ubuf; s->umax = umax; s->lz = lz;
    int k = 0; while (call[k] && k < 11) { s->call[k] = call[k]; k++; } s->call[k] = 0;
    s->st = B2S_LOGIN;
}
/* compress outbox message i into cbuf: its compressed size (and plain size, Mid, subject), or < 0 */
static int32_t b2f__pack(struct b2f *s, int i, struct b2f_prop *p, char *subj, int sm)
{
    int n = s->h->out_get(s->u, i, s->ubuf, (int)s->umax); if (n <= 0) return -1;
    if (!b2f_hdr((const char *)s->ubuf, n, "Mid", p->mid, sizeof p->mid) || !p->mid[0]) return -1;
    if (subj) b2f_hdr((const char *)s->ubuf, n, "Subject", subj, sm);
    p->us = (uint32_t)n; p->type[0] = 'E'; p->type[1] = 'M'; p->type[2] = 0; p->idx = i;
    int32_t c = lzh_pack_b2(s->lz, s->ubuf, (uint32_t)n, s->cbuf, s->cmax); if (c < 0) return -1;
    p->cs = (uint32_t)c; return c;
}
/* our turn: propose what is left in the outbox, or FF */
static void b2f__our_turn(struct b2f *s)
{
    char l[64]; s->npout = 0; uint8_t sum = 0;
    int nout = s->h->out_count(s->u);
    while (s->npout < B2F_MAXP && s->out_next < nout) {
        struct b2f_prop *p = &s->pout[s->npout];
        if (b2f__pack(s, s->out_next, p, 0, 0) < 0) { b2f__log(s, "outbox message too big or broken: skipped", 0); s->out_next++; continue; }
        s->out_next++; s->npout++;
        int n = b2f_fc_line(l, p->mid, p->us, p->cs); sum = b2f__sum(l, n, sum);
        if (b2f__tx(s, l, n)) return;
    }
    if (!s->npout) { if (b2f__txs(s, "FF\r")) return; s->st = B2S_THEIR_TURN; s->npin = 0; s->psum = 0; s->proposed_any = 0; return; }
    int n = b2f_fend_line(l, sum); if (b2f__tx(s, l, n)) return;
    s->tx_props += s->npout; s->proposed_any = 1; s->st = B2S_WAIT_FS;
    char t[24]; *b2f__s(b2f__u(t, (uint32_t)s->npout), " proposed") = 0; b2f__log(s, t, 0);
}
/* send the accepted messages after an FS */
static void b2f__send_blocks(struct b2f *s)
{
    for (int k = 0; k < s->npout && s->st != B2S_FAIL; k++) {
        struct b2f_prop *p = &s->pout[k]; if (p->ans != '+') continue;
        char subj[81]; struct b2f_prop q;
        int32_t c = b2f__pack(s, p->idx, &q, subj, sizeof subj); if (c < 0 || (uint32_t)c != p->cs) { b2f__fail(s, "outbox changed during the session"); return; }
        if (!subj[0]) { subj[0] = '-'; subj[1] = 0; }
        if (p->off > (uint32_t)c) { b2f__fail(s, "resume offset past the end"); return; }
        uint8_t h[100]; char o[12]; *b2f__u(o, p->off) = 0;
        int tl = b2f__len(subj), ol = b2f__len(o); if (tl > 80) tl = 80;
        h[0] = 1; h[1] = (uint8_t)(tl + ol + 2); int n = 2;
        for (int i = 0; i < tl; i++) { h[n++] = (uint8_t)subj[i]; }
        h[n++] = 0;
        for (int i = 0; i < ol; i++) { h[n++] = (uint8_t)o[i]; }
        h[n++] = 0;
        if (b2f__tx(s, h, n)) return;
        uint8_t sum = 0;
        if (p->off) {                                             /* resume: the 6 leading bytes first           */
            uint8_t b[8] = { 2, 6 }; for (int i = 0; i < 6; i++) { b[2 + i] = s->cbuf[i]; sum = (uint8_t)(sum + s->cbuf[i]); }
            if (b2f__tx(s, b, 8)) return;
        }
        for (uint32_t o2 = p->off; o2 < (uint32_t)c; ) {
            uint32_t k2 = (uint32_t)c - o2 > B2F_BLOCK ? B2F_BLOCK : (uint32_t)c - o2;
            uint8_t b[2] = { 2, (uint8_t)k2 }; if (b2f__tx(s, b, 2) || b2f__tx(s, s->cbuf + o2, (int)k2)) return;
            for (uint32_t i = 0; i < k2; i++) sum = (uint8_t)(sum + s->cbuf[o2 + i]);
            o2 += k2;
        }
        uint8_t e[2] = { 4, (uint8_t)-sum }; if (b2f__tx(s, e, 2)) return;
        b2f__log(s, "sent ", p->mid);
    }
}
static void b2f__sent_ok(struct b2f *s)                           /* the server answered after our blocks: they arrived */
{
    for (int k = 0; k < s->npout; k++) if (s->pout[k].ans == '+' || s->pout[k].ans == '-') { s->h->out_sent(s->u, s->pout[k].idx); s->tx_ok += s->pout[k].ans == '+'; }
    s->npout = 0;
}
static void b2f__next_rx(struct b2f *s)                           /* the next accepted proposal, or our turn         */
{
    while (s->irx < s->npin && s->pin[s->irx].ans != '+') s->irx++;
    if (s->irx < s->npin) { s->st = B2S_RX_HDR; s->bst = 0; return; }
    s->npin = 0; b2f__our_turn(s);
}
static void b2f__answer(struct b2f *s)                            /* FS to the server's proposals                    */
{
    char l[16] = "FS "; int n = 3;
    for (int i = 0; i < s->npin; i++) {
        struct b2f_prop *p = &s->pin[i]; char a;
        if (p->type[0] != 'E' || p->type[1] != 'M') a = '=';                 /* only encapsulated messages: later   */
        else if (s->h->have_mid(s->u, p->mid)) a = '-';                      /* already here                        */
        else if (p->us > s->umax || p->cs > s->cmax) { a = '='; s->rx_defer++; b2f__log(s, "too big for MAIL, left on the server: ", p->mid); }
        else a = '+';
        p->ans = a; l[n++] = a;
    }
    l[n++] = '\r'; if (b2f__tx(s, l, n)) return;
    s->rx_props += s->npin; s->irx = 0; b2f__next_rx(s);
}
static void b2f__got_message(struct b2f *s)
{
    struct b2f_prop *p = &s->pin[s->irx]; uint32_t L = 0; int crc = 1;
    if (s->cn != p->cs) { b2f__fail(s, "message size differs from its proposal"); return; }
    int r = lzh_unpack_b2(s->lz, s->cbuf, s->cn, s->ubuf, s->umax, &L, &crc);
    if (r || L != p->us) { b2f__fail(s, "message would not decompress"); return; }
    if (!crc) { s->crc_bad++; b2f__log(s, "CRC differs (kept: checksum good): ", p->mid); }
    if (s->h->store(s->u, s->ubuf, (int)L) < 0) { b2f__fail(s, "card full: message not kept"); return; }
    s->rx_ok++; b2f__log(s, "received ", p->mid);
    s->irx++; b2f__next_rx(s);
}
static int b2f__istarts(const char *l, const char *w) { int n = b2f__len(w); return b2f__len(l) >= n && b2f__ieq(l, w, n); }
static int b2f__has(const char *l, const char *w) { int n = b2f__len(w); for (int i = 0; l[i]; i++) if (b2f__ieq(l + i, w, n)) return 1; return 0; }
/* one text line from the server (no CR / LF) */
static void b2f__line(struct b2f *s, const char *l)
{
    if (!l[0]) return;
    if (l[0] == '*' && l[1] == '*' && l[2] == '*') { b2f__fail(s, l); return; }          /* server error           */
    switch (s->st) {
    case B2S_LOGIN: case B2S_HELLO:
        if (l[0] == '[' && b2f__has(l, "B2F")) { s->sid_ok = 1; s->st = B2S_HELLO; b2f__log(s, "server ", l); return; }
        if (l[0] == '[') { b2f__fail(s, "server does not offer B2F"); return; }
        if (b2f__istarts(l, ";PQ:")) { const char *c = l + 4; while (*c == ' ') c++; int k = 0; while (c[k] >= '0' && c[k] <= '9' && k < 15) { s->chal[k] = c[k]; k++; } s->chal[k] = 0; return; }
        if (s->sid_ok && l[b2f__len(l) - 1] == '>') {                                      /* the prompt: our turn  */
            char r[9] = { 0 }, t[16] = ";PR: ";
            if (s->chal[0] && (!s->h->pr || s->h->pr(s->u, s->chal, r) < 0)) { b2f__fail(s, "secure login asked; no answer available (D13)"); return; }
            if (b2f__txs(s, B2F_SID "\r")) return;                                       /* nothing before this  */
            if (s->chal[0]) {
                for (int i = 0; i < 8; i++) { t[5 + i] = r[i]; }
                t[13] = '\r'; t[14] = 0;
                if (b2f__txs(s, t)) return;
                b2f__log(s, "secure login answered", 0);
            }
            b2f__our_turn(s);
        }
        return;
    case B2S_WAIT_FS:
        if (l[0] == ';') return;
        if (b2f_fs_parse(l, s->pout, s->npout) < 0) { b2f__fail(s, "bad FS answer"); return; }
        b2f__log(s, "server answered ", l + 3);
        b2f__send_blocks(s); if (s->st == B2S_FAIL) return;
        s->st = B2S_THEIR_TURN; s->npin = 0; s->psum = 0;
        return;
    case B2S_THEIR_TURN:
        if (l[0] == ';') return;
        if (s->npout) b2f__sent_ok(s);                            /* any answer means our blocks arrived            */
        if (l[0] == 'F' && l[1] == 'C' && l[2] == ' ') {
            if (s->npin >= B2F_MAXP) { b2f__fail(s, "more than 5 proposals"); return; }
            if (!b2f_fc_parse(l, &s->pin[s->npin])) { b2f__fail(s, "bad proposal line"); return; }
            s->psum = b2f__sum(l, b2f__len(l), s->psum); s->psum = (uint8_t)(s->psum + '\r'); s->npin++;
            return;
        }
        if ((l[0] == 'F' && (l[1] == 'A' || l[1] == 'B') && l[2] == ' ')) {               /* FBB B1 proposal: later */
            if (s->npin >= B2F_MAXP) { b2f__fail(s, "more than 5 proposals"); return; }
            struct b2f_prop *p = &s->pin[s->npin++]; p->type[0] = l[1]; p->type[1] = 0; p->mid[0] = 0; p->us = p->cs = 0;
            s->psum = (uint8_t)(b2f__sum(l, b2f__len(l), s->psum) + '\r'); return;
        }
        if (l[0] == 'F' && l[1] == '>') {
            const char *c = l + 2; while (*c == ' ') c++;
            if (*c) {
                int v = 0; for (int i = 0; i < 2; i++) { int d = c[i] >= '0' && c[i] <= '9' ? c[i] - '0' : (c[i] | 32) >= 'a' && (c[i] | 32) <= 'f' ? (c[i] | 32) - 'a' + 10 : -1; if (d < 0) { v = -1; break; } v = v * 16 + d; }
                if (v < 0 || (uint8_t)(s->psum + v) != 0) { b2f__fail(s, "proposal checksum error"); return; }
            }
            if (!s->npin) { b2f__fail(s, "empty proposal block"); return; }
            b2f__answer(s); return;
        }
        if (l[0] == 'F' && l[1] == 'F') {                                                   /* nothing for us       */
            if (s->out_next < s->h->out_count(s->u)) { b2f__our_turn(s); return; }
            b2f__txs(s, "FQ\r"); s->st = B2S_DONE; b2f__log(s, "done", 0); return;
        }
        if (l[0] == 'F' && l[1] == 'Q') { s->st = B2S_DONE; b2f__log(s, "done (server quit)", 0); return; }
        return;                                                    /* other text: ignored                         */
    }
}
/* bytes from the server */
static void b2f_feed(struct b2f *s, const uint8_t *b, int n)
{
    for (int i = 0; i < n && s->st != B2S_DONE && s->st != B2S_FAIL; i++) {
        uint8_t c = b[i];
        if (s->st == B2S_RX_HDR || s->st == B2S_RX_DATA) {
            switch (s->bst) {
            case 0: if (c != 1) { b2f__fail(s, "no SOH"); return; } s->bst = 1; break;
            case 1: if (c < 4) { b2f__fail(s, "bad message header"); return; } s->blen = c; s->bk = 0; s->bst = 2; break;
            case 2: s->line[s->bk++] = (char)c;                                     /* title NUL offset NUL */
                    if (s->bk == s->blen) {
                        int t = 0; while (t < s->blen && s->line[t]) t++;
                        if (s->blen < 4 || t >= s->blen - 2 || s->line[t + 1] != '0' || s->line[t + 2] != 0) { b2f__fail(s, "bad message header (or an offset we did not ask)"); return; }
                        s->bst = 3; s->cn = 0; s->bsum = 0; s->st = B2S_RX_DATA;
                    }
                    break;
            case 3: if (c == 2) s->bst = 4; else if (c == 4) s->bst = 6; else { b2f__fail(s, "bad block"); return; } break;
            case 4: s->blen = c ? c : 256; s->bk = 0; s->bst = 5; break;
            case 5: if (s->cn >= s->cmax) { b2f__fail(s, "message bigger than its proposal"); return; }
                    s->cbuf[s->cn++] = c; s->bsum = (uint8_t)(s->bsum + c); if (++s->bk == s->blen) s->bst = 3; break;
            case 6: if ((uint8_t)(s->bsum + c) != 0) { b2f__fail(s, "message checksum error"); return; }
                    s->ll = 0; b2f__got_message(s); break;
            }
            continue;
        }
        if (c == '\r' || c == '\n') { s->line[s->ll] = 0; if (s->ll) b2f__line(s, s->line); s->ll = 0; continue; }
        if (s->ll < (int)sizeof s->line - 1) s->line[s->ll++] = (char)c;
        s->line[s->ll] = 0;
        if (s->st == B2S_LOGIN && s->ll > 1 && c == ':') {                       /* telnet prompts end without CR  */
            if (b2f__has(s->line, "allsign")) { s->ll = 0; char t[16]; *b2f__s(b2f__s(t, s->call), "\r") = 0; if (b2f__txs(s, t)) return; s->login_step = 1; }
            else if (b2f__has(s->line, "assword")) { s->ll = 0; if (b2f__txs(s, "CMSTELNET\r")) return; s->login_step = 2; b2f__log(s, "logged in to telnet", 0); }
        }
        if (s->st == B2S_HELLO && c == '>' && s->sid_ok && i == n - 1) { b2f__line(s, s->line); s->ll = 0; }   /* a prompt without CR:
                                                                    '>' last in what arrived (the server waits for us) */
    }
}
static int b2f_over(const struct b2f *s) { return s->st == B2S_DONE || s->st == B2S_FAIL; }
#endif
