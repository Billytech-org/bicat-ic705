/* autoseq.h - shared QSO automation for B-ICAT's transmitting call apps (FT8, FT4, Q65, JT4, JS8 directed calls).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own design and code. The feature list follows the published facts about BI1BIF's IC-705 firmware (their README,
 * release notes v1.5.0-v1.8.1, summarised with citations in docs/COMPETITIVE_BI1BIF.md section 3 and docs/AUTOSEQ.md);
 * none of their code was read or used (their repository has no licence and its README forbids reuse).
 * QSO steps after the WSJT-X User Guide section 7 (CQ, call + grid, report, R + report, RR73 / RRR, 73).
 *
 * What it does, for every app the same way (docs/AUTOSEQ.md):
 *   - operation MANUAL / SEMI-AUTO / FULL AUTO, attempt limit 1-15, what to do after no reply (next / CQ / stop)
 *   - station choice for full auto: prefix include / exclude lists, priority by order heard, signal or distance,
 *     a cooldown for stations that did not answer (rest of the UTC day, 10, 30, 60 min), never a station worked today
 *   - rest periods: after RUN minutes of automatic operation (listening and searching count), REST minutes receive only
 *   - DX marker (distance from our locator >= DX km), "worked before" mark (this log, any day)
 *   - TX audio window (hz_lo..hz_hi, 200-2800 Hz by default) for every transmission
 *   - one ADIF record per completed QSO (after our final RR73 / 73 went out in full; a cancelled TX logs nothing),
 *     appended to LOGS\ICAPQSO.ADI through B-ICAT's file service (so B-ICAT's card-full guard applies: ICAP_E_FULL)
 *   - the reason B-ICAT refused a transmission, as text for the app's screen (as_why)
 * Beyond BI1BIF's list (owner, 2026-12-08: "AHEAD of theirs"), each one a setting that can be turned off:
 *   - QSO queue: stations touched during a QSO are worked next, in order (queue=)
 *   - scheduled CQ: automatic CQ only in windows of slen= minutes every sched= minutes
 *   - per-band cooldown and worked status (band=): the same station on another band is a new one
 *   - watch list (watch= calls / prefixes): an alert line, and full auto calls a watched station first (alert=)
 *   - TX state strip for the app's screen (strip=): next TX slot and countdown, step and attempt n/N, refusal,
 *     rest timer (as_strip)
 *   - a log line per QSO next to the ADIF record (qline=), QSO / call / no-answer / TX / rest statistics (stats=)
 *   - classic=1: the apps' behaviour before autoseq (manual only, 8 tries, no marks, queue, schedule, rest, strip)
 * User slots (2026-12-09, docs/AUTOSEQ.md section 8): eight texts slot1= .. slot8= in <APP>.CFG, edited and checked
 * against the protocol by AUTOSET.APP. cqslot=N: our CQ is "CQ <word> ME GRID" with the word of slot N ("CQ POTA");
 * endslot=N: our closing 73 (the step after their RR73 / RRR, or their 73 to our R-report) is slot N's text instead.
 * One message once: AUTOSET writes "<APP> text" into AUTOSEND.TXT; as_init takes it (and empties the file), and the
 * next as_start sends it in the first TX slot, before what the start does anyway. The other steps stay as the protocol
 * has them (interoperability). JS8: the app maps the CQ word to its CQ form and sends the closing as the 73 text.
 *   HALT / STOP always stops a transmission at once and empties the queue (not a setting).
 * Memory: the station table (call hash, flags, time) lives in the app heap (as_init gets the slice); the rest is the
 * struct autoseq in the app (about 0.3 KB). On ARM the code is Thumb-2 (AS_FN): it runs once per decode / slot.
 *
 * Settings: <APP>.CFG lines auto= tries= after= pri= inc= exc= cqw= cool= run= rest= dx= hzlo= hzhi= (as_cfg_load); other
 * lines of the file are kept by the editors (AUTOSET.APP, JS8's SETTINGS page).
 *
 * The app tells autoseq what happens, autoseq says what to send:
 *   as_init(A, ...)            once: settings, our call / locator, station table, worked-before scan of the log
 *   as_start(A) / as_halt(A)   CQ / START button (or the panel's CQ arm), HALT / STOP
 *   as_touch(A, msg, snr, hz, par)   the operator picked a decode: start a QSO with that station
 *   as_rx(A, msg, snr, hz, par)      every decode of a receive slot (par = that slot's parity) ...
 *   as_slot_end(A)                   ... then once: progress, give-up, station choice
 *   as_want_tx(A, par)         before a slot of parity par: 1 = send A->tx at A->tx_hz in it
 *   as_sent(A, ok)             after that transmission (ok = 0: stopped / refused: no log, no attempt counted)
 *   as_mark(A, msg, out)       " DX 9120km", " wkd" markers for the decode list
 * Hooks (host tests override): AS_OPEN AS_READ AS_WRITE AS_CLOSE AS_CLOCK AS_FREQ. */
#ifndef AUTOSEQ_H
#define AUTOSEQ_H
#include <stdint.h>

#if defined(__arm__) && !defined(AS_ARM)
#define AS_FN static __attribute__((target("thumb"), noinline, unused))      /* cold code: Thumb-2, BL->BLX from ARM callers */
#define AS_IN static __attribute__((target("thumb"), unused))              /* small helpers: Thumb too (no ARM<->Thumb tail
                                                                        calls: those need linker veneers)          */
#else
#define AS_FN static __attribute__((unused))
#define AS_IN static __attribute__((unused))
#endif
#ifndef AS_OPEN
#define AS_OPEN(n, m)      icap_open(n, m)
#define AS_READ(f, b, n)   icap_read(f, b, n)
#define AS_WRITE(f, b, n)  icap_write(f, b, n)
#define AS_CLOSE(f)        icap_close(f)
#define AS_CLOCK(t)        icap_clock_now(t)
AS_IN uint32_t as__freq(void) { struct icap_radio r; return icap_radio_state(&r) == 0 ? r.freq_hz : 0u; }
#define AS_FREQ()          as__freq()
#define AS_OUT(s)          icap_decode_out(s)
#endif
#ifndef AS_O_APPEND
#define AS_O_APPEND 0x40                                  /* BICAT_O_APPEND (API 10)                                 */
#endif
#define AS_LOG "LOGS\\ICAPQSO.ADI"                       /* B-ICAT's QSO log (digi.c @QLOG writes the same file)   */
#define AS_SEND "AUTOSEND.TXT"                          /* one message once: "<APP> text" (AUTOSET), emptied when taken */
/* Late starts (G48, docs/AUTOSEQ.md section 10): the latest a reply may start, in ms after the nominal 0.5 s of the
 * slot, and still be decoded by our own decoder in the receiving app's capture (measured: test/t_late.c). FT4 skips a
 * slot it can no longer reach instead of sending a reply nobody decodes (and spending an attempt on it). Decoder-panel
 * apps (FT8, JT4) cannot use theirs: B-ICAT refuses a first sample more than AS_ICAP_LATE_MS after the period start
 * (bicat/runtime/digi.c, the ICAP rule), and grants only the next period. */
#define AS_FT4_LATE_MS  1600    /* FT4: up to 1.6 s decodes, 1.7 s no longer (the decoder's DT search ends at +1.6 s)     */
#define AS_FT8_LATE_MS  2400    /* FT8: up to 2.7 s decodes (DT search to +2.7 s; the cut tail is recovered); 0.3 s kept */
#define AS_ICAP_LATE_MS 300
#define AS_NSLOT 8                                      /* slot1= .. slot8= in <APP>.CFG                             */

enum { AS_MANUAL = 0, AS_SEMI = 1, AS_FULL = 2 };
enum { AS_PRI_ORDER = 0, AS_PRI_SNR = 1, AS_PRI_DIST = 2 };
enum { AS_COOL_DAY = 0, AS_COOL_10 = 1, AS_COOL_30 = 2, AS_COOL_60 = 3 };
enum { AS_NR_NEXT = 0, AS_NR_CQ = 1, AS_NR_STOP = 2 };
enum { AS_FT = 0, AS_JT4 = 1, AS_JS8 = 2, AS_Q65 = 3 };   /* message style: FT8/FT4, JT4, JS8 (via the FT form), Q65 */
enum { AS_S_IDLE, AS_S_SEARCH, AS_S_CQ, AS_S_CALL, AS_S_RPT, AS_S_RRPT, AS_S_END, AS_S_REST };

struct as_cfg {
    uint8_t mode, tries, after, pri, cool, run, rest, rsv;
    uint16_t dx_km, hz_lo, hz_hi, rsv2;
    uint8_t classic, queue, sched, slen, band, strip, qline, stats, alert, cqs, ends, rsv3;   /* cqs / ends: slot 0-8 */
    char inc[32], exc[32], watch[32];                    /* prefixes / calls, separated by spaces                    */
    char cqword[24];                                      /* full auto: only CQs with one of these words ("POTA SOTA"; CQ = plain) */
};
_Static_assert(__builtin_offsetof(struct as_cfg, dx_km) == 8 && __builtin_offsetof(struct as_cfg, hz_hi) == 12 &&
               __builtin_offsetof(struct as_cfg, classic) == 16 && __builtin_offsetof(struct as_cfg, alert) == 24 &&
               __builtin_offsetof(struct as_cfg, ends) == 26, "AS_KEYS offsets");
struct as_ent { uint32_t h; uint16_t day, min; };        /* h = 24-bit call hash << 8 | AS_F_*                       */
#define AS_F_WT 1u                                       /* worked today (UTC): never called again by automation      */
#define AS_F_WB 2u                                       /* worked before: in the log, any day                       */
#define AS_F_CD 4u                                       /* no answer at (day, min): cooldown                         */
#define AS_F_AL 8u                                       /* watch-list alert given (once per session and band)        */
#define AS_NQ 4                                          /* QSO queue depth                                           */
struct as_cand { char call[12], grid[7]; int8_t snr; uint8_t ok, par; uint16_t km, hz; };
struct autoseq {
    struct as_cfg c;
    char me[12], grid[7], g4[5], mode[6], sub[6];        /* our call, locator (+ its 4 characters); ADIF MODE / SUBMODE */
    uint8_t style, nopar, par_fixed;                     /* nopar: JS8 (any slot); par_fixed 0/1: the app's TX half, 2 free */
    uint8_t st, tx_par, tries, cq_on, logged, final, prog, resume, auto_on;
    struct { char dx[12], grid[7]; int8_t sent, rcvd; uint8_t has_s, has_r; uint32_t t_on; } q;
    struct as_cand best, pick;                           /* best CQ of the slot being decoded / of the last slot     */
    uint8_t nbest;
    char tx[40]; int tx_hz, hz;                          /* next message; app's own TX Hz (CQ, our choice)            */
    uint32_t run_since, rest_until, cqn;                 /* absolute seconds (days since 2000 x 86400 + UTC)         */
    struct as_ent *tab; int ntab;
    char why[48];                                        /* last event / refusal, for the status line                */
    int (*pack_ok)(const char *msg);                     /* 0 = the app can send this message                        */
    struct as_cand qq[AS_NQ]; uint8_t nq, band, watched, refused;   /* queue; current band; best is watched; last TX refused */
    uint32_t sched_t0;                                   /* start of the CQ schedule (absolute s)                    */
    struct { uint16_t qso, call, noans, tx, rests, alerts; uint32_t rest_s; } n;   /* statistics since the app started */
    char cqm[8], endt[24], one[32];                      /* user slots: CQ word, closing text, the message to send once */
    uint8_t uo;                                          /* one: 0 none, 1 taken from AUTOSEND.TXT, 2 armed (as_start)  */
    uint8_t cqw;                                         /* the last slot was outside the CQ window (strip: no "TX in") */
};

/* ---------------------------------------------------------------- small helpers (own, no libc) */
AS_IN int as__len(const char *s) { int n = 0; while (s[n]) n++; return n; }
AS_IN int as__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
AS_IN void as__cpy(char *d, const char *s, int max) { int i = 0; while (s && s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
AS_IN char *as__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
AS_IN char *as__pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
AS_IN char *as__p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10u % 10u); *p++ = (char)('0' + v % 10u); *p = 0; return p; }
AS_IN int as__atoi(const char *s) { int v = 0, n = 0; while (*s == ' ') s++; if (*s == '-' || *s == '+') n = *s++ == '-'; while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return n ? -v : v; }
AS_IN int as__isgrid(const char *g) { return g[0] >= 'A' && g[0] <= 'R' && g[1] >= 'A' && g[1] <= 'R' && g[2] >= '0' && g[2] <= '9' && g[3] >= '0' && g[3] <= '9' && !g[4] && !(g[0] == 'R' && g[1] == 'R'); }
AS_IN int as__isrpt(const char *x) { return (x[0] == '-' || x[0] == '+') && x[1] >= '0' && x[1] <= '9'; }
AS_FN int as__words(const char *m, char w[6][14])
{
    int n = 0;
    while (*m && n < 6) { while (*m == ' ') m++; if (!*m || *m == '|') break; int i = 0; while (*m && *m != ' ') { if (i < 13) w[n][i++] = *m; m++; } w[n++][i] = 0; }
    return n;
}
AS_IN uint32_t as__hash(const char *c) { uint32_t h = 2166136261u; while (*c) { h ^= (uint8_t)*c++; h *= 16777619u; } return h & 0xffffff00u; }
AS_IN uint32_t as__days(int y, int m, int d)              /* days since 2000-03-01 (civil calendar, own arithmetic) */
{
    if (m <= 2) { y--; m += 12; }
    y -= 2000; if (y < 0) y = 0;
    return (uint32_t)(365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 1);
}
AS_FN uint32_t as_now(uint32_t *day, uint32_t *sod)        /* absolute seconds; 0 = no clock                         */
{
    struct icap_time t; if (AS_CLOCK(&t)) return 0;
    uint32_t dd = as__days(t.year, t.mon, t.day), s = (uint32_t)t.hour * 3600u + t.min * 60u + t.sec;
    if (day) *day = dd;
    if (sod) *sod = s;
    return dd * 86400u + s + 1u;
}

/* ---------------------------------------------------------------- settings: <APP>.CFG */
AS_FN void as_cfg_default(struct as_cfg *c)
{
    for (unsigned i = 0; i < sizeof *c; i++) ((char *)c)[i] = 0;
    c->tries = 5; c->cool = AS_COOL_10; c->rest = 5; c->dx_km = 3000; c->hz_lo = 200; c->hz_hi = 2800;
    c->queue = c->band = c->strip = c->qline = c->stats = c->alert = 1; c->slen = 5;
}
/* value of key in "k=v" lines (CR/LF); out gets up to max-1 characters, spaces kept for inc / exc; 1 = found */
AS_FN int as_cfg_get(const char *t, const char *key, char *out, int max)
{
    int kn = as__len(key);
    for (const char *l = t; *l; ) {
        const char *e = l; while (*e && *e != '\n') e++;
        int j = 0; while (j < kn && l[j] == key[j]) j++;
        if (j == kn && l[j] == '=') {
            const char *v = l + kn + 1; int o = 0;
            while (v < e && *v != '\r' && o < max - 1) out[o++] = *v++;
            while (o && out[o - 1] == ' ') o--;
            out[o] = 0; return 1;
        }
        l = *e ? e + 1 : e;
    }
    return 0;
}
AS_IN int as__clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* auto tries after pri cool run rest (uint8_t), dx hzlo hzhi (uint16_t): key, offset in struct as_cfg, min, max */
#define AS_NKEYS 21
static const struct { char k[8]; uint8_t off, w; uint16_t lo, hi; } AS_KEYS[AS_NKEYS] = {
    { "auto", 0, 1, 0, 2 }, { "tries", 1, 1, 1, 15 }, { "after", 2, 1, 0, 2 }, { "pri", 3, 1, 0, 2 }, { "cool", 4, 1, 0, 3 },
    { "run", 5, 1, 0, 240 }, { "rest", 6, 1, 1, 60 }, { "dx", 8, 2, 0, 20000 }, { "hzlo", 10, 2, 200, 2800 }, { "hzhi", 12, 2, 200, 2800 },
    { "classic", 16, 1, 0, 1 }, { "queue", 17, 1, 0, 1 }, { "sched", 18, 1, 0, 240 }, { "slen", 19, 1, 1, 240 }, { "band", 20, 1, 0, 1 },
    { "strip", 21, 1, 0, 1 }, { "qline", 22, 1, 0, 1 }, { "stats", 23, 1, 0, 1 }, { "alert", 24, 1, 0, 1 },
    { "cqslot", 25, 1, 0, AS_NSLOT }, { "endslot", 26, 1, 0, AS_NSLOT } };
AS_FN void as_cfg_parse_raw(struct as_cfg *c, const char *t, int keep)   /* keep: no classic override (AUTOSET) */
{
    char v[12];
    as_cfg_default(c);
    for (int i = 0; i < AS_NKEYS; i++) if (as_cfg_get(t, AS_KEYS[i].k, v, sizeof v)) {
        int x = as__clamp(as__atoi(v), AS_KEYS[i].lo, AS_KEYS[i].hi); uint8_t *d = (uint8_t *)c + AS_KEYS[i].off;
        if (AS_KEYS[i].w == 1) *d = (uint8_t)x; else *(uint16_t *)d = (uint16_t)x;
    }
    if (c->hz_hi < c->hz_lo + 100) { if (c->hz_lo > 2700) c->hz_lo = 2700; c->hz_hi = (uint16_t)(c->hz_lo + 100); }
    as_cfg_get(t, "inc", c->inc, sizeof c->inc); as_cfg_get(t, "exc", c->exc, sizeof c->exc); as_cfg_get(t, "watch", c->watch, sizeof c->watch);
    as_cfg_get(t, "cqw", c->cqword, sizeof c->cqword);
    if (c->classic && !keep) {                             /* the apps as they were: manual, 8 tries, nothing extra   */
        c->mode = AS_MANUAL; c->tries = 8; c->run = 0; c->dx_km = 0; c->hz_lo = 200; c->hz_hi = 2800;
        c->queue = c->sched = c->band = c->strip = c->qline = c->stats = c->alert = c->cqs = c->ends = 0; c->inc[0] = c->exc[0] = c->watch[0] = c->cqword[0] = 0;
    }
}
AS_FN void as_cfg_parse(struct as_cfg *c, const char *t) { as_cfg_parse_raw(c, t, 0); }
/* set key=val in the settings text t (max bytes): the key's line is replaced, or a line is added; other lines kept */
AS_FN void as_cfg_put(char *t, int max, const char *key, const char *val)
{
    int kn = as__len(key), n = as__len(t), vn = as__len(val);
    for (int a = 0; a < n; ) {
        int e = a; while (e < n && t[e] != '\n') e++;
        int j = 0; while (j < kn && t[a + j] == key[j]) j++;
        if (j == kn && t[a + j] == '=') {                  /* drop the old line (with its LF)                         */
            int b = e < n ? e + 1 : e;
            for (int i = b; i <= n; i++) t[a + i - b] = t[i];
            n -= b - a; continue;
        }
        a = e + 1;
    }
    if (n && t[n - 1] != '\n' && n < max - 1) { t[n++] = '\n'; t[n] = 0; }
    if (n + kn + vn + 3 >= max) return;
    char *p = as__ps(t + n, key); *p++ = '='; p = as__ps(p, val); *p++ = '\r'; *p++ = '\n'; *p = 0;
}
AS_FN int as_cfg_write(const char *file, const char *t)    /* 0, or <0 (ICAP_E_FULL: card full)                    */
{
    int fd = AS_OPEN(file, 1); if (fd < 0) return fd;
    int n = as__len(t), w = AS_WRITE(fd, t, (uint32_t)n); AS_CLOSE(fd);
    return w == n ? 0 : w < 0 ? w : -3;
}
AS_FN int as_cfg_load(struct as_cfg *c, const char *file, char *buf, int max)   /* buf: scratch, kept (app keys)  */
{
    int fd = AS_OPEN(file, 0), n = 0;
    if (fd >= 0) { n = AS_READ(fd, buf, (uint32_t)max - 1); AS_CLOSE(fd); }
    if (n < 0) n = 0;
    buf[n] = 0;
    as_cfg_parse(c, buf);
    return n;
}

/* ---------------------------------------------------------------- locator distance (own spherical trigonometry) */
AS_IN float as__sin(float x)                              /* radians, |x| <= 2 pi; odd polynomial after reduction    */
{
    const float PI = 3.14159265f;
    while (x > PI) x -= 2.f * PI;
    while (x < -PI) x += 2.f * PI;
    if (x > PI / 2) x = PI - x; else if (x < -PI / 2) x = -PI - x;
    float x2 = x * x;
    return x * (1.f - x2 / 6.f * (1.f - x2 / 20.f * (1.f - x2 / 42.f * (1.f - x2 / 72.f))));
}
AS_IN float as__cos(float x) { return as__sin(x + 1.5707963f); }
AS_IN int as__ll(const char *g, float *lat, float *lon)    /* centre of a 4- or 6-character locator, degrees         */
{
    if (!(g[0] >= 'A' && g[0] <= 'R' && g[1] >= 'A' && g[1] <= 'R' && g[2] >= '0' && g[2] <= '9' && g[3] >= '0' && g[3] <= '9')) return -1;
    float lo = (float)(g[0] - 'A') * 20.f - 180.f + (float)(g[2] - '0') * 2.f, la = (float)(g[1] - 'A') * 10.f - 90.f + (float)(g[3] - '0');
    char a = g[4] | 32, b = g[5] | 32;
    if (a >= 'a' && a <= 'x' && b >= 'a' && b <= 'x') { lo += (float)(a - 'a') * (2.f / 24.f) + 1.f / 24.f; la += (float)(b - 'a') * (1.f / 24.f) + 0.5f / 24.f; }
    else { lo += 1.f; la += 0.5f; }
    *lat = la; *lon = lo; return 0;
}
AS_FN int as_km(const char *g1, const char *g2)            /* great-circle distance, km; -1 = no locator            */
{
    float a1, o1, a2, o2; const float R = 0.0174532925f;
    if (as__ll(g1, &a1, &o1) || as__ll(g2, &a2, &o2)) return -1;
    float sa = as__sin((a2 - a1) * R * 0.5f), so = as__sin((o2 - o1) * R * 0.5f);
    float h = sa * sa + as__cos(a1 * R) * as__cos(a2 * R) * so * so;
    if (h > 1.f) h = 1.f;
    if (h < 0.f) h = 0.f;
    float x = __builtin_sqrtf(h);                          /* asin(x): series below 0.5, A&S 4.4.45 above (5e-5 rad)  */
    float x2 = x * x, as = x < 0.5f ? x * (1.f + x2 * (1.f / 6.f + x2 * (3.f / 40.f + x2 * (15.f / 336.f + x2 * (105.f / 3456.f)))))
                                 : 1.5707963f - __builtin_sqrtf(1.f - x) * (1.5707288f + x * (-0.2121144f + x * (0.0742610f - 0.0187293f * x)));
    return (int)(2.f * 6371.f * as + 0.5f);
}

/* ---------------------------------------------------------------- bands (per-band cooldown / worked status) */
static const uint32_t AS_BANDS[15] = { 1800, 3500, 5250, 7000, 10100, 14000, 18068, 21000, 24890, 28000, 50000, 70000, 144000, 222000, 420000 };
AS_IN uint8_t as_band(uint32_t hz)                         /* 1..15 (160 m .. 70 cm), 0 = other / unknown             */
{
    uint32_t k = hz / 1000u; uint8_t b = 0;
    for (int i = 0; i < 15; i++) if (k >= AS_BANDS[i]) b = (uint8_t)(i + 1);
    if (b && k > (uint32_t)AS_BANDS[b - 1] * 3u / 2u + 600u) b = 0;   /* far above the band's start: not in it     */
    return b;
}
/* ---------------------------------------------------------------- station table (app heap) */
AS_FN struct as_ent *as_find(struct autoseq *A, const char *call, int add)
{
    if (!A->tab || !call[0]) return 0;
    uint32_t h = as__hash(call); int old = -1; uint32_t oldt = 0xffffffffu;
    if (A->c.band) h = (h ^ (uint32_t)A->band * 0x9e3779b1u) & 0xffffff00u;   /* one entry per call and band        */
    for (int i = 0; i < A->ntab; i++) {
        struct as_ent *e = &A->tab[i];
        if ((e->h & 0xffffff00u) == h && (e->h & 0xffu)) return e;
        if (!add) continue;
        if (!(e->h & 0xffu)) { if (oldt) { old = i; oldt = 0; } continue; }
        uint32_t t = (uint32_t)e->day * 1440u + e->min + ((e->h & AS_F_WB) ? 0x40000000u : 0u);   /* keep worked marks longest */
        if (t < oldt) { oldt = t; old = i; }
    }
    if (!add || old < 0) return 0;
    struct as_ent *e = &A->tab[old]; e->h = h; e->day = 0; e->min = 0;
    return e;
}
AS_FN uint32_t as_flags(struct autoseq *A, const char *call) { struct as_ent *e = as_find(A, call, 0); return e ? e->h & 0xffu : 0u; }
AS_IN uint32_t as__cool_min(int c) { return c == AS_COOL_10 ? 10u : c == AS_COOL_30 ? 30u : c == AS_COOL_60 ? 60u : 0u; }
AS_FN int as_cooling(struct autoseq *A, const char *call)   /* 1 = in its cooldown now                              */
{
    struct as_ent *e = as_find(A, call, 0); uint32_t day, sod;
    if (!e || !(e->h & AS_F_CD) || !as_now(&day, &sod)) return 0;
    if (A->c.cool == AS_COOL_DAY) return e->day == (uint16_t)day;
    uint32_t now = (day & 0xffffu) * 1440u + sod / 60u, then = (uint32_t)e->day * 1440u + e->min;
    return now - then < as__cool_min(A->c.cool);
}
AS_FN void as_mark_call(struct autoseq *A, const char *call, uint32_t f)
{
    struct as_ent *e = as_find(A, call, 1); uint32_t day = 0, sod = 0;
    if (!e) return;
    as_now(&day, &sod);
    e->h |= f; e->day = (uint16_t)day; e->min = (uint16_t)(sod / 60u);
}
/* worked-before marks from the QSO log: <CALL:n>, <QSO_DATE:8> of every record (today's = worked today) */
AS_FN void as_scan_log(struct autoseq *A)
{
    int fd = AS_OPEN(AS_LOG, 0); if (fd < 0) return;
    uint32_t today = 0, sod; as_now(&today, &sod);
    char b[160], tag[12], val[14]; int n = 0, st = 0, tl = 0, vl = 0, vn = 0; char call[12] = ""; uint32_t date = 0;
    uint8_t rb = 0, cur = A->band;                         /* the record's band (FREQ, MHz) against ours              */
    for (;;) {
        n = AS_READ(fd, b, sizeof b); if (n <= 0) break;
        for (int i = 0; i < n; i++) {
            char ch = b[i];
            if (st == 0) { if (ch == '<') { st = 1; tl = 0; vl = 0; } }
            else if (st == 1) {                            /* tag name, then ":len" or ">"                           */
                if (ch == ':') st = 2; else if (ch == '>') { tag[tl] = 0; st = 0;
                    if ((tag[0] | 32) == 'e' && (tag[1] | 32) == 'o' && (tag[2] | 32) == 'r') {
                        if (call[0] && (!A->c.band || !rb || rb == cur)) { struct as_ent *e = as_find(A, call, 1); if (e) { e->h |= AS_F_WB; if (date == today) { e->h |= AS_F_WT; e->day = (uint16_t)today; } } }
                        call[0] = 0; date = 0; rb = 0; } }
                else if (tl < 11) tag[tl++] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
            } else if (st == 2) { if (ch >= '0' && ch <= '9') vl = vl * 10 + ch - '0'; else if (ch == '>') { tag[tl] = 0; st = vl ? 3 : 0; vn = 0; } }
            else if (st == 3) {                            /* the value, vl characters                               */
                if (vn < 13) val[vn] = ch;
                vn++;
                if (vn >= vl) { val[vn < 13 ? vn : 13] = 0; st = 0;
                    if (as__eq(tag, "CALL")) as__cpy(call, val, sizeof call);
                    else if (as__eq(tag, "FREQ")) { uint32_t mhz = (uint32_t)as__atoi(val), k = 0; const char *d = val; while (*d && *d != '.') d++;
                        for (int j = 1; j <= 3; j++) k = k * 10u + (d[0] == '.' && d[j] >= '0' && d[j] <= '9' ? (uint32_t)(d[j] - '0') : 0u);
                        rb = as_band(mhz * 1000000u + k * 1000u); }
                    else if (as__eq(tag, "QSO_DATE") && vn == 8) { int y = (val[0] - '0') * 1000 + (val[1] - '0') * 100 + (val[2] - '0') * 10 + val[3] - '0', m = (val[4] - '0') * 10 + val[5] - '0', d = (val[6] - '0') * 10 + val[7] - '0'; date = as__days(y, m, d); } }
            }
        }
    }
    AS_CLOSE(fd);
}

/* ---------------------------------------------------------------- filters */
AS_IN int as__prefix_in(const char *call, const char *list)   /* call starts with one of the space-separated prefixes */
{
    for (const char *p = list; *p; ) {
        while (*p == ' ') p++;
        if (!*p) break;
        int i = 0; while (p[i] && p[i] != ' ' && call[i] == p[i]) i++;
        if (!p[i] || p[i] == ' ') return 1;
        while (*p && *p != ' ') p++;
    }
    return 0;
}
AS_IN int as__word_in(const char *w, const char *list)   /* w is one of the space-separated words (exactly)     */
{
    for (const char *p = list; *p; ) {
        while (*p == ' ') p++;
        if (!*p) break;
        int i = 0; while (p[i] && p[i] != ' ' && w[i] == (p[i] >= 'a' && p[i] <= 'z' ? p[i] - 32 : p[i])) i++;   /* list: any case */
        if ((!p[i] || p[i] == ' ') && !w[i]) return 1;
        while (*p && *p != ' ') p++;
    }
    return 0;
}
AS_IN int as_watched(const struct autoseq *A, const char *call) { return A->c.watch[0] && as__prefix_in(call, A->c.watch); }
/* may full auto call this station? 0 = yes, else the reason (for the status line) */
AS_FN const char *as_refuse(struct autoseq *A, const char *call)
{
    if (!call[0] || call[0] == '<' || as__eq(call, A->me)) return "not a call";
    if (A->c.inc[0] && !as__prefix_in(call, A->c.inc)) return "prefix not in ONLY list";
    if (A->c.exc[0] && as__prefix_in(call, A->c.exc)) return "prefix in SKIP list";
    if (as_flags(A, call) & AS_F_WT) return "worked today";
    if (as_cooling(A, call)) return "cooldown";
    return 0;
}

/* ---------------------------------------------------------------- messages */
AS_IN char *as__rpt(struct autoseq *A, char *p, int snr)
{
    if (A->style == AS_JT4) { if (snr > -1) snr = -1; if (snr < -30) snr = -30; }
    else if (A->style >= AS_JS8) { if (snr < -30) snr = -30; if (snr > 30) snr = 30; }   /* JS8, Q65: -30..+30      */
    else { if (snr < -24) snr = -24; if (snr > 49) snr = 49; }
    *p++ = snr < 0 ? '-' : '+'; if (snr < 0) snr = -snr;
    return as__p2(p, (uint32_t)snr);
}
AS_IN void as__say(struct autoseq *A, const char *a, const char *b);
AS_FN void as__build(struct autoseq *A)                   /* A->tx for the state                                     */
{
    char *p = A->tx; A->tx[0] = 0;
    if (A->st == AS_S_CQ) {
        p = as__ps(p, "CQ "); if (A->cqm[0]) { p = as__ps(p, A->cqm); *p++ = ' '; } p = as__ps(p, A->me); if (A->g4[0]) { *p++ = ' '; p = as__ps(p, A->g4); }
        if (A->cqm[0] && A->pack_ok && A->pack_ok(A->tx)) { A->cqm[0] = 0; as__say(A, "CQ slot cannot be sent: plain CQ", 0); as__build(A); }
        return;
    }
    if (A->st < AS_S_CALL || A->st > AS_S_END) return;
    if (A->st == AS_S_END && A->final == 2 && A->endt[0] && A->style != AS_JS8) {   /* the closing slot for our 73     */
        if (!A->pack_ok || !A->pack_ok(A->endt)) { as__ps(p, A->endt); return; }
        A->endt[0] = 0; as__say(A, "closing slot cannot be sent: 73", 0);
    }
    p = as__ps(p, A->q.dx); *p++ = ' '; p = as__ps(p, A->me); *p++ = ' '; *p = 0;
    if (A->st == AS_S_CALL) as__ps(p, A->g4);
    else if (A->st == AS_S_RPT) as__rpt(A, p, A->q.sent);
    else if (A->st == AS_S_RRPT) { *p++ = 'R'; as__rpt(A, p, A->q.sent); }
    else as__ps(p, A->final == 2 ? "73" : A->style == AS_JT4 ? "RRR" : "RR73");
}
AS_IN void as__say(struct autoseq *A, const char *a, const char *b) { char *p = as__ps(A->why, a); if (b) as__cpy(p, b, (int)sizeof A->why - (int)(p - A->why)); }
AS_IN int as__auto(const struct autoseq *A) { return A->c.mode != AS_MANUAL && A->auto_on; }

/* the QSO with dx begins (we call it, or it answered / called us) */
AS_FN void as__begin(struct autoseq *A, const char *dx, const char *grid, int snr, int hz, int par)
{
    as__cpy(A->q.dx, dx, sizeof A->q.dx); as__cpy(A->q.grid, grid ? grid : "", sizeof A->q.grid);
    A->q.sent = (int8_t)snr; A->q.has_s = 0; A->q.has_r = 0; A->q.rcvd = 0;
    uint32_t day, sod; A->q.t_on = as_now(&day, &sod) ? sod : 0;
    A->logged = 0; A->final = 0; A->tries = 0; A->prog = 1;
    if (!A->nopar) A->tx_par = (uint8_t)(par ^ 1);
    A->hz = hz;
}
/* a message addressed to us ("ME DX x"), from the station we work or (when allowed) a new one; 1 = taken */
AS_FN int as__to_me(struct autoseq *A, char w[6][14], int n, int snr, int hz, int par)
{
    const char *dx = w[1], *x = n > 2 ? w[2] : "";
    int ours = A->st >= AS_S_CALL && A->st <= AS_S_END && as__eq(dx, A->q.dx);
    if (!ours) {                                           /* a new station calls us                                  */
        int take = A->st == AS_S_CQ || (as__auto(A) && (A->st == AS_S_SEARCH || A->st == AS_S_IDLE));
        if (!take || A->st == AS_S_REST || dx[0] == '<') return 0;
        if (!A->nopar && A->par_fixed < 2 && (par ^ 1) != A->par_fixed) return 0;   /* the app's TX half is fixed    */
        if (as__eq(x, "73") || as__eq(x, "RR73") || as__eq(x, "RRR")) return 0;
        as__begin(A, dx, as__isgrid(x) ? x : 0, snr, hz, par);
    } else { A->prog = 1; A->tries = 0; if (!A->nopar) A->tx_par = (uint8_t)(par ^ 1); }
    if (as__isgrid(x) || !x[0]) {                          /* an answer to our CQ (or a call): our report            */
        if (as__isgrid(x)) as__cpy(A->q.grid, x, sizeof A->q.grid);
        if (A->st == AS_S_RPT || A->st == AS_S_RRPT || A->st == AS_S_END) return 1;   /* repeated call: keep the step  */
        A->q.sent = (int8_t)snr; A->q.has_s = 1; A->st = AS_S_RPT;
    } else if (x[0] == 'R' && as__isrpt(x + 1)) {          /* R + report: both reports -> RR73 (JT4 RRR)              */
        A->q.rcvd = (int8_t)as__atoi(x + 1); A->q.has_r = 1; if (!A->q.has_s) { A->q.sent = (int8_t)snr; A->q.has_s = 1; }
        A->st = AS_S_END; A->final = 1;
    } else if (as__isrpt(x)) {                             /* their report: R + ours                                 */
        A->q.rcvd = (int8_t)as__atoi(x); A->q.has_r = 1;
        if (A->st != AS_S_RRPT) { A->q.sent = (int8_t)snr; } A->q.has_s = 1; A->st = AS_S_RRPT;
    } else if (as__eq(x, "RR73") || as__eq(x, "RRR") || as__eq(x, "RO")) {   /* their roger: our 73 ends it       */
        A->q.has_r = A->q.has_r || A->st >= AS_S_RRPT; A->st = AS_S_END; A->final = 2;
    } else if (as__eq(x, "73")) {                          /* their 73: done (logged when our RR73 went out)          */
        if (A->st == AS_S_END) { A->final = 3; return 1; }
        if (A->st != AS_S_RRPT) return 1;
        A->st = AS_S_END; A->final = 2;                    /* 73 to our R-report: both reports, our 73 ends it        */
    } else return 0;
    as__build(A);
    return 1;
}

/* ---------------------------------------------------------------- the app's events */
AS_FN void as_rx(struct autoseq *A, const char *msg, int snr, int hz, int par)
{
    char w[6][14]; int n = as__words(msg, w);
    if (n < 2 || !A->me[0]) return;
    if (as__eq(w[0], A->me)) { as__to_me(A, w, n, snr, hz, par); return; }
    if (A->st >= AS_S_CALL && A->st <= AS_S_END && (as__eq(w[1], A->q.dx) || (n > 2 && as__eq(w[2], A->q.dx)))) {
        if (!as__eq(w[0], "CQ") && !as__eq(w[0], "QRZ")) A->prog |= 2;   /* our station works someone else            */
    }
    int cq = as__eq(w[0], "CQ") || as__eq(w[0], "QRZ");
    int k = cq ? (n >= 3 && !as__isgrid(w[n - 1]) ? n - 1 : n >= 3 ? n - 2 : 1) : 1;
    if (k >= n || k < 1) return;
    const char *call = w[k], *grid = as__isgrid(w[n - 1]) ? w[n - 1] : "";
    int wl = as_watched(A, call);
    if (wl && A->c.alert) {                                /* watch list: one alert line per call, band and session   */
        struct as_ent *e = as_find(A, call, 1);
        if (e && !(e->h & AS_F_AL)) { e->h |= AS_F_AL; A->n.alerts++; char t[64], *p = as__ps(t, "WATCH: "); as__cpy(p, msg, 50); AS_OUT(t); as__say(A, "WATCH ", call); }
    }
    if (!cq) return;
    /* CQ [modifier] CALL [GRID]: a candidate for full auto */
    if (A->c.cqword[0] && !as__word_in(k == 2 ? w[1] : "CQ", A->c.cqword)) return;   /* CQ-word filter (cqw=; CQ = plain) */
    if (as_refuse(A, call)) return;
    if (!A->nopar && A->par_fixed < 2 && (par ^ 1) != A->par_fixed) return;
    if (A->pack_ok) { char t[40], *p = as__ps(t, call); *p++ = ' '; p = as__ps(p, A->me); *p++ = ' '; as__ps(p, A->g4); if (A->pack_ok(t)) return; }
    int km = grid[0] && A->grid[0] ? as_km(A->grid, grid) : -1;
    struct as_cand *b = &A->best;
    int better = !A->nbest || (A->c.pri == AS_PRI_SNR && snr > b->snr) || (A->c.pri == AS_PRI_DIST && km > (int)b->km);
    if (A->c.pri == AS_PRI_DIST && km < 0 && A->nbest) better = 0;
    if (A->nbest && A->c.alert && wl != A->watched) better = wl;   /* a watched station first                         */
    if (better) A->watched = (uint8_t)(wl && A->c.alert);
    A->nbest++;
    if (!better) return;
    as__cpy(b->call, call, sizeof b->call); as__cpy(b->grid, grid, sizeof b->grid);
    b->snr = (int8_t)(snr < -127 ? -127 : snr > 127 ? 127 : snr); b->km = (uint16_t)(km < 0 ? 0 : km); b->par = (uint8_t)par; b->hz = (uint16_t)hz; b->ok = 1;
}
AS_IN void as__call_pick(struct autoseq *A)
{
    A->n.call++;
    as__begin(A, A->pick.call, A->pick.grid, A->pick.snr, A->pick.hz, A->pick.par);
    A->st = AS_S_CALL; A->q.sent = A->pick.snr; as__build(A); as__say(A, "calling ", A->pick.call);
    A->pick.ok = 0;
}
/* full auto, or after a QSO / a give-up: the next activity */
AS_FN void as__next(struct autoseq *A, int gave_up)
{
    A->st = AS_S_IDLE; A->tx[0] = 0; A->final = 0;
    if (gave_up) A->n.noans++;
    while (A->nq) {                                        /* the QSO queue: the next touched station, in order       */
        A->pick = A->qq[0]; A->nq--; for (int i = 0; i < A->nq; i++) A->qq[i] = A->qq[i + 1];
        if (!A->nopar && A->par_fixed < 2 && (A->pick.par ^ 1) != A->par_fixed) continue;   /* other TX half: skip      */
        as__call_pick(A); return;
    }
    if (!as__auto(A)) { A->cq_on = 0; return; }
    if (gave_up && A->c.after == AS_NR_STOP) { A->auto_on = 0; A->cq_on = 0; as__say(A, "no answer: stopped", 0); return; }
    if (A->c.mode == AS_FULL && !(gave_up && A->c.after == AS_NR_CQ)) { A->st = AS_S_SEARCH; return; }
    if (A->cq_on || A->c.mode == AS_FULL) { A->st = AS_S_CQ; A->cqn = 0; as__build(A); }
}
AS_FN void as_slot_end(struct autoseq *A)
{
    A->pick = A->best; A->best.ok = 0; A->nbest = 0; A->watched = 0; A->band = as_band(AS_FREQ());
    if (A->st == AS_S_END && A->final == 3) { as__next(A, 0); }                 /* their 73 after ours: done          */
    if (A->st >= AS_S_CALL && A->st <= AS_S_RRPT && (A->prog & 2) && !(A->prog & 1) && as__auto(A)) {
        as__say(A, "busy with another station: ", A->q.dx);                     /* our station answered someone else  */
        as_mark_call(A, A->q.dx, AS_F_CD); as__next(A, 1);
    }
    A->prog = 0;
    if (A->st == AS_S_SEARCH) {                            /* full auto: the station of the last slot, else CQ        */
        if (A->pick.ok) as__call_pick(A); else { A->st = AS_S_CQ; A->cqn = 0; as__build(A); as__say(A, "no station: CQ", 0); }
    } else if (A->st == AS_S_CQ && A->c.mode == AS_FULL && as__auto(A) && A->cqn >= A->c.tries && A->pick.ok) as__call_pick(A);
}
/* 1 = transmit A->tx in the coming slot of parity par (A->tx_hz: the audio frequency inside the window) */
AS_FN int as_want_tx(struct autoseq *A, int par)
{
    uint32_t now = as_now(0, 0);
    if (A->st == AS_S_REST) {
        if (now && now >= A->rest_until) { A->n.rest_s += (uint32_t)A->c.rest * 60u; A->st = A->resume; A->run_since = now; if (A->st == AS_S_CQ) { A->cqn = 0; as__build(A); } as__say(A, "rest over", 0); }
        else return 0;
    }
    if (as__auto(A) && A->c.run && now && A->run_since && now - A->run_since >= (uint32_t)A->c.run * 60u &&
        (A->st == AS_S_CQ || A->st == AS_S_SEARCH || A->st == AS_S_IDLE)) {    /* rest: never inside a QSO           */
        A->resume = A->st == AS_S_IDLE ? AS_S_SEARCH : A->st; if (A->c.mode != AS_FULL && A->resume == AS_S_SEARCH) A->resume = AS_S_CQ;
        A->st = AS_S_REST; A->rest_until = now + (uint32_t)A->c.rest * 60u; A->n.rests++; as__say(A, "rest (receive only)", 0);
        return 0;
    }
    if (A->uo == 2) {                                      /* the user's message once, before anything else          */
        if (!A->nopar && par != A->tx_par) return 0;
        as__cpy(A->tx, A->one, sizeof A->tx);
        A->tx_hz = A->tx_hz < A->c.hz_lo ? A->c.hz_lo : A->tx_hz > A->c.hz_hi ? A->c.hz_hi : A->tx_hz;
        return 1;
    }
    if (A->st < AS_S_CQ || A->st > AS_S_END) return 0;
    if (A->st == AS_S_END && A->final == 3) return 0;
    if (A->st >= AS_S_CALL && A->st <= AS_S_RRPT && A->tries >= A->c.tries) {   /* attempt limit: give up            */
        as__say(A, "no answer: ", A->q.dx);
        as_mark_call(A, A->q.dx, AS_F_CD);                 /* cooldown: day / 10 / 30 / 60 min                       */
        as__next(A, 1);
        if (A->st != AS_S_CQ) return 0;
    }
    if (A->st == AS_S_END && A->tries >= 1) { as__next(A, 0); if (A->st != AS_S_CQ) return 0; }   /* RR73 sent once: done */
    if (A->st == AS_S_CQ && A->c.mode == AS_MANUAL && A->cqn >= 20) { A->st = AS_S_IDLE; A->cq_on = 0; as__say(A, "20 CQ without answer: stopped", 0); return 0; }
    if (A->st == AS_S_CQ && A->c.sched && A->auto_on && now) {   /* scheduled CQ: only inside its windows             */
        uint32_t per = (uint32_t)A->c.sched * 60u, in = (now - A->sched_t0) % per;
        if (in >= (uint32_t)A->c.slen * 60u) { uint32_t w = per - in; char t[24], *p = as__ps(t, "CQ window in "); p = as__pu(p, w / 60u); *p++ = ':'; as__p2(p, w % 60u); as__say(A, t, 0); A->cqw = 1; return 0; }
    }
    A->cqw = 0;
    if (!A->nopar && par != A->tx_par) return 0;
    if (!A->tx[0]) as__build(A);
    int hz = A->st == AS_S_CQ ? A->tx_hz : (A->c.mode == AS_MANUAL ? A->tx_hz : A->hz ? A->hz : A->tx_hz);
    A->tx_hz = hz < A->c.hz_lo ? A->c.hz_lo : hz > A->c.hz_hi ? A->c.hz_hi : hz;
    return A->tx[0] != 0;
}
AS_FN int as_log(struct autoseq *A);
AS_FN void as_sent(struct autoseq *A, int ok)
{
    A->refused = (uint8_t)!ok;
    if (!ok) return;                                       /* stopped / refused: nothing counted, nothing logged       */
    A->n.tx++;
    if (A->uo == 2) { A->uo = 0; as__say(A, "sent once: ", A->one); A->one[0] = 0; as__build(A); return; }   /* then on */
    if (A->st == AS_S_CQ) { A->cqn++; return; }
    A->tries++;
    if (A->st != AS_S_END) return;
    if (A->q.has_r && !A->logged && as_log(A) == 0)        /* our RR73 / 73 went out in full: the QSO is complete     */
        as_mark_call(A, A->q.dx, AS_F_WT | AS_F_WB);
    if (A->final == 2) as__next(A, 0);                     /* our 73: done; after RR73 one slot for a repeated R-rpt  */
}
AS_FN void as_start(struct autoseq *A)                     /* CQ / START                                              */
{
    uint32_t now = as_now(0, 0);
    A->auto_on = 1; A->cq_on = 1; A->run_since = now; A->sched_t0 = now; A->cqn = 0; A->why[0] = 0;
    if (A->c.mode == AS_FULL) { A->st = AS_S_SEARCH; as__say(A, "searching (one slot)", 0); }
    else { A->st = AS_S_CQ; as__build(A); }
    if (A->nopar) A->tx_par = 0;
    if (A->uo == 1) {                                      /* the message from AUTOSEND.TXT goes out first, once      */
        if (A->pack_ok && A->pack_ok(A->one)) { A->uo = 0; as__say(A, "slot cannot be sent: ", A->one); }
        else { A->uo = 2; as__say(A, "next TX once: ", A->one); }
    }
}
AS_FN void as_halt(struct autoseq *A) { A->st = AS_S_IDLE; A->tx[0] = 0; A->auto_on = 0; A->cq_on = 0; A->final = 0; A->nq = 0; if (A->uo == 2) A->uo = 0; as__say(A, "halted", 0); }
/* the operator picked a decode: answer a CQ / call the sender / reply to a message to us (manual start) */
AS_FN int as_touch(struct autoseq *A, const char *msg, int snr, int hz, int par)
{
    char w[6][14]; int n = as__words(msg, w);
    if (n < 2 || !A->me[0] || !A->grid[0]) return -1;
    if (as__eq(w[0], A->me)) { int st = A->st; if (st < AS_S_CALL) A->st = AS_S_CQ; if (as__to_me(A, w, n, snr, hz, par)) { A->auto_on = A->auto_on || A->c.mode != AS_MANUAL; return 0; } A->st = (uint8_t)st; return -1; }
    const char *call, *grid = "";
    if (as__eq(w[0], "CQ") || as__eq(w[0], "QRZ")) { int k = n >= 3 && !as__isgrid(w[n - 1]) ? n - 1 : n >= 3 ? n - 2 : 1; call = w[k]; if (as__isgrid(w[n - 1])) grid = w[n - 1]; }
    else { call = w[1]; if (n > 2 && as__isgrid(w[2])) grid = w[2]; }
    if (call[0] == '<' || as__eq(call, A->me)) return -1;
    struct as_cand c; as__cpy(c.call, call, sizeof c.call); as__cpy(c.grid, grid, sizeof c.grid);
    c.snr = (int8_t)snr; c.par = (uint8_t)par; c.hz = (uint16_t)hz; c.ok = 1; c.km = 0;
    if (A->c.queue && A->st >= AS_S_CALL && A->st <= AS_S_END && !as__eq(call, A->q.dx)) {   /* busy: queue it     */
        for (int i = 0; i < A->nq; i++) if (as__eq(A->qq[i].call, call)) return 0;
        if (A->nq >= AS_NQ) { as__say(A, "queue full: ", call); return -1; }
        A->qq[A->nq++] = c; char t[24], *p = as__ps(t, "queued "); p = as__pu(p, A->nq); *p++ = ':'; *p++ = ' '; *p = 0; as__say(A, t, call);
        return 0;
    }
    A->pick = c;
    as__call_pick(A);
    if (A->pack_ok && A->pack_ok(A->tx)) { A->st = AS_S_IDLE; A->tx[0] = 0; as__say(A, "cannot send to ", call); return -1; }
    if (A->c.mode != AS_MANUAL) { A->auto_on = 1; if (!A->run_since) A->run_since = as_now(0, 0); }
    return 0;
}
/* markers for a decode line: " DX 9120km" (>= dx_km), " wkd" (in the log / this session) */
AS_FN void as_mark(struct autoseq *A, const char *msg, char *out, int max)
{
    char w[6][14]; int n = as__words(msg, w); out[0] = 0;
    if (n < 2) return;
    const char *call = w[1], *grid = n > 2 && as__isgrid(w[n - 1]) ? w[n - 1] : "";
    if (as__eq(w[0], "CQ") || as__eq(w[0], "QRZ")) { int k = n >= 3 && !as__isgrid(w[n - 1]) ? n - 1 : n >= 3 ? n - 2 : 1; call = w[k]; }
    char t[24], *p = t; *p = 0;
    int km = grid[0] && A->grid[0] ? as_km(A->grid, grid) : -1;
    if (A->c.dx_km && km >= (int)A->c.dx_km) { p = as__ps(p, " DX "); p = as__pu(p, (uint32_t)km); p = as__ps(p, "km"); }
    if (as_flags(A, call) & AS_F_WB) p = as__ps(p, " wkd");
    as__cpy(out, t, max);
}

/* ---------------------------------------------------------------- ADIF (B-ICAT file service: card-full guard) */
AS_FN char *as__adif(char *p, const char *tag, const char *val)   /* "<TAG:n>val " (nothing for an empty value) */
{
    int n = as__len(val); if (!n) return p;
    *p++ = '<'; p = as__ps(p, tag); *p++ = ':'; p = as__pu(p, (uint32_t)n); *p++ = '>'; p = as__ps(p, val); *p++ = ' '; *p = 0;
    return p;
}
AS_FN char *as__hms(char *p, uint32_t h, uint32_t m, uint32_t s_) { p = as__p2(p, h); p = as__p2(p, m); return as__p2(p, s_); }
AS_FN int as_log(struct autoseq *A)
{
    if (A->logged || !A->q.dx[0]) return 0;
    struct icap_time t; char r[300], v[24], *p = r;
    if (AS_CLOCK(&t)) { as__say(A, "log: no clock", 0); return -1; }
    p = as__adif(p, "CALL", A->q.dx); p = as__adif(p, "GRIDSQUARE", A->q.grid); p = as__adif(p, "MODE", A->mode); p = as__adif(p, "SUBMODE", A->sub);
    *as__rpt(A, v, A->q.sent) = 0; p = as__adif(p, "RST_SENT", v);
    if (A->q.has_r) { *as__rpt(A, v, A->q.rcvd) = 0; p = as__adif(p, "RST_RCVD", v); }
    as__hms(as__pu(v, t.year), t.mon, t.day, 99); v[8] = 0; p = as__adif(p, "QSO_DATE", v);
    as__hms(v, A->q.t_on / 3600u, A->q.t_on / 60u % 60u, A->q.t_on % 60u); p = as__adif(p, "TIME_ON", v);
    as__hms(v, t.hour, t.min, t.sec); p = as__adif(p, "TIME_OFF", v);
    uint32_t hz = AS_FREQ();
    if (hz) { char *q = as__pu(v, hz / 1000000u); *q++ = '.'; uint32_t f = hz % 1000000u; for (uint32_t d = 100000u; d; d /= 10u) *q++ = (char)('0' + f / d % 10u); *q = 0; p = as__adif(p, "FREQ", v); }
    p = as__adif(p, "STATION_CALLSIGN", A->me); p = as__adif(p, "MY_GRIDSQUARE", A->grid);
    p = as__ps(p, "<EOR>\r\n");
    int fresh = 1, fd = AS_OPEN(AS_LOG, 0);
    if (fd >= 0) { char c; fresh = AS_READ(fd, &c, 1) <= 0; AS_CLOSE(fd); }
    fd = AS_OPEN(AS_LOG, 1 | AS_O_APPEND);
    int err = fd < 0 ? fd : 0;
    if (!err && fresh) { static const char hdr[] = "B-ICAT QSO log\r\n<ADIF_VER:5>3.1.4 <PROGRAMID:6>B-ICAT <EOH>\r\n";
        int w = AS_WRITE(fd, hdr, sizeof hdr - 1); if (w != (int)sizeof hdr - 1) err = w < 0 ? w : -3; }
    if (!err) { int w = AS_WRITE(fd, r, (uint32_t)(p - r)); if (w != (int)(p - r)) err = w < 0 ? w : -3; }
    if (fd >= 0) AS_CLOSE(fd);
    if (err) { as__say(A, err == -13 ? "log: SD card full, QSO not logged" : "log: SD card error", 0); return err; }
    A->logged = 1; A->n.qso++; as__say(A, "QSO logged: ", A->q.dx);
    if (A->c.qline) {                                      /* one readable line per QSO in B-ICAT's daily log         */
        char l[80], *q = as__ps(l, "QSO "); q = as__ps(q, A->q.dx); *q++ = ' '; q = as__ps(q, A->q.grid[0] ? A->q.grid : "-");
        q = as__ps(q, " sent "); q = as__rpt(A, q, A->q.sent); q = as__ps(q, " rcvd "); q = as__rpt(A, q, A->q.rcvd);
        *q++ = ' '; q = as__ps(q, A->sub[0] ? A->sub : A->mode);
        int km = A->q.grid[0] ? as_km(A->grid, A->q.grid) : -1; if (km >= 0) { *q++ = ' '; q = as__pu(q, (uint32_t)km); q = as__ps(q, "km"); }
        if (hz) { *q++ = ' '; q = as__pu(q, hz / 1000u); q = as__ps(q, " kHz"); }
        *q = 0; AS_OUT(l);
    }
    return 0;
}

/* ---------------------------------------------------------------- why B-ICAT refused a transmission */
/* B-ICAT's gate codes (bicat/runtime/tx.c rt_tx_gate / rt_tx_begin, "@TX err=") */
AS_FN const char *as_why(int g)
{
    switch (g) {
    case 0:  return "ready";
    case 1:  return "TX refused: firmware TX check failed";
    case 2:  return "TX refused: not armed (BICAT.CFG tx=1)";
    case 3:  return "TX refused: radio not in USB-D / FM-D";
    case 4:  return "TX refused: DATA MOD is not WLAN";
    case 5:  return "TX refused: radio says no (inhibit/band)";
    case 9:  return "TX refused: external keying, not keyed";
    case 13: return "TX refused: PTT / CI-V / USB SEND busy";
    case 20: return "TX refused: STOP pressed (arm CQ again)";
    case 21: return "TX refused: no grant (arm CQ for AUTO)";
    default: return "TX refused by B-ICAT";
    }
}
/* the reason of the last refusal: @TX err= (own TX apps) or, for decoder-panel apps, @TX gate= (ICAP numbers) with the
 * radio's mode to tell USB-D from DATA MOD apart */
AS_FN int as_gate(int decoder_app)
{
    char b[96]; int fd = AS_OPEN("@TX", 0), n = 0;
    if (fd < 0) return -1;
    n = AS_READ(fd, b, sizeof b - 1); AS_CLOSE(fd); if (n < 0) n = 0; b[n] = 0;
    int err = -1, gate = 0, owner = 0;
    for (const char *p = b; *p; p++) {
        if (p[0] != ' ') continue;
        if (p[1] == 'e' && p[2] == 'r' && p[3] == 'r' && p[4] == '=') err = as__atoi(p + 5);
        if (p[1] == 'g' && p[2] == 'a' && p[3] == 't' && p[4] == 'e' && p[5] == '=') gate = as__atoi(p + 6);
        if (p[1] == 'o' && p[2] == 'w' && p[3] == 'n' && p[4] == 'e' && p[5] == 'r' && p[6] == '=') owner = as__atoi(p + 7);
    }
    if (!decoder_app) return err;
    if (gate == 3) return 2;                               /* digi.c gate_icap: 3 not armed, 7 mode / DATA MOD, 8 Icom */
    if (gate == 7) { struct icap_radio r; return icap_radio_state(&r) == 0 && r.mode != 0x11u && r.mode != 0x51u ? 3 : 4; }
    if (gate == 8) return 5;
    return owner ? 20 : 21;
}
/* one status line: "FULL  CQ 3  N0CALL de ..." */
AS_FN void as_status(struct autoseq *A, char *out, int max)
{
    static const char *const M[3] = { "MAN", "SEMI", "FULL" };
    static const char *const S[8] = { "idle", "search", "CQ", "call", "rpt", "R-rpt", "end", "REST" };
    char t[80], *p = as__ps(t, M[A->c.mode % 3]); *p++ = ' '; p = as__ps(p, S[A->st & 7]);
    if (A->st >= AS_S_CALL && A->st <= AS_S_END) { *p++ = ' '; p = as__ps(p, A->q.dx); *p++ = ' '; p = as__pu(p, A->tries); *p++ = '/'; p = as__pu(p, A->c.tries); }
    if (A->st == AS_S_REST) { uint32_t now = as_now(0, 0), r = now && A->rest_until > now ? A->rest_until - now : 0; *p++ = ' '; p = as__pu(p, r / 60u); *p++ = ':'; p = as__p2(p, r % 60u); }
    if (A->why[0]) { p = as__ps(p, "  "); as__cpy(p, A->why, (int)sizeof t - (int)(p - t)); }
    as__cpy(out, t, max);
}

/* will the coming slot of parity par carry a transmission (no side effects; for the strip and the apps' screens) */
AS_IN int as_will_tx(const struct autoseq *A, int par)
{
    if (A->uo == 2) return A->nopar || par == A->tx_par;
    return A->st >= AS_S_CQ && A->st <= AS_S_END && A->tx[0] && (A->nopar || par == A->tx_par) && !(A->st == AS_S_END && A->final == 3)
           && !(A->st == AS_S_CQ && A->cqw);              /* outside the CQ window: "RX CQ  CQ window in 0:39"       */
}
/* the TX state strip: "TX in 4.2 s  call K1ABC 2/5" / "RX  next TX odd" / "REST 3:10 receive only" + refusal
 * ms_next: ms to the next slot start, par_next: its parity */
AS_FN void as_strip(struct autoseq *A, uint32_t ms_next, int par_next, char *out, int max)
{
    static const char *const S[8] = { "idle", "search", "CQ", "call", "report", "R-report", "end", "rest" };
    char t[96], *p = t; uint32_t now = as_now(0, 0);
    if (A->st == AS_S_REST) { uint32_t r = now && A->rest_until > now ? A->rest_until - now : 0; p = as__ps(p, "REST "); p = as__pu(p, r / 60u); *p++ = ':'; p = as__p2(p, r % 60u); p = as__ps(p, " receive only"); }
    else if (as_will_tx(A, par_next) || as_will_tx(A, par_next ^ 1)) {
        int nx = as_will_tx(A, par_next); uint32_t ms = ms_next + (nx ? 0u : 99999u);
        p = as__ps(p, "TX "); if (ms < 99999u) { p = as__ps(p, "in "); p = as__pu(p, ms / 1000u); *p++ = '.'; *p++ = (char)('0' + ms / 100u % 10u); p = as__ps(p, " s"); }
        else p = as__ps(p, A->tx_par ? "odd" : "even");
        *p++ = ' '; p = as__ps(p, A->uo == 2 ? "once" : S[A->st & 7]);
        if (A->st >= AS_S_CALL && A->uo != 2) { *p++ = ' '; p = as__ps(p, A->q.dx); *p++ = ' '; p = as__pu(p, (uint32_t)A->tries + 1u); *p++ = '/'; p = as__pu(p, A->c.tries); }
        if (A->nq) { p = as__ps(p, " +"); p = as__pu(p, A->nq); p = as__ps(p, " queued"); }
    } else { p = as__ps(p, "RX "); p = as__ps(p, S[A->st & 7]); }
    if (A->why[0]) { p = as__ps(p, "  "); as__cpy(p, A->why, (int)sizeof t - (int)(p - t)); }
    as__cpy(out, t, max);
}
AS_FN void as_stats(const struct autoseq *A, char *out, int max)   /* "QSO 3 call 5 noans 2 TX 21 rest 1 5:00" */
{
    char t[72], *p = as__ps(t, "QSO "); p = as__pu(p, A->n.qso); p = as__ps(p, " called "); p = as__pu(p, A->n.call);
    p = as__ps(p, " no-ans "); p = as__pu(p, A->n.noans); p = as__ps(p, " TX "); p = as__pu(p, A->n.tx);
    p = as__ps(p, " rest "); p = as__pu(p, A->n.rests); *p++ = ' '; p = as__pu(p, A->n.rest_s / 60u); *p++ = 'm';
    if (A->n.alerts) { p = as__ps(p, " watch "); p = as__pu(p, A->n.alerts); }
    *p = 0; as__cpy(out, t, max);
}
/* the user slots of the settings text: the CQ word (cqslot=), the closing text (endslot=); the message to send once from
 * AUTOSEND.TXT when it is for this app ("FT8 TNX 73 GL"): taken only if the file could be emptied (never sent twice) */
AS_FN void as__slots(struct autoseq *A, const char *t)
{
    char k[6] = { 's', 'l', 'o', 't', '0', 0 }, v[40]; int fd;
    if (A->c.cqs) { k[4] = (char)('0' + A->c.cqs); if (as_cfg_get(t, k, v, sizeof v) && v[0] == 'C' && v[1] == 'Q' && v[2] == ' ') { const char *s = v + 3; while (*s == ' ') s++; as__cpy(A->cqm, s, sizeof A->cqm); } }
    if (A->c.ends) { k[4] = (char)('0' + A->c.ends); if (as_cfg_get(t, k, v, sizeof v)) as__cpy(A->endt, v, sizeof A->endt); }
    const char *tag = A->sub[0] ? A->sub : A->mode;
    if (A->c.classic || !tag[0] || (fd = AS_OPEN(AS_SEND, 0)) < 0) return;
    int n = AS_READ(fd, v, sizeof v - 1); AS_CLOSE(fd);
    if (n < 5) return;
    v[n] = 0;
    if (v[0] != tag[0] || v[1] != tag[1] || v[2] != tag[2] || v[3] != ' ') return;
    if ((fd = AS_OPEN(AS_SEND, 1)) < 0) return;
    AS_CLOSE(fd);
    int i = 0; while (v[4 + i] && v[4 + i] != '\r' && v[4 + i] != '\n' && i < (int)sizeof A->one - 1) { A->one[i] = v[4 + i]; i++; }
    A->one[i] = 0; A->uo = A->one[0] ? 1 : 0;
}
/* the band now (call at the start and on every slot end: per-band cooldown / worked status) */
AS_IN void as_set_band(struct autoseq *A, uint32_t hz) { A->band = as_band(hz); }
/* once at the start: settings from cfg (the file's text), our call and locator, the station table in the heap */
AS_FN void as_init(struct autoseq *A, const char *cfgtext, const char *me, const char *grid, const char *mode,
                   const char *sub, int style, void *mem, uint32_t bytes)
{
    for (unsigned i = 0; i < sizeof *A; i++) ((char *)A)[i] = 0;
    as_cfg_parse(&A->c, cfgtext ? cfgtext : "");
    as__cpy(A->me, me, sizeof A->me); as__cpy(A->grid, grid, sizeof A->grid); as__cpy(A->g4, grid, sizeof A->g4);
    as__cpy(A->mode, mode, sizeof A->mode); as__cpy(A->sub, sub ? sub : "", sizeof A->sub);
    A->style = (uint8_t)style; A->par_fixed = 2; A->tx_hz = 1500;
    A->tab = (struct as_ent *)mem; A->ntab = mem ? (int)(bytes / sizeof(struct as_ent)) : 0; A->band = as_band(AS_FREQ());
    for (int i = 0; i < A->ntab; i++) { A->tab[i].h = 0; A->tab[i].day = A->tab[i].min = 0; }
    as_scan_log(A);
    as__slots(A, cfgtext ? cfgtext : "");
}
#endif /* AUTOSEQ_H */
