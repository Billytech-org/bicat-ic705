/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * HOTSPOT - B-ICAT network terminal, v1.0 (docs/superpowers/specs/2026-12-24-eight-features-design.md feature 5):
 * listen to an M17 reflector module over the radio's Wi-Fi (B-ICAT API 34 UDP sockets, runtime release RA) and play
 * its voice streams on the speaker with our own Codec 2 3200 decoder.
 *
 * NO RF AT ALL: HOTSPOT never calls tx_begin and never sends voice to the reflector (v1 is listen only; the TALK
 * button of the design needs runtime release RB's mic-listen hook, docs/rewrite/hotspot.md). The radio's PTT keys
 * the RADIO, not the reflector: the app says so on its first start and whenever the radio transmits.
 *
 * Algorithm sources: apps/common/m17ip.h, m17rx.h (M17 specification Part I 2.2.0, Part II Internet Interface),
 * own_c2dec.h (Codec 2 Algorithm Description); the engine apps/hotspot/hs_core.h (host-tested: test/run_tests.py).
 * Files (\IC-705\Apps): HOTSPOT.CFG (call host port module listen jitter mute: tools/cfgschema.py; the setup wizard
 * and the SETUP form write it), HOTSPOT.ACK (the first-start notice was read). Every stream heard and every link
 * change goes to B-ICAT's daily log. */
#include <stdint.h>
#include <stddef.h>
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "gfx_shared.h"                       /* B-ICAT's gfx (API 26): not linked into HOTSPOT */
#include "view.h"
#include "about.h"
#include "hs_core.h"

void *memset(void *d, int c, size_t n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }   /* gcc's zeroing */
void *memcpy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
#define VERSION "1.0"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_OK   GFX_ARGB(0xff, 0x44, 0xdd, 0x88)
#define C_RX   GFX_ARGB(0xff, 0x1e, 0x9a, 0x4c)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define C_BLU  GFX_ARGB(0xff, 0x00, 0xbb, 0xff)

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void scpy(char *d, const char *s, int n) { int i = 0; while (i < n - 1 && s[i]) { d[i] = s[i]; i++; } d[i] = 0; }
static int num(const char *s) { int v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }

/* ---------------------------------------------------------------- settings (HOTSPOT.CFG) */
static char v_call[11] = "", v_host[40] = "", v_port[6] = "17000", v_mod[2] = "A", v_listen[2] = "1", v_jit[5] = "480",
            v_mute[2] = "2";
static struct { const char *key; char *v; int n; } CK[] = {
    { "call", v_call, sizeof v_call }, { "host", v_host, sizeof v_host }, { "port", v_port, sizeof v_port },
    { "module", v_mod, sizeof v_mod }, { "listen", v_listen, sizeof v_listen }, { "jitter", v_jit, sizeof v_jit },
    { "mute", v_mute, sizeof v_mute },
};
#define NCK (int)(sizeof CK / sizeof CK[0])
static void cfg_clamp(void)
{
    int pt = num(v_port), jt = num(v_jit), mu = num(v_mute);
    if (pt < 1 || pt > 65535) scpy(v_port, "17000", sizeof v_port);
    if (jt < 120 || jt > 1000) scpy(v_jit, "480", sizeof v_jit);
    if (mu < 0 || mu > 2 || !v_mute[0]) scpy(v_mute, "2", sizeof v_mute);
    if (v_listen[0] != '0') scpy(v_listen, "1", sizeof v_listen);
    if (v_mod[0] >= 'a' && v_mod[0] <= 'z') v_mod[0] = (char)(v_mod[0] - 32);
    if (v_mod[0] < 'A' || v_mod[0] > 'Z') scpy(v_mod, "A", sizeof v_mod);
    for (int i = 0; v_call[i]; i++) if (v_call[i] >= 'a' && v_call[i] <= 'z') v_call[i] = (char)(v_call[i] - 32);
}
static void cfg_load(void)
{
    char b[256]; int fd = icap_open("HOTSPOT.CFG", ICAP_O_READ); if (fd < 0) { cfg_clamp(); return; }
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) { cfg_clamp(); return; } b[n] = 0;
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n' && *e != '\r') e++;
        char sv = *e; *e = 0;
        char *v = l; while (*v && *v != '=') v++;
        if (*v == '=' && *l != '#') { *v++ = 0; for (int i = 0; i < NCK; i++) if (seq(l, CK[i].key)) scpy(CK[i].v, v, CK[i].n); }
        *e = sv; l = *e ? e + 1 : e;
    }
    cfg_clamp();
}
static int cfg_save(void)
{
    char b[256], *p = ps(b, "# HOTSPOT settings (written by HOTSPOT's SETUP; the manual has every key)\r\n");
    for (int i = 0; i < NCK; i++) { p = ps(p, CK[i].key); *p++ = '='; p = ps(p, CK[i].v); p = ps(p, "\r\n"); }
    int fd = icap_open("HOTSPOT.CFG", ICAP_O_WRITE); if (fd < 0) return -1;
    int w = icap_write(fd, b, (uint32_t)(p - b)); icap_close(fd);
    return w == p - b ? 0 : -1;
}

/* ---------------------------------------------------------------- the platform for hs_core.h */
static int sock = -1, last_net_err;
static int p_reopen(void)
{
    if (sock >= 0) { icap_net_close(sock); sock = -1; }
    int h = icap_net_open(v_host, (uint32_t)num(v_port), ICAP_NET_UDP, 5000);
    if (h < 0) { last_net_err = h; return h; }
    sock = h; last_net_err = 0; return 0;
}
static int p_send(const uint8_t *b, int n) { if (sock < 0) return -1; int r = icap_net_send(sock, b, (uint32_t)n, 1000); if (r < 0) last_net_err = r; return r; }
static int p_recv(uint8_t *b, int max)
{
    if (sock < 0) return 0;
    int r = icap_net_recv(sock, b, (uint32_t)max, 0);
    if (r == ICAP_E_TIMEOUT || r == 0) return 0;
    if (r < 0) last_net_err = r;
    return r;
}
static int p_room(void) { return bicat_spk_room(); }
static int p_spk(const int16_t *pcm, int n) { return bicat_spk_write(pcm, n); }
static void p_log(const char *s) { icap_decode_out(s); }
static uint32_t p_ms(void) { return icap_ticks(); }
static void p_sleep(uint32_t ms) { icap_sleep_ms(ms); }
static int p_stop(void) { return icap_should_stop(); }
static const struct hs_plat PLAT = { p_reopen, p_send, p_recv, p_room, p_spk, p_log, p_ms, p_sleep, p_stop };

static struct hs H; static int ready;         /* ready: call, host and API all fine and the link was started      */
static const char *why_not = "";
static void link_start(void)
{
    ready = 0;
    if (sock >= 0) { icap_net_close(sock); sock = -1; }
    int r = hs_init(&H, &PLAT, v_call, v_mod[0], v_listen[0] == '1', num(v_jit) / 40);
    if (r == -1) { why_not = v_call[0] ? "call sign refused (N0CALL or not a call)" : "no call sign: set it in SETUP"; return; }
    if (r) { why_not = "module must be A-Z"; return; }
    if (!v_host[0]) { why_not = "no reflector: set host in SETUP"; return; }
    bicat_spk_set_mute((uint32_t)num(v_mute));
    char t[80], *p = ps(t, "v" VERSION " "); p = ps(p, v_listen[0] == '1' ? "LSTN " : "CONN "); p = ps(p, v_host); *p++ = ':'; p = ps(p, v_port);
    p = ps(p, " module "); *p++ = v_mod[0]; *p = 0; icap_decode_out(t);
    ready = 1; hs_start(&H);
}
static void link_end(uint32_t budget_ms)
{
    if (!ready) return;
    if (budget_ms < 3500u) {                       /* the runtime is ending us: one DISC, no waiting             */
        uint8_t o[16]; int n = ml_stop(&H.L, icap_ticks(), o); if (n > 0) p_send(o, n);
        icap_decode_out("link closed (DISC sent)");
    } else hs_stop(&H);
    if (sock >= 0) { icap_net_close(sock); sock = -1; }
    bicat_spk_stop(); ready = 0;
}

/* ---------------------------------------------------------------- screen */
static struct view V; static struct gfx_surf S; static int dirty = 1, notice, radio_tx;
static const char *net_why(int e)
{
    return e == ICAP_E_NONET ? "no Wi-Fi network" : e == ICAP_E_DNS ? "host not found" : e == ICAP_E_TIMEOUT ? "timeout"
         : e == ICAP_E_NOSYS ? "no UDP in this runtime" : e == ICAP_E_CONN ? "socket error" : "network error";
}
static char *secs(char *p, uint32_t ms) { uint32_t s = ms / 1000u; if (s >= 60) { p = pu(p, s / 60); *p++ = ':'; *p++ = (char)('0' + s % 60 / 10); *p++ = (char)('0' + s % 10); *p = 0; return p; } p = pu(p, s); return ps(p, " s"); }
static char *ago(char *p, uint32_t ms) { uint32_t s = ms / 1000u; if (s < 60) { p = pu(p, s); return ps(p, "s ago"); } if (s < 3600) { p = pu(p, s / 60); return ps(p, "m ago"); } p = pu(p, s / 3600); return ps(p, "h ago"); }
static void refl_name(char *out)
{
    char r[11]; r[0] = 0;
    if (ready) m17_addr_decode(H.L.refl6, r);
    char *p = ps(out, r[0] ? r : v_host[0] ? v_host : "no reflector");
    if (p - out > 22) p = out + 22;
    *p++ = ' '; *p++ = v_mod[0]; *p = 0;
}
static void title(void)
{
    char t[64];
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "HOTSPOT", GFX_FONT_S, C_ACC);
    refl_name(t); gfx_text(&S, 72, 2, t, GFX_FONT_S, C_TXT);
    const char *st = !ready ? "NOT SET" : ml_state_name(H.L.st);
    gfx_px c = !ready || H.L.st == ML_REFUSED ? C_BAD : H.L.st == ML_LINKED ? C_OK : C_ACC;
    int x = (V.half ? 452 : 380) - gfx_text_w(st, GFX_FONT_S); gfx_text(&S, x, 2, st, GFX_FONT_S, c);
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
/* the status line under the talker: why it is not linked, or the reflector's numbers */
static void status_line(char *t)
{
    char *p = t;
    if (!ready) { ps(p, why_not); return; }
    if (H.L.st == ML_LINKED) { p = ps(p, "linked "); p = secs(p, icap_ticks() - H.L.t_state); p = ps(p, ", "); p = pu(p, H.L.n_ping); p = ps(p, " pings"); }
    else if (H.L.st == ML_REFUSED) ps(p, "module refused (NACK): touch RECONNECT");
    else if (H.L.st == ML_WAIT) {
        uint32_t left = H.L.backoff > icap_ticks() - H.L.t_state ? H.L.backoff - (icap_ticks() - H.L.t_state) : 0;
        p = ps(p, H.L.why == ML_WHY_LOST ? "link lost" : H.L.why == ML_WHY_REFLDISC ? "reflector disconnected" : H.L.why == ML_WHY_NET ? net_why(last_net_err) : "no answer");
        p = ps(p, ", again in "); p = secs(p, left);
    } else if (H.L.st == ML_CONNECTING) { p = ps(p, "connecting, try "); pu(p, H.L.tries); }
    else ps(p, ml_state_name(H.L.st));
}
static const char *const NOTE[5] = {
    "HOTSPOT listens to an M17 reflector over Wi-Fi.",
    "It NEVER transmits on RF: no power, no antenna.",
    "Do NOT press PTT: the PTT keys the RADIO itself,",
    "not the reflector (talking comes in a later version).",
    "Touch here: I understand.",
};
static void draw(void)
{
    title();
    int h = S.h; char t[80], *p;
    gfx_fill(&S, 0, 20, W, h - 20, C_BG);
    if (notice) {
        for (int i = 0; i < 5; i++) gfx_text(&S, 8, 24 + i * 18, NOTE[i], GFX_FONT_S, i == 1 || i == 2 ? C_BAD : i == 4 ? C_ACC : C_TXT);
        view_present(&V); dirty = 0; return;
    }
    int rx = ready && hs_rx_on(&H);
    gfx_fill(&S, 6, 26, 64, 40, rx ? C_RX : C_BTN); gfx_frame(&S, 6, 26, 64, 40, rx ? C_OK : C_DIM);
    gfx_text(&S, 38 - gfx_text_w(rx ? "RX" : "IDLE", GFX_FONT_L) / 2, 34, rx ? "RX" : "IDLE", GFX_FONT_L, rx ? C_TXT : C_DIM);
    if (rx) {
        const struct mrx_info *c = &H.R.cur;
        gfx_text(&S, 80, 24, c->orig[0] ? c->orig : c->src[0] ? c->src : "?", GFX_FONT_L, C_TXT);
        p = ps(t, "-> "); p = ps(p, c->dst[0] ? c->dst : "?");
        if (c->orig[0]) { p = ps(p, " via "); p = ps(p, c->src); }
        gfx_text(&S, 80, 49, t, GFX_FONT_S, C_DIM);
        p = secs(t, mrx_ms(c)); gfx_text(&S, 470 - gfx_text_w(t, GFX_FONT_L), 24, t, GFX_FONT_L, C_ACC);   /* audio received */
        p = t; if (!c->play) ps(p, c->enc ? "encrypted: not played" : c->dt == M17_DT_VD ? "voice+data 1600: not played" : "data: not played");
        else { p = ps(p, "lost "); pu(p, c->lost + c->skip); }
        gfx_text(&S, 470 - gfx_text_w(t, GFX_FONT_S), 49, t, GFX_FONT_S, c->play ? C_DIM : C_ACC);
    } else {
        status_line(t); gfx_text(&S, 80, 24, t, GFX_FONT_S, ready && H.L.st == ML_LINKED ? C_TXT : C_ACC);
        p = ps(t, v_call[0] ? v_call : "-"); p = ps(p, v_listen[0] == '1' ? "  listen only" : "  client"); gfx_text(&S, 80, 44, t, GFX_FONT_S, C_DIM);
    }
    int nl = V.half ? 2 : 6, y0 = V.half ? 70 : 88;
    if (!V.half) gfx_text(&S, 8, 70, "LAST HEARD", GFX_FONT_S, C_BLU);
    for (int i = 0; i < nl; i++) {
        if (!ready || i >= H.n_heard) break;
        const struct hs_heard *e = &H.heard[i];
        p = ps(t, e->call); *p++ = ' '; while (p - t < 11) *p++ = ' '; *p = 0;
        p = ps(p, e->dst); while (p - t < 23) *p++ = ' '; *p = 0;
        p = secs(p, e->ms); p = ps(p, "  "); p = ago(p, icap_ticks() - e->t_end);
        if (!e->play) p = ps(p, e->enc ? "  encrypted" : "  not voice");
        else if (e->lost) { p = ps(p, "  lost "); pu(p, e->lost); }
        gfx_text(&S, 8, y0 + i * 17, t, GFX_FONT_S, i == 0 ? C_TXT : C_DIM);
    }
    if (!V.half) {
        p = ps(t, "rx "); p = pu(p, ready ? H.n_rx : 0); p = ps(p, "  streams "); p = pu(p, ready ? H.n_stream : 0);
        p = ps(p, "  CRC bad "); p = pu(p, ready ? H.n_crc : 0); p = ps(p, "  links "); p = pu(p, ready ? H.L.n_links : 0);
        p = ps(p, "  lost "); pu(p, ready ? H.L.n_lost : 0);
        gfx_text(&S, 8, 192, t, GFX_FONT_S, C_DIM);
        static const char *const B[4] = { "SETUP", "RECONNECT", "", "EXIT" };
        for (int i = 0; i < 4; i++) { if (!B[i][0]) continue; int x = i * 120; gfx_fill(&S, x + 1, 211, 118, 22, C_BTN);
            gfx_text(&S, x + 60 - gfx_text_w(B[i], GFX_FONT_S) / 2, 214, B[i], GFX_FONT_S, C_TXT); }
    }
    gfx_fill(&S, 0, h - 17, W, 17, radio_tx ? C_BAD : C_BAR);
    gfx_text(&S, 6, h - 16, radio_tx ? "THE RADIO IS TRANSMITTING: HOTSPOT never keys - release PTT"
                                     : "NETWORK ONLY: never transmits on RF. Do not press PTT", GFX_FONT_S, radio_tx ? C_TXT : C_ACC);
    view_present(&V); dirty = 0;
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; dirty = 1; } }
static void ack(void)
{
    notice = 0; dirty = 1;
    int fd = icap_open("HOTSPOT.ACK", ICAP_O_WRITE); if (fd >= 0) { icap_write(fd, "notice read\r\n", 13); icap_close(fd); }
}

/* ---------------------------------------------------------------- SETUP (full screen form; the link keeps running) */
static const char *const OPT_LISTEN = "CONN (client)|LSTN (listen only)";
static const char *const OPT_MUTE = "Never|Always|While playing";
static struct bicat_field F[] = {
    { "STATION", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Call sign", v_call, 10, BICAT_FK_TEXT, 0, 0 },
    { "REFLECTOR (M17)", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Host or IP", v_host, 39, BICAT_FK_TEXT, 0, 0 },
    { "UDP port", v_port, 5, BICAT_FK_NUM, 0, 0 },
    { "Module (A-Z)", v_mod, 1, BICAT_FK_TEXT, 0, 0 },
    { "Connect as", v_listen, 1, BICAT_FK_OPT, 0, OPT_LISTEN },
    { "AUDIO", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Jitter buffer (ms)", v_jit, 4, BICAT_FK_NUM, 0, 0 },
    { "Mute the receiver", v_mute, 1, BICAT_FK_OPT, 0, OPT_MUTE },
    { "HOTSPOT never transmits on RF", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Manual: billytech.org/ham/icom/ic705/hotspot", 0, 0, BICAT_FK_HEAD, 0, 0 },
};
static int settings(void)
{
    struct bicat_form f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    f.title = "HOTSPOT SETUP"; f.fld = F; f.n = (uint8_t)(sizeof F / sizeof F[0]); f.sel = 1;
    int stop = 0, saved = 0;
    for (;;) {
        int r = bicat_form_poll(&f);
        if (r == BICAT_FORM_SAVE) { cfg_clamp(); f.status = cfg_save() == 0 ? "Saved to HOTSPOT.CFG" : "SD card: not saved"; f.dirty = 0; f.redraw = 1; saved = 1; }
        if (r == BICAT_FORM_EXIT) break;
        if (icap_should_stop()) { stop = 1; break; }
        if (ready) hs_poll(&H);                       /* PINGs answered, voice played while the form is open        */
        icap_sleep_ms(10);
    }
    if (saved && !stop) { link_end(3500); link_start(); }
    return stop;
}

static int hs_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || !BICAT_HAS(gfx_tab)) { icap_set_line(0, "HOTSPOT: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    if (view_open(&V, 1) != 0) { icap_set_line(0, "HOTSPOT: no panel"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    cfg_load();
    { char t[4]; int fd = icap_open("HOTSPOT.ACK", ICAP_O_READ); notice = fd < 0 || icap_read(fd, t, sizeof t) <= 0; if (fd >= 0) icap_close(fd); }
    if (!BICAT_HAS(net_accept)) why_not = "needs B-ICAT API 34 (runtime RA: UDP)";
    else link_start();
    struct bicat_input ev; uint32_t last = 0; int quit = 0, was_rx = 0;
    while (!quit && !icap_should_stop()) {
        if (ready) hs_poll(&H);
        struct icap_radio rs; int tx = icap_radio_state(&rs) == 0 && rs.is_tx;
        if (tx != radio_tx) { radio_tx = tx; dirty = 1; if (tx) icap_decode_out("the radio transmits (PTT): HOTSPOT never keys; nothing goes to the reflector"); }
        int rx = ready && hs_rx_on(&H); if (rx != was_rx) { was_rx = rx; dirty = 1; }
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            if (ev.type == BICAT_IN_CHAR && (ev.code == 0x0d || ev.code == ' ') && notice) ack();
            if (ev.type != BICAT_IN_TOUCH_DOWN) continue;
            int y = view_y(&V, &ev); if (y < 0) continue;
            int x = ev.x;
            if (notice) { if (y >= 20) ack(); continue; }
            if (V.half) { view_to(0); continue; }             /* half: a touch opens the full view                 */
            if (y < 20 && x >= 388 && x < 440) { view_to(1); continue; }
            if (y < 20 && x >= 450) {
                static const char *const AB[] = { "M17 reflector listener over Wi-Fi.", "Own Codec 2 3200 decoder.",
                                                  "NEVER transmits on RF; listen only.", "Do not press PTT: it keys the radio.",
                                                  "Settings: SETUP or HOTSPOT.CFG." };
                about_show(&S, "HOTSPOT", VERSION, "hotspot", AB, 5); dirty = 1; continue; }
            if (y >= 209 && y < 235) {
                if (x < 120) { if (settings()) quit = 1; view_to(0); }
                else if (x < 240) { link_end(3500); link_start(); }
                else if (x >= 360) quit = 1;
                dirty = 1;
            }
        }
        if (dirty || icap_ticks() - last >= (rx ? 250u : 1000u)) { last = icap_ticks(); draw(); }
        icap_sleep_ms(10);
    }
    link_end(icap_should_stop() ? 0 : 3500);
    view_close(&V);
    return 0;
}
/* the entry stays ARM (app_start.S calls it in ARM state); the rest is Thumb-2 */
__attribute__((target("arm"), optimize("no-optimize-sibling-calls"))) int app_main(const struct icap_svc *svc) { return hs_main(svc); }
