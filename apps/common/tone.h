/* Phase-continuous tone generator for B-ICAT TX apps: 8 kHz s16 into tx_write, with sub-sample timing (durations
 * accumulate exactly, so SSTV lines do not drift). Header-only, no libm. SPDX-License-Identifier: MIT (c) 2026 Hellbilly */
#ifndef TONE_H
#define TONE_H
#include "bicat.h"                 /* the app interface: app_api.h (BICAT_OWN_API) or icap.h */
#define TONE_FS 8000
static int16_t tn_sin[1024];
static uint32_t tn_phase;                 /* 32-bit phase accumulator                                   */
static double tn_carry;                   /* fractional samples owed                                    */
static int16_t tn_buf[256]; static int tn_n;
static int tn_abort;                      /* set by the app (STOP, PTT, should_stop)                    */
static int (*tn_poll)(void);              /* called between writes: return 1 to abort                   */

static void tn_init(void)
{   /* sine by rotation (no libm): s[k] = sin(2 pi k / 1024) */
    double c = 0.99998117528260111, s = 0.0061358846491544753, x = 1.0, y = 0.0;   /* cos/sin(2 pi / 1024) */
    for (int k = 0; k < 1024; k++) { tn_sin[k] = (int16_t)(y * 26000.0); double nx = x * c - y * s; y = x * s + y * c; x = nx; }
    tn_phase = 0; tn_carry = 0; tn_n = 0; tn_abort = 0;
}
static void tn_flush(void)
{
    int k = 0;
    while (k < tn_n && !tn_abort) {
        int w = icap_tx_write(tn_buf + k, tn_n - k);
        if (w < 0) { tn_abort = 1; break; }
        k += w;
        if (k < tn_n) { if (tn_poll && tn_poll()) tn_abort = 1; else icap_sleep_ms(10); }
    }
    tn_n = 0;
}
static void tn_out(int16_t v) { tn_buf[tn_n++] = v; if (tn_n == 256) tn_flush(); }
/* tone of f Hz (0 = silence) for ms milliseconds, amplitude amp (0..1) */
static void tn_tone(double f, double ms, double amp)
{
    double ns = ms * (TONE_FS / 1000.0) + tn_carry;
    int n = (int)ns; tn_carry = ns - n;
    uint32_t inc = (uint32_t)(f * (4294967296.0 / TONE_FS));
    int a = (int)(amp * 32768.0);
    for (int i = 0; i < n && !tn_abort; i++) { tn_out((int16_t)((tn_sin[tn_phase >> 22] * a) >> 15)); tn_phase += inc; }
}
#endif
