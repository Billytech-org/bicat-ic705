/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the decoder is cwdx_core.h (ITU-R M.1677-1; docs/rewrite/cwdx.md); this file is the app:
 * B-ICAT half-screen panel, tags on Icom's scope (B-ICAT API 20 scope_x / scope_panel), CWDX.CFG, spots, log.
 *
 * CWDX: every CW signal in the receive passband decoded at once, in B-ICAT's panel under the radio's display
 * (docs/manual: chapter "CW Decoders"; screens docs/manual/screens/08_cw_apps).
 *
 *   +--------------------------------------------------------------+
 *   | CWDX  6 sig  300-2700   PILE  SET   WIN    ENG NN      EXIT  |  title: signals, decode window, buttons
 *   |       |KJH6ZUY   |DESM9MVSM   |VK AA6CQBDEK                  |  tags: last letters of each signal at its tone
 *   | ~~~~~~~~~~~~~~~~~~ waterfall 0-3 kHz ~~~~~~~~~~~~~~~~~~~~~~~~ |  (on Icom's scope when it is shown)
 *   | 701 20W GM TNX FER CALL UR RST 449 449 NAME ED QTH       NN  |  the selected signal (green); a weak one: its engine
 *   | 402 16W N0ABC DE N0XYZ TNX QSO 73 ES GL SK                  |  the most recent other signals
 *   +--------------------------------------------------------------+
 *
 * Touch: the title text = ABOUT; a tag or the waterfall = select the nearest signal; a lane = select it (the green
 * lane again = back to automatic: the signal printing most). SET = CWDXSET.APP (settings form), WIN = next decode
 * window, ENG = next engine on the selected signal (NN / FIT / MF / OFF: the CW-lab engines, apps/cwlab), EXIT.
 * The selected line shows the engine's copy only while the signal is weak (cdx_eng_shown, the engine's name then
 * green), else the core's: on a good signal the core copies better and keeps the sender's word spaces (the engines
 * split 5-dot letter gaps, "N0X YZ" in the 2026-12-23 manual tour).
 * CWDX.CFG (optional): lo= hi= det= sql= maxch= eng= tag= pitch= (empty: the radio's CW pitch) spots= scp= trust=
 * pile= alert=. 1.1 (2026-12-25, docs/research/CWKEY_PRO_COMPARISON.md): each signal's call through the call assistant
 * (apps/common/cwcall.h: readings voted, MASTER.SCP through scp.h): a sure call is the tag and the CQ spot; alert= in
 * the title (blinking, dial frequency; touch = select); PILE (title) = the pile-up line (apps/common/pileup.h);
 * trust=1 keeps lanes of noise letters off the tags and lanes.
 * Every signal's text goes to the daily log ("CWDX <tone> <WPM>: text"); CQ / TEST calls to SPOTS.TXT (@SPOT).
 * Memory: the decoder (62 KB) and the engine state + CWNN.BIN in the app heap (the large heap: BICAT.CFG t2exec=1);
 * with it B-ICAT gives no full screen, so ABOUT is drawn in the panel.
 */
#include "bicat.h"
#include "gfx.h"
#include "../common/about.h"
#include "cwdx_core.h"
#include "spot.h"
#define CC_FN  static __attribute__((target("thumb"), noinline, unused))   /* call assistant, pile-up, call list:  */
#define PU_FN  static __attribute__((target("thumb"), noinline, unused))   /* per word, not per sample: Thumb-2    */
#define SCP_FN static __attribute__((noinline, unused))                    /* (scp_has: a tail call, ARM)           */
#include "../common/cwcall.h"
#include "../common/pileup.h"
#include "../common/scp.h"
#include "../cwlab/cwlab.h"

#define VERSION "1.1"
int cwl_nn_set_blob(const uint8_t *p, uint32_t n);

/* ---------------------------------------------------------------- small helpers */
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[11]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

/* ---------------------------------------------------------------- settings */
static struct { int lo, hi, det, sql, maxch, eng, tag, pitch, spots, scp, trust, pile; } C = { 300, 2700, 6, 12, 24, 0, 12, 0, 1, 1, 1, 0 };
static char alert[CC_W];                     /* alert=: the DX to watch for (empty: none)                      */
static const char *const ENGN[4] = { "NN", "FIT", "MF", "OFF" };
static const cwl_engine_t *const ENGS[3] = { &cwl_eng_nn, &cwl_eng_fit, &cwl_eng_mf };
static const int WINS[4][2] = { { 300, 2700 }, { 400, 1200 }, { 500, 1000 }, { 200, 3000 } };

static int cfg_val(const char *b, const char *key, char *v, int max)
{
    for (const char *p = b; *p; p++) {
        if (p != b && p[-1] != '\n') continue;
        const char *k = key, *q = p;
        while (*k && *q == *k) { k++; q++; }
        if (*k || *q != '=') continue;
        q++; int n = 0;
        while (*q && *q != '\r' && *q != '\n' && *q != ' ' && n < max - 1) v[n++] = *q++;
        v[n] = 0; return 1;
    }
    return 0;
}
static int num(const char *v, int def) { int x = 0, any = 0; for (; *v >= '0' && *v <= '9'; v++) { x = x * 10 + (*v - '0'); any = 1; } return any ? x : def; }
static void cfg_load(void)
{
    static char b[512]; char v[16];
    int fd = icap_open("CWDX.CFG", ICAP_O_READ), n = 0;
    if (fd >= 0) { n = icap_read(fd, b, sizeof b - 1); icap_close(fd); }
    b[n > 0 ? n : 0] = 0;
    if (cfg_val(b, "lo", v, 16)) C.lo = num(v, C.lo);
    if (cfg_val(b, "hi", v, 16)) C.hi = num(v, C.hi);
    if (cfg_val(b, "det", v, 16)) C.det = num(v, C.det);
    if (cfg_val(b, "sql", v, 16)) C.sql = num(v, C.sql);
    if (cfg_val(b, "maxch", v, 16)) C.maxch = num(v, C.maxch);
    if (cfg_val(b, "tag", v, 16)) C.tag = num(v, C.tag);
    if (cfg_val(b, "pitch", v, 16)) C.pitch = num(v, 0);
    if (cfg_val(b, "spots", v, 16)) C.spots = num(v, 1) != 0;
    if (cfg_val(b, "scp", v, 16)) C.scp = num(v, 1) != 0;
    if (cfg_val(b, "trust", v, 16)) C.trust = num(v, 1) != 0;
    if (cfg_val(b, "pile", v, 16)) C.pile = num(v, 0) != 0;
    if (cfg_val(b, "alert", v, 16)) { int i = 0; for (; v[i] && i < CC_W - 1; i++) alert[i] = v[i] >= 'a' && v[i] <= 'z' ? (char)(v[i] - 32) : v[i]; alert[i] = 0; }
    if (cfg_val(b, "eng", v, 16)) for (int i = 0; i < 4; i++) { const char *a = ENGN[i], *q = v; while (*a && *a == *q) { a++; q++; } if (!*a && !*q) C.eng = i; }
    if (C.lo < 100) C.lo = 100;
    if (C.hi > 3000) C.hi = 3000;
    if (C.hi < C.lo + 100) C.hi = C.lo + 100;
    if (C.maxch < 1) C.maxch = 1;
    if (C.maxch > CDX_MAXCH) C.maxch = CDX_MAXCH;
    if (C.tag < 4) C.tag = 4;
    if (C.tag > 24) C.tag = 24;
}
static int pitch_hz(void)
{
    if (C.pitch >= 200 && C.pitch <= 1500) return C.pitch;
    const struct bicat_stats *s = bicat_stats();
    return s && s->cw_pitch_hz >= 200 && s->cw_pitch_hz <= 1500 ? s->cw_pitch_hz : 600;
}

/* ---------------------------------------------------------------- decoder, engine, per-signal state */
static struct cdx *X;                        /* in the app heap                                                */
static uint8_t *eng_st; static uint32_t eng_room;
static int nn_ok, eng_on, eng_vis;           /* CWNN.BIN loaded; engine state initialised for the selection;  */
                                             /* its copy on the selected line (weak signal: cdx_eng_shown)    */
static uint8_t *heap; static uint32_t heap_n, need_core, need_eng;

struct sig {                                 /* per channel, app side                                          */
    uint16_t gen; float hz;
    char log[64]; int nlog; uint32_t t_log;  /* the daily log line being collected                             */
    uint32_t t_char, rate;                   /* last character (ms), characters in the last ~30 s (x16)       */
    struct spot sp;
    struct cc_lane cc;                       /* the call assistant (cwcall.h): the call this signal sends     */
    char w[8]; int nw;                       /* the word being received (UP, QRZ, reports for the pile-up)    */
};
static struct sig S[CDX_MAXCH];
static struct { uint32_t t; char call[13]; } SPOTS[16];
static int sel = -1, sel_gen, auto_sel = -1;
static struct scp SCP; static int scp_ok;   /* MASTER.SCP on the card (scp.h)                                 */
static int scp_has_cb(void *u, const char *c) { (void)u; return scp_ok ? scp_has(&SCP, c) : -1; }
static struct pu PU;                         /* where the DX listens (pileup.h)                                */
static struct { int k, gen; uint32_t t, t_log; char call[CC_W]; int maybe; float hz; } AL = { -1, 0, 0, 0, { 0 }, 0, 0 };
static char etxt[64]; static int netxt;      /* the engine's text for the selection                           */
static int dirty = 1;

static void log_flush(int k)
{
    struct sig *g = &S[k];
    while (g->nlog && g->log[g->nlog - 1] == ' ') g->nlog--;
    if (g->nlog >= 2) {
        char l[96], *p = ps(l, "CWDX "); p = pu(p, (uint32_t)(g->hz + 0.5f)); *p++ = ' ';
        p = pu(p, (uint32_t)(cdx_wpm(&X->ch[k]) + 0.5f)); p = ps(p, ": ");
        for (int i = 0; i < g->nlog; i++) *p++ = g->log[i];
        *p = 0; icap_decode_out(l);
    }
    g->nlog = 0;
}

static void spot_out(int k, const char *call)
{
    uint32_t now = icap_ticks(); int slot = 0;
    for (int i = 0; i < 16; i++) {
        const char *a = SPOTS[i].call, *b = call; while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b && SPOTS[i].t && now - SPOTS[i].t < 600000u) return;   /* once per call and 10 minutes     */
        if (SPOTS[i].t < SPOTS[slot].t) slot = i;
    }
    SPOTS[slot].t = now ? now : 1;
    { int i = 0; for (; call[i] && i < 12; i++) SPOTS[slot].call[i] = call[i]; SPOTS[slot].call[i] = 0; }
    if (!C.spots) return;
    char l[96], *p = ps(l, "CW "); p = ps(p, call); p = ps(p, " CQ ");
    p = pu(p, (uint32_t)(cdx_wpm(&X->ch[k]) + 0.5f)); p = ps(p, "WPM tone "); p = pu(p, (uint32_t)(X->ch[k].hz + 0.5f));
    p = ps(p, " pitch "); p = pu(p, (uint32_t)pitch_hz()); p = ps(p, " CWDX\n"); *p = 0;
    int fd = icap_open("@SPOT", ICAP_O_WRITE);
    if (fd >= 0) { icap_write(fd, l, (uint32_t)(p - l)); icap_close(fd); }
}

static void on_char(void *u, int k, char c)                 /* the decoder printed c on channel k                */
{
    (void)u;
    struct sig *g = &S[k]; struct cdx_ch *ch = &X->ch[k];
    if (g->gen != ch->gen) { if (g->nlog) log_flush(k); g->gen = ch->gen; g->nlog = 0; g->rate = 0; spot_init(&g->sp);
                             cc_init(&g->cc, C.scp ? scp_has_cb : 0, 0); g->nw = 0; }
    g->hz = ch->hz;
    if (g->nlog >= (int)sizeof g->log - 1 && c == ' ') log_flush(k);
    if (g->nlog < (int)sizeof g->log - 1 && !(c == ' ' && !g->nlog)) g->log[g->nlog++] = c;
    g->t_log = g->t_char = icap_ticks();
    if (c != ' ') g->rate += 16;
    uint32_t now = icap_ticks(); char o[CC_W];
    if (c == ' ' && g->nw) {                                  /* pile-up: the DX says UP / QRZ, a caller a report  */
        g->w[g->nw] = 0;
        if ((g->w[0] == 'U' && g->w[1] == 'P' && !g->w[2]) || (g->w[0] == 'Q' && g->w[1] == 'R' && g->w[2] == 'Z')) pu_dx(&PU, ch->hz, now);
        else if (pu_is_report(g->w)) pu_report(&PU, ch->hz, now);
        g->nw = 0;
    } else if (c != ' ') { if (g->nw < 7) g->w[g->nw++] = c; else g->nw = 7; }
    int ne = cc_put(&g->cc, c, now);
    for (int e = 0; e < ne && alert[0]; e++) {               /* the DX alert: the call, or one element off ("maybe") */
        int d = cc__rdist(g->cc.ev[e], alert);
        if (d < 0 || d > 1) continue;
        if (AL.k != k || AL.gen != ch->gen) { AL.k = k; AL.gen = ch->gen; }
        AL.t = now ? now : 1; AL.maybe = d != 0 || g->cc.evtr[e] < 2; cc__cpy(AL.call, g->cc.ev[e], CC_W); AL.hz = ch->hz;
        pu_dx(&PU, ch->hz, now);
        if (!AL.t_log || now - AL.t_log > 600000u) {
            AL.t_log = now; char l[64], *p = ps(l, "CWDX ALERT "); p = ps(p, g->cc.ev[e]); p = ps(p, AL.maybe ? " (maybe) tone " : " tone ");
            p = pu(p, (uint32_t)(ch->hz + 0.5f)); *p = 0; icap_decode_out(l);
        }
    }
    const char *call = spot_put(&g->sp, c);                  /* a CQ spot only once its call is sure (cwcall.h)   */
    if (call && cc_spot(&g->cc, call, now, o)) spot_out(k, o);
    else if (ne && cc_spot_ready(&g->cc, now, o)) spot_out(k, o);
    dirty = 1;
}

static void eng_start(void)                                 /* the engine on the selected signal                  */
{
    eng_on = 0; eng_vis = 0; netxt = 0; etxt[0] = 0;
    int k = sel >= 0 ? sel : auto_sel;
    if (C.eng >= 3 || k < 0 || !eng_st || (C.eng == 0 && !nn_ok)) return;
    const cwl_engine_t *e = ENGS[C.eng];
    if (e->state_bytes > eng_room) return;
    cwl_cfg_t cfg; cwl_cfg_default(&cfg);
    cfg.tone_hz = X->ch[k].hz; cfg.tone_min = X->ch[k].hz - 100; cfg.tone_max = X->ch[k].hz + 100;
    cfg.wpm = cdx_wpm(&X->ch[k]);
    e->init(eng_st, &cfg);
    eng_on = 1;
}

/* heap: [decoder][engine state][CWNN.BIN]; again after ABOUT (the full screen borrows the large heap) */
static int heap_setup(void)
{
    heap = icap_heap(); heap_n = icap_heap_size();
    need_core = (sizeof(struct cdx) + 7) & ~7u;
    if (!heap || heap_n < need_core) return -1;
    X = (struct cdx *)heap;
    struct cdx_cfg cfg = { (float)C.lo, (float)C.hi, (float)C.det, (float)C.sql, C.maxch };
    cdx_init(X, &cfg, on_char, 0);
    need_eng = 0;
    for (int i = 0; i < 3; i++) if (ENGS[i]->state_bytes > need_eng) need_eng = ENGS[i]->state_bytes;
    need_eng = (need_eng + 7) & ~7u;
    eng_st = 0; eng_room = 0; nn_ok = 0;
    if (heap_n >= need_core + need_eng) {
        eng_st = heap + need_core; eng_room = need_eng;
        uint8_t *wb = eng_st + need_eng; uint32_t room = heap_n - need_core - need_eng, got = 0;
        int fd = icap_open("CWNN.BIN", ICAP_O_READ);
        if (fd >= 0) {
            int k;
            while (got < room && (k = icap_read(fd, wb + got, room - got > 4096 ? 4096 : (int)(room - got))) > 0) got += (uint32_t)k;
            icap_close(fd);
            nn_ok = cwl_nn_set_blob(wb, got) == 0;
        }
        /* MASTER.SCP (optional): its index and one block after CWNN.BIN */
        uint32_t at = (need_core + need_eng + got + 7) & ~7u, ixn = 256 * sizeof(struct scp_ix), bn = 8192;
        if (scp_ok) scp_close(&SCP);
        scp_ok = 0;
        if (C.scp && at + ixn + bn <= heap_n)
            scp_ok = scp_open(&SCP, "MASTER.SCP", (struct scp_ix *)(heap + at), 256, (char *)heap + at + ixn, bn) == 0;
    }
    if (C.eng == 0 && !nn_ok) C.eng = eng_st ? 2 : 3;         /* no CWNN.BIN: the matched filter                   */
    for (int k = 0; k < CDX_MAXCH; k++) { S[k].gen = 0xffff; S[k].nlog = 0; }
    sel = -1; auto_sel = -1; eng_on = 0; pu_init(&PU); AL.k = -1;
    return 0;
}

/* ---------------------------------------------------------------- drawing (480 x 120 panel) */
static struct bicat_gfx G; static struct gfx_surf P;
#define W 480
#define Y_TAG 17
#define Y_WF 34
#define H_WF 20
#define Y_LANE 56
static gfx_px c_bg, c_bar, c_acc, c_txt, c_dim, c_sel, c_tag, c_btn, c_red, pal[32];
static float wf_floor;
static uint32_t wf_frame;
static int win_idx;

static void colours(void)
{
    c_bg = GFX_ARGB(0xff, 0x10, 0x14, 0x18); c_bar = GFX_ARGB(0xff, 0x20, 0x28, 0x30); c_acc = GFX_ARGB(0xff, 0xff, 0x9a, 0x2e);
    c_txt = GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0); c_dim = GFX_ARGB(0xff, 0x98, 0xa0, 0xa8); c_sel = GFX_ARGB(0xff, 0x40, 0xe0, 0x50);
    c_tag = GFX_ARGB(0xff, 0xf0, 0xe0, 0x60); c_btn = GFX_ARGB(0xff, 0x2c, 0x34, 0x40); c_red = GFX_ARGB(0xff, 0xff, 0x50, 0x40);
    for (int i = 0; i < 32; i++) {                           /* dark blue - blue - cyan - yellow - white            */
        int t = i * 8, r, g, b;
        if (t < 64) { r = 0; g = 0; b = 40 + t * 2; }
        else if (t < 128) { r = 0; g = (t - 64) * 4; b = 168 + (t - 64); }
        else if (t < 192) { r = (t - 128) * 4; g = 255; b = 232 - (t - 128) * 3; }
        else { r = 255; g = 255; b = (t - 192) * 4; }
        pal[i] = GFX_ARGB(0xff, r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
    }
}

static float lg2(float v) { union { float f; uint32_t u; } q = { v }; return (float)((int)(q.u >> 23) - 127) + (float)(q.u & 0x7fffff) * (1.0f / 8388608.0f); }

static void wf_row(void)                                    /* the newest spectrum as the waterfall's top row      */
{
    for (int y = Y_WF + H_WF - 1; y > Y_WF; y--) {
        gfx_px *d = P.px + y * P.stride, *s = d - P.stride;
        for (int x = 0; x < W; x++) d[x] = s[x];
    }
    float lp[CDX_NB], sum = 0;
    for (int b = 0; b < CDX_NB; b++) { lp[b] = lg2(X->spec[b] + 1e-12f); sum += lp[b]; }
    float mean = sum / CDX_NB;
    wf_floor = wf_floor == 0 ? mean : 0.97f * wf_floor + 0.03f * mean;
    gfx_px *d = P.px + Y_WF * P.stride;
    for (int x = 0; x < W; x++) {
        int b = x * CDX_NB / W, ci = (int)((lp[b] - wf_floor + 0.5f) * 3.0f);
        d[x] = pal[ci < 0 ? 0 : ci > 31 ? 31 : ci];
    }
    int lo = C.lo * W / 3000, hi = C.hi * W / 3000;            /* the decode window's edges                          */
    if (lo > 0) d[lo] = c_acc;
    if (hi < W) d[hi - 1] = c_acc;
}

static int sig_x(int k, int pitch)                          /* x of a signal: on Icom's scope, else the waterfall */
{
    int x = bicat_scope_x((int)(X->ch[k].hz + 0.5f), pitch);
    if (x == -2) x = (int)(X->ch[k].hz * W / 3000.0f);
    return x;
}

static int text_of(int k, char *out, int max)              /* the last max characters of channel k, no leading ' ' */
{
    const char *t = X->ch[k].txt; int n = slen(t), a = n > max ? n - max : 0;
    while (t[a] == ' ' && a < n) a++;
    int j = 0; for (int i = a; i < n; i++) out[j++] = t[i];
    while (j && out[j - 1] == ' ') j--;
    out[j] = 0; return j;
}

/* the dial frequency of a tone, in 10 Hz (7025.30 kHz = 702530): CW = USB side, CW-R mirrored; 0 = no radio data */
static uint32_t dial10(float tone, int pitch)
{
    const struct bicat_stats *s = bicat_stats();
    if (!s || !s->freq_hz) return 0;
    int d = (int)(tone + 0.5f) - pitch; if ((s->mode >> 4) == 3) d = -d;
    return (uint32_t)(((int)s->freq_hz + d + 5) / 10);
}
static char *pk(char *p, uint32_t f10) { p = pu(p, f10 / 100); *p++ = '.'; *p++ = (char)('0' + f10 / 10 % 10); *p++ = (char)('0' + f10 % 10); return p; }
static int shown(int k)                                    /* trust=1: lanes of noise letters stay out            */
{
    if (!X->ch[k].used || !X->ch[k].nchar) return 0;
    if (!C.trust || S[k].cc.trust || S[k].gen != X->ch[k].gen) return 1;
    char t[CDX_TXT + 1]; int n = text_of(k, t, CDX_TXT);
    return n < 12 || cc_trust_text(t) >= 30;
}
static int alert_on(void) { return alert[0] && AL.k >= 0 && AL.t && icap_ticks() - AL.t < 120000u; }

static int lane_ch[4];
static void draw(void)
{
    char l[80], *p;
    int pitch = pitch_hz();
    /* title */
    gfx_fill(&P, 0, 0, W, Y_TAG - 1, c_bar); gfx_hline(&P, 0, Y_TAG - 1, W, c_acc);
    int nsig = 0; for (int k = 0; k < CDX_MAXCH; k++) if (X->ch[k].used && X->ch[k].nchar) nsig++;
    if (alert_on()) {                                       /* the DX alert: the call and its frequency, blinking */
        uint32_t f = dial10(AL.hz, pitch);
        p = ps(l, "DX "); p = ps(p, AL.call); if (AL.maybe) *p++ = '?'; *p++ = ' ';
        if (f) p = pk(p, f); else { p = pu(p, (uint32_t)(AL.hz + 0.5f)); p = ps(p, "Hz"); }
        *p = 0;
        gfx_text(&P, 4, 0, l, GFX_FONT_S, (icap_ticks() / 500) & 1 ? c_red : c_tag);
    } else {
        p = ps(l, "CWDX  "); p = pu(p, (uint32_t)nsig); p = ps(p, " sig  "); p = pu(p, (uint32_t)C.lo); *p++ = '-'; p = pu(p, (uint32_t)C.hi); *p = 0;
        gfx_text(&P, 4, 0, l, GFX_FONT_S, c_acc);
    }
    gfx_text(&P, 184, 0, "PILE", GFX_FONT_S, C.pile ? c_acc : c_txt);
    gfx_text(&P, 232, 0, "SET", GFX_FONT_S, c_txt);
    gfx_text(&P, 288, 0, "WIN", GFX_FONT_S, c_txt);
    p = ps(l, "ENG "); p = ps(p, ENGN[C.eng]); *p = 0;
    gfx_text(&P, 344, 0, l, GFX_FONT_S, c_txt);
    gfx_text(&P, 440, 0, "EXIT", GFX_FONT_S, c_txt);
    /* tags: left to right, a tag that would overlap the previous one is left out */
    gfx_fill(&P, 0, Y_TAG, W, Y_WF - Y_TAG, c_bg);
    int ord[CDX_MAXCH], xs[CDX_MAXCH], n = 0, cur = sel >= 0 ? sel : auto_sel;
    for (int k = 0; k < CDX_MAXCH; k++) if (shown(k)) {
        int x = sig_x(k, pitch);
        if (x < 0 || x >= W) continue;
        int j = n++; while (j > 0 && xs[j - 1] > x) { xs[j] = xs[j - 1]; ord[j] = ord[j - 1]; j--; }
        xs[j] = x; ord[j] = k;
    }
    int end = -1;
    for (int i = 0; i < n; i++) {
        int k = ord[i], x = xs[i];
        if (x <= end && k != cur) continue;
        char t[32]; int m = text_of(k, t, C.tag);
        if (S[k].gen == X->ch[k].gen && S[k].cc.trust >= 2) { cc__cpy(t, S[k].cc.best, CC_W); m = slen(t); }   /* its call */
        gfx_px c = k == cur ? c_sel : alert_on() && k == AL.k && X->ch[k].gen == AL.gen ? c_red : c_tag;
        gfx_vline(&P, x, Y_TAG + 1, 15, c);
        gfx_vline(&P, x + 1, Y_TAG + 1, 15, c);
        end = gfx_text(&P, x + 3, Y_TAG, t, GFX_FONT_S, c) + 4;
        (void)m;
    }
    /* lanes: the selected signal first, then the most recently active */
    gfx_fill(&P, 0, Y_LANE, W, P.h - Y_LANE, c_bg);
    int nl = 0;
    if (cur >= 0 && X->ch[cur].used) lane_ch[nl++] = cur;
    while (nl < 4) {
        int best = -1; uint32_t bt = 0;
        for (int k = 0; k < CDX_MAXCH; k++) {
            if (!shown(k) || S[k].gen != X->ch[k].gen) continue;
            int used = 0; for (int i = 0; i < nl; i++) if (lane_ch[i] == k) used = 1;
            if (!used && S[k].t_char >= bt) { bt = S[k].t_char; best = k; }
        }
        if (best < 0) break;
        lane_ch[nl++] = best;
    }
    struct pu_res pr; pu_predict(&PU, &pr);
    if (C.pile && nl == 4) nl = 3;                          /* PILE: the last line is the pile-up tracker's       */
    for (int i = nl; i < 4; i++) lane_ch[i] = -1;
    if (C.pile) {
        static const char *const PAT[5] = { "", "FIXED", "UP", "DOWN", "UP/DOWN" };
        p = ps(l, "PILE ");
        if (!pr.n) p = ps(p, "listening: no 5NN / 599 decoded yet");
        else {
            uint32_t fl = dial10(pr.last, pitch), fp = dial10(pr.prev, pitch), fn = dial10(pr.next, pitch);
            if (pr.n >= 2) { p = ps(p, "prev "); p = fp ? pk(p, fp) : pu(p, (uint32_t)pr.prev); *p++ = ' '; }
            p = ps(p, "last "); p = fl ? pk(p, fl) : pu(p, (uint32_t)pr.last); *p++ = ' ';
            if (pr.pattern) { p = ps(p, PAT[pr.pattern]); *p++ = ' '; }
            p = ps(p, "next~"); p = fn ? pk(p, fn) : pu(p, (uint32_t)(pr.next < 0 ? 0 : pr.next));
        }
        *p = 0;
        gfx_text(&P, 0, Y_LANE + 48, l, GFX_FONT_S, pr.n ? c_acc : c_dim);
    }
    for (int i = 0; i < nl; i++) {
        int k = lane_ch[i], y = Y_LANE + i * 16, eng = i == 0 && k == cur && eng_on && eng_vis && netxt >= 6;
        p = l; uint32_t hz = (uint32_t)(X->ch[k].hz + 0.5f);
        if (hz < 1000) *p++ = ' ';
        p = pu(p, hz); *p++ = ' ';
        uint32_t w = (uint32_t)(cdx_wpm(&X->ch[k]) + 0.5f); if (w < 10) *p++ = ' ';
        p = pu(p, w); p = ps(p, "W "); *p = 0;
        gfx_px c = k == cur ? c_sel : c_txt;
        gfx_text(&P, 0, y, l, GFX_FONT_S, k == cur ? c_sel : c_dim);
        char t[64];
        if (eng) { int a = netxt > 46 ? netxt - 46 : 0; int j = 0; while (etxt[a] == ' ' && a < netxt) a++; for (; a < netxt; a++) t[j++] = etxt[a]; t[j] = 0; }
        else text_of(k, t, i == 0 && k == cur ? 46 : 50);
        gfx_text(&P, 72, y, t, GFX_FONT_S, c);
        if (i == 0 && k == cur && C.eng < 3) gfx_text(&P, W - 8 * slen(ENGN[C.eng]), y, ENGN[C.eng], GFX_FONT_S, eng ? c_sel : c_dim);
    }
    if (!nl) gfx_text(&P, 4, Y_LANE, "listening ... (CW in the passband: tune the stations in)", GFX_FONT_S, c_dim);
    bicat_gfx_present();
}

/* ---------------------------------------------------------------- ABOUT */
/* B-ICAT gives no full screen while an app holds the large heap (screen.c: heap_t2 -> busy), so with it ABOUT is
 * drawn in the panel itself: name, version, text, the manual's QR code. With the small heap: the shared about_show. */
static const char *const AB[] = { "Every CW signal in the passband at once:", "a decoder per signal, tags on Icom's",
                                  "scope, CQ / TEST spots, the daily log.", "Touch a tag or a lane: that signal,",
                                  "also copied by a CW-lab engine (ENG).", "SET: settings (CWDX.CFG)." };
static void about(void)
{
    struct bicat_gfx g;
    if (bicat_screen_open(&g) == 0) {
        struct gfx_surf s = { g.px, g.w, g.h, g.stride };
        about_show(&s, "CWDX", VERSION, "cwdx", AB, 6);
        bicat_screen_close();
        gfx_fill(&P, 0, 0, W, P.h, c_bg); dirty = 1;
        return;
    }
    static uint8_t m[QR_MAX * QR_MAX];
    gfx_fill(&P, 0, 0, W, P.h, c_bg);
    gfx_fill(&P, 0, 0, W, 16, c_bar); gfx_hline(&P, 0, 16, W, c_acc);
    gfx_text(&P, 4, 0, "ABOUT CWDX  version " VERSION, GFX_FONT_S, c_acc);
    for (int i = 0; i < 5; i++) gfx_text(&P, 4, 18 + i * 16, AB[i], GFX_FONT_S, i < 3 ? c_txt : c_dim);
    gfx_text(&P, 4, 100, "billytech.org/ham/icom/ic705/cwdx", GFX_FONT_S, c_acc);
    int qn = qr_encode(ABOUT_URL "cwdx", m);
    if (qn) { int sc = 100 / (qn + 8); if (sc < 1) sc = 1; qr_draw(&P, W - (qn + 8) * sc - 4, 18, m, qn, sc); }
    bicat_gfx_present();
    struct bicat_input e; int armed = 0; static int16_t ab[256];
    while (!icap_should_stop()) {                            /* any touch or EXIT returns; the decoder keeps going */
        int n = icap_audio_read(ab, 256);
        if (n > 0) cdx_feed(X, ab, n); else icap_sleep_ms(10);
        int done = 0;
        while (bicat_input_get(&e)) {
            if ((e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) || (e.type == BICAT_IN_CHAR && (e.code == 0x1b || e.code == 0x0d))) done = 1;
            if (e.type == BICAT_IN_TOUCH_DOWN) armed = 1;
            if (e.type == BICAT_IN_TOUCH_UP && armed) done = 1;
        }
        if (done) break;
    }
    gfx_fill(&P, 0, 0, W, P.h, c_bg); wf_floor = 0; dirty = 1;
}

/* ---------------------------------------------------------------- input */
static int nearest(int x)
{
    int pitch = pitch_hz(), best = -1, bd = 40;
    for (int k = 0; k < CDX_MAXCH; k++) if (X->ch[k].used && X->ch[k].nchar) {
        int d = sig_x(k, pitch) - x; if (d < 0) d = -d;
        if (d < bd) { bd = d; best = k; }
    }
    return best;
}
static void select_ch(int k)
{
    if (k == (sel >= 0 ? sel : auto_sel) && sel >= 0) { sel = -1; }      /* the selected one again: automatic        */
    else if (k >= 0) { sel = k; sel_gen = X->ch[k].gen; }
    eng_start(); dirty = 1;
}

static int quit;
static void input(void)
{
    struct bicat_input e;
    while (bicat_input_get(&e)) {
        if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) { quit = 1; return; }
        if (e.type == BICAT_IN_CHAR && e.code == 0x1b) { quit = 1; return; }
        if (e.type != BICAT_IN_TOUCH_DOWN || !(e.flags & BICAT_INF_PANEL)) continue;
        int x = e.x - G.x, y = e.y - G.y;
        if (y < Y_TAG) {
            if (x < 176) { if (alert_on() && X->ch[AL.k].used && X->ch[AL.k].gen == AL.gen) select_ch(AL.k); else if (!alert_on()) about(); }
            else if (x < 224) { C.pile = !C.pile; dirty = 1; }                /* PILE                                */
            else if (x < 276) { for (int k = 0; k < CDX_MAXCH; k++) if (S[k].nlog) log_flush(k); bicat_app_start("CWDXSET.APP"); quit = 1; return; }
            else if (x < 336) {                                              /* WIN                                 */
                win_idx = (win_idx + 1) & 3; C.lo = WINS[win_idx][0]; C.hi = WINS[win_idx][1];
                cdx_set_window(X, (float)C.lo, (float)C.hi); dirty = 1;
            } else if (x < 432) {                                            /* ENG                                 */
                do C.eng = (C.eng + 1) & 3; while ((C.eng == 0 && !nn_ok) || (C.eng < 3 && !eng_st));
                eng_start(); dirty = 1;
            } else { quit = 1; return; }
        } else if (y < Y_LANE) select_ch(nearest(x));
        else { int i = (y - Y_LANE) / 16; if (i < 4 && lane_ch[i] >= 0) select_ch(lane_ch[i]); }
    }
}

/* ---------------------------------------------------------------- main */
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    icap_clear();
    cfg_load();
    for (int i = 0; i < 4; i++) if (WINS[i][0] == C.lo && WINS[i][1] == C.hi) win_idx = i;
    if (!bicat_present() || !BICAT_HAS(gfx_tab) || bicat_gfx_open(&G) != 0 || G.format != BICAT_GFX_ARGB4444) {
        icap_set_line(0, "CWDX " VERSION ": needs B-ICAT (API 26) and its panel");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    P.px = G.px; P.w = G.w; P.h = G.h; P.stride = G.stride;
    colours();
    gfx_fill(&P, 0, 0, W, P.h, c_bg);
    if (heap_setup() != 0) {
        char l[80], *p = ps(l, "CWDX needs "); p = pu(p, need_core / 1024); p = ps(p, " KB of app heap, has "); p = pu(p, heap_n / 1024); p = ps(p, " KB"); *p = 0;
        gfx_text(&P, 4, 20, l, GFX_FONT_S, c_acc); gfx_text(&P, 4, 40, "(BICAT.CFG t2exec=1)", GFX_FONT_S, c_dim); bicat_gfx_present();
        while (!icap_should_stop()) { struct bicat_input e; while (bicat_input_get(&e)) if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) return 1; icap_sleep_ms(100); }
        return 1;
    }
    bicat_scope_panel(1);                                                    /* stay shown under Icom's scope       */
    static int16_t buf[256]; static char eout[128];
    uint32_t t_draw = 0, t_sec = icap_ticks();
    while (!quit && !icap_should_stop()) {
        int n = icap_audio_read(buf, 256);
        if (n > 0) {
            cdx_feed(X, buf, n);
            if (eng_on) {
                int m = ENGS[C.eng]->run(eng_st, buf, n, eout, sizeof eout);
                for (int i = 0; i < m; i++) {
                    if (netxt >= (int)sizeof etxt - 1) { for (int j = 1; j < netxt; j++) etxt[j - 1] = etxt[j]; netxt--; }
                    if (!(eout[i] == ' ' && (!netxt || etxt[netxt - 1] == ' '))) etxt[netxt++] = eout[i];
                }
                etxt[netxt] = 0; if (m > 0) dirty = 1;
            }
            if (X->frames != wf_frame && !(X->frames & 1)) { wf_frame = X->frames; wf_row(); dirty = 1; }
        } else if (n == 0) icap_sleep_ms(10);
        input();
        if (quit) break;
        uint32_t now = icap_ticks();
        if (now - t_sec >= 1000) {                                           /* once a second                       */
            t_sec = now;
            int best = -1; uint32_t br = 0;
            for (int k = 0; k < CDX_MAXCH; k++) {
                struct sig *g = &S[k]; struct cdx_ch *ch = &X->ch[k];
                if (g->nlog && (!ch->used || g->gen != ch->gen || now - g->t_log > 5000)) log_flush(k);
                g->rate -= g->rate >> 5;                                     /* ~30 s memory                        */
                if (ch->used && g->gen == ch->gen && g->rate > br) { br = g->rate; best = k; }
            }
            if (sel >= 0 && (!X->ch[sel].used || X->ch[sel].gen != sel_gen)) { sel = -1; eng_start(); }
            if (sel < 0 && best != auto_sel) { auto_sel = best; eng_start(); }
            { int k = sel >= 0 ? sel : auto_sel; if (eng_on && k >= 0) eng_vis = cdx_eng_shown(&X->ch[k], eng_vis); }
            dirty = 1;
        }
        if (alert_on() && now - t_draw >= 500) dirty = 1;                  /* the alert blinks                    */
        if (dirty && now - t_draw >= 120) { t_draw = now; dirty = 0; draw(); }
    }
    for (int k = 0; k < CDX_MAXCH; k++) if (S[k].nlog) log_flush(k);
    bicat_scope_panel(0);
    bicat_gfx_close();
    return 0;
}
