/* secret.h - small secrets of B-ICAT apps (DTMF.APP's PIN in DTMF.KEY): the parse, a constant-time compare and a
 * wipe. A secret is read into RAM, compared, and wiped when the app ends; it is never shown, logged or written back.
 * Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. No algorithm source (a compare that does not stop at the first difference, so its time does not tell
 * how many digits were right).
 *   sc_pin(text, pin)   line 1 of the text: exactly 4 digits (blanks around allowed) -> pin[5]; 0, or -1 (pin "")
 *   sc_eq(a, b, n)      1 when the n bytes are equal; the time does not depend on where they differ
 *   sc_wipe(p, n)       zero n bytes (volatile, so the compiler keeps it)
 *   sc_line(text, k, out, max)   line k (1 = the first) without its CR / LF into out: its length, or -1 (no such line,
 *                       empty, or longer than max - 1; out "" then). DTMF.APP v1.1: line 2 of DTMF.KEY = the MQTT password */
#ifndef SECRET_H
#define SECRET_H
#include <stdint.h>
#define SC_FN static __attribute__((unused))

SC_FN void sc_wipe(void *p, unsigned n) { volatile uint8_t *v = (volatile uint8_t *)p; while (n--) *v++ = 0; }
SC_FN int sc_eq(const char *a, const char *b, int n)
{
    uint8_t d = 0;
    for (int i = 0; i < n; i++) d |= (uint8_t)(a[i] ^ b[i]);
    return d == 0;
}
SC_FN int sc_pin(const char *t, char *pin)
{
    int i = 0, n = 0;
    pin[0] = 0;
    while (t[i] == ' ' || t[i] == '\t') i++;
    while (t[i] >= '0' && t[i] <= '9') { if (n < 4) pin[n] = t[i]; n++; i++; }
    while (t[i] == ' ' || t[i] == '\t') i++;
    if (n != 4 || (t[i] && t[i] != '\r' && t[i] != '\n')) { sc_wipe(pin, 5); return -1; }
    pin[4] = 0;
    return 0;
}
SC_FN int sc_line(const char *t, int k, char *out, int max)
{
    out[0] = 0;
    for (int line = 1; *t; line++) {
        int n = 0; while (t[n] && t[n] != '\r' && t[n] != '\n') n++;
        if (line == k) {
            if (!n || n > max - 1) return -1;
            for (int i = 0; i < n; i++) out[i] = t[i];
            out[n] = 0; return n;
        }
        t += n; if (*t == '\r') t++; if (*t == '\n') t++;
    }
    return -1;
}
#endif
