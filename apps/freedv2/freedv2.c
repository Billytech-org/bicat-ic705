/* FREEDV - B-ICAT FreeDV 1600 / 700D / 700E transceiver on our own modems and Codec 2 (apps/common/own_fdv1600.h,
 * own_c2dec.h, own_c2enc.h; 700D / 700E: own_ofdm700.h, own_ldpc_ra.h, own_c2_700c.h, own_rtext700.h).
 * Receive: tune USB on a FreeDV frequency; the app syncs within +-100 Hz (1600) / +-60 Hz (700D / 700E), shows
 * SYNC, the SNR (3 kHz) and the offset, plays the speech (VOICE turns it off) and shows the text channel in large
 * letters (700D / 700E: a reliable-text callsign replaces it once decoded). MODE (button row) cycles 1600 / 700D /
 * 700E; the choice is kept in FREEDV.CFG. 700D / 700E load the Codec 2 700C tables from FDV700C.BIN (app folder).
 * Transmit (tx=1, USB-D, DATA MOD = WLAN): hold the PTT and talk; the text channel sends BICAT.CFG mycall=.
 * Memory: every mode's receive / transmit state lives in the app heap, one union (RX and TX never run together),
 * the 700C tables after it (docs/SIZE_AND_STORAGE.md, docs/MEMORY_MOVES.md).
 * Screen as FREEDV.APP 0.2 (docs/manual/screens/24_freedv): title bar, waterfall 0..3 kHz with the signal's band
 * marked in green, status line, text, EXIT button (0.3.1; the EXIT key works too). HALF / FULL, ABOUT (title bar or
 * FUNCTION).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: see the three headers (Rowe's Codec 2 description, the FreeDV specification, golden-data
 * measurements in docs/rewrite/codec2/JOURNAL.md). */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/radio.h"
#include "../common/about.h"
#include "../common/wf.h"
#include "../common/own_fdv1600.h"
#include "../common/own_c2dec.h"
#include "../common/own_c2enc.h"
#include "../common/own_ofdm700.h"
#include "../common/own_c2_700c.h"
#include "../common/own_rtext700.h"

#define VERSION "0.4.1"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_OK   GFX_ARGB(0xff, 0x30, 0xc0, 0x50)
#define C_RED  GFX_ARGB(0xff, 0xd0, 0x30, 0x30)

void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }

static struct view V; static struct gfx_surf S; static struct wf WFS;
/* mode state in the app heap: one of these at a time (receive and transmit never run together) */
union mst {
    struct { struct fdv_rx rx; struct c2dec dec; } r16;
    struct { struct fdv_tx tx; struct c2enc enc; } t16;
    struct { struct o7_rx rx; struct c700dec dec; struct rt7_rx rt; } r7;
    struct { struct o7_tx tx; struct c700enc enc; int16_t air[O7_NSMAX * O7_NSYM + O7_NSYM + O7_BPFN]; } t7;
};
#define M16 0
#define M7D 1
#define M7E 2
static const char *const MNAME[3] = { "1600", "700D", "700E" };
static union mst *M; static int16_t *VQ7; static int vq_ok, heap_ok, mode;
#define RX  (M->r16.rx)
#define DEC (M->r16.dec)
#define R7  (M->r7.rx)
static int voice = 1, dirty = 1, tx_on, frames, gfx_ok;
static char mycall[16] = "N0CALL", txtext[24], lastline[48], rtcall[12];
static int16_t PCM[320];

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pi(char *p, int v) { char t[12]; int n = 0; if (v < 0) { *p++ = '-'; v = -v; } do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }

/* ---------------------------------------------------------------- receive */
static void spk(int n)
{
    if (!voice || tx_on) return;
    int off = 0, tries = 0;
    while (off < n && tries < 3) { int k = bicat_spk_write(PCM + off, n - off); if (k < 0) break; if (k == 0) tries++; off += k > 0 ? k : 0; }
}
static void on_frame(void *ctx, const uint8_t *c7, int fl)
{
    (void)ctx; (void)fl; frames++;
    spk(c2dec_frame(&DEC, c7, PCM));
}
/* 700D / 700E packet: 4 / 2 Codec 2 700C frames of 28 bits */
static void on_packet(void *ctx, const uint8_t *pl, int fl)
{
    (void)ctx; (void)fl; frames++;
    for (int i = 0; i < R7.m->k / 28; i++) {
        uint8_t b[4] = { 0 };
        for (int j = 0; j < 28; j++) b[j >> 3] |= (uint8_t)(o7_bit(pl, 28 * i + j) << (7 - (j & 7)));
        spk(c700_dec_frame(&M->r7.dec, b, PCM));
    }
}
static void on_rtext(void *ctx, const float *soft, int n)
{
    (void)ctx;
    for (int i = 0; i < n; i++) if (rt7_rx_bit(&M->r7.rt, soft[i])) {
        int j = 0; while (M->r7.rt.str[j] && j < 11) { if (M->r7.rt.str[j] != rtcall[j]) dirty = 1; rtcall[j] = M->r7.rt.str[j]; j++; }
        if (rtcall[j]) dirty = 1;
        rtcall[j] = 0;
    }
}
/* receiver views common to the modes */
static int rx_sync(void) { return !heap_ok ? 0 : mode == M16 ? RX.sync : R7.sync; }
static float rx_snr(void) { return mode == M16 ? RX.snr_db : R7.snr_db; }
static float rx_foff(void) { return mode == M16 ? RX.foff : R7.foff; }
static const char *rx_text(void) { return !heap_ok ? "" : mode == M16 ? RX.text : rtcall[0] ? rtcall : R7.text; }
static void rx_feed(const int16_t *b, int n)
{
    if (!heap_ok) return;
    if (mode == M16) fdv_rx_feed(&RX, b, n, on_frame, 0);
    else o7_rx_feed(&R7, b, n, on_packet, 0);
}

/* heap: [union mst][FDV700C.BIN tables]; the tables load once, at the first 700D / 700E start */
static int load_vq(void)
{
    if (vq_ok) return 0;
    uint32_t base = (sizeof(union mst) + 7u) & ~7u, need = base + 2u * C7_VQN;
    if (icap_heap_size() < need) { ps(lastline, "700D/E: app heap too small"); return -1; }
    VQ7 = (int16_t *)((uint8_t *)icap_heap() + base);
    int fd = icap_open("FDV700C.BIN", ICAP_O_READ);
    if (fd < 0) { ps(lastline, "700D/E: FDV700C.BIN missing"); return -1; }
    uint8_t h[16]; uint32_t got = 0; int k;
    if (icap_read(fd, h, 16) != 16) got = 1u << 30;
    while (got < 2u * C7_VQN && (k = icap_read(fd, (uint8_t *)VQ7 + got, 2u * C7_VQN - got > 4096 ? 4096 : 2u * C7_VQN - got)) > 0) got += (uint32_t)k;
    icap_close(fd);
    uint16_t sum = 0; for (int i = 0; i < C7_VQN; i++) sum = (uint16_t)(sum + (uint16_t)VQ7[i]);
    if (got != 2u * C7_VQN || h[0] != 'F' || h[6] != 'C' || h[7] != '1' || h[8] != C7_K || (h[14] | h[15] << 8) != sum) {
        ps(lastline, "700D/E: FDV700C.BIN does not match"); return -1;
    }
    vq_ok = 1; return 0;
}
static void rx_start(void)
{
    heap_ok = M != 0; rtcall[0] = 0;
    if (!heap_ok) return;
    memset(M, 0, sizeof *M);                                     /* the union held the other mode or the TX state */
    if (mode == M16) { fdv_rx_init(&RX); c2dec_init(&DEC, 1300); return; }
    if (load_vq() < 0) { heap_ok = 0; return; }
    o7_rx_init(&R7, mode == M7D ? &O7_700D : &O7_700E); R7.text_cb = on_rtext;
    c700_dec_init(&M->r7.dec, VQ7); rt7_rx_init(&M->r7.rt, &R7.ld);
}
static void cfg_save(void)
{
    int fd = icap_open("FREEDV.CFG", ICAP_O_WRITE); if (fd < 0) return;
    char t[16]; char *p = ps(t, "mode="); p = ps(p, MNAME[mode]); ps(p, "\n");
    icap_write(fd, t, (uint32_t)(p - t + 1)); icap_close(fd);
}
static void cfg_load(void)
{
    char b[32]; int fd = icap_open("FREEDV.CFG", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) return; b[n] = 0;
    for (int m = 0; m < 3; m++) { const char *q = MNAME[m]; int i = 0; while (q[i] && b[5 + i] == q[i]) i++; if (!q[i] && b[0] == 'm') mode = m; }
}

/* ---------------------------------------------------------------- screen */
static int y_wf(void) { return V.half ? 30 : 30; }
static int h_wf(void) { return V.half ? 40 : 46; }
static void title(void)
{
    struct icap_radio rs; char t[64], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "FreeDV", GFX_FONT_S, C_ACC);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
        uint32_t k = rs.freq_hz / 100u; p = pi(p, (int)(k / 10000u)); *p++ = '.'; uint32_t r = k % 10000u;
        *p++ = (char)('0' + r / 1000); *p++ = (char)('0' + r / 100 % 10); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10);
        p = ps(p, (rs.mode >> 4) == 1 ? " USB" : " (USB!)");
        gfx_text(&S, 64, 2, t, GFX_FONT_S, (rs.mode >> 4) == 1 ? C_TXT : C_ACC);
    }
    { char f[32]; radio_filter(f); f[12] = 0; gfx_text(&S, 250, 2, f, GFX_FONT_S, C_DIM); }
    if (tx_on) { gfx_fill(&S, 340, 1, 40, 17, C_RED); gfx_text(&S, 348, 2, "TX", GFX_FONT_S, C_TXT); }
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void status(void)
{
    int y = y_wf() + h_wf() + 8;
    gfx_fill(&S, 0, y_wf() + h_wf(), W, 6, C_BG);
    if (rx_sync() == 2) {                                       /* the signal's band + offset                       */
        float lo = 860.0f, hi = 2140.0f;                        /* 1600: 1500 +- 640 Hz                             */
        if (mode != M16) { lo = (float)R7.m->pbin0 * 8000.0f / (float)R7.m->M; hi = lo + (float)(R7.m->np - 1) * 8000.0f / (float)R7.m->M; }
        int x0 = wf_x(&WFS, lo + rx_foff()), x1 = wf_x(&WFS, hi + rx_foff());
        if (x0 < 0) x0 = 0;
        if (x1 > W) x1 = W;
        gfx_fill(&S, x0, y_wf() + h_wf() + 1, x1 - x0, 2, C_OK);
    }
    gfx_fill(&S, 0, y, W, 20, C_BG);
    char t[64], *p = t;
    if (tx_on) { gfx_fill(&S, 6, y, 60, 19, C_RED); gfx_text(&S, 22, y + 2, "TX", GFX_FONT_S, C_TXT); p = ps(p, "sending "); p = ps(p, txtext); }
    else if (rx_sync() == 2) {
        gfx_fill(&S, 6, y, 60, 19, C_OK); gfx_text(&S, 14, y + 2, "SYNC", GFX_FONT_S, C_BG);
        float sn = rx_snr(), fo = rx_foff();
        p = ps(p, MNAME[mode]); p = ps(p, "  SNR "); int s = (int)(sn + (sn >= 0 ? 0.5f : -0.5f)); if (s >= 0) *p++ = '+'; p = pi(p, s);
        p = ps(p, " dB  offset "); int o = (int)(fo + (fo >= 0 ? 0.5f : -0.5f)); if (o >= 0) *p++ = '+'; p = pi(p, o);
    } else if (!heap_ok) { gfx_fill(&S, 6, y, 60, 19, C_RED); gfx_text(&S, 14, y + 2, "----", GFX_FONT_S, C_TXT); p = ps(p, MNAME[mode]); p = ps(p, " not available"); }
    else { gfx_fill(&S, 6, y, 60, 19, C_BTN); gfx_text(&S, 14, y + 2, "----", GFX_FONT_S, C_DIM); p = ps(p, "searching for a FreeDV "); p = ps(p, MNAME[mode]); p = ps(p, " signal"); }
    gfx_text(&S, 76, y + 2, t, GFX_FONT_S, C_TXT);
    if (!V.half) {                                              /* VOICE switch                                    */
        gfx_fill(&S, 392, y, 84, 19, voice ? C_BTN : C_BAR);
        gfx_text(&S, 400, y + 2, voice ? "VOICE on" : "VOICE off", GFX_FONT_S, voice ? C_TXT : C_DIM);
    }
    /* text channel, large: the last characters received */
    int ty = y + 26;
    if (V.half) { if (ty + 24 > S.h) return; }
    gfx_fill(&S, 0, ty, W, 26, C_BG);
    const char *tx = rx_text(); int n = 0; while (tx[n]) n++;
    if (n > 38) tx += n - 38;
    gfx_text(&S, 6, ty, tx, GFX_FONT_L, C_TXT);
    if (V.half) return;
    gfx_fill(&S, 0, 228, 290, 18, C_BG);
    if (lastline[0]) { char l[48]; int i = 0; while (lastline[i] && i < 35) { l[i] = lastline[i]; i++; } l[i] = 0;   /* 35: up to the MODE button */
                       gfx_text(&S, 6, 228, l, GFX_FONT_S, C_DIM); }
    gfx_fill(&S, 292, 222, 88, 28, C_BTN); gfx_text(&S, 316, 228, MNAME[mode], GFX_FONT_S, C_ACC);    /* MODE: 1600 / 700D / 700E */
    gfx_fill(&S, 384, 222, 92, 28, C_BTN); gfx_text(&S, 414, 228, "EXIT", GFX_FONT_S, C_TXT);   /* docs/APP_LAYOUT.md button row */
}
static void draw_all(void)
{
    gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    wf_init(&WFS, &S, 0, y_wf(), W, h_wf());
    title(); wf_scale(&WFS, 21, 1500.0f, C_BG, C_DIM, C_ACC); status(); view_present(&V); dirty = 0;
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; draw_all(); } }
static void about(void)
{
    static const char *const A[] = { "FreeDV 1600 digital voice (HF).", "USB on a FreeDV frequency: sync,", "SNR, offset, text; speech on the",
                                     "speaker. PTT with tx=1, USB-D:", "Codec 2 1300 + 16 DQPSK carriers.", "Own modem and Codec 2 (B-ICAT)." };
    if (V.half) view_to(0);
    if (!V.half) about_show(&S, "FreeDV", VERSION, "freedv", A, 6);
    draw_all();
}

/* ---------------------------------------------------------------- transmit: PTT held -> mic -> Codec 2 -> modem */
static int ptt_down(void)
{
    struct icap_radio rs;
    if (icap_radio_state(&rs) != 0) return 0;
    return (rs.reserved[0] & BICAT_RS_PTT_VALID) && (rs.reserved[0] & BICAT_RS_OPERATOR);
}
static int tx_write(const int16_t *b, int n)
{
    int off = 0; uint32_t t0 = icap_ticks();
    while (off < n) {
        int k = icap_tx_write(b + off, n - off);
        if (k < 0) return k;
        off += k;
        if (k == 0) { if (icap_ticks() - t0 > 2000u || icap_should_stop()) return -1; icap_sleep_ms(5); }
    }
    return n;
}
static void voice_tx(void)
{
    if (bicat_tx_set_rate(8000) != 8000) { ps(lastline, "TX: no 8 kHz transmit audio"); return; }
    bicat_tx_set_keying(BICAT_KEY_EXTERNAL);
    /* Voice source (docs/MIC_PATH.md, 2026-12-13): the wired mic cannot reach the CPU while our signal is on the air,
     * and BICAT_STREAM_MIC carries the transmit mix (our own modem). Use the WLAN remote's mic (RS-MS3A / RS-BA1 /
     * wfview) when the runtime offers it; with no client connected the modem sends silence + the text channel.
     * Older runtimes (no NETMIC probe bit): the old stream, as before. */
    int net = bicat_audio_set_stream(BICAT_STREAM_NETMIC) == 0;
    if (!net && bicat_audio_set_stream(BICAT_STREAM_MIC) != 0) { ps(lastline, "TX: no microphone stream"); return; }
    if (icap_tx_begin() < 0) { bicat_audio_set_stream(BICAT_STREAM_RX_AF); ps(lastline, "TX refused: tx=1, USB-D, DATA MOD=WLAN"); return; }
    char *q = ps(txtext, mycall); ps(q, " ");
    const struct o7_mode *m7 = mode == M7D ? &O7_700D : &O7_700E;
    int per = mode == M16 ? 1 : m7->k / 28, j7 = 0; uint8_t pl[LDPC_RA_KMAX / 8] = { 0 };
    memset(M, 0, sizeof *M);                                     /* the receive state is rebuilt after TX         */
    if (mode == M16) { fdv_tx_init(&M->t16.tx, txtext); c2enc_init(&M->t16.enc, 1300); }
    else { o7_tx_init(&M->t7.tx, m7, txtext); c700_enc_init(&M->t7.enc, VQ7); }
    tx_on = 1; bicat_spk_stop(); if (gfx_ok) { title(); status(); view_present(&V); }
    static int16_t mic[320], air[320]; int np = 0, held = 1, nfr = 0; uint32_t heard = icap_ticks();
    for (int fin = 0; !icap_should_stop(); ) {
        if (!fin) {
            if (held && !ptt_down()) held = 0;
            if (!held) { for (int i = 0; i < 320; i++) mic[i] = 0; fin = 1; np = 320; }   /* silence lets the filters ring out */
            else {
                int n = icap_audio_read(mic + np, 320 - np);
                if (n <= 0) {                                    /* no remote audio: keep the modem fed with silence */
                    if (icap_ticks() - heard < 60u) { icap_sleep_ms(5); continue; }
                    for (int i = np; i < 320; i++) mic[i] = 0;
                    n = 320 - np;
                } else heard = icap_ticks();
                np += n;
                if (np < 320) continue;
            }
        }
        np = 0;
        if (mode == M16) {
            uint8_t c7[8]; c2enc_frame(&M->t16.enc, mic, c7);
            fdv_tx_frame(&M->t16.tx, c7, air);
            if (tx_write(air, 320) < 0 || fin) break;
        } else {                                                 /* 700C frames into the packet; a full packet is sent */
            uint8_t b[4]; c700_enc_frame(&M->t7.enc, mic, b);
            for (int i = 0; i < 28; i++) if (o7_bit(b, i)) pl[(28 * j7 + i) >> 3] |= (uint8_t)(0x80 >> ((28 * j7 + i) & 7));
            if (++j7 < per) continue;
            j7 = 0;
            int n = o7_tx_frame(&M->t7.tx, pl, M->t7.air);
            for (unsigned i = 0; i < sizeof pl; i++) pl[i] = 0;
            if (tx_write(M->t7.air, n) < 0) break;
            if (fin) { n = o7_tx_end(&M->t7.tx, M->t7.air); tx_write(M->t7.air, n); break; }
        }
        nfr++;
    }
    icap_tx_end();
    bicat_audio_set_stream(BICAT_STREAM_RX_AF);
    tx_on = 0;
    q = ps(lastline, net ? "TX end (WLAN mic): " : "TX end: "); q = pi(q, nfr); ps(q, " frames");
    icap_decode_out(lastline);
    rx_start(); dirty = 1;
}

static void read_call(void)
{
    char b[16]; int fd = icap_open("@MYCALL", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) return; b[n] = 0;
    for (int i = 0; i < n; i++) if (b[i] <= ' ') { b[i] = 0; break; }
    if (b[0]) ps(mycall, b);
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    gfx_ok = bicat_present() && view_open(&V, 0) == 0;
    if (!gfx_ok) icap_set_line(0, "FREEDV: no B-ICAT screen, decoding to the log");
    else S = V.s;
    bicat_audio_set_rate(8000);
    if (icap_heap() && icap_heap_size() >= sizeof(union mst)) M = (union mst *)icap_heap();
    cfg_load(); rx_start(); read_call();
    if (gfx_ok) draw_all();
    icap_decode_out("FreeDV " VERSION ": own modem and Codec 2");
    static int16_t ab[320]; struct bicat_input e; uint32_t last = 0; int quit = 0, was_sync = 0; char lasttext[48] = { 0 };
    while (!quit && !icap_should_stop()) {
        int n;
        while ((n = icap_audio_read(ab, 320)) > 0) { rx_feed(ab, n); if (gfx_ok) wf_feed(&WFS, ab, n); }
        int sy = rx_sync();
        if (sy == 2 && !was_sync) icap_decode_out("FreeDV: sync");
        if (sy != 2 && was_sync) {
            icap_decode_out("FreeDV: sync lost");
            if (mode != M16 && rtcall[0]) { R7.text[0] = 0; R7.tn = 0; }   /* raw reliable-text bits read as varicode */
            rtcall[0] = 0;
        }
        if (sy != was_sync) dirty = 1;
        was_sync = sy == 2 ? 2 : 0;
        { const char *t = rx_text(); int i = 0; while (t[i] && t[i] == lasttext[i]) i++;   /* new text: redraw  */
          if (t[i] != lasttext[i]) { int k = 0; while (t[k] && k < 47) { lasttext[k] = t[k]; k++; } lasttext[k] = 0; dirty = 1; } }
        if (ptt_down() && heap_ok) { voice_tx(); dirty = 1; }
        while (gfx_ok && bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) quit = 1;
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_FUNCTION) { about(); continue; }
            if (e.type != BICAT_IN_TOUCH_DOWN) continue;
            if (V.half) { if (e.flags & BICAT_INF_PANEL) view_to(0); continue; }
            if (!(e.flags & BICAT_INF_GRAB)) continue;
            int x = e.x, y = e.y - BICAT_SCREEN_Y;
            if (y < 20 && x >= 388 && x < 440) { view_to(1); continue; }
            if (y < 20 && x >= 246 && x < 380) { bicat_rx_panel(); draw_all(); continue; }
            if (y < 20) { about(); continue; }
            int ys = y_wf() + h_wf() + 8;
            if (y >= ys && y < ys + 20 && x >= 388) { voice = !voice; if (!voice) bicat_spk_stop(); dirty = 1; }
            if (y >= 222 && x >= 384) quit = 1;                       /* EXIT button                                  */
            else if (y >= 222 && x >= 292) {                          /* MODE button: 1600 -> 700D -> 700E            */
                mode = (mode + 1) % 3; bicat_spk_stop(); lastline[0] = 0; rx_start(); cfg_save(); lasttext[0] = 0;
                if (heap_ok) { char t[32]; ps(ps(t, "FreeDV mode "), MNAME[mode]); icap_decode_out(t); }
                draw_all(); continue;
            }
        }
        if (gfx_ok && (dirty || WFS.dirty || icap_ticks() - last >= 500u)) {
            if (icap_ticks() - last >= 500u) { last = icap_ticks(); title(); }
            status(); view_present(&V); dirty = 0; WFS.dirty = 0;
        }
        icap_sleep_ms(10);
    }
    bicat_spk_stop();
    if (gfx_ok) view_close(&V);
    return 0;
}
