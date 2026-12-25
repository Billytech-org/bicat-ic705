/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none (settings form, B-ICAT API 9 forms).
 *
 * CWDXSET: the CWDX settings form (full screen, B-ICAT's form). Started by CWDX's SET button; SAVE writes CWDX.CFG
 * (lines of the file it does not know are kept), EXIT starts CWDX again. The last line, ABOUT, shows the ABOUT
 * screen. Keys: lo hi det sql maxch eng tag pitch spots alert scp trust pile (docs/manual, chapter "CW: CWDX"). */
#include "bicat.h"
#include "gfx.h"
#include "../common/about.h"

#define VERSION "1.1"
struct sk { const char *key, *label; uint8_t kind, max; const char *opts, *def; };
static const struct sk SK[] = {
    { 0, "DECODE WINDOW  (audio, Hz)", BICAT_FK_HEAD, 0, 0, 0 },
    { "lo", "Low edge (Hz)", BICAT_FK_NUM, 4, 0, "300" },
    { "hi", "High edge (Hz)", BICAT_FK_NUM, 4, 0, "2700" },
    { 0, "FINDING SIGNALS", BICAT_FK_HEAD, 0, 0, 0 },
    { "det", "Find threshold (dB)", BICAT_FK_NUM, 2, 0, "6" },
    { "sql", "Squelch (dB)", BICAT_FK_NUM, 2, 0, "12" },
    { "maxch", "Signals at once", BICAT_FK_NUM, 2, 0, "24" },
    { 0, "SELECTED SIGNAL", BICAT_FK_HEAD, 0, 0, 0 },
    { "eng", "Second decoder", BICAT_FK_OPT, 1, "NN|FIT|MF|OFF", "0" },
    { 0, "TAGS AND SCOPE", BICAT_FK_HEAD, 0, 0, 0 },
    { "tag", "Letters per tag", BICAT_FK_NUM, 2, 0, "12" },
    { "pitch", "CW pitch (Hz, empty: radio)", BICAT_FK_NUM, 4, 0, "" },
    { 0, "SPOTS", BICAT_FK_HEAD, 0, 0, 0 },
    { "spots", "CQ / TEST to SPOTS.TXT", BICAT_FK_OPT, 1, "Off|On", "1" },
    { 0, "CALLS AND PILE-UPS", BICAT_FK_HEAD, 0, 0, 0 },
    { "alert", "DX alert: the call", BICAT_FK_TEXT, 10, 0, "" },
    { "scp", "Call list MASTER.SCP", BICAT_FK_OPT, 1, "Off|On", "1" },
    { "trust", "Hide lanes of noise", BICAT_FK_OPT, 1, "Off|On", "1" },
    { "pile", "Pile-up line (PILE)", BICAT_FK_OPT, 1, "Off|On", "0" },
    { 0, "ABOUT", BICAT_FK_HEAD, 0, 0, 0 },
    { "", "About CWDX (touch)", BICAT_FK_OPT, 1, "-|-", "0" },
};
#define NSK (int)(sizeof SK / sizeof SK[0])
#define ABOUT_ROW (NSK - 1)
static const char *const ENGN[4] = { "NN", "FIT", "MF", "OFF" };
static char cin[1024], cout[1400], sv[NSK][12];
static struct bicat_field sf[NSK];

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int cfg_read(void) { int fd = icap_open("CWDX.CFG", ICAP_O_READ), n = 0; if (fd >= 0) { n = icap_read(fd, cin, sizeof cin - 1); icap_close(fd); } if (n < 0) n = 0; cin[n] = 0; return n; }
static int keyat(const char *l, int e, const char *k) { int j = 0; while (k[j] && l[j] == k[j]) j++; return !k[j] && j < e && l[j] == '='; }
static int is_key(int i) { return SK[i].key && SK[i].key[0]; }

static void cfg_get(int n)
{
    for (int i = 0; i < NSK; i++) {
        int k = 0; sv[i][0] = 0;
        if (SK[i].def) { for (; SK[i].def[k]; k++) sv[i][k] = SK[i].def[k]; sv[i][k] = 0; }
        if (!is_key(i)) continue;
        for (int a = 0; a < n; ) {
            int e = a; while (e < n && cin[e] != '\n') e++;
            if (keyat(cin + a, e - a, SK[i].key)) {
                int v = a + slen(SK[i].key) + 1, o = 0;
                while (v < e && cin[v] != '\r' && cin[v] != ' ' && o < SK[i].max && o < 11) sv[i][o++] = cin[v++];
                sv[i][o] = 0;
                if (SK[i].kind == BICAT_FK_OPT && SK[i].key[0] == 'e')       /* eng=NN|FIT|MF|OFF -> option index   */
                    for (int j = 0; j < 4; j++) { const char *x = ENGN[j]; int m = 0; while (x[m] && x[m] == cin[a + 4 + m]) m++;
                        if (!x[m] && (a + 4 + m >= e || cin[a + 4 + m] == '\r')) { sv[i][0] = (char)('0' + j); sv[i][1] = 0; } }
            }
            a = e + 1;
        }
    }
}

static int put_val(int i, int o)                         /* "key=value\r" of field i into cout at o           */
{
    for (const char *k = SK[i].key; *k; ) cout[o++] = *k++;
    cout[o++] = '=';
    if (SK[i].key[0] == 'e' && SK[i].kind == BICAT_FK_OPT) { int j = sv[i][0] - '0'; for (const char *v = ENGN[j >= 0 && j < 4 ? j : 0]; *v; ) cout[o++] = *v++; }
    else for (const char *v = sv[i]; *v; ) cout[o++] = *v++;
    cout[o++] = '\r';
    return o;
}

static int cfg_put(void)
{
    int n = cfg_read(), o = 0; uint8_t done[NSK] = { 0 };
    for (int a = 0; a < n && o < (int)sizeof cout - 48; ) {          /* known keys replaced in place, others kept     */
        int e = a; while (e < n && cin[e] != '\n') e++;
        int hit = -1; for (int i = 0; i < NSK; i++) if (is_key(i) && keyat(cin + a, e - a, SK[i].key)) { hit = i; break; }
        if (hit >= 0) { if (!done[hit]) { o = put_val(hit, o); cout[o++] = '\n'; done[hit] = 1; } }
        else if (e > a || e < n) { for (int j = a; j < e; j++) cout[o++] = cin[j]; if (e < n) cout[o++] = '\n'; }
        a = e + 1;
    }
    if (o && cout[o - 1] != '\n') cout[o++] = '\n';
    for (int i = 0; i < NSK && o < (int)sizeof cout - 24; i++) if (is_key(i) && !done[i]) { o = put_val(i, o); cout[o++] = '\n'; }
    int fd = icap_open("CWDX.CFG", ICAP_O_WRITE);
    if (fd < 0) return -1;
    int w = icap_write(fd, cout, (uint32_t)o); icap_close(fd);
    return w == o ? 0 : -1;
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    struct bicat_gfx g;
    if (!bicat_present() || bicat_screen_open(&g) != 0) {
        icap_set_line(0, "CWDXSET: needs B-ICAT (forms, API 9) and t2exec=1");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    struct gfx_surf s = { g.px, g.w, g.h, g.stride };
    cfg_get(cfg_read());
    for (int i = 0; i < NSK; i++) { sf[i].label = SK[i].label; sf[i].val = sv[i]; sf[i].max = SK[i].max; sf[i].kind = SK[i].kind; sf[i].rsv = 0; sf[i].opts = SK[i].opts; }
    struct bicat_form f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    f.title = "CWDX SETTINGS"; f.fld = sf; f.n = (uint8_t)NSK; f.sel = 1;
    char about_was = sv[ABOUT_ROW][0];
    for (;;) {
        int r = bicat_form_poll(&f);
        if (sv[ABOUT_ROW][0] != about_was) {                             /* the ABOUT line was touched            */
            sv[ABOUT_ROW][0] = about_was;
            static const char *const L[] = { "Settings of CWDX, the multi-signal", "CW decoder: decode window, finding",
                                             "threshold, squelch, signals at once,", "second decoder, tags, CW pitch, spots.",
                                             "SAVE writes CWDX.CFG; EXIT: CWDX." };
            about_show(&s, "CWDXSET", VERSION, "cwdx", L, 6);
            f.redraw = 1;
        }
        if (r == BICAT_FORM_SAVE) { if (cfg_put() == 0) f.status = "saved: CWDX.CFG"; else { f.status = "SD card: not saved"; f.dirty = 1; } }
        if (r == BICAT_FORM_EXIT || icap_should_stop()) break;
        icap_sleep_ms(20);
    }
    bicat_screen_close();
    if (!icap_should_stop()) bicat_app_start("CWDX.APP");                 /* back to CWDX, with the new settings   */
    return 0;
}
