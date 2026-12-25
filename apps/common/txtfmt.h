/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * txtfmt.h - number and text formatting for the screens of SAT, FOX, SCOUT and MORSE (no libc). No algorithm source.
 * Each call writes at p, NUL-terminates and returns the end (so calls chain):
 *   tf_s(p, "text")  tf_u(p, 123)  tf_i(p, -5)  tf_2(p, 7) -> "07"  tf_f(p, 12.345, 2) -> "12.35"  tf_pad(p, s, w)
 *   tf_mhz(p, 145800000, 5) -> "145.80000"  tf_hms(p, seconds of day) -> "12:34:56"  tf_hm(p, s) -> "12:34"
 *   tf_wrap(s, w): how many characters of s go on a line of w (cut at the last space; a word longer than w is cut). */
#ifndef APP_TXTFMT_H
#define APP_TXTFMT_H
#include <stdint.h>

static char *tf_s(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *tf_u(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *tf_i(char *p, int32_t v) { if (v < 0) { *p++ = '-'; return tf_u(p, (uint32_t)(-(v + 1)) + 1u); } return tf_u(p, (uint32_t)v); }
static char *tf_2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10u % 10u); *p++ = (char)('0' + v % 10u); *p = 0; return p; }
/* v with d decimals (0..6), rounded half away from zero; |v| * 10^d < 4e9 (larger values print 4294967295) */
static char *tf_f(char *p, double v, int d)
{
    static const uint32_t P[7] = { 1, 10, 100, 1000, 10000, 100000, 1000000 };
    if (d < 0) d = 0;
    if (d > 6) d = 6;
    int neg = v < 0; if (neg) v = -v;
    double x = v * P[d] + 0.5; uint32_t r = x < 4294967295.0 ? (uint32_t)x : 4294967295u;
    if (neg && r) *p++ = '-';
    uint32_t w = (uint32_t)((double)r / P[d]);                  /* no integer division by a variable on the A9      */
    while ((uint64_t)w * P[d] > r) w--;
    while ((uint64_t)(w + 1) * P[d] <= r) w++;
    p = tf_u(p, w);
    if (d) { *p++ = '.'; uint32_t f = r - w * P[d]; for (int k = d - 1; k >= 0; k--) { p[k] = (char)('0' + f % 10u); f /= 10u; } p += d; }
    *p = 0; return p;
}
/* Hz as MHz with d decimals (d <= 6) */
static char *tf_mhz(char *p, uint32_t hz, int d) { return tf_f(p, hz / 1e6, d); }
static char *tf_hms(char *p, uint32_t s) { s %= 86400u; p = tf_2(p, s / 3600u); *p++ = ':'; p = tf_2(p, s / 60u % 60u); *p++ = ':'; return tf_2(p, s % 60u); }
static char *tf_hm(char *p, uint32_t s) { s %= 86400u; p = tf_2(p, s / 3600u); *p++ = ':'; return tf_2(p, s / 60u % 60u); }
/* s, cut or padded with spaces to w characters */
static char *tf_pad(char *p, const char *s, int w) { int i = 0; for (; i < w && s[i]; i++) *p++ = s[i]; for (; i < w; i++) *p++ = ' '; *p = 0; return p; }
/* the first line of s on a line of w characters: its length (s + that, past the spaces, is the rest) */
static int tf_wrap(const char *s, int w)
{
    int n = 0, sp = -1;
    while (s[n] && n < w) { if (s[n] == ' ') sp = n; n++; }
    if (!s[n] || s[n] == ' ' || sp <= 0) return n;
    return sp;
}
static const char *tf_rest(const char *s, int n) { s += n; while (*s == ' ') s++; return s; }
#endif /* APP_TXTFMT_H */
