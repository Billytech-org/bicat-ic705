/* BillyBEAST APRS transmit side: AX.25 UI frame builder, HDLC (FCS, bit stuffing, NRZI, flags) and a phase-continuous
 * Bell 202 AFSK modulator; position report encoders (plain, compressed); SmartBeaconing (HamHUD algorithm).
 * Header-only, freestanding. SPDX-License-Identifier: MIT */
#ifndef BEAST_APRS_TX_H
#define BEAST_APRS_TX_H
#include <stdint.h>

/* ---------------------------------------------------------------- AX.25 UI frame */
static int tx_addr(uint8_t *o, const char *call, int last, int h)   /* "CALL-SS" -> 7 bytes                          */
{
    int i = 0, ss = 0;
    for (; i < 6 && call[i] && call[i] != '-'; i++) o[i] = (uint8_t)((call[i] >= 'a' && call[i] <= 'z' ? call[i] - 32 : call[i]) << 1);
    const char *d = call + i; while (*d && *d != '-') d++;
    if (*d == '-') for (d++; *d >= '0' && *d <= '9'; d++) ss = ss * 10 + (*d - '0');
    for (; i < 6; i++) o[i] = ' ' << 1;
    o[6] = (uint8_t)(0x60 | (ss & 15) << 1 | (last ? 1 : 0) | (h ? 0x80 : 0));
    return 7;
}
/* frame without FCS; path = "WIDE1-1,WIDE2-1" or ""; returns length */
static int tx_frame(uint8_t *o, int max, const char *src, const char *dst, const char *path, const uint8_t *info, int il)
{
    const char *v[8]; int nv = 0; char pb[80]; int k = 0;
    for (const char *p = path; *p && k < 79; p++) pb[k++] = *p; pb[k] = 0;
    if (pb[0]) { v[nv++] = pb; for (int i = 0; pb[i] && nv < 8; i++) if (pb[i] == ',') { pb[i] = 0; v[nv++] = pb + i + 1; } }
    int n = 0;
    if (14 + 7 * nv + 2 + il > max) return -1;
    n += tx_addr(o + n, dst, 0, 0); n += tx_addr(o + n, src, nv == 0, 0);
    for (int i = 0; i < nv; i++) n += tx_addr(o + n, v[i], i == nv - 1, 0);
    o[n++] = 0x03; o[n++] = 0xf0;
    for (int i = 0; i < il; i++) o[n++] = info[i];
    return n;
}

/* ---------------------------------------------------------------- modulator */
static float tx_fm = 1200, tx_fsp = 2200; static int tx_baud = 1200;   /* tx_set_hf(): 300 Bd 1600 / 1800 Hz (HF) */
static void tx_set_hf(int hf) { tx_fm = hf ? 1600.0f : 1200.0f; tx_fsp = hf ? 1800.0f : 2200.0f; tx_baud = hf ? 300 : 1200; }
struct tx_mod {
    float fs, ph, amp; int spb_acc;            /* phase (cycles), amplitude, bit-clock accumulator (1/1200 s units * fs) */
    int nrzi;                                  /* current tone: 1 = mark (1200), 0 = space (2200)                        */
};
static inline float tx_sin2pi(float c)          /* sin(2 pi c), c in cycles */
{
    c -= (float)(int)c; if (c < 0) c += 1; float x = c * 6.28318531f;
    if (x > 3.14159265f) x -= 6.28318531f;
    if (x > 1.5707963f) x = 3.14159265f - x; else if (x < -1.5707963f) x = -3.14159265f - x;
    float x2 = x * x; return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
}
/* emit one bit time of the current tone; out() gets each sample */
typedef void (*tx_out_fn)(void *u, int16_t s);
static void tx_bit(struct tx_mod *m, int bit, tx_out_fn out, void *u)
{
    if (!bit) m->nrzi ^= 1;                                       /* NRZI: 0 = change tone                     */
    float f = m->nrzi ? tx_fm : tx_fsp, step = f / m->fs;
    m->spb_acc += (int)m->fs;                                     /* samples for this bit: fs / baud on average */
    while (m->spb_acc >= tx_baud) { m->spb_acc -= tx_baud; out(u, (int16_t)(m->amp * tx_sin2pi(m->ph))); m->ph += step; if (m->ph >= 1) m->ph -= 1; }
}
static void tx_byte_raw(struct tx_mod *m, uint8_t b, tx_out_fn out, void *u) { for (int i = 0; i < 8; i++) tx_bit(m, (b >> i) & 1, out, u); }
/* whole transmission: txdelay flags, frame + FCS (stuffed), 3 tail flags. Returns samples emitted. */
static uint32_t tx_packet(struct tx_mod *m, const uint8_t *f, int n, int txdelay_ms, tx_out_fn out, void *u)
{
    uint16_t c = 0xffff;
    for (int i = 0; i < n; i++) { c ^= f[i]; for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0x8408 : c >> 1; }
    c ^= 0xffff;
    int nflag = txdelay_ms * tx_baud / 8000 + 1; if (nflag < 4) nflag = 4;
    uint32_t before = 0; (void)before;
    for (int i = 0; i < nflag; i++) tx_byte_raw(m, 0x7e, out, u);
    int ones = 0;
    for (int i = 0; i < n + 2; i++) {
        uint8_t b = i < n ? f[i] : (uint8_t)(i == n ? c & 0xff : c >> 8);
        for (int k = 0; k < 8; k++) {
            int bit = (b >> k) & 1; tx_bit(m, bit, out, u);
            if (bit) { if (++ones == 5) { tx_bit(m, 0, out, u); ones = 0; } } else ones = 0;
        }
    }
    for (int i = 0; i < 3; i++) tx_byte_raw(m, 0x7e, out, u);
    return 0;
}
static void tx_mod_init(struct tx_mod *m, float fs, float amp) { m->fs = fs; m->ph = 0; m->amp = amp; m->spb_acc = 0; m->nrzi = 1; }

/* ---------------------------------------------------------------- position reports */
static char *tx_ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *tx_dig(char *p, int v, int n) { for (int i = n - 1; i >= 0; i--) { p[i] = (char)('0' + v % 10); v /= 10; } return p + n; }
/* "!DDMM.hhN/DDDMM.hhW>CCC/SSS/A=aaaaaa comment"; lat/lon micro-degrees; course < 0 = none; alt_m < -9000 = none */
static int tx_pos_plain(char *o, int32_t lat, int32_t lon, char symtab, char sym, int course, int kn, int alt_m, const char *cmt, int msg)
{
    char *p = o; *p++ = msg ? '=' : '!';
    int32_t a = lat < 0 ? -lat : lat; int d = a / 1000000; int hm = (int)((int64_t)(a - d * 1000000) * 6000 / 1000000);   /* 1/100 min */
    p = tx_dig(p, d, 2); p = tx_dig(p, hm / 100, 2); *p++ = '.'; p = tx_dig(p, hm % 100, 2); *p++ = lat < 0 ? 'S' : 'N';
    *p++ = symtab;
    a = lon < 0 ? -lon : lon; d = a / 1000000; hm = (int)((int64_t)(a - d * 1000000) * 6000 / 1000000);
    p = tx_dig(p, d, 3); p = tx_dig(p, hm / 100, 2); *p++ = '.'; p = tx_dig(p, hm % 100, 2); *p++ = lon < 0 ? 'W' : 'E';
    *p++ = sym;
    if (course >= 0) { p = tx_dig(p, course == 0 ? 360 : course, 3); *p++ = '/'; p = tx_dig(p, kn > 999 ? 999 : kn, 3); }
    if (alt_m > -9000) { int ft = (int)(alt_m * 3.28084f + (alt_m >= 0 ? 0.5f : -0.5f)); p = tx_ps(p, "/A="); if (ft < 0) { *p++ = '-'; p = tx_dig(p, -ft, 5); } else p = tx_dig(p, ft, 6); }
    if (cmt) p = tx_ps(p, cmt);
    *p = 0; return (int)(p - o);
}
static char *tx_b91(char *p, uint32_t v, int n) { for (int i = n - 1; i >= 0; i--) { p[i] = (char)(33 + v % 91); v /= 91; } return p + n; }
/* compressed "!/YYYYXXXX>csT" + "/A=" + comment (13 bytes for the position: less air time) */
static int tx_pos_comp(char *o, int32_t lat, int32_t lon, char symtab, char sym, int course, float kn, int alt_m, const char *cmt, int msg)
{
    char *p = o; *p++ = msg ? '=' : '!'; *p++ = symtab;
    p = tx_b91(p, (uint32_t)((90.0 - lat / 1e6) * 380926.0 + 0.5), 4);
    p = tx_b91(p, (uint32_t)((180.0 + lon / 1e6) * 190463.0 + 0.5), 4);
    *p++ = sym;
    if (course >= 0) {
        int c = (course % 360 + 2) / 4; if (c > 89) c = 0;
        int s = 0; float v = 1, bd = 1e9f;                          /* speed: nearest 1.08^s - 1 knots */
        for (int k = 0; k < 90; k++) { float d = v - 1 - kn; if (d < 0) d = -d; if (d < bd) { bd = d; s = k; } v *= 1.08f; }
        *p++ = (char)(33 + c); *p++ = (char)(33 + s); *p++ = (char)(33 + 0x20 + 0x18 + 0x02);   /* T: current, GPS, other */
    } else { *p++ = ' '; *p++ = 's'; *p++ = 'T'; }
    if (alt_m > -9000) { int ft = (int)(alt_m * 3.28084f + 0.5f); p = tx_ps(p, "/A="); if (ft < 0) { *p++ = '-'; p = tx_dig(p, -ft, 5); } else p = tx_dig(p, ft, 6); }
    if (cmt) p = tx_ps(p, cmt);
    *p = 0; return (int)(p - o);
}

/* ---------------------------------------------------------------- SmartBeaconing (HamHUD) */
struct sb_cfg { float fast_kmh, slow_kmh; int fast_s, slow_s, turn_min_deg, turn_slope, turn_time_s; };
static inline struct sb_cfg sb_default(void)
{   /* HamHUD / APRSdroid style defaults, speeds in km/h (turn slope in deg * mph, as everyone quotes it) */
    struct sb_cfg c = { 90.0f, 5.0f, 60, 1800, 28, 26, 30 }; return c;
}
struct sb_state { uint32_t last_ms; int last_course; uint8_t sent; };
/* 1 = beacon now. now_ms monotonic, kmh / course from the GPS (course < 0 unknown) */
static int sb_check(const struct sb_cfg *c, struct sb_state *s, uint32_t now_ms, float kmh, int course)
{
    if (!s->sent) return 1;
    uint32_t el = (now_ms - s->last_ms) / 1000;
    int rate;
    if (kmh <= c->slow_kmh) rate = c->slow_s;
    else if (kmh >= c->fast_kmh) rate = c->fast_s;
    else rate = (int)(c->fast_s * c->fast_kmh / kmh);
    if ((int)el >= rate) return 1;
    if (kmh > c->slow_kmh && course >= 0 && s->last_course >= 0 && (int)el >= c->turn_time_s) {   /* corner pegging */
        int d = course - s->last_course; if (d < 0) d = -d; if (d > 180) d = 360 - d;
        float mph = kmh / 1.609344f;
        if (d > c->turn_min_deg + (int)(c->turn_slope / mph)) return 1;
    }
    return 0;
}
static void sb_sent(struct sb_state *s, uint32_t now_ms, int course) { s->last_ms = now_ms; s->last_course = course; s->sent = 1; }
#endif
