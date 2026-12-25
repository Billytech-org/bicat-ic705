/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * DTMF - B-ICAT DTMF automation (v1.1, docs/superpowers/specs/2026-12-24-eight-features-design.md feature 6). The radio
 * listens on the frequency it is tuned to (FM, simplex preferred); a handheld sends * PIN CODE #, and DTMF.APP calls
 * the HTTP webhook of that code (Home Assistant, Node-RED) over the radio's WLAN. Receive only: it never transmits.
 * v1.1: a code may publish an MQTT 3.1.1 message instead (mqtt=TOPIC PAYLOAD, QoS 0, retain=1 optional) to the
 * broker of DTMF.CFG mqtt= host:port, user mqttuser=, password = line 2 of DTMF.KEY, keep alive mqttka=. No TLS (B-ICAT's
 * network service has none): user name and password cross the LAN in the clear - a broker on the home LAN only.
 * Algorithm sources: apps/common/dtmf.h (Goertzel 1958, ITU-T Q.23 / Q.24), apps/common/httpmsg.h (RFC 9110 / 9112),
 * apps/common/mqtt311.h (OASIS MQTT 3.1.1).
 *
 * Files (\IC-705\Apps): DTMF.KEY line 1 = the 4-digit PIN (never shown, never logged; no file = every command refused),
 * DTMF.TXT = the codes (code=21 name=Porch light on http=POST http://203.0.113.20:8123/api/webhook/porch_on, at most
 * 32 lines), DTMF.CFG = the rules (tries= lockmin= gap= again= tmo=; the setup wizard writes it), DTMF.ACK = the
 * warning was read once. Every command and refusal goes to B-ICAT's daily log (codes and names only, the PIN never).
 * DTMF goes over the air in the clear: anyone can hear and repeat it. Lights and status pings only - never locks,
 * alarms, garage doors or anything that costs money or safety. The warning stays on the screen's bottom line. */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/dtmf.h"

void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }   /* gcc's zeroing */
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
#define VERSION "1.1"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_OK   GFX_ARGB(0xff, 0x50, 0xd0, 0x70)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define NACT 32
#define NL 12
static struct view V; static struct gfx_surf S;
static struct dt_det D; static struct dt_rules R;
static struct dt_act A[NACT]; static int nact, bad_lines;
static char pin[8]; static int has_pin;
static char mqpass[64]; static int has_mqpass; static char mycall[12];   /* line 2 of DTMF.KEY: never shown or logged */
static char L[NL][64]; static uint8_t LC[NL]; static int ln, dirty = 1, warn;
static uint32_t ncmd;
static void draw(void);

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
/* one screen line (time + text, colour 0 text / 1 ok / 2 refused) and the same text in B-ICAT's daily log */
static void say(const char *t, int col, int log)
{
    struct icap_time c; char *p = L[ln % NL]; LC[ln % NL] = (uint8_t)col;
    if (icap_clock_now(&c) == 0) { p = p2(p, c.hour); *p++ = ':'; p = p2(p, c.min); *p++ = ':'; p = p2(p, c.sec); *p++ = ' '; }
    for (int i = 0; t[i] && p < L[ln % NL] + 63; i++) *p++ = t[i];
    *p = 0; ln++; dirty = 1;
    if (log) icap_decode_out(t);                                  /* B-ICAT puts the app's name in front            */
}
/* the whole file (at most max - 1 bytes) as text; bytes read or < 0 */
static int read_file(const char *name, char *b, int max)
{
    int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return fd;
    int n = 0, r;
    while (n < max - 1 && (r = icap_read(fd, b + n, (uint32_t)(max - 1 - n))) > 0) n += r;
    icap_close(fd); b[n] = 0; return n;
}
static void load(void)
{
    static char b[512]; int fd;                                   /* DTMF.CFG: the rules (tools/cfgschema.py)      */
    if (read_file("DTMF.CFG", b, sizeof b) < 0) b[0] = 0;
    dt_rules_init(&R, b);
    { char k[160]; int n = read_file("DTMF.KEY", k, sizeof k); has_pin = n > 0 && sc_pin(k, pin) == 0;
      has_mqpass = n > 0 && sc_line(k, 2, mqpass, sizeof mqpass) > 0; sc_wipe(k, sizeof k); }
    nact = bad_lines = 0;                                         /* DTMF.TXT, line by line (lines up to 255 B)    */
    if ((fd = icap_open("DTMF.TXT", ICAP_O_READ)) >= 0) {
        static char ch[512], l[256]; int n, ll = 0;
        while ((n = icap_read(fd, ch, sizeof ch)) > 0) for (int i = 0; i < n; i++) {
            char c = ch[i];
            if (c != '\n' && ll < 255) { l[ll++] = c; continue; }
            if (c != '\n') continue;
            l[ll] = 0; ll = 0;
            int r = nact < NACT ? dt_parse_act(l, &A[nact]) : -1;
            if (r == 0) nact++; else if (l[0] == 'c' && l[1] == 'o') bad_lines++;   /* a code= line that is wrong     */
        }
        if (ll && nact < NACT) { l[ll] = 0; if (dt_parse_act(l, &A[nact]) == 0) nact++; }
        icap_close(fd);
    }
    { char t[4]; warn = read_file("DTMF.ACK", t, sizeof t) <= 0; }
}

/* ---------------------------------------------------------------- the webhook */
static const char *net_why(int e)
{
    return e == ICAP_E_NONET ? "no network (WLAN)" : e == ICAP_E_DNS ? "host not found" : e == ICAP_E_TIMEOUT ? "timeout"
         : e == ICAP_E_NOSYS ? "no network service" : e == ICAP_E_CONN ? "connect failed" : "network error";
}
/* call action a; the result goes to out ("200 OK", "timeout") and returns 1 for a 2xx status */
static int call(const struct dt_act *a, char *out)
{
    static char rq[384], rx[256]; char host[40], path[96]; uint16_t port; int ok = 0;
    if (hm_url(a->url, host, sizeof host, &port, path, sizeof path)) { ps(out, "bad URL"); return 0; }
    int n = hm_request(rq, sizeof rq, a->post, host, port, path, a->body, "B-ICAT-DTMF/" VERSION);
    if (n < 0) { ps(out, "request too long"); return 0; }
    uint32_t tmo = (uint32_t)R.c.tmo_s * 1000u, t0 = icap_ticks();
    int h = icap_net_open(host, port, 0, tmo);
    if (h < 0) { ps(out, net_why(h)); return 0; }
    int r = icap_net_send(h, rq, (uint32_t)n, tmo);
    if (r < 0) { ps(out, net_why(r)); icap_net_close(h); return 0; }
    int got = 0, st = 0, code = 0; char rs[24];
    while (!icap_should_stop() && icap_ticks() - t0 < tmo && got < (int)sizeof rx - 1) {
        r = icap_net_recv(h, rx + got, (uint32_t)(sizeof rx - 1 - got), 300);
        if (r == ICAP_E_TIMEOUT) continue;
        if (r <= 0) break;                                        /* closed (0) or an error                         */
        got += r; st = hm_status(rx, got, &code, rs, sizeof rs);
        if (st) break;
    }
    icap_net_close(h);
    if (st == 1) { char *p = pu(out, (uint32_t)code); *p++ = ' '; ps(p, rs); ok = code >= 200 && code < 300; }
    else ps(out, st < 0 ? "not an HTTP answer" : r == ICAP_E_TIMEOUT || icap_ticks() - t0 >= tmo ? "timeout" : r < 0 ? net_why(r) : "no answer");
    return ok;
}
/* MQTT (v1.1): one connection per command (apps/common/mqtt311.h); result text into out, 1 when the broker took it */
static uint32_t n_ticks(void) { return icap_ticks(); }
static int n_open(const char *h, uint32_t p, uint32_t f, uint32_t t) { return icap_net_open(h, p, f, t); }
static int n_send(int h, const void *b, uint32_t n, uint32_t t) { return icap_net_send(h, b, n, t); }
static int n_recv(int h, void *b, uint32_t n, uint32_t t) { return icap_net_recv(h, b, n, t); }
static int n_close(int h) { return icap_net_close(h); }
static const struct mq_net MQN = { n_open, n_send, n_recv, n_close, n_ticks, icap_should_stop, ICAP_E_TIMEOUT };
static int mq_call(const struct dt_act *a, char *out)
{
    static uint8_t pk[256]; char host[40], id[24]; uint16_t port;
    if (!R.mq_host[0]) { ps(out, "no broker (DTMF.CFG mqtt=)"); return 0; }
    if (dt_hostport(R.mq_host, host, sizeof host, &port)) { ps(out, "bad mqtt= host:port"); return 0; }
    mq_client_id(id, mycall);
    struct mq_job j = { host, port, id, R.mq_user[0] ? R.mq_user : 0, R.mq_user[0] && has_mqpass ? mqpass : 0, R.c.ka_s,
                        a->url, (const uint8_t *)a->body, 0, a->retain, (uint32_t)R.c.tmo_s * 1000u, 0, 0 };
    { int n = 0; while (a->body[n]) n++; j.plen = n; }
    int r = mq_publish_once(&MQN, &j, pk, sizeof pk);
    sc_wipe(pk, sizeof pk);                                       /* the CONNECT held the password                  */
    if (r == MQ_OK) { ps(out, "MQTT sent"); return 1; }
    ps(out, r == MQ_R_REFUSED ? MQ_REFUSED[j.refused] : r == MQ_R_NET ? net_why(j.neterr) : r == MQ_R_TIMEOUT ? "MQTT: timeout"
          : r == MQ_R_CLOSED ? "MQTT: broker closed" : r == MQ_R_ARG ? "MQTT: bad topic or too long" : "MQTT: not an MQTT answer");
    return 0;
}
static void command(const char *code)
{
    char t[64], *p; const struct dt_act *a = 0;
    for (int i = 0; i < nact && !a; i++) { int j = 0; while (code[j] && code[j] == A[i].code[j]) j++; if (!code[j] && !A[i].code[j]) a = &A[i]; }
    if (!a) { p = ps(t, "code "); p = ps(p, code); ps(p, ": unknown code"); say(t, 2, 1); return; }
    struct icap_time c;
    if (a->h1 != 255 && (icap_clock_now(&c) != 0 || !dt_hours_ok(a->h1, a->h2, c.hour))) {
        p = ps(t, "code "); p = ps(p, code); p = ps(p, ": outside hours "); p = pu(p, a->h1); *p++ = '-'; pu(p, a->h2); say(t, 2, 1); return;
    }
    p = ps(t, code); *p++ = ' '; p = ps(p, a->name); ps(p, ": sending"); say(t, 0, 0); draw();
    char res[40]; int ok = a->post == DT_MQTT ? mq_call(a, res) : call(a, res);
    ln--;                                                         /* the "sending" line becomes the result          */
    p = ps(t, code); *p++ = ' '; p = ps(p, a->name); p = ps(p, ": "); ps(p, res); say(t, ok ? 1 : 2, 1); ncmd++;
    dt_init(&D);                                                  /* audio heard during the call is gone (overrun)   */
}
static void on_key(char k)
{
    char code[8]; int r = dt_key(&R, k, icap_ticks(), has_pin ? pin : 0, code);
    dirty = 1;
    switch (r) {
    case DT_CMD: command(code); break;
    case DT_E_FORMAT: say("refused: not * PIN CODE # (CODE 1-6 digits)", 2, 1); break;
    case DT_E_PIN: say("refused: PIN", 2, 1); break;
    case DT_E_LOCKED: { char t[48], *p = ps(t, "refused: PIN - locked for "); p = pu(p, R.c.lockmin); ps(p, " min"); say(t, 2, 1); } break;
    case DT_E_LOCKOUT: say("refused: locked", 2, 1); break;
    case DT_E_REPEAT: say("refused: same code again too soon", 2, 1); break;
    case DT_E_NOPIN: say("refused: no PIN file (DTMF.KEY)", 2, 1); break;
    default: break;
    }
}

/* ---------------------------------------------------------------- screen */
static void title(void)
{
    struct icap_radio rs; char t[64], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "DTMF", GFX_FONT_S, C_ACC);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
        uint32_t k = rs.freq_hz / 1000u; p = pu(p, k / 1000u); *p++ = '.'; uint32_t r = k % 1000u;
        *p++ = (char)('0' + r / 100); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10);
        ps(p, (rs.mode >> 4) == 7 ? " FM" : " (FM!)");
        gfx_text(&S, 52, 2, t, GFX_FONT_S, (rs.mode >> 4) == 7 ? C_TXT : C_ACC);
    }
    p = t;
    if (!has_pin) ps(p, "NO PIN: disabled");
    else { int s = dt_locked_s(&R, icap_ticks()); if (s) { p = ps(p, "LOCKED "); p = pu(p, (uint32_t)(s + 59) / 60u); ps(p, " min"); }
           else { p = pu(p, (uint32_t)nact); ps(p, nact == 1 ? " code" : " codes"); } }
    gfx_text(&S, 200, 2, t, GFX_FONT_S, !has_pin || dt_locked_s(&R, icap_ticks()) ? C_BAD : C_DIM);
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static const char *const WARN[6] = {
    "DTMF goes over the air IN THE CLEAR.",
    "Anyone listening hears the PIN and the code",
    "and can send them again. Lights and status",
    "pings only: NEVER locks, alarms, garage doors",
    "or anything that costs money or safety.",
    "Touch here: I understand.",
};
static void draw(void)
{
    title();
    int h = S.h, nl = V.half ? 3 : 10;
    gfx_fill(&S, 0, 20, W, h - 20, C_BG);
    if (warn) {                                                   /* first start: the warning until touched         */
        for (int i = 0; i < 6; i++) gfx_text(&S, 8, 22 + i * 16, WARN[i], GFX_FONT_S, i == 0 || i == 3 ? C_BAD : i == 5 ? C_ACC : C_TXT);
        view_present(&V); dirty = 0; return;
    }
    char e[24], t[64]; dt_show(&R, e, sizeof e);
    char *p = ps(t, "heard: "); ps(p, e[0] ? e : "-");
    gfx_text(&S, 8, 22, t, GFX_FONT_S, e[0] ? C_ACC : C_DIM);
    if (bad_lines) { p = pu(t, (uint32_t)bad_lines); ps(p, " bad line(s) in DTMF.TXT"); gfx_text(&S, 250, 22, t, GFX_FONT_S, C_BAD); }
    for (int i = 0; i < nl; i++) { int k = ln - nl + i; if (k < 0) continue;
        gfx_text(&S, 8, 39 + i * 17, L[k % NL], GFX_FONT_S, LC[k % NL] == 1 ? C_OK : LC[k % NL] == 2 ? C_BAD : C_TXT); }
    if (!V.half) {
        static const char *const B[4] = { "CLEAR", "RELOAD", "", "EXIT" };
        for (int i = 0; i < 4; i++) { if (!B[i][0]) continue; int x = i * 120; gfx_fill(&S, x + 1, 210, 118, 22, C_BTN);
            gfx_text(&S, x + 60 - gfx_text_w(B[i], GFX_FONT_S) / 2, 213, B[i], GFX_FONT_S, C_TXT); }
    }
    gfx_fill(&S, 0, h - 17, W, 17, C_BAR);
    gfx_text(&S, 6, h - 16, "CLEAR TEXT ON AIR: lights / pings only, never locks", GFX_FONT_S, C_ACC);
    view_present(&V); dirty = 0;
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; dirty = 1; } }
static void ack(void)
{
    warn = 0; dirty = 1;
    int fd = icap_open("DTMF.ACK", ICAP_O_WRITE); if (fd >= 0) { icap_write(fd, "warning read\r\n", 14); icap_close(fd); }
    say("listening (warning read)", 0, 1);
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 1) != 0) { icap_set_line(0, "DTMF: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    bicat_audio_set_rate(8000);
    { int fd = icap_open("@MYCALL", ICAP_O_READ); if (fd >= 0) { int k = icap_read(fd, mycall, sizeof mycall - 1); icap_close(fd); mycall[k > 0 ? k : 0] = 0; } }
    dt_init(&D); load();
    { char t[64], *p = ps(t, "v" VERSION " "); p = pu(p, (uint32_t)nact); p = ps(p, " codes, PIN "); ps(p, has_pin ? "set" : "MISSING - disabled");
      say(t, has_pin ? 0 : 2, 1); }
    static int16_t ab[512]; struct bicat_input ev; uint32_t last = 0; int quit = 0;
    while (!quit && !icap_should_stop()) {
        int n; char k[8];
        while ((n = icap_audio_read(ab, 512)) > 0 || n == ICAP_E_OVERRUN) {
            if (n <= 0) { dt_init(&D); continue; }
            int m = dt_feed(&D, ab, n, k, 8);
            for (int i = 0; i < m; i++) on_key(k[i]);
        }
        if (dt_timeout(&R, icap_ticks()) == DT_E_GAP) { say("entry dropped (gap)", 2, 0); }
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            if (ev.type == BICAT_IN_CHAR && (ev.code == 0x0d || ev.code == ' ') && warn) ack();
            if (ev.type != BICAT_IN_TOUCH_DOWN) continue;
            int y = view_y(&V, &ev); if (y < 0) continue;
            int x = ev.x;
            if (warn) { if (y >= 20) ack(); continue; }
            if (V.half) { view_to(0); continue; }                 /* half: a touch opens the full view              */
            if (y < 20 && x >= 388 && x < 440) { view_to(1); continue; }
            if (y < 20 && x >= 450) {
                static const char *const AB[] = { "DTMF commands from a handheld: * PIN", "CODE #. The code's webhook or MQTT",
                                                  "message goes over WLAN (no TLS).", "DTMF is IN THE CLEAR: anyone can repeat",
                                                  "it. Never for locks, alarms or doors.", "Receive only: never transmits." };
                about_show(&S, "DTMF", VERSION, "dtmf", AB, 6); dirty = 1; continue; }
            if (y >= 208 && y < 234) {
                if (x < 120) ln = 0; else if (x < 240) { load(); say("settings and codes read again", 0, 0); } else if (x >= 360) quit = 1;
                dirty = 1;
            }
        }
        if (dirty || icap_ticks() - last >= 1000u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(20);
    }
    sc_wipe(pin, sizeof pin); sc_wipe(mqpass, sizeof mqpass);
    view_close(&V);
    return 0;
}
