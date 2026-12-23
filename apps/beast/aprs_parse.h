/* BillyBEAST APRS decoder: APRS packet parser (APRS 1.01 + 1.1 additions as used on air).
 * Header-only, freestanding (no libc / libm). Input: an AX.25 UI frame without FCS (as afsk1200.h delivers it).
 * Decodes: plain / compressed / Mic-E positions (course, speed, altitude, PHG, range, ambiguity, timestamps), objects,
 * items, messages (msg numbers, ack, rej, reply-ack), bulletins, status (+ Maidenhead), positionless and positional
 * weather, raw NMEA (RMC, GGA), telemetry, queries, capabilities, third-party (}) packets; Mic-E status and device.
 * Text fields point into the frame (keep it while using the result) except the copied calls / names.
 * Device names: aprs_dev_lookup() with a table loaded from BEASTDEV.TXT (tools/gen_beastdev.py, from the APRS device
 * identification list by OH7LZB / aprs.fi, CC BY-SA 2.0).
 * SPDX-License-Identifier: MIT */
#ifndef BEAST_APRS_PARSE_H
#define BEAST_APRS_PARSE_H
#include <stdint.h>

enum aprs_type {
    AT_UNKNOWN, AT_POS, AT_MICE, AT_OBJECT, AT_ITEM, AT_MSG, AT_ACK, AT_REJ, AT_BULLETIN, AT_STATUS, AT_WX,
    AT_TELEM, AT_NMEA, AT_QUERY, AT_CAPS, AT_USER, AT_THIRD_BAD
};
static const char *const aprs_type_name[] = { "unknown", "position", "Mic-E", "object", "item", "message", "ack", "rej",
    "bulletin", "status", "weather", "telemetry", "NMEA", "query", "capabilities", "user-defined", "third-party?" };

struct aprs_call { char c[10]; uint8_t h; };           /* "CALL-SS"; h = has-been-repeated bit                    */
struct aprs_wx {                                        /* -32768 = not reported                                   */
    int16_t wdir, wspd_mph, gust_mph, temp_f, hum, rain1h, rain24, rainmid;   /* rain in 1/100 inch             */
    int16_t lum; int32_t baro;                          /* baro in 1/10 hPa                                        */
};
struct aprs_pkt {
    struct aprs_call src, dst, via[8]; uint8_t nvia; int8_t heard;   /* heard: index of the last repeated digi, -1 direct */
    uint8_t type, third;                                 /* third: was inside a } third-party packet                */
    uint8_t has_pos, ambig, compressed, messaging, killed, has_course, has_speed, has_alt, has_wx, has_phg, has_range;
    int32_t lat, lon;                                    /* micro-degrees, + = N / E                                */
    char symtab, sym;
    int16_t course;                                      /* degrees                                                 */
    float speed_kmh; int32_t alt_m; float range_km;
    uint8_t phg_p, phg_h, phg_g, phg_d;                  /* PHG digits as sent                                      */
    char name[10];                                       /* object / item name, message addressee                    */
    char msgno[6], ackno[6];                             /* message number; reply-ack                               */
    char tstamp[8];                                      /* DDHHMMz / DDHHMM/ / HHMMSSh as sent                      */
    char grid[7];                                        /* status Maidenhead                                       */
    int8_t mice_msg;                                     /* 0..7 standard (7 = Off Duty .. 0 = Emergency), 8..14 custom 0..6, -1 */
    const uint8_t *info; int infolen;                    /* the whole information field                             */
    const uint8_t *text; int textlen;                    /* comment / status / message text                         */
    const uint8_t *mice_tail; int mice_taillen;          /* Mic-E text after the position (device codes in it)      */
    struct aprs_wx wx;
};
static const char *const aprs_mice_msg[] = { "Emergency", "Priority", "Special", "Committed", "Returning", "In Service",
    "En Route", "Off Duty" };

/* ---------------------------------------------------------------- small helpers (no libc) */
static inline int ap_dig(uint8_t c) { return c >= '0' && c <= '9'; }
static inline int ap_num(const uint8_t *p, int n, int *v)        /* n digits; spaces / dots -> fail */
{
    int x = 0; for (int i = 0; i < n; i++) { if (!ap_dig(p[i])) return 0; x = x * 10 + (p[i] - '0'); } *v = x; return 1;
}
static inline int ap_snum(const uint8_t *p, int n, int *v)       /* optional leading '-' inside n chars     */
{
    if (p[0] == '-') { int x; if (!ap_num(p + 1, n - 1, &x)) return 0; *v = -x; return 1; }
    return ap_num(p, n, v);
}
static float ap_powi(float b, int e) { float r = 1; while (e > 0) { if (e & 1) r *= b; b *= b; e >>= 1; } return r; }
/* decimal "123.4567" up to a non-digit; returns chars used (0 = none) */
static int ap_decd(const uint8_t *p, int n, double *v)
{
    int i = 0, neg = 0; double x = 0, f = 0.1; int any = 0;
    if (i < n && p[i] == '-') { neg = 1; i++; }
    for (; i < n && ap_dig(p[i]); i++) { x = x * 10 + (p[i] - '0'); any = 1; }
    if (i < n && p[i] == '.') for (i++; i < n && ap_dig(p[i]); i++) { x += f * (p[i] - '0'); f *= 0.1; any = 1; }
    if (!any) return 0;
    *v = neg ? -x : x; return i;
}
static int ap_dec(const uint8_t *p, int n, float *v)
{
    int i = 0, neg = 0; float x = 0, f = 0.1f; int any = 0;
    if (i < n && p[i] == '-') { neg = 1; i++; }
    for (; i < n && ap_dig(p[i]); i++) { x = x * 10 + (float)(p[i] - '0'); any = 1; }
    if (i < n && p[i] == '.') for (i++; i < n && ap_dig(p[i]); i++) { x += f * (float)(p[i] - '0'); f *= 0.1f; any = 1; }
    if (!any) return 0;
    *v = neg ? -x : x; return i;
}
static void ap_copy(char *d, int dn, const uint8_t *s, int n)    /* copy, trim trailing spaces */
{
    int k = 0; for (int i = 0; i < n && k < dn - 1; i++) d[k++] = (char)s[i];
    while (k > 0 && d[k - 1] == ' ') k--; d[k] = 0;
}
static void ap_call(struct aprs_call *c, const uint8_t *a)      /* AX.25 address -> "CALL-SS" */
{
    int k = 0, sp = 0;                                  /* a char after a space, or a control char, decodes as '?' (rejected by address checks) */
    for (int i = 0; i < 6; i++) {
        char ch = (char)(a[i] >> 1);
        if (ch == ' ') { sp = 1; continue; }
        if (sp || (uint8_t)ch < 0x20) ch = '?';
        c->c[k++] = ch;
    }
    int ss = (a[6] >> 1) & 15;
    if (ss) { c->c[k++] = '-'; if (ss >= 10) { c->c[k++] = '1'; ss -= 10; } c->c[k++] = (char)('0' + ss); }
    c->c[k] = 0; c->h = (uint8_t)(a[6] >> 7);
}

/* ---------------------------------------------------------------- positions */
/* "ddmm.hhN" / "dddmm.hhW", spaces = ambiguity (taken as 0 here, the middle of the box is the UI's business) */
static int ap_latlon(const uint8_t *p, int deg_digits, int32_t *out, int *amb)
{
    uint8_t b[9]; int n = deg_digits + 5, a = 0;
    for (int i = 0; i < n; i++) { b[i] = p[i]; if (b[i] == ' ') { b[i] = '0'; a++; } }
    if (b[deg_digits + 2] != '.') return 0;
    int d, m, h;
    if (!ap_num(b, deg_digits, &d) || !ap_num(b + deg_digits, 2, &m) || !ap_num(b + deg_digits + 3, 2, &h)) return 0;
    if (m > 59) return 0;
    uint8_t hemi = p[n]; if (hemi >= 'a' && hemi <= 'z') hemi = (uint8_t)(hemi - 32);   /* some send n / w */
    int64_t v = (int64_t)d * 1000000 + ((int64_t)m * 100 + h) * 1000000 / 6000;
    if (deg_digits == 2) { if (hemi != 'N' && hemi != 'S') return 0; if (d > 90) return 0; if (hemi == 'S') v = -v; }
    else { if (hemi != 'E' && hemi != 'W') return 0; if (d > 180) return 0; if (hemi == 'W') v = -v; }
    *out = (int32_t)v; if (amb && a > *amb) *amb = a; return 1;
}
static int ap_b91(const uint8_t *p, int n, int32_t *v)
{
    int32_t x = 0; for (int i = 0; i < n; i++) { if (p[i] < 33 || p[i] > 124) return 0; x = x * 91 + (p[i] - 33); } *v = x; return 1;
}
static inline int ap_symtab_ok(uint8_t c) { return c == '/' || c == '\\' || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

/* data extension + comment after the symbol; "/A=" altitude anywhere in the comment */
static void ap_extension(struct aprs_pkt *k, const uint8_t *p, int n)
{
    if (n >= 7 && ap_dig(p[0]) && ap_dig(p[1]) && ap_dig(p[2]) && p[3] == '/' && ap_dig(p[4]) && ap_dig(p[5]) && ap_dig(p[6])) {
        int c = 0, s = 0; ap_num(p, 3, &c); ap_num(p + 4, 3, &s);
        if (k->sym == '_' && k->symtab == '/') { k->has_wx = 1; k->wx.wdir = (int16_t)c; k->wx.wspd_mph = (int16_t)s; }
        else { if (c >= 1 && c <= 360) { k->course = (int16_t)(c % 360); k->has_course = 1; }
               k->speed_kmh = (float)s * 1.852f; k->has_speed = 1; if (c == 0 && s == 0) k->has_course = 0; }
        p += 7; n -= 7;
        if (n >= 8 && p[0] == '/' && p[4] == '/') p += 8, n -= 8;            /* /BRG/NRQ (DF): skipped        */
    } else if (n >= 7 && p[0] == 'P' && p[1] == 'H' && p[2] == 'G' && ap_dig(p[3]) && ap_dig(p[4]) && ap_dig(p[5]) && ap_dig(p[6])) {
        k->has_phg = 1; k->phg_p = (uint8_t)(p[3] - '0'); k->phg_h = (uint8_t)(p[4] - '0'); k->phg_g = (uint8_t)(p[5] - '0'); k->phg_d = (uint8_t)(p[6] - '0');
        p += 7; n -= 7;
    } else if (n >= 7 && p[0] == 'R' && p[1] == 'N' && p[2] == 'G') {
        int r; if (ap_num(p + 3, 4, &r)) { k->has_range = 1; k->range_km = (float)r * 1.609344f; p += 7; n -= 7; }
    }
    for (int i = 0; i + 8 < n + 0 && i + 9 <= n; i++)                         /* /A=aaaaaa (feet, may be -00012) */
        if (p[i] == '/' && p[i + 1] == 'A' && p[i + 2] == '=') {
            int ft; if (ap_snum(p + i + 3, 6, &ft)) { k->alt_m = (int32_t)((float)ft * 0.3048f + (ft >= 0 ? 0.5f : -0.5f)); k->has_alt = 1; }
            break;
        }
    k->text = p; k->textlen = n;
}

static void ap_wx_fields(struct aprs_pkt *k, const uint8_t *p, int n, int *used)
{
    struct aprs_wx *w = &k->wx; int i = 0;
    while (i < n) {
        uint8_t c = p[i]; int len, v = 0, ok;
        switch (c) { case 'c': case 's': case 'g': case 't': case 'r': case 'p': case 'P': case 'L': case 'l': len = 3; break;
                     case 'h': len = 2; break; case 'b': len = 5; break; default: len = 0; }
        if (!len || i + 1 + len > n) break;
        ok = ap_snum(p + i + 1, len, &v);
        int blank = 1; for (int j = 1; j <= len; j++) if (p[i + j] != '.' && p[i + j] != ' ') blank = 0;
        if (!ok && !blank) break;
        if (ok) {
            k->has_wx = 1;
            switch (c) { case 'c': w->wdir = (int16_t)v; break; case 's': w->wspd_mph = (int16_t)v; break; case 'g': w->gust_mph = (int16_t)v; break;
                         case 't': w->temp_f = (int16_t)v; break; case 'r': w->rain1h = (int16_t)v; break; case 'p': w->rain24 = (int16_t)v; break;
                         case 'P': w->rainmid = (int16_t)v; break; case 'h': w->hum = (int16_t)(v == 0 ? 100 : v); break; case 'b': w->baro = v; break;
                         case 'L': w->lum = (int16_t)v; break; case 'l': w->lum = (int16_t)(v + 1000); break; }
        }
        i += 1 + len;
    }
    *used = i;
}

/* plain or compressed position at p (symbol table first for compressed); returns bytes used, 0 = not a position */
static int ap_position(struct aprs_pkt *k, const uint8_t *p, int n)
{
    if (n >= 19 && (ap_dig(p[0]) || p[0] == ' ')) {                               /* plain                          */
        int amb = 0;
        if (!ap_latlon(p, 2, &k->lat, &amb) || !ap_latlon(p + 9, 3, &k->lon, &amb)) return 0;
        k->symtab = (char)p[8]; k->sym = (char)p[18]; k->ambig = (uint8_t)amb; k->has_pos = 1;
        return 19;
    }
    if (n >= 13 && (p[0] == '/' || p[0] == '\\' || (p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'j'))) {   /* compressed */
        int32_t y, x; if (!ap_b91(p + 1, 4, &y) || !ap_b91(p + 5, 4, &x)) return 0;
        uint8_t st = p[0]; if (st >= 'a' && st <= 'j') st = (uint8_t)(st - 'a' + '0');
        k->symtab = (char)st; k->sym = (char)p[9];
        k->lat = (int32_t)((90.0f - (float)y / 380926.0f) * 1e6f); k->lon = (int32_t)((-180.0f + (float)x / 190463.0f) * 1e6f);
        if (k->lat > 90000000 || k->lat < -90000000 || k->lon > 180000000 || k->lon < -180000000) return 0;
        k->has_pos = 1; k->compressed = 1;
        uint8_t c = p[10], s = p[11], t = p[12];
        if (c != ' ' && t >= 33) {
            if ((((t - 33) >> 3) & 3) == 2) {                                     /* GGA source: altitude           */
                float ft = ap_powi(1.002f, (c - 33) * 91 + (s - 33)); k->alt_m = (int32_t)(ft * 0.3048f + 0.5f); k->has_alt = 1;
            } else if (c >= '!' && c <= 'z') {
                k->course = (int16_t)(((c - 33) * 4) % 360); k->has_course = c != '!';
                k->speed_kmh = (ap_powi(1.08f, s - 33) - 1) * 1.852f; k->has_speed = 1;
            } else if (c == '{') { k->range_km = 2 * ap_powi(1.08f, s - 33) * 1.609344f; k->has_range = 1; }
        }
        return 13;
    }
    return 0;
}

/* ---------------------------------------------------------------- Mic-E */
static int ap_mice(struct aprs_pkt *k, const uint8_t *in, int n)
{
    const char *d = k->dst.c; int dl = 0; while (d[dl] && d[dl] != '-') dl++;
    if (dl != 6 || n < 9) return 0;
    int dig[6], amb = 0, mb[3], cust = 0, std = 0;
    for (int i = 0; i < 6; i++) {
        char c = d[i]; int bit;
        if (c >= '0' && c <= '9') { dig[i] = c - '0'; bit = 0; }
        else if (c >= 'A' && c <= 'J') { dig[i] = c - 'A'; bit = 1; if (i < 3) cust = 1; }
        else if (c >= 'P' && c <= 'Y') { dig[i] = c - 'P'; bit = 1; if (i < 3) std = 1; }
        else if (c == 'K') { dig[i] = 0; amb++; bit = 1; if (i < 3) cust = 1; }
        else if (c == 'L') { dig[i] = 0; amb++; bit = 0; }
        else if (c == 'Z') { dig[i] = 0; amb++; bit = 1; if (i < 3) std = 1; }
        else return 0;
        if (i < 3) mb[i] = bit;
        if (i >= 3 && c >= 'A' && c <= 'K') return 0;                              /* 4..6: no A-K            */
    }
    int north = d[3] >= 'P', lonoff = d[4] >= 'P', west = d[5] >= 'P';
    int latd = dig[0] * 10 + dig[1], latm = dig[2] * 10 + dig[3], lath = dig[4] * 10 + dig[5];
    if (latd > 90 || latm > 59) return 0;
    int64_t la = (int64_t)latd * 1000000 + ((int64_t)latm * 100 + lath) * 1000000 / 6000;
    int lond = in[1] - 28; if (lonoff) lond += 100;
    if (lond >= 180 && lond <= 189) lond -= 80; else if (lond >= 190 && lond <= 199) lond -= 190;
    int lonm = in[2] - 28; if (lonm >= 60) lonm -= 60;
    int lonh = in[3] - 28;
    if (lond < 0 || lond > 180 || lonm < 0 || lonm > 59 || lonh < 0 || lonh > 99) return 0;
    int64_t lo = (int64_t)lond * 1000000 + ((int64_t)lonm * 100 + lonh) * 1000000 / 6000;
    k->lat = (int32_t)(north ? la : -la); k->lon = (int32_t)(west ? -lo : lo); k->ambig = (uint8_t)amb; k->has_pos = 1;
    int sp = (in[4] - 28) * 10 + (in[5] - 28) / 10, co = ((in[5] - 28) % 10) * 100 + (in[6] - 28);
    if (sp >= 800) sp -= 800; if (co >= 400) co -= 400;
    k->speed_kmh = (float)sp * 1.852f; k->has_speed = 1;
    if (co > 0 && co <= 360) { k->course = (int16_t)(co % 360); k->has_course = 1; }
    k->sym = (char)in[7]; k->symtab = (char)in[8];
    int v = mb[0] * 4 + mb[1] * 2 + mb[2];
    k->mice_msg = (int8_t)(cust && std ? -1 : cust ? 8 + 7 - v : v);          /* 111 Off Duty (7) .. 000 Emergency (0); custom 111 = Custom-0 (8) */
    const uint8_t *t = in + 9; int tl = n - 9;
    k->mice_tail = t; k->mice_taillen = tl;
    for (int i = 0; i + 3 < tl; i++)                                              /* altitude: 3 base-91 + '}'     */
        if (t[i + 3] == '}') { int32_t a; if (ap_b91(t + i, 3, &a)) { k->alt_m = a - 10000; k->has_alt = 1; } t += i + 4; tl -= i + 4; break; }
    if (tl > 0 && (t[0] == '>' || t[0] == ']' || t[0] == '`' || t[0] == '\'')) { /* device prefix (Kenwood, ...)   */
        t++; tl--;
    }
    if (in[0] == '\'' || in[0] == 0x1c || in[0] == 0x1d) {                     /* Kenwood: ]..= / >..^ etc.     */
        if (tl >= 1 && (t[tl - 1] == '=' || t[tl - 1] == '^')) tl--;
    } else if (tl >= 2 && (t[tl - 2] == '_' || t[tl - 2] == '|' || t[tl - 2] == '(' || t[tl - 2] == '*' || t[tl - 2] == ':' || t[tl - 2] == '~'))
        tl -= 2;                                                                /* 2-char device suffix (Yaesu _x ..) */
    k->text = t; k->textlen = tl;
    return 1;
}

/* ---------------------------------------------------------------- the info field */
static int ap_tstamp(struct aprs_pkt *k, const uint8_t *p, int n)
{
    if (n < 7) return 0;
    for (int i = 0; i < 6; i++) if (!ap_dig(p[i])) return 0;
    if (p[6] != 'z' && p[6] != '/' && p[6] != 'h') return 0;
    for (int i = 0; i < 7; i++) k->tstamp[i] = (char)p[i]; k->tstamp[7] = 0; return 7;
}
static void ap_info(struct aprs_pkt *k, const uint8_t *p, int n, int depth);

static void ap_third(struct aprs_pkt *k, const uint8_t *p, int n, int depth)  /* }SRC>DST,PATH:info */
{
    int i = 0, j; struct aprs_call c;
    for (j = 0; i < n && p[i] != '>' && j < 9; i++) c.c[j++] = (char)p[i]; c.c[j] = 0;
    if (i >= n || p[i] != '>' || !j) { k->type = AT_THIRD_BAD; return; }
    k->src = c; k->src.h = 0; i++;
    for (j = 0; i < n && p[i] != ',' && p[i] != ':' && j < 9; i++) k->dst.c[j++] = (char)p[i]; k->dst.c[j] = 0;
    k->nvia = 0; k->heard = -1;
    while (i < n && p[i] == ',') {                                   /* third-party path: kept, not as RF digis      */
        i++; struct aprs_call *v = &k->via[k->nvia < 8 ? k->nvia : 7]; j = 0; v->h = 0;
        for (; i < n && p[i] != ',' && p[i] != ':'; i++) { if (p[i] == '*') v->h = 1; else if (j < 9) v->c[j++] = (char)p[i]; }
        v->c[j] = 0; if (k->nvia < 8) k->nvia++;
    }
    if (i >= n || p[i] != ':') { k->type = AT_THIRD_BAD; return; }
    k->third = 1; ap_info(k, p + i + 1, n - i - 1, depth + 1);
}

static void ap_info(struct aprs_pkt *k, const uint8_t *p, int n, int depth)
{
    while (n > 0 && (p[n - 1] == '\r' || p[n - 1] == '\n')) n--;           /* many stations end with CR / CR LF */
    k->info = p; k->infolen = n; k->text = p; k->textlen = n;
    if (n < 1) return;
    uint8_t t = p[0]; int u;
    switch (t) {
    case '!': case '=': case '/': case '@': {
        int o = 1; k->messaging = t == '=' || t == '@';
        if (t == '/' || t == '@') { if (!ap_tstamp(k, p + 1, n - 1)) return; o = 8; }
        if (n > o && p[o] == '!' && t == '!' ) o++;                                  /* "!!" Ultimeter: rare, skip   */
        if (!(u = ap_position(k, p + o, n - o))) return;
        k->type = AT_POS; o += u;
        if (k->sym == '_' && k->symtab == '/') { k->type = AT_WX; ap_extension(k, p + o, n - o);
            int used; ap_wx_fields(k, k->text, k->textlen, &used); k->text += used; k->textlen -= used; }
        else if (k->compressed) { k->text = p + o; k->textlen = n - o;
            for (int i = 0; i + 9 <= n - o; i++) if (p[o + i] == '/' && p[o + i + 1] == 'A' && p[o + i + 2] == '=') {
                int ft; if (ap_snum(p + o + i + 3, 6, &ft)) { k->alt_m = (int32_t)((float)ft * 0.3048f + 0.5f); k->has_alt = 1; } break; } }
        else ap_extension(k, p + o, n - o);
        return;
    }
    case '`': case '\'': case 0x1c: case 0x1d:
        if (ap_mice(k, p, n)) k->type = AT_MICE;
        return;
    case ';':                                                                   /* object                        */
        if (n < 18 || (p[10] != '*' && p[10] != '_')) return;
        ap_copy(k->name, sizeof k->name, p + 1, 9); k->killed = p[10] == '_';
        if (!ap_tstamp(k, p + 11, n - 11)) return;
        if (!(u = ap_position(k, p + 18, n - 18))) return;
        k->type = AT_OBJECT;
        if (k->compressed) { k->text = p + 18 + u; k->textlen = n - 18 - u; } else ap_extension(k, p + 18 + u, n - 18 - u);
        return;
    case ')': {                                                                 /* item                          */
        int e = 1; while (e < n && e <= 10 && p[e] != '!' && p[e] != '_') e++;
        if (e >= n || e < 4 || e > 10) return;
        ap_copy(k->name, sizeof k->name, p + 1, e - 1); k->killed = p[e] == '_';
        if (!(u = ap_position(k, p + e + 1, n - e - 1))) return;
        k->type = AT_ITEM;
        if (k->compressed) { k->text = p + e + 1 + u; k->textlen = n - e - 1 - u; } else ap_extension(k, p + e + 1 + u, n - e - 1 - u);
        return;
    }
    case ':': {                                                                 /* message / ack / rej / bulletin */
        if (n < 11 || p[10] != ':') return;
        ap_copy(k->name, sizeof k->name, p + 1, 9);
        const uint8_t *m = p + 11; int ml = n - 11;
        if (ml >= 3 && m[0] == 'a' && m[1] == 'c' && m[2] == 'k') { k->type = AT_ACK; ap_copy(k->msgno, sizeof k->msgno, m + 3, ml - 3); k->text = m; k->textlen = 0; return; }
        if (ml >= 3 && m[0] == 'r' && m[1] == 'e' && m[2] == 'j') { k->type = AT_REJ; ap_copy(k->msgno, sizeof k->msgno, m + 3, ml - 3); k->text = m; k->textlen = 0; return; }
        int b = ml; for (int i = ml - 1; i >= 0 && i >= ml - 12; i--) if (m[i] == '{') { b = i; break; }
        if (b < ml) {                                                           /* {MM or {MM}AA (reply-ack)      */
            int e = b + 1; while (e < ml && m[e] != '}' && e - b <= 5) e++;
            ap_copy(k->msgno, sizeof k->msgno, m + b + 1, e - b - 1);
            if (e < ml && m[e] == '}') ap_copy(k->ackno, sizeof k->ackno, m + e + 1, ml - e - 1);
        }
        k->text = m; k->textlen = b;
        k->type = (k->name[0] == 'B' && k->name[1] == 'L' && k->name[2] == 'N') ? AT_BULLETIN : AT_MSG;
        return;
    }
    case '>': {
        int o = 1; if (n >= 8 && ap_tstamp(k, p + 1, n - 1)) o = 8;
        k->type = AT_STATUS; k->text = p + o; k->textlen = n - o;
        int g = 0; while (g < 6 && o + g < n && ((g < 2 && p[o + g] >= 'A' && p[o + g] <= 'R') || (g >= 2 && g < 4 && ap_dig(p[o + g])) || (g >= 4 && p[o + g] >= 'a' && p[o + g] <= 'x'))) g++;
        if ((g == 4 || g == 6) && (o + g == n || p[o + g] == ' ' || ap_symtab_ok(p[o + g]))) { ap_copy(k->grid, sizeof k->grid, p + o, g); }
        return;
    }
    case '_': {                                                                 /* positionless weather          */
        int x; if (n < 9 || !ap_num(p + 1, 8, &x)) return;
        k->type = AT_WX; int used; ap_wx_fields(k, p + 9, n - 9, &used); k->text = p + 9 + used; k->textlen = n - 9 - used;
        return;
    }
    case '$': {                                                                 /* raw NMEA                      */
        if (n >= 5 && p[1] == 'U' && p[2] == 'L' && p[3] == 'T' && p[4] == 'W') { k->type = AT_WX; return; }   /* Ultimeter raw */
        if (n < 7 || p[1] != 'G') return;
        k->type = AT_NMEA;
        int rmc = p[3] == 'R' && p[4] == 'M' && p[5] == 'C', gga = p[3] == 'G' && p[4] == 'G' && p[5] == 'A';
        if (!rmc && !gga) return;
        const uint8_t *f[14]; int fl[14], nf = 0, s = 7;                       /* split at commas               */
        for (int i = 7; i <= n && nf < 14; i++) if (i == n || p[i] == ',' || p[i] == '*') { f[nf] = p + s; fl[nf++] = i - s; s = i + 1; if (i < n && p[i] == '*') break; }
        int il = rmc ? 2 : 1;                                                   /* index of latitude              */
        if (nf < il + 4 || (rmc && (fl[1] != 1 || f[1][0] != 'A'))) return;
        double la, lo;
        if (!ap_decd(f[il], fl[il], &la) || !ap_decd(f[il + 2], fl[il + 2], &lo) || fl[il + 1] != 1 || fl[il + 3] != 1) return;
        int ld = (int)(la / 100), od = (int)(lo / 100);
        double lat = ld + (la - ld * 100) / 60.0, lon = od + (lo - od * 100) / 60.0;
        if (f[il + 1][0] == 'S') lat = -lat; if (f[il + 3][0] == 'W') lon = -lon;
        k->lat = (int32_t)(lat * 1e6 + (lat >= 0 ? 0.5 : -0.5)); k->lon = (int32_t)(lon * 1e6 + (lon >= 0 ? 0.5 : -0.5)); k->has_pos = 1;
        float v;
        if (rmc && nf > 7) {
            if (ap_dec(f[6], fl[6], &v)) { k->speed_kmh = v * 1.852f; k->has_speed = 1; }
            if (ap_dec(f[7], fl[7], &v)) { int r = (int)(v + 0.5f); if ((float)r - v == 0.5f && (r & 1)) r--;   /* round half to even (as printf) */
                k->course = (int16_t)(r % 360); k->has_course = r != 0; }
        }
        if (gga && nf > 8 && ap_dec(f[8], fl[8], &v)) { k->alt_m = (int32_t)(v + (v >= 0 ? 0.5f : -0.5f)); k->has_alt = 1; }
        return;
    }
    case 'T': if (n > 1 && p[1] == '#') k->type = AT_TELEM; return;
    case '?': k->type = AT_QUERY; return;
    case '<': k->type = AT_CAPS; return;
    case '{': k->type = AT_USER; return;
    case '}': if (depth < 2) ap_third(k, p + 1, n - 1, depth); return;
    default: {                                                                  /* position anywhere in 40 chars  */
        for (int i = 1; i < n && i < 40; i++) if (p[i] == '!') {
            if ((u = ap_position(k, p + i + 1, n - i - 1))) { k->type = AT_POS; ap_extension(k, p + i + 1 + u, n - i - 1 - u); return; }
            break;
        }
        return;
    }
    }
}

/* frame (no FCS) -> packet; 0 = not an AX.25 UI frame */
static int aprs_parse(const uint8_t *f, int n, struct aprs_pkt *k)
{
    uint8_t *z = (uint8_t *)k; for (unsigned i = 0; i < sizeof *k; i++) z[i] = 0;
    k->heard = -1; k->mice_msg = -1; k->course = -1;
    k->wx.wdir = k->wx.wspd_mph = k->wx.gust_mph = k->wx.temp_f = k->wx.hum = k->wx.rain1h = k->wx.rain24 = k->wx.rainmid = k->wx.lum = -32768;
    k->wx.baro = -1;
    if (n < 16) return 0;
    ap_call(&k->dst, f); ap_call(&k->src, f + 7);
    int a = 14;
    if (!(f[13] & 1))
        while (a + 7 <= n && k->nvia < 8) { ap_call(&k->via[k->nvia], f + a); if (k->via[k->nvia].h) k->heard = (int8_t)k->nvia; k->nvia++; a += 7; if (f[a - 1] & 1) break; }
    if (a + 2 > n || f[a] != 0x03 || f[a + 1] != 0xf0) return 0;
    ap_info(k, f + a + 2, n - a - 2, 0);
    return 1;
}

/* ---------------------------------------------------------------- devices (table from BEASTDEV.TXT) */
/* lines: "T APxxxx<TAB>Vendor Model" (tocall, '?' / 'n' / '*' wildcards), "M <suffix><TAB>..." (Mic-E, at the end of the
 * text), "L <prefix><suffix><TAB>..." (legacy Mic-E: prefix '>' / ']' / '`' / '\'' + optional suffix) */
struct aprs_devtab { const char *txt; int len; };
static int ap_tocall_match(const char *pat, int pl, const char *call)
{
    int i = 0; for (; i < pl && call[i] && call[i] != '-'; i++) {
        char c = pat[i], d = call[i];
        if (c == '*') return 1;
        if (c == '?' ) continue;
        if (c == 'n' && d >= '0' && d <= '9') continue;
        if (c != d) return 0;
    }
    return i == pl || (i < pl && pat[i] == '*');
}
/* best match in t better than *bscore (in / out): pointer to "Vendor Model" (length in *ol) or 0. Call it on
 * successive chunks of the file (whole lines) to search a table that is not in RAM. */
static const char *aprs_dev_lookup_chunk(const struct aprs_devtab *t, const struct aprs_pkt *k, int *ol, int *bscore_io)
{
    if (!t || !t->txt) return 0;
    const char *best = 0; int bl = 0, bscore = *bscore_io;
    for (int i = 0; i < t->len; ) {
        int e = i; while (e < t->len && t->txt[e] != '\n') e++;
        const char *l = t->txt + i; int ll = e - i; i = e + 1;
        if (ll < 4) continue;
        int tab = 2; while (tab < ll && l[tab] != '\t') tab++;
        if (tab >= ll) continue;
        const char *key = l + 2; int kl = tab - 2; int score = -1;
        if (l[0] == 'T' && k->type != AT_MICE) { if (ap_tocall_match(key, kl, k->dst.c)) { score = 0; for (int j = 0; j < kl; j++) if (key[j] != '?' && key[j] != 'n' && key[j] != '*') score++; } }
        else if (l[0] == 'M' && k->type == AT_MICE && k->mice_tail && k->info[0] == '`') {
            int tl = k->mice_taillen; const uint8_t *tt = k->mice_tail;
            if (tl >= kl) { int ok = 1; for (int j = 0; j < kl; j++) if (tt[tl - kl + j] != (uint8_t)key[j]) ok = 0; if (ok) score = 10 + kl; }
        } else if (l[0] == 'L' && k->type == AT_MICE && k->mice_tail) {
            int tl = k->mice_taillen; const uint8_t *tt = k->mice_tail;
            if (kl >= 1 && tl >= 1 && tt[0] == (uint8_t)key[0]) {         /* prefix, then optional suffix chars */
                int sl = kl - 1, ok = 1;
                if (sl > 0) { if (tl < sl + 1) ok = 0; else for (int j = 0; j < sl; j++) if (tt[tl - sl + j] != (uint8_t)key[1 + j]) ok = 0; }
                if (ok) score = 5 + kl;
            }
        }
        if (score > bscore && !(ll - tab - 1 >= 7 && l[tab + 1] == 'U' && l[tab + 2] == 'n' && l[tab + 3] == 'k')) { bscore = score; best = l + tab + 1; bl = ll - tab - 1; }
    }
    if (ol && best) *ol = bl;
    *bscore_io = bscore;
    return best;
}
static const char *aprs_dev_lookup(const struct aprs_devtab *t, const struct aprs_pkt *k, int *ol)
{
    int sc = -1; return aprs_dev_lookup_chunk(t, k, ol, &sc);
}
#endif
