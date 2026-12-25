/* dtmf.h - DTMF detector and the *PIN CODE # command rules of DTMF.APP (docs/superpowers/specs/2026-12-24-eight-
 * features-design.md, feature 6). Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: G. Goertzel, "An algorithm for the evaluation of finite trigonometric series", Amer. Math. Monthly
 * 65 (1958); ITU-T Q.23 (the eight frequencies, +-1.8 % tolerance) and Q.24 (signal timing, twist). The limits below
 * were measured with the host prototype research/feat8/dtmf_goertzel.c (2026-12-24) and apps/dtmf/test/t_dtmf.c.
 *
 * Detector: 8 kHz 16-bit audio, windows of DT_N = 205 samples (25.6 ms) every 102 samples (half overlap). One
 * Goertzel per tone (8), two more per column tone at -+0.75 % (8), plus the column tones' 2nd harmonics (4: the speech /
 * music check). The rows' 2nd harmonics
 * are NOT tested: 2 x 697..941 Hz = 1394..1882 Hz sits next to the column tones and leaks into them (valid keys 2 and
 * 6 failed). A window is a key when
 *   - the strongest row and the strongest column hold at least about -51 dBFS each (absolute level);
 *   - twist (column / row) is within 8 dB both ways: Q.24 allows less, but a +1.5 % tone loses up to 5 dB in its
 *     39 Hz Goertzel bin, and an FM receiver's de-emphasis tilts a flat sender's tones by up to 7.4 dB;
 *   - every other row (column) is 8 dB below the strongest one;
 *   - the column's 2nd harmonic is 10 dB below the column tone;
 *   - the two tones hold at least 25 % of the window's energy as their Goertzel bins see it (a legal tone at
 *     +-1.5 % in 6 dB SNR: 33 % or more; a 740 + 370 Hz chord with harmonics, 770 / 1477 Hz bins: 17-19 %).
 * A key is accepted after 4 equal windows in a row (a tone of about 36 ms or longer; Q.24: accept >= 40 ms, reject
 * < 23 ms) and released after 2 windows without it. Cost: 20 Goertzels x 205 samples per window, about 0.64 M
 * multiply-adds per second (well under 1 % of the Cortex-A9).
 *
 * Rules (dt_key, one call per detected key, now = icap_ticks() ms; dt_timeout once per loop):
 *   *      starts an entry (again: starts over)
 *   0-9    digits: the first 4 are the PIN, the rest (1-6) the CODE
 *   #      ends it: DT_CMD (code in code[]) or a refusal
 *   A-D    ends it as DT_E_FORMAT
 *   more than gap_s seconds between keys: the entry is dropped (DT_E_GAP)
 *   tries wrong PINs in a row: locked for lockmin minutes (DT_E_LOCKED once, then DT_E_LOCKOUT); keys still decode
 *   the same CODE again within again_s seconds: DT_E_REPEAT (an accidental double send)
 * The PIN is compared in constant time (secret.h) and never stored here beyond the entry buffer, which dt_key wipes
 * when the entry ends. dt_show gives the entry with the PIN digits as '*'.
 * Settings (DTMF.CFG, tools/cfgschema.py): the DT_CK table - key, default, min, max - and the DT_CS text keys (v1.1:
 * the MQTT broker host:port and user name); the first line of a key counts. */
#ifndef DTMF_H
#define DTMF_H
#include <stdint.h>
#include "secret.h"
#include "httpmsg.h"
#include "mqtt311.h"

#if defined(__arm__)
#define DT_FN static __attribute__((target("thumb"), noinline, unused))   /* cold code: Thumb-2 (smaller)               */
#else
#define DT_FN static __attribute__((unused))
#endif

#define DT_N   205                     /* window: 25.6 ms at 8 kHz, 39 Hz bins                                       */
#define DT_HOP 102                     /* half overlap                                                               */
static const char DT_KEYS[16] = { '1', '2', '3', 'A', '4', '5', '6', 'B', '7', '8', '9', 'C', '*', '0', '#', 'D' };
/* 2 cos(2 pi f / 8000): rows 697 770 852 941, columns 1209 1336 1477 1633, the columns' 2nd harmonics, then the
 * columns at -0.75 % and +0.75 % (a column's power is the largest of its three bins: 1.5 % of 1633 Hz is 24 Hz, more
 * than half the 39 Hz bin, and lost up to 6 dB in the centre bin alone) */
static const float DT_CO[20] = { 1.7077378f, 1.6452810f, 1.5686870f, 1.4782046f, 1.1641040f, 0.9963702f, 0.7986184f,
                                 0.5685327f, -0.6448618f, -1.0072464f, -1.3622087f, -1.6767706f,
                                 1.1756563f, 1.0099864f, 0.8145410f, 0.5869508f, 1.1524927f, 0.9826923f, 0.7826353f, 0.5500620f };

/* one window (DT_N samples, full scale 1.0) -> the key, or 0 */
static __attribute__((unused)) char dt_block(const float *x)
{
    float p[20], e = 0;
    for (int k = 0; k < 20; k++) {
        float s1 = 0, s2 = 0, c = DT_CO[k];
        for (int n = 0; n < DT_N; n++) { float s = x[n] + c * s1 - s2; s2 = s1; s1 = s; }
        p[k] = s1 * s1 + s2 * s2 - c * s1 * s2;
    }
    for (int n = 0; n < DT_N; n++) e += x[n] * x[n];
    float pc0[4]; for (int i = 0; i < 4; i++) pc0[i] = p[i + 4];          /* the centre bins: the energy-share test */
    for (int i = 4; i < 8; i++) { if (p[i + 8] > p[i]) p[i] = p[i + 8]; if (p[i + 12] > p[i]) p[i] = p[i + 12]; }
    int r = 0, c = 4;
    for (int i = 1; i < 4; i++) if (p[i] > p[r]) r = i;
    for (int i = 5; i < 8; i++) if (p[i] > p[c]) c = i;
    float pr = p[r], pc = p[c];
    if (pr < 1e-6f * DT_N * DT_N || pc < 1e-6f * DT_N * DT_N) return 0;     /* each tone about -51 dBFS or more      */
    if (pc > pr * 6.3f || pr > pc * 6.3f) return 0;                         /* twist 8 dB either way                 */
    for (int i = 0; i < 4; i++) if (i != r && p[i] * 6.3f > pr) return 0;   /* other rows 8 dB below                 */
    for (int i = 4; i < 8; i++) if (i != c && p[i] * 6.3f > pc) return 0;   /* other columns 8 dB below              */
    if (p[c + 4] * 10.f > pc) return 0;                                     /* column 2nd harmonic 10 dB below       */
    if ((pr + pc0[c - 4]) / (DT_N * 0.5f) < 0.25f * e) return 0;                    /* tones >= 25 % of the window's energy  */
    return DT_KEYS[r * 4 + (c - 4)];
}

struct dt_det { float x[DT_N]; int fill; char last, cur; uint8_t same, gap; uint32_t windows; };
static __attribute__((unused)) void dt_init(struct dt_det *d)
{
    for (int i = 0; i < DT_N; i++) d->x[i] = 0;
    d->fill = 0; d->last = d->cur = 0; d->same = 0; d->gap = 2; d->windows = 0;
}
/* one window's key -> a newly accepted key or 0 */
static __attribute__((unused)) char dt__step(struct dt_det *d, char k)
{
    char out = 0;
    if (k && k == d->last) { if (d->same < 255 && ++d->same == 4 && k != d->cur) { d->cur = k; out = k; } }
    else d->same = k ? 1 : 0;
    if (!k) { if (d->gap < 255 && ++d->gap >= 2) d->cur = 0; } else d->gap = 0;
    d->last = k; return out;
}
/* feed n samples; accepted keys go to out (at most max); returns how many */
static __attribute__((unused)) int dt_feed(struct dt_det *d, const int16_t *s, int n, char *out, int max)
{
    int got = 0;
    for (int i = 0; i < n; i++) {
        d->x[d->fill++] = (float)s[i] * (1.f / 32768.f);
        if (d->fill < DT_N) continue;
        char k = dt__step(d, dt_block(d->x)); d->windows++;
        if (k && got < max) out[got++] = k;
        for (int j = 0; j < DT_N - DT_HOP; j++) d->x[j] = d->x[j + DT_HOP];
        d->fill = DT_N - DT_HOP;
    }
    return got;
}

/* ---------------------------------------------------------------- the command rules */
enum { DT_NONE = 0, DT_START, DT_DIGIT, DT_CMD, DT_E_FORMAT, DT_E_PIN, DT_E_LOCKED, DT_E_LOCKOUT, DT_E_REPEAT, DT_E_GAP,
       DT_E_NOPIN };
struct dt_cfg { uint8_t tries, lockmin, gap_s, again_s, tmo_s, ka_s; };
/* DTMF.CFG keys: name, default, min, max (tools/cfgschema.py DTMF.CFG; tests/cfgschema/test_schema.py reads this) */
struct dt_ck { const char *key; uint8_t def, min, max; };
#define DT_NCK 6
static const struct dt_ck DT_CK[DT_NCK] = {
    { "tries", 3, 1, 9 },              /* wrong PINs in a row before the lock                                        */
    { "lockmin", 10, 1, 60 },          /* lock, minutes                                                              */
    { "gap", 3, 1, 9 },                /* seconds at most between two keys of an entry                               */
    { "again", 5, 0, 60 },             /* the same code again within this many seconds is refused (0 = never)        */
    { "tmo", 5, 1, 30 },               /* HTTP timeout, seconds                                                      */
    { "mqttka", 60, 10, 255 },         /* v1.1: MQTT keep alive in CONNECT, seconds                                   */
};
/* DTMF.CFG text keys (v1.1): name, the most characters kept (a longer value is dropped, not cut) */
struct dt_cs { const char *key; uint8_t max; };
#define DT_NCS 2
static const struct dt_cs DT_CS[DT_NCS] = {
    { "mqtt", 39 },                    /* the broker, host:port (port 1883 when left out); empty = no MQTT            */
    { "mqttuser", 23 },                /* MQTT user name; the password is line 2 of DTMF.KEY                          */
};
struct dt_rules {
    struct dt_cfg c;
    char mq_host[40], mq_user[24];     /* DT_CS values                                                                */
    char buf[16]; uint8_t n, on, fails, locked, has_last;
    uint32_t t_last, lock_until, t_code;
    char last_code[8];
};
/* the value of key k in a settings text (first line that has it), or -1 */
DT_FN int dt_cfg_val(const char *b, const char *k)
{
    for (const char *l = b; l && *l; ) {
        int i = 0; while (k[i] && l[i] == k[i]) i++;
        if (!k[i] && l[i] == '=') {
            int v = 0, d = 0; const char *p = l + i + 1;
            while (*p >= '0' && *p <= '9' && d < 3) { v = v * 10 + (*p - '0'); p++; d++; }
            return d && (*p == 0 || *p == '\r' || *p == '\n' || *p == ' ') ? v : -1;
        }
        while (*l && *l != '\n') l++;
        if (*l) l++;
    }
    return -1;
}
/* the text value of key k (first line that has it, trailing blanks dropped) into out; 1, or 0 (missing or too long) */
DT_FN int dt_cfg_str(const char *b, const char *k, char *out, int max)
{
    out[0] = 0;
    for (const char *l = b; l && *l; ) {
        int i = 0; while (k[i] && l[i] == k[i]) i++;
        if (!k[i] && l[i] == '=') {
            const char *p = l + i + 1; int n = 0; while (p[n] && p[n] != '\r' && p[n] != '\n') n++;
            while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
            if (n > max - 1) return 0;
            for (int j = 0; j < n; j++) out[j] = p[j];
            out[n] = 0; return n > 0;
        }
        while (*l && *l != '\n') l++;
        if (*l) l++;
    }
    return 0;
}
DT_FN void dt_rules_init(struct dt_rules *r, const char *cfg)
{
    uint8_t *f[DT_NCK] = { &r->c.tries, &r->c.lockmin, &r->c.gap_s, &r->c.again_s, &r->c.tmo_s, &r->c.ka_s };
    for (int i = 0; i < DT_NCK; i++) {
        int v = cfg ? dt_cfg_val(cfg, DT_CK[i].key) : -1;
        *f[i] = v >= DT_CK[i].min && v <= DT_CK[i].max ? (uint8_t)v : DT_CK[i].def;
    }
    char *t[DT_NCS] = { r->mq_host, r->mq_user };
    for (int i = 0; i < DT_NCS; i++) if (!cfg || !dt_cfg_str(cfg, DT_CS[i].key, t[i], DT_CS[i].max + 1)) t[i][0] = 0;
    sc_wipe(r->buf, sizeof r->buf); r->n = r->on = r->fails = r->locked = r->has_last = 0;
    r->t_last = r->lock_until = r->t_code = 0; r->last_code[0] = 0;
}
/* seconds the lock still holds (0 = not locked) */
DT_FN int dt_locked_s(struct dt_rules *r, uint32_t now)
{
    if (!r->locked) return 0;
    int32_t left = (int32_t)(r->lock_until - now);
    if (left <= 0) { r->locked = 0; return 0; }
    return (int)((left + 999) / 1000);
}
DT_FN void dt__end(struct dt_rules *r) { sc_wipe(r->buf, sizeof r->buf); r->n = 0; r->on = 0; }
/* once per loop: an entry with no key for more than gap_s seconds is dropped */
DT_FN int dt_timeout(struct dt_rules *r, uint32_t now)
{
    if (!r->on || now - r->t_last <= (uint32_t)r->c.gap_s * 1000u) return DT_NONE;
    dt__end(r); return DT_E_GAP;
}
/* one detected key. pin: the 4 PIN digits (0 = no PIN file: every command refused). code: at least 7 bytes. */
DT_FN int dt_key(struct dt_rules *r, char k, uint32_t now, const char *pin, char *code)
{
    if (k == '*') { dt__end(r); r->on = 1; r->t_last = now; return DT_START; }
    if (!r->on) return DT_NONE;
    r->t_last = now;
    if (k >= '0' && k <= '9') { if (r->n < 15) r->buf[r->n] = k; if (r->n < 16) r->n++; return DT_DIGIT; }
    if (k != '#') { dt__end(r); return DT_E_FORMAT; }
    int n = r->n;
    if (n < 5 || n > 10) { dt__end(r); return DT_E_FORMAT; }
    if (!pin) { dt__end(r); return DT_E_NOPIN; }
    if (dt_locked_s(r, now)) { dt__end(r); return DT_E_LOCKOUT; }
    if (!sc_eq(r->buf, pin, 4)) {
        dt__end(r);
        if (++r->fails >= r->c.tries) { r->fails = 0; r->locked = 1; r->lock_until = now + (uint32_t)r->c.lockmin * 60000u; if (!r->lock_until) r->lock_until = 1; return DT_E_LOCKED; }
        return DT_E_PIN;
    }
    r->fails = 0;
    int m = 0; for (int i = 4; i < n; i++) code[m++] = r->buf[i];
    code[m] = 0; dt__end(r);
    int same = r->has_last; for (int i = 0; same && (code[i] || r->last_code[i]); i++) same = code[i] == r->last_code[i];
    if (same && r->c.again_s && now - r->t_code < (uint32_t)r->c.again_s * 1000u) return DT_E_REPEAT;
    for (int i = 0; i <= m; i++) r->last_code[i] = code[i];
    r->has_last = 1; r->t_code = now;
    return DT_CMD;
}
/* the entry being typed, PIN digits as '*' ("" when none) */
DT_FN void dt_show(const struct dt_rules *r, char *out, int max)
{
    int o = 0;
    if (r->on && o < max - 1) out[o++] = '*';
    for (int i = 0; r->on && i < r->n && i < 15 && o < max - 1; i++) out[o++] = i < 4 ? '*' : r->buf[i];
    out[o] = 0;
}
/* "host:port" or "host" (port 1883) -> 0, or -1 */
DT_FN int dt_hostport(const char *s, char *host, int hmax, uint16_t *port)
{
    int h = 0;
    for (; *s && *s != ':'; s++) {
        char c = *s; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return -1;
        if (h >= hmax - 1) return -1;
        host[h++] = c;
    }
    host[h] = 0; if (!h) return -1;
    uint32_t p = 1883;
    if (*s == ':') { s++; p = 0; int d = 0; while (*s >= '0' && *s <= '9') { p = p * 10u + (uint32_t)(*s++ - '0'); if (++d > 5) return -1; } if (!d || *s || p < 1 || p > 65535) return -1; }
    *port = (uint16_t)p; return 0;
}
/* hour (0-23) inside h1..h2 (both included; h1 > h2 wraps past midnight; h1 = 255: any hour) */
static __attribute__((unused)) int dt_hours_ok(int h1, int h2, int hour)
{
    if (h1 == 255) return 1;
    return h1 <= h2 ? hour >= h1 && hour <= h2 : hour >= h1 || hour <= h2;
}

/* ---------------------------------------------------------------- the action table (DTMF.TXT, one line per code)
 *   code=21 name=Porch light on http=POST http://203.0.113.20:8123/api/webhook/porch_on
 *   code=30 name=Status http=POST http://192.0.2.5:1880/x body={"state":"on"} hours=7-23
 *   code=20 name=Porch light off mqtt=home/porch/set OFF retain=1                  (v1.1: MQTT 3.1.1, QoS 0)
 * Keys in any order after code=; a value runs to the next " name=" / " http=" / " body=" / " hours=" / " mqtt=" /
 * " retain=" or the line's end. http= is "POST url", "GET url" or a url alone (POST). Only http:// (no TLS).
 * mqtt= is "TOPIC PAYLOAD" (the topic up to the first blank, no + or #; the payload may be empty) to the broker of
 * DTMF.CFG mqtt=; retain=1 asks the broker to keep it. Exactly one of http= and mqtt=; body= only with http=.
 * Lines that do not start with code= (comments, blank lines) are not actions. */
#define DT_E_HTTPS (-2)
#define DT_E_TOPIC (-3)
#define DT_MQTT 2                      /* dt_act.post: 0 GET, 1 POST, 2 MQTT (url = topic, body = payload)            */
struct dt_act { char code[7], name[24]; uint8_t post, h1, h2, retain; char url[96], body[64]; };
DT_FN int dt__isk(const char *p, const char **val)
{
    static const char *const K[6] = { "name=", "http=", "body=", "hours=", "mqtt=", "retain=" };
    for (int k = 0; k < 6; k++) { int i = 0; while (K[k][i] && p[i] == K[k][i]) i++; if (!K[k][i]) { *val = p + i; return k; } }
    return -1;
}
DT_FN int dt_parse_act(const char *l, struct dt_act *a)
{
    while (*l == ' ' || *l == '\t') l++;
    static const char c5[] = "code=";
    for (int i = 0; i < 5; i++) if (l[i] != c5[i]) return -1;
    l += 5;
    int n = 0;
    while (*l >= '0' && *l <= '9') { if (n >= 6) return -1; a->code[n++] = *l++; }
    a->code[n] = 0;
    if (!n || (*l && *l != ' ' && *l != '\r' && *l != '\n')) return -1;
    a->name[0] = a->url[0] = a->body[0] = 0; a->post = 1; a->h1 = a->h2 = 255; a->retain = 0;
    char http[110]; http[0] = 0; int got_http = 0, got_mq = 0, got_body = 0;
    while (*l == ' ') l++;
    while (*l && *l != '\r' && *l != '\n') {
        const char *v; int k = dt__isk(l, &v);
        if (k < 0) return -1;
        const char *e = v, *w;
        while (*e && *e != '\r' && *e != '\n' && !(*e == ' ' && dt__isk(e + 1, &w) >= 0)) e++;
        const char *z = e; while (z > v && (z[-1] == ' ' || z[-1] == '\t')) z--;
        char *dst = k == 0 ? a->name : k == 1 ? http : k == 2 ? a->body : 0; int cap = k == 0 ? 24 : k == 1 ? 110 : 64;
        if (k == 5) {                                              /* retain=0 / 1                                    */
            if (z != v + 1 || (*v != '0' && *v != '1')) return -1;
            a->retain = (uint8_t)(*v - '0');
        } else if (k == 4) {                                       /* mqtt=TOPIC PAYLOAD                              */
            const char *p = v; int m = 0;
            while (p < z && *p != ' ') { if (m >= 95) return -1; a->url[m++] = *p++; }
            a->url[m] = 0;
            while (p < z && *p == ' ') p++;
            m = 0; while (p < z) { if (m >= 63) return -1; a->body[m++] = *p++; }
            a->body[m] = 0; got_mq = 1;
            if (!mq_topic_ok(a->url)) return DT_E_TOPIC;
        } else if (k == 3) {
            int h1 = 0, h2 = 0, d1 = 0, d2 = 0; const char *p = v;
            while (p < z && *p >= '0' && *p <= '9' && d1 < 2) { h1 = h1 * 10 + (*p++ - '0'); d1++; }
            if (p >= z || *p != '-') return -1;
            p++;
            while (p < z && *p >= '0' && *p <= '9' && d2 < 2) { h2 = h2 * 10 + (*p++ - '0'); d2++; }
            if (p != z || !d1 || !d2 || h1 > 23 || h2 > 23) return -1;
            a->h1 = (uint8_t)h1; a->h2 = (uint8_t)h2;
        } else {
            int m = 0; for (const char *p = v; p < z; p++) { if (m >= cap - 1) { if (k == 0) break; return -1; } dst[m++] = *p; }
            dst[m] = 0;
            if (k == 1) got_http = 1;
            if (k == 2) got_body = 1;
        }
        l = e; while (*l == ' ') l++;
    }
    if (got_mq) {
        if (got_http || got_body) return -1;                       /* one way per code; the payload is in mqtt=      */
        a->post = DT_MQTT;
        if (!a->name[0]) for (int i = 0; i <= n; i++) a->name[i] = a->code[i];
        return 0;
    }
    if (!got_http || a->retain) return -1;
    const char *u = http;
    if (u[0] == 'P' && u[1] == 'O' && u[2] == 'S' && u[3] == 'T' && u[4] == ' ') { a->post = 1; u += 5; }
    else if (u[0] == 'G' && u[1] == 'E' && u[2] == 'T' && u[3] == ' ') { a->post = 0; u += 4; }
    while (*u == ' ') u++;
    char host[40], path[96]; uint16_t port;
    int r = hm_url(u, host, sizeof host, &port, path, sizeof path);
    if (r == HM_E_TLS) return DT_E_HTTPS;
    if (r) return -1;
    int m = 0; while (u[m] && m < 95) { a->url[m] = u[m]; m++; }
    a->url[m] = 0;
    if (!a->name[0]) for (int i = 0; i <= n; i++) a->name[i] = a->code[i];
    return 0;
}
#endif
