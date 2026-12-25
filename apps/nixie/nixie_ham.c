/* NIXIE HAM face renderer (see nixie_ham.h). SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "nixie_ham.h"
#include "nxmoon.h"

#define TS 7                               /* tube scale: 28 x 50 px                                            */
static const int TX[6] = { 10, 40, 79, 109, 148, 178 }, CX[2] = { 69, 138 };
#define TY 22
#define MAP_Y 84                           /* the mini map: 240 x 120 at (0, 84)                                */
#define PX 248                             /* the right panel                                                   */
static int shown[12] = { -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2 }, colon = -1, last_min = -1;

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static char *two(char *p, int v) { p[0] = (char)('0' + v / 10 % 10); p[1] = (char)('0' + v % 10); return p + 2; }
static char *hm(char *p, int m) { m = (m % 1440 + 1440) % 1440; p = two(p, m / 60); *p++ = ':'; return two(p, m % 60); }
static char *dec1(char *p, double v)       /* one decimal: "-12.3" */
{
    int t = (int)(v * 10.0 + (v < 0 ? -0.5 : 0.5));
    if (t < 0) { *p++ = '-'; t = -t; }
    p = pu(p, (uint32_t)(t / 10)); *p++ = '.'; *p++ = (char)('0' + t % 10); return p;
}
static char *off_txt(char *p, int m)       /* "UTC-6", "UTC+5:30" */
{
    p = ps(p, "UTC"); *p++ = m < 0 ? '-' : '+'; if (m < 0) m = -m;
    p = pu(p, (uint32_t)(m / 60)); if (m % 60) { *p++ = ':'; p = two(p, m % 60); }
    return p;
}
static const char *const DAY[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
static const char *const MON[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
static char *date(char *p, int32_t day)
{
    int y, m, d; nx_civil(day, &y, &m, &d);
    p = ps(p, DAY[((day + 6) % 7 + 7) % 7]); *p++ = ' '; p = pu(p, (uint32_t)d); *p++ = ' '; p = ps(p, MON[m - 1]); *p++ = ' ';
    return pu(p, (uint32_t)y);
}
static const char *const PHASE[8] = { "new moon", "waxing crescent", "first quarter", "waxing gibbous", "full moon",
                                       "waning gibbous", "last quarter", "waning crescent" };

/* the next rise and set after now (minutes from 00:00 UTC of day; -1e9 = none in the next two days) */
static void next_sun(int32_t day, double now, double lat, double lon, double *rise, double *set)
{
    *rise = *set = -1e9;
    for (int k = 0; k <= 2; k++) {
        double r, s; if (nx_sun_event(day + k, lat, lon, -0.833, &r, &s) != 0) continue;
        r += 1440.0 * k; s += 1440.0 * k;
        if (*rise < -1e8 && r > now) *rise = r;
        if (*set < -1e8 && s > now) *set = s;
    }
}
static void next_moon(int32_t day, double now, double lat, double lon, double *rise, double *set)
{
    *rise = *set = -1e9;
    for (int k = 0; k <= 2; k++) {               /* (a day can have no moonrise: three days) */
        double r, s; nx_moon_event(day + k, lat, lon, &r, &s);
        if (r >= 0 && *rise < -1e8 && r + 1440.0 * k > now) *rise = r + 1440.0 * k;
        if (s >= 0 && *set < -1e8 && s + 1440.0 * k > now) *set = s + 1440.0 * k;
    }
}
static char *event(char *p, const char *what, double t, int off)
{
    p = ps(p, what);
    if (t < -1e8) return ps(p, " --:--");
    *p++ = ' '; return hm(p, (int)(t + 0.5) + off);
}
static void put(struct gfx_surf *s, int x, int y, gfx_px c) { if (x >= 0 && x < s->w && y >= 0 && y < s->h) s->px[y * s->stride + x] = c; }
static int isq(int v) { int r = 0; while ((r + 1) * (r + 1) <= v) r++; return r; }
static void moon_pic(struct gfx_surf *s, int cx, int cy, int r, const struct nx_phase *ph)   /* lit side: waxing right */
{
    gfx_px lit = GFX_ARGB(0xff, 0xf0, 0xf0, 0xe0), dark = GFX_ARGB(0xff, 0x30, 0x30, 0x38), rim = GFX_ARGB(0xff, 0x60, 0x60, 0x68);
    int k = (int)(ph->illum * 1000.0 + 0.5);
    for (int y = -r; y <= r; y++) {
        int w = isq(r * r - y * y);
        for (int x = -w; x <= w; x++) {
            int xs = ph->waxing ? x : -x;               /* lit when xs >= w (1 - 2k) */
            put(s, cx + x, cy + y, xs * 1000 >= w * (1000 - 2 * k) ? lit : dark);
        }
        put(s, cx - w - 1, cy + y, rim); put(s, cx + w + 1, cy + y, rim);
    }
}

void nx_ham_draw(struct gfx_surf *gs, struct nx_surf *s, const struct nx_ham_in *in, int full)
{
    gfx_px bg = nx_bg(), fg = GFX_ARGB(0xff, 0xf0, 0xe8, 0xd8), dim = GFX_ARGB(0xff, 0xa8, 0xa0, 0x98),
           hd = GFX_ARGB(0xff, 0xff, 0xb2, 0x5c), line = GFX_ARGB(0xff, 0x40, 0x38, 0x30);
    if (full) { nx_clear(s, bg); for (int i = 0; i < 12; i++) shown[i] = -2; colon = -1; last_min = -1; }
    int ls = in->utc_sod + in->loc_off * 60; int32_t ld = in->utc_day;
    while (ls < 0) { ls += 86400; ld--; }
    while (ls >= 86400) { ls -= 86400; ld++; }
    int d[12] = { in->utc_sod / 36000, in->utc_sod / 3600 % 10, in->utc_sod / 600 % 6, in->utc_sod / 60 % 10, in->utc_sod % 60 / 10, in->utc_sod % 10,
                  ls / 36000, ls / 3600 % 10, ls / 600 % 6, ls / 60 % 10, ls % 60 / 10, ls % 10 };
    for (int i = 0; i < 12; i++) if (d[i] != shown[i]) { nx_tube(s, TX[i % 6] + (i >= 6 ? 240 : 0), TY, d[i], TS); shown[i] = d[i]; }
    int c = !(in->utc_sod & 1);
    if (c != colon) { for (int k = 0; k < 4; k++) nx_colon(s, CX[k & 1] + (k >= 2 ? 240 : 0), TY, c, TS); colon = c; }
    if (in->utc_sod / 60 == last_min) return;
    last_min = in->utc_sod / 60;
    char b[64], *p;
    /* headers: UTC and the local date */
    gfx_fill(gs, 0, 0, 480, 18, bg);
    p = ps(b, "UTC  "); p = date(p, in->utc_day); *p = 0; gfx_text(gs, 6, 1, b, GFX_FONT_S, hd);
    p = ps(b, "LOCAL "); if (in->loc_abbr && in->loc_abbr[0]) { p = ps(p, in->loc_abbr); *p++ = ' '; } *p++ = ' '; p = date(p, ld); *p = 0;
    gfx_text(gs, 246, 1, b, GFX_FONT_S, hd);
    gfx_fill(gs, 0, 80, 480, 2, line);
    /* the Sun and the Moon */
    double now = in->utc_sod / 60.0;
    struct nx_sun su; nx_sun_at(&su, in->utc_day, (double)in->utc_sod);
    struct nx_moon mo; nx_moon_at(&mo, in->utc_day, (double)in->utc_sod);
    struct nx_phase ph; nx_moon_phase(&mo, &su, &ph);
    if (in->map) {
        in->map->sun = su; in->map->moon = 1; in->map->moon_lat = mo.sl_lat; in->map->moon_lon = mo.sl_lon;
        in->map->own = in->own; in->map->own_lat = in->lat; in->map->own_lon = in->lon;
        nx_map_mini(gs, 0, MAP_Y, in->map);
    } else gfx_fill(gs, 0, MAP_Y, NX_MINI_W, NX_MINI_H, GFX_ARGB(0xff, 0x14, 0x22, 0x34));
    gfx_fill(gs, PX - 4, MAP_Y, 480 - PX + 4, 168, bg);
    int y = MAP_Y, o = in->loc_off;
    gfx_text(gs, PX, y, "SUN", GFX_FONT_S, hd);
    gfx_text(gs, PX, y + 52, "MOON", GFX_FONT_S, hd);
    if (in->own) {
        double r, st, az; next_sun(in->utc_day, now, in->lat, in->lon, &r, &st);
        p = event(b, "rise", r, o); p = event(ps(p, "  "), "set", st, o); *p = 0; gfx_text(gs, PX + 40, y, b, GFX_FONT_S, fg);
        double el = nx_altaz(su.ss_lat, su.ss_lon, in->lat, in->lon, &az);
        p = ps(b, "elev "); p = dec1(p, el); p = ps(p, "  az "); p = pu(p, (uint32_t)((int)(az + 0.5) % 360)); *p = 0;
        gfx_text(gs, PX + 40, y + 17, b, GFX_FONT_S, dim);
        double cr, cs; int e = nx_sun_event(in->utc_day, in->lat, in->lon, -6.0, &cr, &cs);
        if (e == 0) { p = ps(b, "civil "); p = hm(p, (int)(cr + 0.5) + o); *p++ = '-'; p = hm(p, (int)(cs + 0.5) + o); *p = 0; }
        else ps(b, e > 0 ? "no night today" : "no daylight today")[0] = 0;
        gfx_text(gs, PX + 40, y + 34, b, GFX_FONT_S, dim);
        next_moon(in->utc_day, now, in->lat, in->lon, &r, &st);
        p = event(b, "rise", r, o); p = event(ps(p, "  "), "set", st, o); *p = 0; gfx_text(gs, PX + 40, y + 86, b, GFX_FONT_S, fg);
        el = nx_moon_alt(&mo, in->lat, in->lon, &az);
        p = ps(b, "elev "); p = dec1(p, el); p = ps(p, "  az "); p = pu(p, (uint32_t)((int)(az + 0.5) % 360)); *p = 0;
        gfx_text(gs, PX + 40, y + 103, b, GFX_FONT_S, dim);
    } else {
        gfx_text(gs, PX + 40, y, "no position:", GFX_FONT_S, dim);
        gfx_text(gs, PX + 40, y + 17, "GPS or locator", GFX_FONT_S, dim);
    }
    p = ps(b, PHASE[nx_phase_name(&ph)]); *p = 0; gfx_text(gs, PX + 40, y + 52, b, GFX_FONT_S, fg);
    p = pu(b, (uint32_t)(ph.illum * 100.0 + 0.5)); p = ps(p, "% lit  "); p = dec1(p, ph.age); p = ps(p, " d"); *p = 0;
    gfx_text(gs, PX + 40, y + 69, b, GFX_FONT_S, dim);
    moon_pic(gs, 466, y + 58, 12, &ph);
    /* the station and where the local time comes from */
    gfx_fill(gs, 0, 206, 480, 46, bg);
    gfx_fill(gs, 0, 205, 480, 1, line);
    p = ps(b, "DE ");
    p = ps(p, in->call && in->call[0] ? in->call : "(no call)");
    if (in->grid && in->grid[0]) { *p++ = ' '; *p++ = ' '; p = ps(p, in->grid); }
    if (in->own) {
        *p++ = ' '; *p++ = ' '; double la = in->lat, lo = in->lon;
        p = dec1(p, la < 0 ? -la : la); *p++ = la < 0 ? 'S' : 'N'; *p++ = ' '; p = dec1(p, lo < 0 ? -lo : lo); *p++ = lo < 0 ? 'W' : 'E';
        p = ps(p, in->gps ? " (GPS)" : " (locator)");
    }
    *p = 0; gfx_text(gs, 6, 210, b, GFX_FONT_S, fg);
    p = ps(b, "local "); p = off_txt(p, o);
    p = ps(p, in->loc_src == 1 ? " from the position" : in->loc_src == 2 ? " at sea (nautical)" : " (offset set by hand)"); *p = 0;
    gfx_text(gs, 6, 230, b, GFX_FONT_S, dim);
    const char *h = "hold: settings"; gfx_text(gs, 480 - 6 - gfx_text_w(h, GFX_FONT_S), 230, h, GFX_FONT_S, dim);
}
