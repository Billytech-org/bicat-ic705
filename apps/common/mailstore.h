/* The mail store of MAIL.APP: inbox, outbox and sent mail on the SD card, own design.
 *
 * Why this shape: an app may only open files in \IC-705\Apps and one level of LOGS\ (bicat/runtime/svc.c s_f_open),
 * and it cannot delete, rename or write into the middle of a file (remove is NOSYS; files open to read, to write from
 * empty, or to append). So the store is a log: one file to which every change is appended, read once at start into
 * an index in RAM. When more than half of it is dead (deleted mail), it is copied, live part only, into its twin file,
 * and the old one is emptied.
 *
 *   LOGS\MAILA.DAT, LOGS\MAILB.DAT (one current, the other empty or older)
 *     "BICAT MAIL 1 gen=<n>\r\n"                         first line; the higher valid generation is current
 *     "\x01S\r\n"                                        seal: the file is complete up to here (after a copy)
 *     "\x01M <id> <folder> <flags> <len>\r\n" <len bytes> "\r\n"     a message (B2F format: header lines, blank, body)
 *     "\x01F <id> <folder> <flags>\r\n"                  a later change of folder or flags
 *   folder: I inbox, O outbox, S sent; flags (hex): MS_READ, MS_DEL, MS_HEARD (heard for us on the channel), MS_PKT.
 * A record cut off by a power loss (the last one) is ignored, and the file is then copied clean.
 * The message itself is text in the B2F message structure (Mid:, Date:, Type:, From:, To:, Subject:, Mbo:, Body:),
 * so Winlink mail and packet mail look the same; the index keeps Mid, Date, From and Subject of each.
 * Header-only, freestanding; card access through struct ms_io (icap_* in the app, files in a folder in the host test).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef APP_MAILSTORE_H
#define APP_MAILSTORE_H
#include <stdint.h>

#ifndef MS_MAX
#define MS_MAX 150                         /* messages in the index (73 B each)                                    */
#endif
#define MS_READ  0x1
#define MS_DEL   0x2
#define MS_HEARD 0x4                       /* "heard for you": a BBS on the channel named our call                  */
#define MS_PKT   0x8                       /* came over packet radio (not Winlink)                                  */
#define MS_E_IO   (-3)
#define MS_E_FULL (-13)                    /* card full (ICAP_E_FULL) or the index is full                          */
#define MS_E_NONE (-1)

struct ms_io {
    int (*open)(const char *name, int mode);           /* mode 0 read, 1 write (from empty), 2 append              */
    int (*read)(int fd, void *b, uint32_t n);
    int (*write)(int fd, const void *b, uint32_t n);
    int (*close)(int fd);
    int (*seek)(int fd, uint32_t off);                 /* read handles; 0 or < 0                                    */
};
struct ms_ent {
    uint16_t id; char folder; uint8_t flags;
    uint32_t off, len;                                 /* the message bytes in the file                            */
    char mid[13], date[12], from[12], subj[24];        /* date "MM/DD HH:MM"                                        */
};
struct ms_store {
    const struct ms_io *io;
    int cur;                                           /* 0 = MAILA.DAT, 1 = MAILB.DAT                              */
    uint32_t gen, size, dead;                          /* file size, bytes of deleted messages                       */
    uint16_t next_id; int n, torn;
    struct ms_ent e[MS_MAX];
};
static const char *const MS_FILE[2] = { "LOGS\\MAILA.DAT", "LOGS\\MAILB.DAT" };

static char *ms__u(char *p, uint32_t v, int hex) { char t[12]; int n = 0; do { t[n++] = "0123456789abcdef"[v % (hex ? 16u : 10u)]; v /= hex ? 16u : 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static int ms__num(const char **pp, uint32_t *v, int hex)
{
    const char *p = *pp; uint32_t x = 0; int k = 0;
    for (;; p++, k++) { int c = *p, d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) break; x = x * (hex ? 16u : 10u) + (uint32_t)d; }
    if (!k || k > 9) return 0;
    *v = x; *pp = p; return 1;
}
static int ms__ieq(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if ((a[i] | 32) != (b[i] | 32)) return 0; return 1; }
/* the index fields from the first bytes of a message */
static void ms__fields(struct ms_ent *e, const char *h, int n)
{
    e->mid[0] = e->date[0] = e->from[0] = e->subj[0] = 0;
    for (int i = 0; i < n; ) {
        int j = i; while (j < n && h[j] != '\r' && h[j] != '\n') j++;
        if (j == i) break;                                             /* blank line: end of the header             */
        const char *l = h + i; int ll = j - i; char *dst = 0; int max = 0, skip = 0;
        if (ll > 4 && ms__ieq(l, "Mid:", 4)) { dst = e->mid; max = 13; skip = 4; }
        else if (ll > 5 && ms__ieq(l, "Date:", 5)) { dst = e->date; max = 12; skip = 5; }
        else if (ll > 5 && ms__ieq(l, "From:", 5)) { dst = e->from; max = 12; skip = 5; }
        else if (ll > 8 && ms__ieq(l, "Subject:", 8)) { dst = e->subj; max = 24; skip = 8; }
        if (dst) {
            const char *v = l + skip; int vl = ll - skip; while (vl && *v == ' ') { v++; vl--; }
            if (dst == e->date && vl >= 16) { v += 5; vl = 11; }       /* "YYYY/MM/DD HH:MM" -> "MM/DD HH:MM"        */
            if (dst == e->from && vl > 5 && ms__ieq(v, "SMTP:", 5)) { v += 5; vl -= 5; }
            int k = 0; while (k < vl && k < max - 1) { dst[k] = v[k]; k++; } dst[k] = 0;
        }
        i = j; if (i < n && h[i] == '\r') i++; if (i < n && h[i] == '\n') i++;
    }
}
static struct ms_ent *ms_get(struct ms_store *s, int id) { for (int i = 0; i < s->n; i++) if (s->e[i].id == id) return &s->e[i]; return 0; }

/* scan one file (into the index when load): 2 sealed, 1 a valid header but no seal (a copy cut short), 0 nothing usable;
 * *gen its generation */
static int ms__scan(struct ms_store *s, int which, uint32_t *gen, int load)
{
    const struct ms_io *io = s->io; int fd = io->open(MS_FILE[which], 0); if (fd < 0) return 0;
    char b[600]; uint32_t pos = 0; int sealed = 0, ok = 1; s->torn = 0;
    if (load) { s->n = 0; s->dead = 0; s->next_id = 1; }
    for (int first = 1;; first = 0) {
        if (io->seek(fd, pos) < 0) { ok = 0; break; }
        int n = io->read(fd, b, sizeof b - 1); if (n <= 0) break;
        b[n] = 0;
        int e = 0; while (e < n && b[e] != '\n') e++;
        if (e >= n || e < 2 || b[e - 1] != '\r') { s->torn = 1; break; }   /* no whole line: a cut record             */
        const char *p = b; uint32_t id = 0, fl = 0, len = 0;
        if (first) {
            static const char H[] = "BICAT MAIL 1 gen=";
            for (int i = 0; i < 17; i++) if (b[i] != H[i]) { ok = 0; break; }
            p = b + 17; if (!ok || !ms__num(&p, gen, 0)) { ok = 0; break; }
            pos += (uint32_t)e + 1; continue;
        }
        if (b[0] != 1) { s->torn = 1; break; }
        char kind = b[1], folder = 0; p = b + 2;
        if (kind == 'S') { sealed = 1; pos += (uint32_t)e + 1; continue; }
        if (*p++ != ' ' || !ms__num(&p, &id, 0) || *p++ != ' ') { s->torn = 1; break; }
        folder = *p++;
        if (*p++ != ' ' || !ms__num(&p, &fl, 1) || (folder != 'I' && folder != 'O' && folder != 'S')) { s->torn = 1; break; }
        if (kind == 'M') {
            if (*p++ != ' ' || !ms__num(&p, &len, 0)) { s->torn = 1; break; }
            uint32_t body = pos + (uint32_t)e + 1;
            /* the record must be whole: its CR LF after the body */
            char t[2]; if (io->seek(fd, body + len) < 0 || io->read(fd, t, 2) != 2 || t[0] != '\r' || t[1] != '\n') { s->torn = 1; break; }
            if (load) {
                if (s->n >= MS_MAX) { ok = 0; break; }
                struct ms_ent *m = &s->e[s->n++];
                m->id = (uint16_t)id; m->folder = folder; m->flags = (uint8_t)fl; m->off = body; m->len = len;
                uint32_t hl = len < sizeof b - 1 ? len : sizeof b - 1;
                if (io->seek(fd, body) < 0) { ok = 0; break; }
                int k = io->read(fd, b, hl); ms__fields(m, b, k > 0 ? k : 0);
                if (fl & MS_DEL) s->dead += len;
                if (id >= s->next_id) s->next_id = (uint16_t)(id + 1);
            }
            pos = body + len + 2;
        } else if (kind == 'F') {
            if (load) { struct ms_ent *m = ms_get(s, (int)id); if (m) { if (!(m->flags & MS_DEL) && (fl & MS_DEL)) s->dead += m->len; m->folder = folder; m->flags = (uint8_t)fl; } }
            pos += (uint32_t)e + 1;
        } else { s->torn = 1; break; }
    }
    io->close(fd);
    if (load) s->size = pos;
    return !ok || pos == 0 ? 0 : sealed ? 2 : 1;
}
static int ms__append(struct ms_store *s, const char *a, uint32_t an, const uint8_t *b, uint32_t bn, const char *c, uint32_t cn)
{
    int fd = s->io->open(MS_FILE[s->cur], 2); if (fd < 0) return fd == MS_E_FULL ? MS_E_FULL : MS_E_IO;
    int r = s->io->write(fd, a, an);
    if (r == (int)an && bn) r = s->io->write(fd, b, bn) == (int)bn ? (int)an : -1;
    if (r == (int)an && cn) r = s->io->write(fd, c, cn) == (int)cn ? (int)an : -1;
    s->io->close(fd);
    if (r != (int)an) return r == MS_E_FULL ? MS_E_FULL : MS_E_IO;
    s->size += an + bn + cn; return 0;
}
static char *ms__rec(char *p, char kind, int id, char folder, int flags)
{
    *p++ = 1; *p++ = kind; *p++ = ' '; p = ms__u(p, (uint32_t)id, 0); *p++ = ' '; *p++ = folder; *p++ = ' '; return ms__u(p, (uint32_t)flags, 1);
}
static int ms__fresh(struct ms_store *s, int which, uint32_t gen)   /* a new file: header + seal */
{
    char h[40], *p = h; const char *H = "BICAT MAIL 1 gen="; while (*H) *p++ = *H++; p = ms__u(p, gen, 0);
    *p++ = '\r'; *p++ = '\n'; *p++ = 1; *p++ = 'S'; *p++ = '\r'; *p++ = '\n';
    int fd = s->io->open(MS_FILE[which], 1); if (fd < 0) return MS_E_IO;
    int w = s->io->write(fd, h, (uint32_t)(p - h)); s->io->close(fd);
    return w == p - h ? 0 : w == MS_E_FULL ? MS_E_FULL : MS_E_IO;
}
static int ms_compact(struct ms_store *s, uint8_t *buf, uint32_t bufn);
/* open the store (index in s); 0, or < 0 (card) */
static int ms_open(struct ms_store *s, const struct ms_io *io, uint8_t *scratch, uint32_t scn)
{
    s->io = io; s->n = 0; s->next_id = 1;
    uint32_t g[2] = { 0, 0 }; int v[2];
    for (int i = 0; i < 2; i++) v[i] = ms__scan(s, i, &g[i], 0);
    if (!v[0] && !v[1]) {                                           /* first start: a fresh MAILA.DAT               */
        s->cur = 0; s->gen = 1; int r = ms__fresh(s, 0, 1); if (r) return r;
        s->size = 0; return ms__scan(s, 0, &s->gen, 1) == 2 ? 0 : MS_E_IO;
    }
    /* the sealed file of the higher generation; with none sealed (a copy cut short and the old one gone), the one with
     * a valid header: its whole records are kept and copied clean */
    int best = v[0] > v[1] || (v[0] == v[1] && g[0] > g[1]) ? 0 : 1;
    s->cur = best;
    ms__scan(s, s->cur, &s->gen, 1);
    if ((s->torn || v[best] == 1) && scratch) return ms_compact(s, scratch, scn);   /* copy clean            */
    return 0;
}
/* add a message (B2F text); its id, or < 0 */
static int ms_add(struct ms_store *s, char folder, int flags, const uint8_t *msg, uint32_t len)
{
    if (s->n >= MS_MAX) return MS_E_FULL;
    char h[48], *p = ms__rec(h, 'M', s->next_id, folder, flags); *p++ = ' '; p = ms__u(p, len, 0); *p++ = '\r'; *p++ = '\n';
    uint32_t off = s->size + (uint32_t)(p - h);
    int r = ms__append(s, h, (uint32_t)(p - h), msg, len, "\r\n", 2); if (r) return r;
    struct ms_ent *m = &s->e[s->n++];
    m->id = s->next_id++; m->folder = folder; m->flags = (uint8_t)flags; m->off = off; m->len = len;
    ms__fields(m, (const char *)msg, len < 600 ? (int)len : 600);
    return m->id;
}
/* change folder / flags of a message; 0 or < 0 */
static int ms_set(struct ms_store *s, int id, char folder, int flags)
{
    struct ms_ent *m = ms_get(s, id); if (!m) return MS_E_NONE;
    if (m->folder == folder && m->flags == flags) return 0;
    char h[40], *p = ms__rec(h, 'F', id, folder, flags); *p++ = '\r'; *p++ = '\n';
    int r = ms__append(s, h, (uint32_t)(p - h), 0, 0, 0, 0); if (r) return r;
    if (!(m->flags & MS_DEL) && (flags & MS_DEL)) s->dead += m->len;
    m->folder = folder; m->flags = (uint8_t)flags;
    return 0;
}
/* read up to max bytes of message id from byte off; bytes read or < 0 */
static int ms_read(struct ms_store *s, int id, uint32_t off, uint8_t *buf, uint32_t max)
{
    struct ms_ent *m = ms_get(s, id); if (!m) return MS_E_NONE;
    if (off >= m->len) return 0;
    if (max > m->len - off) max = m->len - off;
    int fd = s->io->open(MS_FILE[s->cur], 0); if (fd < 0) return MS_E_IO;
    int r = s->io->seek(fd, m->off + off) < 0 ? MS_E_IO : s->io->read(fd, buf, max);
    s->io->close(fd);
    return r < 0 ? MS_E_IO : r;
}
static int ms_has_mid(const struct ms_store *s, const char *mid)
{
    for (int i = 0; i < s->n; i++) { const char *a = s->e[i].mid, *b = mid; while (*a && *a == *b) { a++; b++; } if (!*a && !*b && s->e[i].mid[0]) return 1; }
    return 0;
}
static int ms_count(const struct ms_store *s, char folder, int unread)
{
    int k = 0; for (int i = 0; i < s->n; i++) if (s->e[i].folder == folder && !(s->e[i].flags & MS_DEL) && (!unread || !(s->e[i].flags & MS_READ))) k++;
    return k;
}
static int ms_want_compact(const struct ms_store *s) { return s->dead > 16384u && s->dead * 2 > s->size; }
/* copy the live messages into the other file (buf: scratch for the copy), then empty the old one; 0 or < 0 */
static int ms_compact(struct ms_store *s, uint8_t *buf, uint32_t bufn)
{
    int to = !s->cur; uint32_t gen = s->gen + 1;
    char h[48], *p = h; const char *H = "BICAT MAIL 1 gen="; while (*H) *p++ = *H++; p = ms__u(p, gen, 0); *p++ = '\r'; *p++ = '\n';
    int out = s->io->open(MS_FILE[to], 1); if (out < 0) return MS_E_IO;
    int bad = s->io->write(out, h, (uint32_t)(p - h)) != p - h;
    for (int i = 0; i < s->n && !bad; i++) {
        struct ms_ent *m = &s->e[i]; if (m->flags & MS_DEL) continue;
        p = ms__rec(h, 'M', m->id, m->folder, m->flags); *p++ = ' '; p = ms__u(p, m->len, 0); *p++ = '\r'; *p++ = '\n';
        bad = s->io->write(out, h, (uint32_t)(p - h)) != p - h;
        int in = bad ? -1 : s->io->open(MS_FILE[s->cur], 0); if (in < 0) { bad = 1; break; }
        for (uint32_t o = 0; o < m->len && !bad; ) {
            uint32_t k = m->len - o < bufn ? m->len - o : bufn;
            if (s->io->seek(in, m->off + o) < 0 || s->io->read(in, buf, k) != (int)k || s->io->write(out, buf, k) != (int)k) bad = 1;
            o += k;
        }
        s->io->close(in);
        if (!bad) bad = s->io->write(out, "\r\n", 2) != 2;
    }
    if (!bad) bad = s->io->write(out, "\x01S\r\n", 4) != 4;
    s->io->close(out);
    if (bad) { int e = s->io->open(MS_FILE[to], 1); if (e >= 0) s->io->close(e); return MS_E_IO; }   /* the old file stays current */
    int e = s->io->open(MS_FILE[s->cur], 1); if (e >= 0) s->io->close(e);   /* empty the old one */
    s->cur = to; s->gen = gen;
    return ms__scan(s, to, &s->gen, 1) == 2 ? 0 : MS_E_IO;
}
#endif
