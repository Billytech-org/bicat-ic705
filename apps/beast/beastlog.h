/* BillyBEAST position log and GPX export.  Included by beast.c after its helpers.
 *   LOGS\Pyymmdd.CSV   one line per position heard (and your own every minute while you move):
 *                      hh:mm:ss,CALL,lat,lon,alt_m,kmh,course,symbol   (lat / lon decimal degrees, radio clock)
 *   LOGS\<call>.GPX    a station's track of today (GPX 1.1: Google Earth, Garmin BaseCamp, OsmAnd, ...)
 * Lines are collected in RAM (never written from the decoder's callback) and flushed by pl_service every minute.
 * SPDX-License-Identifier: MIT */
static int pl_n;                                                   /* PL: D->PL_ (beast.c struct db) */
static char *p_e6(char *p, int32_t v)                              /* micro-degrees -> "-118.243700" */
{
    if (v < 0) { *p++ = '-'; v = -v; }
    p = pu(p, (uint32_t)v / 1000000u); *p++ = '.'; uint32_t f = (uint32_t)v % 1000000u;
    for (uint32_t d = 100000; d; d /= 10) *p++ = (char)('0' + f / d % 10);
    *p = 0; return p;
}
static void pl_name(char *o, char kind, const char *ext)          /* LOGS\Pyymmdd.CSV */
{
    struct icap_time t; char *p = ps(o, "LOGS\\"); *p++ = kind;
    if (icap_clock_now(&t) == 0) { p = pu2(p, (uint32_t)(t.year % 100)); p = pu2(p, t.mon); p = pu2(p, t.day); } else p = ps(p, "000000");
    ps(p, ext);
}
static void pl_flush(void)
{
    if (!pl_n) return;
    char fn[24]; pl_name(fn, 'P', ".CSV");
    int fd = icap_open(fn, ICAP_O_WRITE | BICAT_O_APPEND); if (fd >= 0) { icap_write(fd, PL, (uint32_t)pl_n); icap_close(fd); }
    pl_n = 0;
}
static void pl_add(const char *call, int32_t lat, int32_t lon, int alt, int kmh, int course, char sym)   /* safe in the callback */
{
    char l[96], *p = l; struct icap_time t;
    if (icap_clock_now(&t) == 0) { p = pu2(p, t.hour); *p++ = ':'; p = pu2(p, t.min); *p++ = ':'; p = pu2(p, t.sec); } else p = ps(p, "--:--:--");
    *p++ = ','; p = ps(p, call); *p++ = ','; p = p_e6(p, lat); *p++ = ','; p = p_e6(p, lon); *p++ = ',';
    p = pi(p, alt); *p++ = ','; p = pi(p, kmh); *p++ = ','; p = pi(p, course); *p++ = ','; *p++ = sym ? sym : '/'; *p++ = '\r'; *p++ = '\n';
    int n = (int)(p - l); if (pl_n + n > (int)sizeof PL) return;      /* full until the next flush: drop (rare) */
    for (int i = 0; i < n; i++) PL[pl_n + i] = l[i]; pl_n += n;
}
static void pl_service(void)                                       /* main loop: flush each minute, own position */
{
    static uint32_t last, own_t; static int32_t own_la, own_lo; uint32_t now = icap_ticks();
    if (my_fix && mycall[0] && !rt_sim_on() && now - own_t > 60000) {
        float km; int b; gc(own_la, own_lo, my_lat, my_lon, &km, &b);
        if (!own_t || km > 0.03f) { pl_add(mycall, my_lat, my_lon, 0, (int)(my_kmh + 0.5f), my_crs, C.sym[1]); own_la = my_lat; own_lo = my_lon; }
        own_t = now;
    }
    if (pl_n > (int)sizeof PL - 120 || (pl_n && now - last > 60000)) { pl_flush(); last = now; }
}
/* GPX of one station's track today, from LOGS\Pyymmdd.CSV; returns points written (-1: no log) */
static int pl_gpx(const char *call, char *msg, int mn)
{
    pl_flush();
    char fn[24], gn[24]; pl_name(fn, 'P', ".CSV");
    int in = icap_open(fn, ICAP_O_READ); if (in < 0) { scpy(msg, "no position log today", mn); return -1; }
    char *g = ps(gn, "LOGS\\"); int k = 0; for (int i = 0; call[i] && k < 8; i++) if (call[i] != '-') g[k++] = call[i]; g[k] = 0; ps(g + k, ".GPX");
    int out = icap_open(gn, ICAP_O_WRITE); if (out < 0) { icap_close(in); scpy(msg, "cannot write the GPX file", mn); return -1; }
    struct icap_time t; char date[12] = "2000-01-01";
    if (icap_clock_now(&t) == 0) { char *p = pu(date, t.year); *p++ = '-'; p = pu2(p, t.mon); *p++ = '-'; p = pu2(p, t.day); *p = 0; }
    char ob[512]; int on = 0, pts = 0;                                  /* on the stack (20 KB): bss is tight */
    #define GPXW(s) do { const char *s_ = (s); while (*s_) { if (on == (int)sizeof ob) { icap_write(out, ob, (uint32_t)on); on = 0; } ob[on++] = *s_++; } } while (0)
    GPXW("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n<gpx version=\"1.1\" creator=\"BillyBEAST\" xmlns=\"http://www.topografix.com/GPX/1/1\">\r\n<trk><name>");
    GPXW(call); GPXW(" "); GPXW(date); GPXW("</name><trkseg>\r\n");
    char *buf = scratch; int keep = 0, n, cl = 0; while (call[cl]) cl++;
    for (;;) {
        int r = icap_read(in, buf + keep, 2048); if (r < 0) r = 0; n = keep + r; int a = 0;
        for (int e = 0; e < n; e++) {
            if (buf[e] != '\n') continue;
            /* hh:mm:ss,CALL,lat,lon,alt,... */
            const char *L = buf + a; int len = e - a; a = e + 1;
            if (len < 20 || L[8] != ',') continue;
            int j = 0; while (j < cl && L[9 + j] == call[j]) j++;
            if (j != cl || L[9 + cl] != ',') continue;
            const char *la = L + 10 + cl, *lo = la; while (*lo != ',' && lo < L + len) lo++; lo++;
            const char *al = lo; while (*al != ',' && al < L + len) al++; al++;
            const char *ae = al; while (*ae != ',' && ae < L + len) ae++;
            char tb[80], *p = ps(tb, "<trkpt lat=\""); p = pn(p, la, (int)(lo - 1 - la)); p = ps(p, "\" lon=\""); p = pn(p, lo, (int)(al - 1 - lo));
            p = ps(p, "\"><ele>"); p = pn(p, al, (int)(ae - al)); p = ps(p, "</ele><time>"); GPXW(tb);
            p = ps(tb, date); *p++ = 'T'; p = pn(p, L, 8); ps(p, "</time></trkpt>\r\n"); GPXW(tb); pts++;
            audio_pump();
        }
        if (!r) break;                                               /* end of the file (a last line without CR LF is dropped) */
        keep = n - a; if (keep > 256) keep = 0;                      /* an endless line: drop */
        for (int i = 0; i < keep; i++) buf[i] = buf[a + i];
    }
    GPXW("</trkseg></trk>\r\n</gpx>\r\n"); icap_write(out, ob, (uint32_t)on);
    icap_close(out); icap_close(in);
    #undef GPXW
    char *p = ps(msg, gn + 5); p = ps(p, ": "); p = pu(p, (uint32_t)pts); ps(p, " points (LOGS folder)");
    return pts;
}
