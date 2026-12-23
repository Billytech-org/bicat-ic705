/* The shared ABOUT screen of the B-ICAT apps (owner, 2026-11-29: an ABOUT in each app, with a QR code to that
 * app's manual page). Opened the same way in every app: touch the title bar. Full screen (the app's open screen):
 *   left: the app's name and version, its lines of text, "B-ICAT app" and the manual's address;
 *   right: the QR code of https://billytech.org/ham/icom/ic705/<page> (qr.h, version 3, 4 px modules); text lines up to 39 characters.
 * Any touch or EXIT returns; the caller redraws its own screen.
 *   about_show(&surf, "NIXIE", "0.2", "nixie", lines, nlines);
 * Header-only, no libc. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef APP_ABOUT_H
#define APP_ABOUT_H
#include "bicat.h"
#include "gfx.h"
#include "qr.h"

#define ABOUT_URL "https://billytech.org/ham/icom/ic705/"
static void about_show(struct gfx_surf *s, const char *name, const char *ver, const char *page, const char *const *lines, int n)
{
    char url[80], *p = url; const char *b = ABOUT_URL;
    while (*b) *p++ = *b++;
    while (*page && p < url + sizeof url - 1) *p++ = *page++;
    *p = 0;
    gfx_px bg = GFX_ARGB(0xff, 0x10, 0x14, 0x18), acc = GFX_ARGB(0xff, 0xff, 0x9a, 0x2e), txt = GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0),
           dim = GFX_ARGB(0xff, 0x98, 0xa0, 0xa8);
    gfx_fill(s, 0, 0, s->w, s->h, bg);
    gfx_fill(s, 0, 0, s->w, 20, GFX_ARGB(0xff, 0x20, 0x28, 0x30)); gfx_hline(s, 0, 19, s->w, acc);
    char t[48]; p = t; for (const char *q = "ABOUT "; *q; ) *p++ = *q++;
    for (const char *q = name; *q && p < t + 40; ) *p++ = *q++;
    *p = 0;
    gfx_text(s, 6, 2, t, GFX_FONT_S, acc);
    gfx_text(s, 8, 28, name, GFX_FONT_L, txt);
    p = t; for (const char *q = "version "; *q; ) *p++ = *q++;
    for (const char *q = ver; *q && p < t + 40; ) *p++ = *q++;
    *p = 0;
    gfx_text(s, 8, 54, t, GFX_FONT_S, dim);
    int y = 78;
    for (int i = 0; i < n && y < 192; i++, y += 17) gfx_text(s, 8, y, lines[i], GFX_FONT_S, txt);
    gfx_text(s, 8, 200, "B-ICAT app - Billy's ICOM Control", GFX_FONT_S, dim);
    gfx_text(s, 8, 217, "and Automation Toolkit", GFX_FONT_S, dim);
    gfx_text(s, 8, 234, url + 8, GFX_FONT_S, acc);                     /* without "https://"                  */
#ifdef QR_STACK                                                        /* big-stack apps: 3.3 KB on the stack   */
    uint8_t m[QR_MAX * QR_MAX];
#else
    static uint8_t m[QR_MAX * QR_MAX];
#endif
    int qn = qr_encode(url, m);
    if (qn) { int sc = 4, sz = (qn + 8) * sc; if (sz > 160) { sc = 160 / (qn + 8); sz = (qn + 8) * sc; }
              qr_draw(s, s->w - sz - 8, 26, m, qn, sc);
              gfx_text(s, s->w - sz - 8 + (sz - gfx_text_w("manual", GFX_FONT_S)) / 2, 30 + sz, "manual", GFX_FONT_S, dim); }
    bicat_screen_present();
    struct bicat_input e; int armed = 0;                               /* the press that opened it is not reused */
    for (;;) {                                                         /* any touch or EXIT returns             */
        if (icap_should_stop()) return;
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) return;
            if (e.type == BICAT_IN_CHAR && (e.code == 0x1b || e.code == 0x0d)) return;
            if (e.type == BICAT_IN_TOUCH_DOWN) armed = 1;
            if (e.type == BICAT_IN_TOUCH_UP && armed) return;          /* a new touch, on release               */
        }
        icap_sleep_ms(30);
    }
}
#endif
