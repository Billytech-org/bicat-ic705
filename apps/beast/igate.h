/* BillyBEAST iGate rules: RF -> IS (spec docs/superpowers/specs/2026-12-19-beast-aprs-is-igate-design.md 2.4) and
 * IS -> RF messages (spec 2026-12-20-beast-aprs-is-gaps-design.md 3, 4).
 * Pure functions, no I/O, freestanding; host test test/t_igate.c. Include after aprs_parse.h. */
#ifndef BEAST_IGATE_H
#define BEAST_IGATE_H
#include <stdint.h>
enum { IG_OK = 0, IG_OFF, IG_NOCALL, IG_UNVERIFIED, IG_PATH, IG_THIRD, IG_QUERY, IG_OWN, IG_BADINFO, IG_BADCALL, IG_DUP };
#define IG_NDUP 32
#define IG_DUP_MS 30000u
struct ig_dup { uint32_t h, t; uint8_t used; };         /* used = 0: empty slot */
struct igate { struct ig_dup d[IG_NDUP]; uint8_t next; uint32_t gated, dups; };

static char ig_up(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
static int ig_ssid(const char *p)                        /* "-12" -> 12, "" -> 0 */
{
    if (*p != '-') return 0;
    int v = 0; for (p++; *p >= '0' && *p <= '9'; p++) v = v * 10 + (*p - '0');
    return v;
}
static int ig_base_eq(const char *call, const char *w)  /* the call before any "-SSID" equals w (case-insensitive) */
{
    int i = 0; while (w[i] && ig_up(call[i]) == ig_up(w[i])) i++;
    return !w[i] && (call[i] == 0 || call[i] == '-');
}
static int ig_call_eq(const char *a, const char *b)     /* case-insensitive, "CALL-0" == "CALL" */
{
    int i = 0; while (a[i] && a[i] != '-' && ig_up(a[i]) == ig_up(b[i])) i++;
    if ((a[i] && a[i] != '-') || (b[i] && b[i] != '-')) return 0;
    return ig_ssid(a + i) == ig_ssid(b + i);
}
static int ig_nocall(const char *c) { return !c || !c[0] || ig_base_eq(c, "N0CALL") || ig_base_eq(c, "NOCALL"); }
static int ig_call_ok(const char *c)                    /* 1-6 of [A-Z0-9], optional -1..-15 (no leading zero) */
{
    int n = 0; while ((c[n] >= 'A' && c[n] <= 'Z') || (c[n] >= '0' && c[n] <= '9')) n++;
    if (n < 1 || n > 6) return 0;
    if (!c[n]) return 1;
    if (c[n] != '-') return 0;
    const char *s = c + n + 1;
    if (s[0] < '1' || s[0] > '9') return 0;
    if (!s[1]) return 1;
    return s[1] >= '0' && s[1] <= '5' && s[0] == '1' && !s[2];
}
static int ig_call_ok_ci(const char *c)                 /* ig_call_ok after upper-casing */
{
    char b[16]; int i = 0;
    for (; c[i]; i++) { if (i >= 15) return 0; b[i] = ig_up(c[i]); }
    if (i >= 2 && b[i - 2] == '-' && b[i - 1] == '0') i -= 2;   /* "-0" = no SSID */
    b[i] = 0; return ig_call_ok(b);
}
/* mycall as it goes to APRS-IS (qAR,<call> and BEAST's own beacon): upper case, no "-0"; o >= 16 bytes, NUL-terminated.
 * Returns the end of the call in o, or 0 when mycall is N0CALL / NOCALL or fails ig_call_ok_ci (o is then undefined) */
static char *ig_mycall(char *o, const char *mycall)
{
    if (ig_nocall(mycall) || !ig_call_ok_ci(mycall)) return 0;
    for (const char *p = mycall; *p && !(p[0] == '-' && p[1] == '0' && !p[2]); p++) *o++ = ig_up(*p);
    *o = 0; return o;
}
static uint32_t ig_hash(const struct aprs_pkt *k)       /* FNV-1a of "SRC>DST:" + info (Mic-E carries latitude in DST) */
{
    uint32_t h = 0x811c9dc5u;
    for (const char *p = k->src.c; *p; p++) h = (h ^ (uint8_t)*p) * 0x01000193u;
    h = (h ^ (uint8_t)'>') * 0x01000193u;
    for (const char *p = k->dst.c; *p; p++) h = (h ^ (uint8_t)*p) * 0x01000193u;
    h = (h ^ (uint8_t)':') * 0x01000193u;
    for (int i = 0; i < k->infolen; i++) h = (h ^ k->info[i]) * 0x01000193u;
    return h;
}
/* IG_OK: it may be gated; else the reason it is not. Records nothing except the g->dups counter:
 * call ig_mark() once the line was built and sent. */
static int ig_check(struct igate *g, const struct aprs_pkt *k, const char *mycall, int on, int verified, uint32_t now)
{
    if (!on) return IG_OFF;
    if (ig_nocall(mycall) || !ig_call_ok_ci(mycall)) return IG_NOCALL;
    if (!verified) return IG_UNVERIFIED;
    if (k->third || (k->infolen > 0 && k->info[0] == '}')) return IG_THIRD;   /* first: the inner packet may fill via[] */
    if (!ig_call_ok(k->src.c) || !ig_call_ok(k->dst.c)) return IG_BADCALL;
    for (int i = 0; i < k->nvia; i++) if (!ig_call_ok(k->via[i].c)) return IG_BADCALL;
    if (k->infolen > 0 && k->info[0] == '?') return IG_QUERY;
    for (int i = 0; i < k->nvia; i++) {
        const char *v = k->via[i].c;
        if (ig_base_eq(v, "TCPIP") || ig_base_eq(v, "TCPXX") || ig_base_eq(v, "NOGATE") || ig_base_eq(v, "RFONLY")) return IG_PATH;
    }
    if (ig_call_eq(k->src.c, mycall)) return IG_OWN;
    if (k->infolen <= 0) return IG_BADINFO;
    for (int i = 0; i < k->infolen; i++) if (k->info[i] == 0 || k->info[i] == '\r' || k->info[i] == '\n') return IG_BADINFO;
    uint32_t h = ig_hash(k);
    for (int i = 0; i < IG_NDUP; i++)
        if (g->d[i].used && g->d[i].h == h && now - g->d[i].t < IG_DUP_MS) { g->dups++; return IG_DUP; }
    return IG_OK;
}
/* record a packet as gated (after ig_line() > 0 and the send succeeded) */
static void ig_mark(struct igate *g, const struct aprs_pkt *k, uint32_t now)
{
    g->d[g->next].h = ig_hash(k); g->d[g->next].t = now; g->d[g->next].used = 1;
    g->next = (uint8_t)((g->next + 1) % IG_NDUP); g->gated++;
}
/* "SRC>DST,VIA,...,LASTUSED*,...,qAR,MYCALL:info\r\n" (NUL-terminated); the length, or 0 if it does not fit in on
 * or mycall fails ig_mycall (o may then hold a partial line: do not send it) */
static int ig_line(char *o, int on, const struct aprs_pkt *k, const char *mycall)
{
    int n = 0;
#define IG_PUT(c) do { if (n >= on - 3) return 0; o[n++] = (char)(c); } while (0)
    for (const char *p = k->src.c; *p; p++) IG_PUT(*p);
    IG_PUT('>');
    for (const char *p = k->dst.c; *p; p++) IG_PUT(*p);
    for (int i = 0; i < k->nvia; i++) { IG_PUT(','); for (const char *p = k->via[i].c; *p; p++) IG_PUT(*p); if (i == k->heard) IG_PUT('*'); }
    for (const char *q = ",qAR,"; *q; q++) IG_PUT(*q);
    { char c[16]; if (!ig_mycall(c, mycall)) return 0; for (const char *p = c; *p; p++) IG_PUT(*p); }   /* upper case, no "-0" */
    IG_PUT(':');
    for (int i = 0; i < k->infolen; i++) IG_PUT(k->info[i]);
#undef IG_PUT
    o[n++] = '\r'; o[n++] = '\n'; o[n] = 0;
    return n;
}
/* ---------------------------------------------------------------- RF side: hops, station table */
static int ig_pfx(const char *s, const char *p) { while (*p && *s == *p) { s++; p++; } return !*p; }
/* digipeaters an RF packet went through: used vias that are calls (not WIDEn / TRACEn / RELAY); aliases only = 1 */
static int ig_hops(const struct aprs_pkt *k)
{
    int n = 0;
    for (int i = 0; i <= k->heard && i < k->nvia; i++) {
        const char *v = k->via[i].c;
        if (!ig_pfx(v, "WIDE") && !ig_pfx(v, "TRACE") && !ig_base_eq(v, "RELAY")) n++;
    }
    return k->heard >= 0 && !n ? 1 : n;
}
/* full station table: the slot to replace = the oldest station never heard on RF (rfm == 0), else the oldest one.
 * st: array of structs with uint32_t last and uint16_t rfm; out: an int lvalue */
#define IG_VICTIM(st, n, out) do { int v_ = -1, w_ = 0;                                               \
    for (int k_ = 0; k_ < (n); k_++) {                                                                \
        if (!(st)[k_].rfm && (v_ < 0 || (st)[k_].last < (st)[v_].last)) v_ = k_;                     \
        if ((st)[k_].last < (st)[w_].last) w_ = k_;                                                   \
    }                                                                                                 \
    (out) = v_ >= 0 ? v_ : w_; } while (0)

/* ---------------------------------------------------------------- IS -> RF: APRS messages to local stations */
enum { IR_OK = 0, IR_OFF, IR_NOCALL, IR_UNVERIFIED, IR_FORMAT, IR_NOTMSG, IR_BULLETIN, IR_PATH, IR_OWN, IR_NOTLOCAL,
       IR_DUP, IR_RATE };
#define IR_NDUP 8
#define IR_GAP_MS 10000u                       /* at most one gated packet per 10 s */
#define IR_MIN 30                              /* addressee heard on RF within 30 min; sender position once per 30 min */
struct ir_line { char src[10], dst[10], to[10]; const char *path, *info; int pn, in; };   /* to: "" = not a message */
struct ig_rf { struct ig_dup d[IR_NDUP]; uint8_t next, any; uint32_t t_last, sent, dropped; };
/* "SRC>DST[,PATH]:info" (no CR / LF) -> x; 0 = not a line we can gate (src / dst 1-9 characters, info not empty) */
static int ir_split(const char *l, int n, struct ir_line *x)
{
    int gt = -1, co = -1; x->src[0] = x->dst[0] = x->to[0] = 0;
    for (int i = 0; i < n; i++) { if (l[i] == '>' && gt < 0) gt = i; if (l[i] == ':' && gt >= 0) { co = i; break; } }
    if (gt < 1 || gt > 9 || co < 0) return 0;
    int de = gt + 1; while (de < co && l[de] != ',') de++;
    if (de - gt - 1 < 1 || de - gt - 1 > 9 || n - co - 1 < 1) return 0;
    for (int i = 0; i < gt; i++) x->src[i] = l[i];
    x->src[gt] = 0;
    for (int i = gt + 1; i < de; i++) x->dst[i - gt - 1] = l[i];
    x->dst[de - gt - 1] = 0;
    x->path = l + de + (de < co); x->pn = de < co ? co - de - 1 : 0;
    x->info = l + co + 1; x->in = n - co - 1;
    if (x->in >= 11 && x->info[0] == ':' && x->info[10] == ':') {           /* ":ADDRESSEE:" (9 wide, space-padded) */
        int k = 9; while (k > 0 && x->info[k] == ' ') k--;
        for (int i = 0; i < k; i++) x->to[i] = x->info[1 + i];
        x->to[k] = 0;
    }
    return 1;
}
static int ir_has(const char *p, int pn, const char *w)         /* a path token equal to w (a trailing '*' ignored) */
{
    for (int i = 0; i < pn; ) {
        int j = i; while (j < pn && p[j] != ',') j++;
        int e = j; if (e > i && p[e - 1] == '*') e--;
        int k = 0; while (i + k < e && w[k] && p[i + k] == w[k]) k++;
        if (i + k == e && !w[k]) return 1;
        i = j + 1;
    }
    return 0;
}
/* sent by an internet station (not gated from RF by an iGate: those carry qAR / qAo) */
static int ir_native(const struct ir_line *x)
{
    return ir_has(x->path, x->pn, "TCPIP") || ir_has(x->path, x->pn, "qAC") || ir_has(x->path, x->pn, "qAX") ||
           ir_has(x->path, x->pn, "qAU");
}
/* minute stamps are minute + 1 (0 = never), as struct station's rfm; m = now / 60000 */
static int ir_local(uint16_t rfm, uint8_t rfh, uint16_t ism, uint16_t m)
{
    uint16_t m1 = (uint16_t)(m + 1);
    if (!rfm || (uint16_t)(m1 - rfm) >= IR_MIN || rfh > 1) return 0;
    return !ism || (uint16_t)(m1 - ism) >= IR_MIN;
}
static int ir_pos_due(uint16_t gpm, uint16_t m) { return !gpm || (uint16_t)(m + 1 - gpm) >= IR_MIN; }
static int ir_printable(const char *p, int n)                   /* no NUL / control byte / DEL: queue_tx stores C strings */
{ for (int i = 0; i < n; i++) if ((uint8_t)p[i] < 32 || (uint8_t)p[i] == 127) return 0; return 1; }
/* a stored symbol that can be rebuilt into a position (aprs_parse.h copies them unchecked; NMEA leaves 0, 0) */
static int ir_sym_ok(char symtab, char sym) { return ap_symtab_ok((uint8_t)symtab) && sym > 32 && sym < 127; }
static int ir_dst_ok(const char *d)                             /* the inner destination: 1-9 of [A-Za-z0-9-] */
{
    int n = 0;
    for (; d[n]; n++) if (n >= 9 || !((d[n] >= 'A' && d[n] <= 'Z') || (d[n] >= 'a' && d[n] <= 'z') || (d[n] >= '0' && d[n] <= '9') || d[n] == '-')) return 0;
    return n > 0;
}
static uint32_t ir_hash(const struct ir_line *x)                /* FNV-1a of "SRC:" + info (addressee, text, number) */
{
    uint32_t h = 0x811c9dc5u;
    for (const char *p = x->src; *p; p++) h = (h ^ (uint8_t)*p) * 0x01000193u;
    h = (h ^ (uint8_t)':') * 0x01000193u;
    for (int i = 0; i < x->in; i++) h = (h ^ (uint8_t)x->info[i]) * 0x01000193u;
    return h;
}
/* IR_OK: gate it (then ir_mark once it was queued); local = the addressee passes ir_local (the caller's station table).
 * Counts g->dropped for IR_RATE only */
static int ir_check(struct ig_rf *g, const struct ir_line *x, const char *mycall, int on, int verified, int local, uint32_t now)
{
    if (!on) return IR_OFF;
    if (ig_nocall(mycall) || !ig_call_ok_ci(mycall)) return IR_NOCALL;
    if (!verified) return IR_UNVERIFIED;
    if (ig_nocall(x->src) || !ig_call_ok(x->src) || !ir_dst_ok(x->dst) || !ir_printable(x->info, x->in)) return IR_FORMAT;
    if (!x->to[0]) return IR_NOTMSG;
    if (ig_pfx(x->to, "BLN") || ig_pfx(x->to, "NWS") || ig_pfx(x->to, "SKY") || ig_pfx(x->to, "CWA") || ig_pfx(x->to, "BOM"))
        return IR_BULLETIN;
    if (ir_has(x->path, x->pn, "NOGATE") || ir_has(x->path, x->pn, "RFONLY") || ir_has(x->path, x->pn, "TCPXX")) return IR_PATH;
    if (ig_call_eq(x->to, mycall) || ig_call_eq(x->src, mycall)) return IR_OWN;
    if (!local) return IR_NOTLOCAL;
    uint32_t h = ir_hash(x);
    for (int i = 0; i < IR_NDUP; i++) if (g->d[i].used && g->d[i].h == h && now - g->d[i].t < IG_DUP_MS) return IR_DUP;
    if (g->any && now - g->t_last < IR_GAP_MS) { g->dropped++; return IR_RATE; }
    return IR_OK;
}
static void ir_mark(struct ig_rf *g, const struct ir_line *x, uint32_t now)
{
    g->d[g->next].h = ir_hash(x); g->d[g->next].t = now; g->d[g->next].used = 1;
    g->next = (uint8_t)((g->next + 1) % IR_NDUP); g->t_last = now; g->any = 1; g->sent++;
}
/* third-party info "}SRC>DST,TCPIP,MYCALL*:info" (NUL-terminated): its length, or 0 when it does not fit on bytes
 * with the NUL (a TX queue entry: 110) or mycall fails ig_mycall */
static int ir_third(char *o, int on, const char *src, const char *dst, const char *info, int in, const char *mycall)
{
    char c[16]; if (!ig_mycall(c, mycall)) return 0;
    int n = 0;
#define IR_PUT(ch) do { if (n >= on - 1) return 0; o[n++] = (char)(ch); } while (0)
    IR_PUT('}'); for (const char *p = src; *p; p++) IR_PUT(*p);
    IR_PUT('>'); for (const char *p = dst; *p; p++) IR_PUT(*p);
    for (const char *p = ",TCPIP,"; *p; p++) IR_PUT(*p);
    for (const char *p = c; *p; p++) IR_PUT(*p);
    IR_PUT('*'); IR_PUT(':');
    for (int i = 0; i < in; i++) IR_PUT(info[i]);
#undef IR_PUT
    o[n] = 0; return n;
}
#endif
