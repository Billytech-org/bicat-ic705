/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * DXCLUS - B-ICAT DX cluster client (v1.1: PROP page, G46; v1.0, docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G30). Full screen, two pages:
 *   SPOTS  the spots of a DX Spider / AR-Cluster / CC Cluster node over the radio's Wi-Fi (B-ICAT's TCP client, API
 *          13), newest first: time, frequency, call, mode (a guess from the band plan ends in '?'), spotter, comment.
 *          BAND (every band, the radio's band, or one band) and MODE (all, CW, phone, data) filter them; a touch on a
 *          spot tunes the radio (B-ICAT's tune service, BICAT_CAP_TUNE: CW and phone spots the frequency only, the
 *          mode stays; FT8 / FT4 spots their calling frequency in USB-D). Never while transmitting (B-ICAT refuses).
 *   PROP   OUR OWN band estimate (Good / Fair / Poor by day and night, 80-10 m) from the SFI, A and K of the
 *          node's WWV lines (apps/common/propest.h: ITU-R P.371 / P.1239 and stated own constants), labelled as an
 *          estimate; the last values are kept in SOLAR.TXT on the card (shown at the next start; NIXIE may read it).
 *   SETUP  the node (host, port), the login call (empty: yours), one SHOW / SET command sent after the login, tune
 *          on touch, connect at start, how long a spot is kept; SAVE writes DXCLUS.CFG (also the setup wizard's).
 * DXCLUS never sends a spot or a message: the login, the one SHOW / SET command, telnet refusals, nothing else. It
 * never transmits. Algorithm sources: apps/dxclus/dxspot.h, apps/common/kvstr.h. */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/osk.h"
#include "dxspot.h"
#include "../common/kvstr.h"
#include "../common/propest.h"

void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
#define VERSION "1.1"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_FLD  GFX_ARGB(0xff, 0x1c, 0x22, 0x2a)
#define C_FOC  GFX_ARGB(0xff, 0x00, 0xbb, 0xff)
#define C_OK   GFX_ARGB(0xff, 0x50, 0xd0, 0x70)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define C_GO   GFX_ARGB(0xff, 0x20, 0x90, 0x40)
#define C_RED  GFX_ARGB(0xff, 0x80, 0x28, 0x20)
#define KY 140
#define KH 110
#define ROWS 11

/* ---------------------------------------------------------------- DXCLUS.CFG (tools/cfgschema.py DXCLUS, the drift test reads this table) */
static const struct kvs_ck DX_CK[] = {
    { "host", 't', "", 0, 39, "" },
    { "port", 'i', "7300", 1, 65535, "" },
    { "login", 't', "", 0, 11, "" },
    { "cmd", 't', "sh/dx 30", 0, 39, "" },
    { "band", 'c', "radio", 0, 0, "all radio 160m 80m 60m 40m 30m 20m 17m 15m 12m 10m 6m 2m 70cm" },
    { "mode", 'c', "all", 0, 0, "all cw ph dg" },
    { "age", 'i', "30", 0, 240, "" },
    { "tune", 'c', "1", 0, 0, "0 1" },
    { "auto", 'c', "0", 0, 0, "0 1" },
};
enum { K_HOST, K_PORT, K_LOGIN, K_CMD, K_BAND, K_MODE, K_AGE, K_TUNE, K_AUTO, K_N };
static char V[K_N][KVS_VMAX];
static char cfgb[512];

enum { PG_SPOTS, PG_SET, PG_PROP };
enum { F_HOST, F_PORT, F_LOGIN, F_CMD, F_NF };
static struct view VW; static struct gfx_surf S;
static struct dx_store D; static struct dx_stream T;
static int page, foc = F_HOST, dirty = 1, top, band_i, mode_i;
static char fld[F_NF][KVS_VMAX];
static const uint8_t FMAX[F_NF] = { 39, 5, 11, 39 };
static char msg[64]; static int msg_bad; static uint32_t msg_t;
static char me[12];
/* the connection: 0 off, 1 waiting for the login prompt, 2 logged in (the command still to send), 3 streaming */
static int st, h = -1, want, nlines; static uint32_t t_st, t_retry, t_draw;

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static void say(const char *a, const char *b, int bad) { char *p = ps(msg, a); if (b) ps(p, b); msg_bad = bad; msg_t = icap_ticks(); dirty = 1; }
static void vf(const char *name, char *out, int max)
{
    int fd = icap_open(name, ICAP_O_READ), n = 0; out[0] = 0;
    if (fd >= 0) { n = icap_read(fd, out, (uint32_t)(max - 1)); icap_close(fd); }
    if (n < 0) n = 0;
    out[n] = 0; for (int i = 0; out[i]; i++) if (out[i] <= ' ') { out[i] = 0; break; }
}
static uint32_t secs(void) { return icap_ticks() / 1000u; }
static uint32_t radio_khz(void) { struct icap_radio r; return icap_radio_state(&r) == 0 ? r.freq_hz / 1000u : 0; }
static int nwords(const char *l) { int n = 0; for (const char *w = l; *w; ) { n++; while (*w && *w != ' ') w++; while (*w == ' ') w++; } return n; }
static void word(const char *list, int i, char *out)
{
    const char *w = list; while (i-- > 0 && *w) { while (*w && *w != ' ') w++; while (*w == ' ') w++; }
    int k = 0; while (w[k] && w[k] != ' ' && k < KVS_VMAX - 1) { out[k] = w[k]; k++; } out[k] = 0;
}
static int widx(const char *list, const char *v)
{
    char t[KVS_VMAX]; for (int i = 0, n = nwords(list); i < n; i++) { word(list, i, t); if (pl__eq(t, v)) return i; }
    return 0;
}
/* the filter now: band 0 = all; the radio's band; else the band named */
static int fband(void)
{
    if (band_i == 0) return 0;
    if (band_i == 1) return pl_band(radio_khz());
    char t[KVS_VMAX]; word(DX_CK[K_BAND].choices, band_i, t);
    for (int b = 1; b < PL_NBAND; b++) if (pl__eq(pl_band_name(b), t)) return b;
    return 0;
}
static int fmode(void) { return mode_i; }                    /* all cw ph dg = DXM_ANY .. DXM_DG                    */

/* ---------------------------------------------------------------- the connection */
static void hang_up(const char *why, int bad)
{
    if (h >= 0) icap_net_close(h);
    h = -1; st = 0; if (why) say(why, 0, bad);
    if (want) t_retry = secs() + 30u;
}
/* SOLAR.TXT: the last WWV values, written when they change (one short line; once every few hours) */
static int wwv_card;                                         /* 1: D.wwv came from SOLAR.TXT, not this session      */
static void solar_save(void)
{
    char t[40]; int n = pe_solar_text(t, D.wwv.sfi, D.wwv.a, D.wwv.k, D.wwv.hhmm);
    int fd = icap_open("SOLAR.TXT", ICAP_O_WRITE); if (fd < 0) return;
    icap_write(fd, t, (uint32_t)n); icap_close(fd);
}
static void solar_load(void)
{
    char t[40]; int fd = icap_open("SOLAR.TXT", ICAP_O_READ), n = 0, h;
    if (fd >= 0) { n = icap_read(fd, t, sizeof t - 1); icap_close(fd); }
    if (n <= 0) return;
    t[n] = 0;
    if (pe_solar_read(t, &D.wwv.sfi, &D.wwv.a, &D.wwv.k, &h)) { D.wwv.hhmm = (uint16_t)(h < 0 ? 0 : h); D.wwv.ok = 1; wwv_card = 1; }
}
static void on_line(void *ctx, const char *l)
{
    (void)ctx; struct dx_spot s; nlines++;
    struct dx_wwv w0 = D.wwv;
    if (dx_parse(l, &s)) { dx_add(&D, &s, secs()); dirty = 1; }
    else if (dx_wwv(l, &D.wwv)) { dirty = 1; wwv_card = 0; if (w0.sfi != D.wwv.sfi || w0.a != D.wwv.a || w0.k != D.wwv.k || w0.hhmm != D.wwv.hhmm || !w0.ok) solar_save(); }
    else if (st == 1 && dx_is_prompt(l)) t_st = 0;            /* a prompt on its own line: log in now               */
}
static void send_txt(const char *t) { if (h >= 0) icap_net_send(h, t, (uint32_t)pl__len(t), 1000); }
static void connect(void)
{
    if (!V[K_HOST][0]) { page = PG_SET; foc = F_HOST; say("type the cluster node (host and port) in SETUP", 0, 1); return; }
    const char *call = V[K_LOGIN][0] ? V[K_LOGIN] : me;
    if (!call[0]) { say("set your call first (HOMEBREW > SETTINGS)", 0, 1); return; }
    int ns = icap_net_status();
    if (ns != 0) { say(ns == ICAP_E_NOSYS ? "no network service in this B-ICAT" : "Wi-Fi not connected (Icom's WLAN settings)", 0, 1); want = 0; return; }
    say("connecting to ", V[K_HOST], 0); dirty = 1; view_present(&VW);
    int p = (int)pl__num(V[K_PORT], 0);
    h = icap_net_open(V[K_HOST], (uint32_t)p, 0, 2000);           /* short: a stop request must not hit SimpleLink   */
    if (h < 0) { int e = h; h = -1; hang_up(0, 1);
                 say(e == ICAP_E_DNS ? "host not found: " : e == ICAP_E_CONN || e == ICAP_E_TIMEOUT ? "no answer from " : "cannot connect: ", V[K_HOST], 1); return; }
    dx_stream_init(&T); st = 1; t_st = icap_ticks() + 4000u; nlines = 0;
    say("connected: waiting for the login prompt", 0, 0);
}
static void service(void)
{
    if (st == 0) { if (want && t_retry && secs() >= t_retry) { t_retry = 0; connect(); } return; }
    static uint8_t b[512];
    int r = icap_net_recv(h, b, sizeof b, 20);
    if (r == 0) { hang_up("the node closed the connection", 1); return; }
    if (r > 0) dx_feed(&T, b, r, on_line, 0);
    else if (r != ICAP_E_TIMEOUT) { hang_up("connection lost", 1); return; }
    if (T.nreply) { icap_net_send(h, T.reply, (uint32_t)T.nreply, 1000); T.nreply = 0; }
    if (st == 1 && (dx_is_prompt(T.line) || (int32_t)(icap_ticks() - t_st) >= 0)) {
        char l[16], *p = ps(l, V[K_LOGIN][0] ? V[K_LOGIN] : me); ps(p, "\r\n"); send_txt(l);
        st = 2; t_st = icap_ticks() + 1500u; say("logged in as ", V[K_LOGIN][0] ? V[K_LOGIN] : me, 0);
    } else if (st == 2 && (int32_t)(icap_ticks() - t_st) >= 0) {
        if (V[K_CMD][0] && dx_cmd_ok(V[K_CMD])) { char l[48], *p = ps(l, V[K_CMD]); ps(p, "\r\n"); send_txt(l); }
        st = 3;
    }
}

/* ---------------------------------------------------------------- tuning */
static void tune_to(int i)
{
    const struct dx_spot *s = &D.s[i];
    if (V[K_TUNE][0] != '1') { say("tune on touch is off (SETUP)", 0, 1); return; }
    int fmd; uint32_t hz = dx_tune_hz(s, &fmd);
    int r = bicat_tune(hz, fmd);
    char t[64], *p = ps(t, r == 0 ? "tuned " : "");
    if (r == 0) {
        p = pu(p, hz / 1000000u); *p++ = '.'; uint32_t k = hz / 100u % 10000u;
        *p++ = (char)('0' + k / 1000u); *p++ = (char)('0' + k / 100u % 10u); *p++ = (char)('0' + k / 10u % 10u); *p++ = '.'; *p++ = (char)('0' + k % 10u);
        p = ps(p, fmd ? " USB-D for " : " (mode kept) for "); ps(p, s->call);
        char l[48]; p = ps(l, "tune "); p = ps(p, s->call); icap_decode_out(l);
        say(t, 0, 0);
    } else say(r == ICAP_E_PERM ? "this DXCLUS.APP has no tune right" : r == ICAP_E_NOSYS ? "no tune service in this B-ICAT" : "the radio refused (transmitting?)", 0, 1);
}

/* ---------------------------------------------------------------- screen */
static void btn(int x, int y, int w, int hh, const char *t, gfx_px c)
{
    gfx_fill(&S, x, y, w, hh, c); gfx_text(&S, x + (w - gfx_text_w(t, GFX_FONT_S)) / 2, y + (hh - 16) / 2, t, GFX_FONT_S, C_TXT);
}
static void field(int f, int x, int y, int w, const char *label, const char *hint)
{
    if (label) { gfx_text(&S, x, y + 3, label, GFX_FONT_S, C_DIM); int lw = gfx_text_w(label, GFX_FONT_S) + 4; x += lw; w -= lw; }
    gfx_fill(&S, x, y, w, 22, C_FLD); gfx_frame(&S, x, y, w, 22, foc == f ? C_FOC : C_BTN);
    const char *t = fld[f][0] ? fld[f] : hint; int max = (w - 8) / 8, n = pl__len(t);
    gfx_text(&S, x + 4, y + 3, n > max ? t + n - max : t, GFX_FONT_S, fld[f][0] ? C_TXT : C_DIM);
    if (foc == f) { int cx = x + 4 + (fld[f][0] ? 8 * (n > max ? max : n) : 0); gfx_fill(&S, cx, y + 4, 2, 14, C_FOC); }
}
static void title(void)
{
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "DX CLUSTER", GFX_FONT_S, C_ACC);
    static const char *const TT[3] = { "SPOTS", "SETUP", "PROP" }; static const int TX[4] = { 98, 150, 206, 250 };
    for (int i = 0; i < 3; i++) {
        if (i == page) gfx_fill(&S, TX[i] - 4, 1, TX[i + 1] - TX[i] - 2, 18, C_BTN);
        gfx_text(&S, TX[i], 2, TT[i], GFX_FONT_S, i == page ? C_ACC : C_TXT);
    }
    uint32_t khz = radio_khz(); char t[24], *p = pu(t, khz / 1000u); *p++ = '.'; uint32_t r = khz % 1000u;
    *p++ = (char)('0' + r / 100); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10); *p++ = ' '; ps(p, pl_band(khz) ? pl_band_name(pl_band(khz)) : "--");
    gfx_text(&S, 330, 2, t, GFX_FONT_S, C_TXT);
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void row(int y, const struct dx_spot *s)
{
    char t[80], *p = t;
    *p++ = (char)('0' + s->hhmm / 1000); *p++ = (char)('0' + s->hhmm / 100 % 10); *p++ = (char)('0' + s->hhmm / 10 % 10); *p++ = (char)('0' + s->hhmm % 10); *p++ = ' ';
    char f[12], *q = pu(f, s->hz100 / 10u); *q++ = '.'; *q++ = (char)('0' + s->hz100 % 10u); *q = 0;
    for (int n = pl__len(f); n < 8; n++) *p++ = ' ';
    p = ps(p, f); *p++ = ' ';
    char *c = p; p = ps(p, s->call); while (p < c + 11) *p++ = ' ';
    c = p; p = ps(p, s->mode); if (s->guess) *p++ = '?'; while (p < c + 6) *p++ = ' ';
    c = p; for (const char *z = s->spotter; *z && p < c + 8; z++) *p++ = *z; while (p < c + 9) *p++ = ' ';
    for (const char *z = s->comment; *z && p < t + 59; z++) *p++ = *z;
    *p = 0;
    gfx_text(&S, 6, y, t, GFX_FONT_S, s->grp == DXM_CW ? GFX_ARGB(0xff, 0xa0, 0xe0, 0xff) : s->grp == DXM_DG ? GFX_ARGB(0xff, 0xc0, 0xf0, 0xa0) : C_TXT);
}
static void draw(void)
{
    if (VW.half) {
        gfx_fill(&S, 0, 0, S.w, S.h, C_BG); title();
        gfx_text(&S, 8, 30, "DXCLUS needs the full screen:", GFX_FONT_S, C_BAD);
        gfx_text(&S, 8, 48, "HOMEBREW > SETTINGS > Module region (t2exec=1)", GFX_FONT_S, C_TXT);
        gfx_text(&S, 8, 66, "is off, or the radio is transmitting. EXIT ends.", GFX_FONT_S, C_DIM);
        view_present(&VW); dirty = 0; return;
    }
    gfx_fill(&S, 0, 20, W, S.h - 20, C_BG); title();
    char t[80], *p;
    if (page == PG_SPOTS) {
        int b = fband(), g = fmode(), n = dx_count(&D, b, g);
        if (top > n - ROWS) top = n - ROWS;
        if (top < 0) top = 0;
        if (!n) gfx_text(&S, 6, 26, st ? "no spots yet for this filter" : D.n ? "no spots for this filter" : "not connected: touch CONNECT", GFX_FONT_S, C_DIM);
        for (int k = 0; k < ROWS; k++) { int i = dx_nth(&D, top + k, b, g); if (i < 0) break; row(24 + k * 17, &D.s[i]); }
        char bt[24], v[KVS_VMAX]; word(DX_CK[K_BAND].choices, band_i, v);
        p = ps(bt, "BAND "); if (band_i == 1) { p = ps(p, b ? pl_band_name(b) : "--"); ps(p, "*"); } else ps(p, v);
        btn(6, 216, 110, 22, bt, C_BTN);
        static const char *const MN[4] = { "MODE all", "MODE CW", "MODE phone", "MODE data" };
        btn(122, 216, 110, 22, MN[mode_i], C_BTN);
        btn(238, 216, 50, 22, "UP", C_BTN); btn(294, 216, 50, 22, "DN", C_BTN);
        btn(350, 216, 124, 22, st || want ? "DISCONNECT" : "CONNECT", st || want ? C_RED : C_GO);
        gfx_fill(&S, 0, 239, W, 13, C_BG);
        if (msg[0]) gfx_text(&S, 6, 236, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
        else {
            p = ps(t, st == 3 ? "on " : st ? "logging in to " : want ? "retrying " : "off  "); if (st || want) p = ps(p, V[K_HOST]);
            p = ps(p, "  "); p = pu(p, (uint32_t)n); *p++ = '/'; p = pu(p, (uint32_t)D.n); p = ps(p, " spots");
            if (D.wwv.ok) { p = ps(p, "  SFI "); p = pu(p, (uint32_t)(D.wwv.sfi < 0 ? 0 : D.wwv.sfi)); p = ps(p, " A "); p = pu(p, (uint32_t)(D.wwv.a < 0 ? 0 : D.wwv.a));
                            p = ps(p, " K "); pu(p, (uint32_t)(D.wwv.k < 0 ? 0 : D.wwv.k)); }
            gfx_text(&S, 6, 236, t, GFX_FONT_S, st == 3 ? C_TXT : C_DIM);
        }
    } else if (page == PG_PROP) {
        static const char *const CN[3] = { "Poor", "Fair", "Good" };
        static const gfx_px CC[3] = { GFX_ARGB(0xff, 0xff, 0x60, 0x50), GFX_ARGB(0xff, 0xf0, 0xd0, 0x40), GFX_ARGB(0xff, 0x50, 0xd0, 0x70) };
        const struct dx_wwv *w = &D.wwv;
        if (!w->ok || w->sfi < 0) {
            gfx_text(&S, 6, 28, "No solar flux yet.", GFX_FONT_S, C_TXT);
            gfx_text(&S, 6, 48, "The node sends WWV lines (SFI, A, K) every 3 hours", GFX_FONT_S, C_DIM);
            gfx_text(&S, 6, 66, "while you are connected; the page fills then, and", GFX_FONT_S, C_DIM);
            gfx_text(&S, 6, 84, "SOLAR.TXT keeps them for the next start.", GFX_FONT_S, C_DIM);
        } else {
            int r = pe_r12(w->sfi), k = w->k < 0 ? 0 : w->k;
            p = ps(t, "SFI "); p = pu(p, (uint32_t)w->sfi); p = ps(p, "  A "); p = w->a < 0 ? ps(p, "-") : pu(p, (uint32_t)w->a);
            p = ps(p, "  K "); p = w->k < 0 ? ps(p, "-") : pu(p, (uint32_t)w->k); p = ps(p, "  at "); p = pu(p, w->hhmm / 100u); p = ps(p, "Z");
            p = ps(p, wwv_card ? " (SOLAR.TXT)" : " (WWV)"); p = ps(p, "  R12 ~"); pu(p, (uint32_t)(r < 0 ? 0 : r));
            gfx_text(&S, 6, 24, t, GFX_FONT_S, C_TXT);
            p = ps(t, "MUF 3000 km ~"); { int m = pe_muf(r, 1); p = pu(p, (uint32_t)m / 10u); *p++ = '.'; *p++ = (char)('0' + m % 10); }
            p = ps(p, " MHz by day, ~"); { int m = pe_muf(r, 0); p = pu(p, (uint32_t)m / 10u); *p++ = '.'; *p++ = (char)('0' + m % 10); } ps(p, " by night");
            gfx_text(&S, 6, 42, t, GFX_FONT_S, C_DIM);
            gfx_text(&S, 6, 62, "Band   Day    Night", GFX_FONT_S, C_ACC);
            for (int b = 0; b < PE_NBAND; b++) {
                int y = 80 + b * 17;
                gfx_text(&S, 6, y, PE_BANDS[b].name, GFX_FONT_S, C_TXT);
                for (int dn = 0; dn < 2; dn++) { int c = pe_band(PE_BANDS[b].khz, r, !dn, k); gfx_text(&S, 62 + dn * 56, y, CN[c], GFX_FONT_S, CC[c]); }
            }
            static const char *const NT[] = { "OUR OWN ESTIMATE, not a forecast:", "a ~3,000 km mid-latitude path.",
                                              "R12 from SFI: ITU-R P.371 eq. 4.", "foF2 linear in R12 (P.1239 3),",
                                              "own ends: day 5-10, night 2.5-4.5", "MHz at R12 0-100; MUF = 3 x foF2.",
                                              "Day: D layer takes 80 / 40 m.", "K 5+: 20 m and up one step down." };
            for (int i = 0; i < 8; i++) gfx_text(&S, 196, 62 + i * 18, NT[i], GFX_FONT_S, i ? C_DIM : C_ACC);
        }
        gfx_fill(&S, 0, 239, W, 13, C_BG);
        if (msg[0]) gfx_text(&S, 6, 236, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
        else gfx_text(&S, 6, 236, st == 3 ? "connected: WWV lines update this page" : "not connected (SPOTS > CONNECT)", GFX_FONT_S, C_DIM);
    } else {
        field(F_HOST, 6, 24, 330, "Node", "dxc.example.org"); field(F_PORT, 340, 24, 134, "Port", "7300");
        field(F_LOGIN, 6, 48, 170, "Call", me[0] ? me : "yours"); field(F_CMD, 180, 48, 294, "Cmd", "sh/dx 30");
        p = ps(t, "Tune "); ps(p, V[K_TUNE][0] == '1' ? "on" : "off"); btn(6, 74, 100, 22, t, C_BTN);
        p = ps(t, "Start "); ps(p, V[K_AUTO][0] == '1' ? "on" : "off"); btn(112, 74, 100, 22, t, C_BTN);
        p = ps(t, "Keep "); if (V[K_AGE][0] == '0' && !V[K_AGE][1]) ps(p, "all"); else { p = ps(p, V[K_AGE]); ps(p, "m"); } btn(218, 74, 110, 22, t, C_BTN);
        btn(334, 74, 140, 22, "SAVE + CONNECT", C_GO);
        gfx_text(&S, 6, 100, "Cmd: one SHOW or SET command after the login.", GFX_FONT_S, C_DIM);
        gfx_fill(&S, 0, KY - 18, W, 17, C_BG);
        if (msg[0]) gfx_text(&S, 6, KY - 18, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
        else gfx_text(&S, 6, KY - 18, "Receive only: DXCLUS never sends a spot.", GFX_FONT_S, C_DIM);
        osk_draw(&S, 0, KY, W, KH);
        osk__key(&S, 9 * (W / 10), KY + 3 * (KH / 5), W / 10, KH / 5, "-", OSK_KEY);   /* '?' is '-' here (host names)   */
    }
    view_present(&VW); dirty = 0; t_draw = icap_ticks();
}

/* ---------------------------------------------------------------- input */
static void save_setup(void)
{
    char hb[KVS_VMAX]; pl__cpy(hb, fld[F_HOST], sizeof hb);
    for (char *c = hb; *c; c++) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c + 32);             /* host names: lower case */
    int port = (int)pl__num(fld[F_PORT], 0);
    if (fld[F_PORT][0] && (port < 1 || port > 65535)) { say("port: 1 to 65535", 0, 1); return; }
    if (fld[F_CMD][0] && !dx_cmd_ok(fld[F_CMD])) { say("Cmd: a SHOW or SET command only", 0, 1); return; }
    pl__cpy(V[K_HOST], hb, 40); pl__cpy(V[K_PORT], fld[F_PORT][0] ? fld[F_PORT] : "7300", 6);
    pl__cpy(V[K_LOGIN], fld[F_LOGIN], 12); pl__cpy(V[K_CMD], fld[F_CMD], 40);
    for (char *c = V[K_CMD]; *c; c++) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c + 32);
    int r = kvs_save("DXCLUS.CFG", "# DXCLUS.APP settings (also the setup wizard's). Written by DXCLUS.APP SETUP.\r\n", DX_CK, K_N, V, cfgb, sizeof cfgb);
    if (r) { say("DXCLUS.CFG not written", 0, 1); return; }
    if (h >= 0) hang_up(0, 0);
    want = 1; t_retry = 0; page = PG_SPOTS; connect();
}
static void ch(int c)
{
    if (page != PG_SET) return;
    char *f = fld[foc]; int n = pl__len(f);
    if (c == 0x0d) { save_setup(); return; }
    if (c == 0x08) { if (n) f[n - 1] = 0; dirty = 1; return; }
    if (c == 0x1b) { f[0] = 0; dirty = 1; return; }
    if (c >= 'a' && c <= 'z' && foc != F_HOST && foc != F_CMD) c -= 32;
    if (c < ' ' || c > '~' || n >= FMAX[foc]) return;
    if (foc == F_PORT) { if (c < '0' || c > '9') return; }
    else if (foc == F_LOGIN) { if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-')) return; }
    else if (foc == F_HOST) { if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return; }
    else if (c == ',' || c == '=') return;
    f[n] = (char)c; f[n + 1] = 0; msg[0] = 0; dirty = 1;
}
static void touch(int x, int y)
{
    if (y < 20) {
        if (x >= 94 && x < 146) page = PG_SPOTS;
        else if (x >= 202 && x < 250) page = PG_PROP;
        else if (x >= 146 && x < 202) { page = PG_SET; for (int i = 0; i < F_NF; i++) pl__cpy(fld[i], V[i], sizeof fld[i]); }
        else if (x >= 300 && x < 450) bicat_rx_panel();
        else if (x >= 450) {
            static const char *const AB[] = { "DX cluster client: DX Spider, AR-", "Cluster and CC Cluster nodes over the",
                                              "radio's Wi-Fi; spots by band and mode,", "a touch tunes the radio. Sends no",
                                              "spots. Receive only." };
            about_show(&S, "DXCLUS", VERSION, "dxclus", AB, 5);
        }
        msg[0] = 0; dirty = 1; return;
    }
    if (page == PG_SET) {
        if (y >= KY) { int k = osk_hit(0, KY, W, KH, x, y); if (k == '?') k = '-'; if (k) ch(k); return; }
        if (y >= 24 && y < 46) foc = x < 338 ? F_HOST : F_PORT;
        else if (y >= 48 && y < 70) foc = x < 178 ? F_LOGIN : F_CMD;
        else if (y >= 74 && y < 96) {
            if (x < 106) V[K_TUNE][0] = V[K_TUNE][0] == '1' ? '0' : '1';
            else if (x >= 112 && x < 212) V[K_AUTO][0] = V[K_AUTO][0] == '1' ? '0' : '1';
            else if (x >= 218 && x < 328) { static const char *const AG[] = { "15", "30", "60", "120", "0" }; int i = 0; while (i < 4 && !pl__eq(AG[i], V[K_AGE])) i++; pl__cpy(V[K_AGE], AG[(i + 1) % 5], 4); }
            else if (x >= 334) { save_setup(); return; }
        }
        dirty = 1; return;
    }
    if (page == PG_PROP) return;
    if (y >= 24 && y < 24 + ROWS * 17) {
        int i = dx_nth(&D, top + (y - 24) / 17, fband(), fmode());
        if (i >= 0) tune_to(i);
        return;
    }
    if (y >= 216 && y < 238) {
        msg[0] = 0;
        if (x < 116) { band_i = (band_i + 1) % nwords(DX_CK[K_BAND].choices); top = 0; }
        else if (x >= 122 && x < 232) { mode_i = (mode_i + 1) % 4; top = 0; }
        else if (x >= 238 && x < 288) { top -= ROWS; if (top < 0) top = 0; }
        else if (x >= 294 && x < 344) top += ROWS;
        else if (x >= 350) { if (st || want) { want = 0; hang_up("disconnected", 0); } else { want = 1; t_retry = 0; connect(); } }
        dirty = 1;
    }
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&VW, 0) != 0) { icap_set_line(0, "DXCLUS: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = VW.s;
    vf("@MYCALL", me, sizeof me); pl__upper(me);
    kvs_load("DXCLUS.CFG", DX_CK, K_N, V, cfgb, sizeof cfgb);
    band_i = widx(DX_CK[K_BAND].choices, V[K_BAND]); mode_i = widx(DX_CK[K_MODE].choices, V[K_MODE]);
    dx_store_init(&D); dx_stream_init(&T); solar_load();
    if (V[K_AUTO][0] == '1' && V[K_HOST][0]) { want = 1; connect(); }
    struct bicat_input ev; int quit = 0; uint32_t last = 0;
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            else if (ev.type == BICAT_IN_CHAR) ch(ev.code);
            else if (ev.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&VW, &ev); if (y >= 0 && !VW.half) touch(ev.x, y); }
        }
        service();
        if (icap_ticks() - last >= 1000u) { last = icap_ticks(); dx_prune(&D, secs(), (uint32_t)pl__num(V[K_AGE], 0) * 60u); dirty = 1;
            /* a message in green goes after 6 s so the bottom line shows the node, the spots and the solar values again
             * ("logged in as" stayed until the next touch, emulator check 2026-12-25); a red one stays */
            if (msg[0] && !msg_bad && icap_ticks() - msg_t >= 6000u) msg[0] = 0; }
        if (dirty && icap_ticks() - t_draw >= 200u) draw();
        if (st == 0) icap_sleep_ms(20);                       /* connected: net_recv waited 20 ms already            */
    }
    if (h >= 0) icap_net_close(h);
    view_close(&VW);
    return 0;
}
