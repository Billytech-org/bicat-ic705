/* SSTV -- B-ICAT SSTV receiver and transmitter, 28 modes, JPEG and BMP pictures, 8 kHz audio.
 * SSTV 0.5 (sstv24, 2026-12-08, docs/rewrite/sstv24.md):
 * Modes (RX and TX): Martin M1-M4, Scottie S1-S4 / DX, Robot 12 / 24 / 36 / 72 colour, Robot B/W 8 / 12 / 24,
 *   PD 50 / 90 / 120 / 160 / 180 / 240 / 290, Wraase SC2-180, Pasokon P3 / P5 / P7, AVT 90 (../common/sstv_rx.h).
 * RX: always listening while not sending; a VIS starts the picture in its mode, or RX > a mode starts one by hand
 *   now (no VIS heard). Drawn into the preview as it arrives, saved at the mode's own size as SRXnnn.JPG (our own
 *   T.81 encoder, ../common/jpeg_enc.h; ~25 KB instead of 240 KB), SRXnnn.BMP or both (RX > SAVE).
 * TX: MODE picks any mode (the button shows its length). Pictures: every .JPG / .BMP in \IC-705\Apps (any size: our
 *   own baseline JPEG decoder ../common/jpeg_dec.h, scaled and cropped to the mode's size on the fly by
 *   ../common/imgscale.h, no frame buffer), then five built-in test images. Overlay text: the [SSTV] group of
 *   TXMEM.TXT ({CALL} {LOC}) on the top of the picture.
 * Full screen (B-ICAT API 9, t2exec=1): preview, IMAGE / MODE / TEXT / RX / SEND|STOP / EXIT. Transmits only after
 *   SEND and with the owner's BICAT.CFG tx=1, USB-D, DATA MOD = WLAN. Settings (TX mode, save format): SSTV.CFG.
 * Heap (76 KB, docs/MEMORY_MOVES.md): receiver state | RX JPEG encoder (or the preview's JPEG decoder). While
 *   sending, the receiver is idle and the whole heap holds the picture decoder, its scaler and a 4-row cache.
 * Timings: JL Barber "Proposal for SSTV mode specifications" (Dayton 2000) and M. Bruchanov OK2MNM "Image
 *   Communication on Short Waves" (sstv-handbook.com). SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/tone.h"
#include "../common/txmem.h"
#include "../common/about.h"
#include "../common/radio.h"
#include "../common/view.h"
#include "../common/sstv_rx.h"
#include "../common/sstv_tx.h"
#include "../common/jpeg_dec.h"
#include "../common/jpeg_enc.h"

#define W 480
#define H BICAT_SCREEN_H                     /* 252 (API 28) */
#define SCR_Y BICAT_SCREEN_Y
#define IW 320
#define IH 256

static struct gfx_surf S;
static struct view V;                     /* HALF / FULL (common/view.h)                                  */
static struct txmem TM; static char tmbuf[4096];
static char call[16], loc[12], overlay[64];
static int mode;                          /* index into SSTV_MODES (sstv_rx.h)                             */
/* card pictures: *.JPG / *.BMP in the Apps folder (and SSTV\ once B-ICAT opens that folder to apps) */
#define NIMG_MAX 40
static char imgn[NIMG_MAX][18]; static int img, nimg;
#define NTEST 5
static const char *const TEST_NAME[NTEST] = { "test: colour bars", "test: colour wheel", "test: grid + ramps", "test: CQ card", "test: resolution" };
static int ovl_idx = -1;
static uint8_t line[IW * 3];
static gfx_px ovl_px[IW * 28]; static struct gfx_surf OV = { ovl_px, IW, 28, IW };
static int sending, abort_req;
static uint8_t *HEAP; static uint32_t HEAPN;   /* the app heap                                                 */
static struct sstv_rx *RX;                /* receiver state (25 KB) at the heap's start                      */
#define RX_SZ ((sizeof(struct sstv_rx) + 15u) & ~15u)
static int rx_on, rx_view, rx_h, rx_y, rx_dirty, rx_fd = -1, rx_fdj = -1, rx_num, rx_full, rx_w, rx_jerr; static char rx_file[32], rx_msg[64];
static int save_fmt = 1;                  /* RX save: 1 JPEG, 2 BMP, 3 both                                   */
static struct jpge *ENC;                  /* RX JPEG encoder, after the receiver state                         */
static int page;                          /* 0 main, 1 TX mode list, 2 RX (start a mode now, save format), 3 HIST */
static int prev_ok;                       /* the preview on screen is the current picture                      */

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, unsigned v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int ext_is(const char *n, const char *e) { int k = 0; while (n[k]) k++; return k > 4 && n[k - 4] == '.' && up(n[k - 3]) == e[0] && up(n[k - 2]) == e[1] && up(n[k - 1]) == e[2]; }

/* ---- pictures on the card ---- */
static void scan_dir(const char *dir)
{
    struct bicat_appent a[160];                                         /* (stack: 3.8 KB, at start only)          */
    int n = bicat_dir_list(dir, a, 160);
    for (int i = 0; i < n && nimg < NIMG_MAX; i++) {
        if (a[i].rsv[0] & 0x10 || !(ext_is(a[i].name, "JPG") || ext_is(a[i].name, "BMP"))) continue;
        char *p = imgn[nimg]; if (dir[0]) { p = ps(p, dir); *p++ = '\\'; } ps(p, a[i].name)[0] = 0; nimg++;
    }
}
static void scan_images(void)
{
    nimg = 0;
    scan_dir("SSTV");                                                    /* refused by B-ICAT up to API 30          */
    scan_dir("");
    if (nimg == 0) for (int i = 0; i < 9; i++) {                         /* no dir_list (old B-ICAT): SSTVn.BMP      */
        char n[16], *p = ps(n, "SSTV"); *p++ = (char)('1' + i); ps(p, ".BMP")[0] = 0;
        int fd = icap_open(n, ICAP_O_READ); if (fd >= 0) { icap_close(fd); ps(imgn[nimg++], n)[0] = 0; }
    }
}
/* a picture source: a card JPEG / BMP scaled and cropped to tw x th, rows in order (imgscale.h) */
static struct { int type, fd; uint32_t off, stride; int bpp, topdown, sw, sh, tw, next; struct jpgd *J; struct isc S; uint8_t *cache; } SRC = { 0, -1 };
static int src_rd(void *c, uint8_t *b, int n) { (void)c; int r = icap_read(SRC.fd, b, (uint32_t)n); return r < 0 ? 0 : r; }
static int bmp_fill(void *ctx, struct isc *s)                            /* one BMP row (only its crop) into the band */
{
    (void)ctx;
    if (s->sy >= SRC.sh) return 0;
    int row = SRC.topdown ? s->sy : SRC.sh - 1 - s->sy, bp = SRC.bpp / 8;
    isc_band(s, s->sy, 1);
    if (bicat_f_seek(SRC.fd, SRC.off + (uint32_t)row * SRC.stride + (uint32_t)(s->cx * bp)) != 0) return -1;
    uint8_t b[384];
    for (int x = s->cx; x < s->cx + s->cw; ) {
        int n = s->cx + s->cw - x; if (n > 384 / bp) n = 384 / bp;
        if (icap_read(SRC.fd, b, (uint32_t)(n * bp)) != n * bp) return -1;
        for (int i = 0; i < n; i++) isc_px(s, 0, x + i, b[i * bp + 2], b[i * bp + 1], b[i * bp]);
        x += n;
    }
    return 1;
}
static void src_close(void) { if (SRC.fd >= 0) icap_close(SRC.fd); SRC.fd = -1; SRC.type = 0; }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24); }
/* open card picture i for a tw x th target in mem; cache: keep the last four rows (TX). 0 or the reason */
static const char *src_open(int i, int tw, int th, uint8_t *mem, uint32_t size, int cache)
{
    src_close();
    if (i < 0 || i >= nimg) return "no picture";
    int fd = icap_open(imgn[i], ICAP_O_READ); if (fd < 0) return "cannot open the file";
    SRC.fd = fd; SRC.tw = tw; SRC.next = 0;
    if (cache) { SRC.cache = mem; mem += (uint32_t)tw * 12u; size -= (uint32_t)tw * 12u; }
    uint8_t h[54];
    if (icap_read(fd, h, 54) != 54) { src_close(); return "file too short"; }
    if (h[0] == 0xFF && h[1] == 0xD8) {                                  /* JPEG                                   */
        bicat_f_seek(fd, 0);
        SRC.J = (struct jpgd *)mem; uint32_t js = (sizeof(struct jpgd) + 15u) & ~15u; mem += js; size -= js;
        int r = jpgd_head(SRC.J, src_rd, 0);
        if (r == JPGD_OK) r = jpgd_start(SRC.J, &SRC.S, tw, th, 1, mem, size);
        if (r) { src_close(); return r == JPGD_E_PROGRESSIVE ? "progressive JPEG: save it as baseline" : r == JPGD_E_MEM ? "JPEG needs too much memory" :
                                    r == JPGD_E_UNSUP ? "JPEG kind not supported (CMYK, 12-bit ...)" : "not a valid JPEG"; }
        SRC.type = 2; return 0;
    }
    if (h[0] != 'B' || h[1] != 'M') { src_close(); return "neither JPEG nor BMP"; }
    int32_t w = (int32_t)rd32(h + 18), ht = (int32_t)rd32(h + 22); int bpp = h[28] | h[29] << 8, comp = (int)rd32(h + 30);
    if ((bpp != 24 && bpp != 32) || (comp != 0 && !(comp == 3 && bpp == 32)) || w <= 0 || ht == 0) { src_close(); return "BMP: 24 or 32 bit, uncompressed only"; }
    SRC.off = rd32(h + 10); SRC.bpp = bpp; SRC.topdown = ht < 0; SRC.sw = w; SRC.sh = ht < 0 ? -ht : ht;
    SRC.stride = ((uint32_t)w * (uint32_t)(bpp / 8) + 3u) & ~3u;
    if (isc_init(&SRC.S, w, SRC.sh, tw, th, 1, 1, mem, size)) { src_close(); return "BMP: not enough memory"; }
    SRC.S.fill = bmp_fill; SRC.S.ctx = 0; SRC.type = 1;
    return 0;
}
static const uint8_t *src_get(int y)                                     /* target row y (TX: in order, 4 kept)    */
{
    uint32_t rb = (uint32_t)SRC.tw * 3u;
    while (SRC.next <= y) {
        uint8_t *d = SRC.cache + (uint32_t)(SRC.next & 3) * rb;
        if (SRC.type == 0 || isc_row(&SRC.S, d) != 1) for (uint32_t i = 0; i < rb; i++) d[i] = 0;
        SRC.next++;
    }
    if (y < SRC.next - 4) y = SRC.next - 4;
    if (y < 0) y = 0;
    return SRC.cache + (uint32_t)(y & 3) * rb;
}

static void make_overlay(void)
{
    const char *src = "{CALL} {LOC}";
    if (ovl_idx >= 0) for (int g = 0; g < TM.ng; g++) if (TM.gname[g][0] == 'S' && TM.gname[g][1] == 'S' && ovl_idx < TM.n[g]) src = TM.m[g][ovl_idx];
    txm_expand(src, call, loc, "", overlay, sizeof overlay);
    gfx_fill(&OV, 0, 0, IW, 28, GFX_CLEAR);
    int w = gfx_text_w(overlay, GFX_FONT_L);
    int x = (IW - w) / 2; if (x < 2) x = 2;
    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) gfx_text(&OV, x + dx, 2 + dy, overlay, GFX_FONT_L, GFX_ARGB(0xff, 0, 0, 0));
    gfx_text(&OV, x, 2, overlay, GFX_FONT_L, GFX_ARGB(0xff, 0xff, 0xff, 0xff));
}
/* the overlay text on row y of a sw x sh picture (it covers the top 28 of 256 rows, 320 wide, scaled) */
static void put_overlay(uint8_t *rgb, int y, int sw, int sh)
{
    int oy = y * IH / sh; if (oy < 0 || oy >= 28) return;
    for (int x = 0; x < sw; x++) { gfx_px p = ovl_px[oy * IW + x * IW / sw];
        if (p >> 12) { rgb[x * 3] = (uint8_t)((p >> 8 & 15) * 17); rgb[x * 3 + 1] = (uint8_t)((p >> 4 & 15) * 17); rgb[x * 3 + 2] = (uint8_t)((p & 15) * 17); } }
}
/* the five built-in test images (owner, 2026-11-29), drawn line by line so they cost no card space */
static uint8_t cq_fg[48][IW / 8], cq_ol[48][IW / 8]; static int cq_ok;   /* CQ card: text / outline as 1-bit masks */
__attribute__((noinline)) static int cq_at(int row, int x)     /* 2 text, 1 outline, 0 none (noinline: mkapp offsets) */
{ return cq_fg[row][x >> 3] >> (x & 7) & 1 ? 2 : cq_ol[row][x >> 3] >> (x & 7) & 1; }
static int isin(int a)                             /* sin(a / 256 turns) * 256, parabola approximation            */
{
    a &= 255; int s = a < 128 ? 1 : -1, t = a & 127;
    return s * (4 * t * (128 - t)) / 64;
}
static void hsv(int h, int sat, int val, uint8_t *o)    /* h 0..767, sat / val 0..255 -> RGB                     */
{
    int r, g, b, f = h % 256, sec = h / 256;
    if (sec == 0) { r = 255 - f; g = f; b = 0; } else if (sec == 1) { r = 0; g = 255 - f; b = f; } else { r = f; g = 0; b = 255 - f; }
    r = 255 - (255 - r) * sat / 255; g = 255 - (255 - g) * sat / 255; b = 255 - (255 - b) * sat / 255;
    o[0] = (uint8_t)(r * val / 255); o[1] = (uint8_t)(g * val / 255); o[2] = (uint8_t)(b * val / 255);
}
static void test_line(int k, int y)
{
    for (int x = 0; x < IW; x++) {
        uint8_t *o = line + x * 3;
        switch (k) {
        case 0:                                    /* colour bars, grey ramp, blue band for the text            */
            if (y < 128) { static const uint8_t bars[8][3] = {{255,255,255},{255,255,0},{0,255,255},{0,255,0},{255,0,255},{255,0,0},{0,0,255},{0,0,0}};
                           int b = x / 40; o[0] = bars[b][0]; o[1] = bars[b][1]; o[2] = bars[b][2]; }
            else if (y < 192) o[0] = o[1] = o[2] = (uint8_t)(x * 255 / (IW - 1));
            else { o[0] = 0x10; o[1] = (uint8_t)(0x40 + y - 192); o[2] = 0x80; }
            break;
        case 1: {                                  /* colour wheel: hue by angle, white in the middle           */
            int dx = x - IW / 2, dy = y - IH / 2 - 10, r2 = dx * dx + dy * dy;
            if (r2 > 110 * 110) { o[0] = o[1] = o[2] = (uint8_t)(y * 60 / IH); break; }
            int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, a = ax + ay ? 192 * ay / (ax + ay) : 0;   /* 0..192 per quadrant */
            int h = dx >= 0 ? (dy >= 0 ? a : 768 - a) : (dy >= 0 ? 384 - a : 384 + a);
            int r = 0; while (r * r < r2) r++;                                                  /* radius 0..110          */
            hsv(h % 768, r * 255 / 110, 255, o); break; }
        case 2: {                                  /* grid on RGB ramps                                         */
            o[0] = (uint8_t)(x * 255 / IW); o[1] = (uint8_t)(y * 255 / IH); o[2] = (uint8_t)(255 - x * 255 / IW);
            if (x % 40 == 0 || y % 32 == 0 || x == IW - 1 || y == IH - 1) o[0] = o[1] = o[2] = 255;
            break; }
        case 3: {                                  /* CQ card: big call sign over a sky gradient               */
            o[0] = (uint8_t)(20 + y / 4); o[1] = (uint8_t)(60 + y / 3); o[2] = (uint8_t)(160 + y / 4);
            if (y >= 200) { o[0] = 40; o[1] = (uint8_t)(110 + isin(x) / 8); o[2] = 40; }          /* green hills          */
            int cy = y - 110;
            if (cq_ok && cy >= 0 && cy < 48) { int k = cq_at(cy, x);
                if (k == 2) { o[0] = 255; o[1] = 255; o[2] = 64; } else if (k == 1) o[0] = o[1] = o[2] = 0; }
            break; }
        default: {                                 /* resolution: line pairs getting finer, a checkerboard      */
            if (y < 128) { int w = 1 + (x / 64); o[0] = o[1] = o[2] = (uint8_t)(((x / w) & 1) ? 255 : 0); }
            else if (y < 192) { int c = ((x / 20) + (y / 16)) & 1; o[0] = c ? 255 : 30; o[1] = c ? 255 : 30; o[2] = c ? 255 : 30; }
            else { static const uint8_t pr[4][3] = {{255,0,0},{0,255,0},{0,0,255},{128,128,128}}; int b = x / 80; o[0] = pr[b][0]; o[1] = pr[b][1]; o[2] = pr[b][2]; }
            break; }
        }
    }
}
static void make_cq(void)                          /* uses the overlay surface as scratch (made after this)  */
{
    char t[24], *p = ps(t, "CQ "); p = ps(p, call); *p = 0;
    int w = gfx_text_w(t, GFX_FONT_L) * 2, x0 = (IW - w) / 2; if (x0 < 0) x0 = 0;
    gfx_fill(&OV, 0, 0, IW, 28, GFX_CLEAR); gfx_text(&OV, 0, 0, t, GFX_FONT_L, GFX_ARGB(0xff, 0xff, 0xff, 0x40));   /* 12 x 24, doubled */
    for (int y = 0; y < 48; y++) for (int x = 0; x < IW; x++) {
        int sx = (x - x0) / 2, sy = y / 2;
        if (x < x0 || sx >= IW) continue;
        if (ovl_px[sy * IW + sx] >> 12) cq_fg[y][x >> 3] |= (uint8_t)(1 << (x & 7));
        else if ((sx + 1 < IW && ovl_px[sy * IW + sx + 1] >> 12) || (sx > 0 && ovl_px[sy * IW + sx - 1] >> 12)) cq_ol[y][x >> 3] |= (uint8_t)(1 << (x & 7));
    }
    cq_ok = 1;
}
/* RGB of test picture line y (0 = top, of 256) into line[], with the overlay */
static void get_line(int y)
{
    test_line(img >= nimg ? img - nimg : 0, y);
    put_overlay(line, y, IW, IH);
}

/* ---- UI ---- */
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_SEL  GFX_ARGB(0xff, 0x5a, 0x40, 0x18)
#define C_EDGE GFX_ARGB(0xff, 0x60, 0x6c, 0x78)
#define BX 262
#define BW 210
#define BH 28
#define NBTN 6
static int btn_y(int i) { return 30 + i * (BH + 4); }
static void button(int i, const char *label, const char *val, gfx_px bg)
{
    int y = btn_y(i);
    gfx_fill(&S, BX, y, BW, BH, bg); gfx_frame(&S, BX, y, BW, BH, C_EDGE);
    gfx_text(&S, BX + 8, y + 6, label, GFX_FONT_S, val ? C_DIM : C_TXT);
    if (val) gfx_text(&S, BX + 64, y + 6, val, GFX_FONT_S, C_TXT);
}
static void status(const char *t, int prog)
{
    int y = V.half ? 80 : 222;                                          /* half: under the picture's name      */
    gfx_fill(&S, 0, y, W, 30, C_BG);
    gfx_text(&S, 8, y + 4, t, GFX_FONT_S, C_TXT);
    gfx_fill(&S, 8, y + 22, 464, 5, C_BTN);
    if (prog > 0) gfx_fill(&S, 8, y + 22, 464 * prog / 256, 5, C_ACC);
}
static void rx_status(void);
static void rx_pump(void);
static void prev_row(int r, const uint8_t *rgb, int w)                 /* one of the 192 preview rows, from w px */
{
    gfx_px *d = S.px + (30 + r) * S.stride + 8;
    for (int c = 0; c < 240; c++) { const uint8_t *q = rgb + (c * w / 240) * 3; d[c] = GFX_ARGB(0xff, q[0], q[1], q[2]); }
}
static void preview(void)
{
    if (V.half || rx_view || prev_ok) return;                           /* no room / the received picture stays */
    if (img >= nimg) { for (int r = 0; r < 192; r++) { get_line(r * 4 / 3); prev_row(r, line, IW); } prev_ok = 1; return; }
    if (rx_on) { gfx_fill(&S, 8, 30, 240, 192, C_BTN); gfx_text(&S, 20, 120, "(preview after receiving)", GFX_FONT_S, C_DIM); return; }
    gfx_fill(&S, 8, 30, 240, 192, GFX_ARGB(0xff, 0, 0, 0)); status("Loading the picture ...", 0); view_present(&V);
    uint32_t t0 = icap_ticks();
    const char *e = src_open(img, 240, 192, HEAP + RX_SZ, HEAPN - RX_SZ, 0);   /* the encoder's area: idle now */
    if (e) {                                                            /* the reason, wrapped to the 240-px preview */
        char t[48]; int n = 0, cut = 0; while (e[n] && n < 47) { t[n] = e[n]; if (e[n] == ' ' && n <= 28) cut = n; n++; } t[n] = 0;
        if (n > 28 && cut) { t[cut] = 0; gfx_text(&S, 16, 112, t, GFX_FONT_S, C_ACC); gfx_text(&S, 16, 128, t + cut + 1, GFX_FONT_S, C_ACC); }
        else gfx_text(&S, 16, 120, t, GFX_FONT_S, C_ACC);
        src_close(); prev_ok = 1; return; }
    for (int r = 0; r < 192; r++) {
        uint8_t rgb[240 * 3];
        if (isc_row(&SRC.S, rgb) != 1) break;
        put_overlay(rgb, r * IH / 192, 240, IH);
        prev_row(r, rgb, 240);
        if ((r & 7) == 7) { rx_pump(); if (rx_on) { src_close(); return; } }   /* a VIS: the receiver needs the area */
    }
    {   char t[80], *p = ps(t, "SSTV picture "); p = ps(p, imgn[img]); p = ps(p, SRC.type == 2 ? " JPEG " : " BMP ");   /* log: size, time */
        if (SRC.type == 2) { p = pu(p, (unsigned)SRC.J->w); *p++ = 'x'; p = pu(p, (unsigned)SRC.J->h); p = ps(p, SRC.J->dc_only ? " DC" : ""); }
        else { p = pu(p, (unsigned)SRC.sw); *p++ = 'x'; p = pu(p, (unsigned)SRC.sh); }
        p = ps(p, ", preview "); p = pu(p, icap_ticks() - t0); ps(p, " ms")[0] = 0; icap_decode_out(t); }
    src_close(); prev_ok = 1;
}
static void title_radio(void)                      /* frequency and mode, as the radio has them                   */
{
    struct icap_radio rs; char t[40], *p = t;
    gfx_fill(&S, 48, 2, 300, 20, C_BAR);
    if (icap_radio_state(&rs) != 0) return;
    if (rs.freq_hz) { p = pu(p, rs.freq_hz / 1000000u); *p++ = '.'; unsigned k = rs.freq_hz % 1000000u / 100u;
                      *p++ = (char)('0' + k / 1000); *p++ = (char)('0' + k / 100 % 10); *p++ = (char)('0' + k / 10 % 10); *p++ = (char)('0' + k % 10); p = ps(p, " MHz  "); }
    static const char *const N[16] = { "LSB", "USB", "CW", "CW-R", "RTTY", "RTTY-R", "AM", "FM", "WFM", "DV", "", "", "", "", "", "" };
    p = ps(p, N[rs.mode >> 4]); if (rs.mode & 1) p = ps(p, "-D"); *p = 0;
    gfx_text(&S, 56, 4, t, GFX_FONT_S, C_TXT);
    if (rs.mode != 0x11 && rs.mode != 0x71) gfx_text(&S, 240, 4, "needs USB-D", GFX_FONT_S, C_ACC);
    else { char f[32]; radio_filter(f); f[17] = 0; gfx_text(&S, 240, 4, f, GFX_FONT_S, C_DIM); }       /* A7: FIL / BW / PBT */
}
static void img_label(char *v)
{
    if (img >= nimg) ps(v, TEST_NAME[img - nimg] + 6)[0] = 0;
    else { const char *n = imgn[img]; if (n[0] == 'S' && n[4] == '\\') n += 5; ps(v, n)[0] = 0; }
}
static char *mode_label(char *p, int m) { p = ps(p, SSTV_MODES[m].name); *p++ = ' '; p = pu(p, (unsigned)(sstv_tx_seconds(m) + 0.5)); return ps(p, " s"); }
/* the mode lists: families in order, 4 columns x 7 rows */
static const uint8_t MODE_ORDER[28] = { 0, 1, 9, 10,  2, 3, 11, 12,  4, 13, 14, 5,  15, 24, 25, 26,  16, 6, 7, 17,  8, 18, 19, 20,  21, 22, 23, 27 };
static const char *const SAVE_NAME[4] = { "", "JPEG", "BMP", "JPEG+BMP" };
static const char *const SHORT[28] = { "M1", "M2", "S1", "S2", "SDX", "R36", "PD90", "PD120", "PD180", "M3", "M4", "S3", "S4", "R12", "R24", "R72",
                                       "PD50", "PD160", "PD240", "PD290", "SC2-180", "P3", "P5", "P7", "BW8", "BW12", "BW24", "AVT90" };
/* ---- history (G49): SSTV.IDX, one line per picture received (and saved) or sent:
 * "YYMMDD HHMM[Z] MHz MODE RX|TX FILE" (Z: the GPS's UTC, else the radio's clock). HIST shows the newest ten; a touch
 * loads that picture into the preview and selects it for SEND. ---- */
#define HN 10
static char hring[HN][44]; static int hk;
static char *p2(char *p, unsigned v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }
static void hist_add(const char *file, int m, int tx)
{
    char t[72], *p = t; const struct bicat_stats *st = bicat_stats(); struct icap_time c; struct icap_radio rs;
    if (st && st->utc_ok) { const char *d = st->utc_date; *p++ = d[4]; *p++ = d[5]; *p++ = d[2]; *p++ = d[3]; *p++ = d[0]; *p++ = d[1]; *p++ = ' ';
                            for (int i = 0; i < 4; i++) *p++ = st->utc_time[i]; *p++ = 'Z'; }
    else if (icap_clock_now(&c) == 0) { p = p2(p, c.year); p = p2(p, c.mon); p = p2(p, c.day); *p++ = ' '; p = p2(p, c.hour); p = p2(p, c.min); *p++ = ' '; }
    else p = ps(p, "------ ---- ");
    unsigned f = icap_radio_state(&rs) == 0 ? rs.freq_hz / 100u : 0;
    *p++ = ' '; p = pu(p, f / 10000u); *p++ = '.'; p = p2(p, f / 100u % 100u); p = p2(p, f % 100u);
    *p++ = ' '; p = ps(p, SHORT[m]); p = ps(p, tx ? " TX " : " RX ");
    for (int i = 0; file[i] && file[i] != '+' && i < 17; i++) *p++ = file[i];
    *p++ = '\r'; *p++ = '\n';
    int fd = icap_open("SSTV.IDX", ICAP_O_WRITE | BICAT_O_APPEND); if (fd >= 0) { icap_write(fd, t, (uint32_t)(p - t)); icap_close(fd); }
}
static void hist_load(void)                        /* the last HN lines into the ring (hk: lines read)          */
{
    hk = 0; int fd = icap_open("SSTV.IDX", ICAP_O_READ); if (fd < 0) return;
    char l[44]; int ln = 0, n; uint8_t b[128];
    while ((n = icap_read(fd, b, sizeof b)) > 0) for (int i = 0; i < n; i++) {
        if (b[i] == '\n') { if (ln) { l[ln] = 0; ps(hring[hk % HN], l)[0] = 0; hk++; } ln = 0; }
        else if (b[i] >= ' ' && ln < 43) l[ln++] = (char)b[i];
    }
    icap_close(fd);
}
static const char *hist_line(int i) { return hring[(hk - 1 - i) % HN]; }   /* i = 0: the newest              */
static int hist_n(void) { return hk < HN ? hk : HN; }
static void draw_page(void)
{
    gfx_fill(&S, 0, 0, W, H, C_BG);
    gfx_fill(&S, 0, 0, W, 24, C_BAR); gfx_hline(&S, 0, 23, W, C_ACC);
    gfx_text(&S, 8, 4, page == 1 ? "SSTV  TX mode" : page == 3 ? "SSTV  history, newest first" : "SSTV  RX: start", GFX_FONT_S, C_ACC);
    if (page == 2) { char t[24]; ps(ps(t, "SAVE "), SAVE_NAME[save_fmt])[0] = 0; gfx_fill(&S, 250, 2, 140, 19, C_BTN); gfx_text(&S, 256, 4, t, GFX_FONT_S, C_TXT);
                     gfx_fill(&S, 170, 2, 72, 19, C_BTN); gfx_text(&S, 190, 4, "HIST", GFX_FONT_S, C_TXT); }
    gfx_fill(&S, 400, 2, 72, 19, C_BTN); gfx_text(&S, 410, 4, "BACK", GFX_FONT_S, C_TXT);
    if (page == 3) {
        if (!hist_n()) gfx_text(&S, 8, 34, "No pictures yet: received and sent ones go here.", GFX_FONT_S, C_DIM);
        for (int i = 0; i < hist_n(); i++) gfx_text(&S, 8, 30 + i * 22, hist_line(i), GFX_FONT_S, C_TXT);
        view_present(&V); return;
    }
    for (int i = 0; i < 28; i++) {
        int m = MODE_ORDER[i], x = 4 + (i % 4) * 119, y = 28 + (i / 4) * 32;
        int sel = page == 1 ? m == mode : rx_on && RX && RX->mode == m;
        gfx_fill(&S, x, y, 115, 29, sel ? C_SEL : C_BTN); gfx_frame(&S, x, y, 115, 29, C_EDGE);
        char t[32], *p = ps(t, SHORT[m]); if (page == 1) { *p++ = ' '; p = pu(p, (unsigned)(sstv_tx_seconds(m) + 0.5)); *p++ = 's'; } *p = 0;
        gfx_text(&S, x + 4, y + 7, t, GFX_FONT_S, C_TXT);
    }
    view_present(&V);
}
static void rx_button(void)                        /* RX: 'receiving <mode>' or 'save <format>'               */
{
    char t[32], *p = ps(t, rx_on ? "receiving " : "save "); ps(p, rx_on ? SHORT[RX->mode] : SAVE_NAME[save_fmt])[0] = 0; button(3, "RX", t, C_BTN);   /* short: fits the button */
}
static void draw(int full)
{
    char v[32];
    if (page) { draw_page(); return; }
    if (full) {
        gfx_fill(&S, 0, 0, W, 24, C_BAR); gfx_hline(&S, 0, 23, W, C_ACC);
        gfx_fill(&S, 0, 24, W, 6, C_BG); gfx_fill(&S, 0, 24, 8, H - 24, C_BG); gfx_fill(&S, 248, 24, W - 248, H - 24, C_BG); gfx_fill(&S, 8, 222, 240, H - 222, C_BG);
        gfx_text(&S, 8, 4, "SSTV", GFX_FONT_S, C_ACC);
        if (!V.half) { gfx_fill(&S, 400, 2, 44, 19, C_BTN); gfx_text(&S, 406, 4, "HALF", GFX_FONT_S, C_TXT); }
        gfx_text(&S, 466, 4, "?", GFX_FONT_S, C_DIM);
        if (V.half) gfx_fill(&S, 0, 24, W, H - 24, C_BG);
        preview();
    }
    title_radio();
    if (V.half) {                                                       /* HALF: title, picture / mode, status */
        char t[80], *p = ps(t, "IMAGE "); img_label(p); while (*p) p++;
        p = ps(p, "   MODE "); p = ps(p, SSTV_MODES[mode].name); *p = 0;
        gfx_fill(&S, 0, 30, W, 40, C_BG); gfx_text(&S, 8, 34, t, GFX_FONT_S, C_TXT);
        gfx_text(&S, 8, 54, "touch for the full screen (SEND, IMAGE ...)", GFX_FONT_S, C_DIM);
        if (!sending) rx_status();
        view_present(&V); return;
    }
    img_label(v);
    button(0, "IMAGE", v, C_BTN);
    { char mv[32]; mode_label(mv, mode)[0] = 0; button(1, "MODE", mv, C_BTN); }
    button(2, "TEXT", overlay[0] ? overlay : "-", C_BTN);
    rx_button();
    button(4, sending ? "STOP" : "SEND", 0, sending ? GFX_ARGB(0xff, 0xc0, 0x30, 0x20) : GFX_ARGB(0xff, 0x20, 0x90, 0x40));
    button(5, "EXIT", 0, C_BTN);
    if (!sending) rx_status();
    view_present(&V);
}
static int hit(const struct bicat_input *e)        /* button index touched, or -1 (9 = EXIT key, 8 = title)  */
{
    if (e->type == BICAT_IN_KEY && e->code == BICAT_KEYC_EXIT) return 9;
    if (e->type == BICAT_IN_CHAR && e->code == 0x1b) return 9;
    if (e->type == BICAT_IN_TOUCH_DOWN && V.half && (e->flags & BICAT_INF_PANEL)) return 10;   /* panel: FULL */
    if (e->type != BICAT_IN_TOUCH_DOWN || !(e->flags & BICAT_INF_GRAB)) return -1;
    int x = e->x, y = e->y - SCR_Y;
    if (page) {                                                         /* mode lists: 100 + position, BACK, SAVE */
        if (y < 24) return x >= 400 ? 20 : (page == 2 && x >= 250 && x < 390) ? 21 : (page == 2 && x >= 170 && x < 242) ? 22 : -1;
        if (page == 3) { int r = (y - 28) / 22; return y >= 28 && r < hist_n() ? 200 + r : -1; }
        int c = (x - 4) / 119, r = (y - 28) / 32;
        if (x >= 4 && c < 4 && y >= 28 && r < 7) return 100 + r * 4 + c;
        return -1;
    }
    if (y < 24 && x >= 396 && x < 448) return 11;                       /* HALF                                    */
    if (y < 24 && x >= 236 && x < 380) return 7;                        /* filter / PBT: B-ICAT's RX pop-up       */
    if (y < 24) return 8;                                               /* title bar: ABOUT                       */
    for (int i = 0; i < NBTN; i++) if (x >= BX && x < BX + BW && y >= btn_y(i) && y < btn_y(i) + BH) return i;
    return -1;
}
static int tx_poll(void)                           /* during TX: STOP / EXIT / app stop                       */
{
    struct bicat_input e;
    while (bicat_input_get(&e)) { int b = hit(&e); if (b == 4 || b == 5 || b == 9) abort_req = 1; }
    return abort_req || icap_should_stop();
}

/* ---- settings: SSTV.CFG "mode=<name>" and "save=jpg|bmp|both" ---- */
static void cfg_save(void)
{
    char t[64], *p = ps(t, "mode="); p = ps(p, SSTV_MODES[mode].name); p = ps(p, "\nsave="); p = ps(p, save_fmt == 1 ? "jpg" : save_fmt == 2 ? "bmp" : "both"); *p++ = '\n';
    int fd = icap_open("SSTV.CFG", ICAP_O_WRITE); if (fd >= 0) { icap_write(fd, t, (uint32_t)(p - t)); icap_close(fd); }
}
static int streq_line(const char *a, const char *b) { while (*b && *a == *b) { a++; b++; } return !*b && (*a == '\n' || *a == '\r' || !*a); }
static void cfg_load(void)
{
    char t[128]; int fd = icap_open("SSTV.CFG", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, t, sizeof t - 1); icap_close(fd); if (n <= 0) return; t[n] = 0;
    for (char *p = t; *p; ) {
        if (p[0] == 'm' && p[1] == 'o' && p[4] == '=') for (int i = 0; i < SRX_NMODES; i++) if (streq_line(p + 5, SSTV_MODES[i].name)) mode = i;
        if (p[0] == 's' && p[1] == 'a' && p[4] == '=') save_fmt = p[5] == 'b' && p[6] == 'm' ? 2 : p[5] == 'b' ? 3 : 1;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}

/* ---- reception ---- */
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static int enc_wr(void *c, const uint8_t *b, int n) { (void)c; return rx_fdj >= 0 ? icap_write(rx_fdj, b, (uint32_t)n) : -1; }
static void rx_name(char *p, int n, const char *ext) { p = ps(p, "SRX"); *p++ = (char)('0' + n / 100); *p++ = (char)('0' + n / 10 % 10); *p++ = (char)('0' + n % 10); ps(p, ext)[0] = 0; }
static int exists(const char *n) { int fd = icap_open(n, ICAP_O_READ); if (fd < 0) return 0; icap_close(fd); return 1; }
static void rx_open_file(int w, int h)              /* SRXnnn.JPG (own encoder) and / or SRXnnn.BMP (24-bit, top-down) */
{
    char nj[16], nb[16];
    for (int tries = 0; tries < 999; tries++) {
        rx_num = rx_num % 999 + 1; rx_name(nj, rx_num, ".JPG"); rx_name(nb, rx_num, ".BMP");
        if (!exists(nj) && !exists(nb)) break;
    }
    rx_file[0] = 0; rx_full = 0; rx_jerr = 0;
    if (save_fmt & 1) {
        rx_fdj = icap_open(nj, ICAP_O_WRITE);
        if (rx_fdj == ICAP_E_FULL) rx_full = 1;                       /* B-ICAT API 30: card full, no file made */
        if (rx_fdj >= 0) {
            ENC = (struct jpge *)(HEAP + RX_SZ); uint8_t *wk = (uint8_t *)ENC + ((sizeof(struct jpge) + 15u) & ~15u);
            char cm[64], *p = ps(cm, "SSTV "); p = ps(p, SSTV_MODES[RX->mode].name); p = ps(p, ", B-ICAT SSTV 0.5"); *p = 0;
            if (jpge_begin(ENC, w, h, 85, cm, enc_wr, 0, wk, (uint32_t)(HEAP + HEAPN - wk)) != 0) { icap_close(rx_fdj); rx_fdj = -1; }
            else ps(rx_file, nj)[0] = 0;
        }
    }
    if (save_fmt & 2) {
        rx_fd = icap_open(nb, ICAP_O_WRITE);
        if (rx_fd == ICAP_E_FULL) rx_full = 1;
        if (rx_fd >= 0) {
            uint8_t hd[54]; for (int i = 0; i < 54; i++) hd[i] = 0;
            hd[0] = 'B'; hd[1] = 'M'; uint32_t im = (uint32_t)w * 3u * (uint32_t)h;   /* w * 3 is a multiple of 4: no padding */
            put32(hd + 2, 54u + im); put32(hd + 10, 54); put32(hd + 14, 40); put32(hd + 18, (uint32_t)w); put32(hd + 22, (uint32_t)-h);
            hd[26] = 1; hd[28] = 24; put32(hd + 34, im); put32(hd + 38, 2835); put32(hd + 42, 2835);
            icap_write(rx_fd, hd, 54);
            if (rx_file[0]) ps(rx_file + 10, "+BMP")[0] = 0; else ps(rx_file, nb)[0] = 0;
        }
    }
}
static void rx_close_files(void)                    /* the picture ended (or SEND / EXIT): complete the files    */
{
    if (rx_fdj >= 0) { if (jpge_end(ENC) != 0) { rx_jerr = 1; rx_full = 1; } icap_close(rx_fdj); rx_fdj = -1; }
    if (rx_fd >= 0) { icap_close(rx_fd); rx_fd = -1; }
}
static void rx_line(void *ctx, int y, const uint8_t *rgb, int w, int h)
{
    (void)ctx;
    if (y == -1) {                                      /* a VIS (or RX > mode): a new picture                     */
        rx_on = 1; rx_view = 1; rx_h = h; rx_w = w; rx_y = 0; prev_ok = 0;
        src_close();                                    /* a preview decode stops: the encoder takes its memory    */
        rx_open_file(w, h);
        if (!V.half && !page) { gfx_fill(&S, 8, 30, 240, 192, GFX_ARGB(0xff, 0, 0, 0)); }
        char t[64], *p = ps(t, "SSTV RX "); ps(p, SSTV_MODES[RX->mode].name)[0] = 0; icap_decode_out(t);
        if (!V.half && !page && !sending) rx_button();    /* the button follows a VIS start too (drawn on input only) */
        rx_dirty = 1; return;
    }
    if (y == -2) {                                      /* picture ended                                           */
        rx_close_files();
        char *p = ps(rx_msg, "Received "); p = ps(p, SSTV_MODES[RX->mode].name);
        if (rx_file[0] && !rx_jerr) { p = ps(p, ", saved "); p = ps(p, rx_file); hist_add(rx_file, RX->mode, 0); }
        else if (rx_full) p = ps(p, ", not saved: SD card full");
        *p = 0; icap_decode_out(rx_msg);
        rx_on = 0; if (!V.half && !page && !sending) rx_button();
        rx_dirty = 1; return;
    }
    rx_y = y + 1;
    if (rx_fdj >= 0) { jpge_row(ENC, rgb); if (ENC->err) { icap_close(rx_fdj); rx_fdj = -1; rx_jerr = 1; rx_full = 1; } }
    if (rx_fd >= 0) {
        uint8_t b[96 * 3]; int ok = 1;
        for (int x0 = 0; x0 < w && ok; x0 += 96) {
            int n = w - x0 < 96 ? w - x0 : 96;
            for (int x = 0; x < n; x++) { b[x * 3] = rgb[(x0 + x) * 3 + 2]; b[x * 3 + 1] = rgb[(x0 + x) * 3 + 1]; b[x * 3 + 2] = rgb[(x0 + x) * 3]; }
            int r = icap_write(rx_fd, b, (uint32_t)n * 3u);   /* card full: B-ICAT empties the half picture */
            if (r != n * 3) { ok = 0; icap_close(rx_fd); rx_fd = -1; rx_full = r == ICAP_E_FULL; }
        }
    }
    if (rx_view && !V.half && !page) {                  /* preview: 240 x 192                                      */
        int r0 = y * 192 / h, r1 = (y + 1) * 192 / h; if (r1 <= r0) r1 = r0 + 1;
        for (int r = r0; r < r1 && r < 192; r++) prev_row(r, rgb, w);
    }
    rx_dirty = 1;
}
static void rx_status(void)
{
    if (sending || page) return;
    char t[80], *p = t;
    if (rx_on) { p = ps(p, "RX "); p = ps(p, SSTV_MODES[RX->mode].name); p = ps(p, "  line "); p = pu(p, (unsigned)rx_y); p = ps(p, " / "); p = pu(p, (unsigned)rx_h);
                 if (rx_file[0]) { p = ps(p, "  -> "); p = ps(p, rx_file); } *p = 0; status(t, rx_h ? rx_y * 256 / rx_h : 0); }
    else if (rx_msg[0]) status(rx_msg, 256);
    else status(RX ? "Listening for a VIS (28 modes); RX: start one by hand." : "RX off (no heap).", 0);
}
static void rx_pump(void)                          /* audio into the receiver                                 */
{
    static int16_t ab[256]; int n;
    while ((n = icap_audio_read(ab, 256)) > 0) if (RX && !sending) sstv_rx_feed(RX, ab, n);
}
static void rx_poll(void)
{
    rx_pump();
    if (rx_dirty) { rx_dirty = 0; static uint32_t last; uint32_t now = icap_ticks();
                    if (now - last >= 300u || !rx_on) { last = now; rx_status(); if (!page) view_present(&V); } else rx_dirty = 1; }
}

/* ---- the transmission ---- */
static int tx_sw, tx_sh;                           /* the source picture's size                              */
static void tx_tone(double hz, double ms) { if (!tn_abort) tn_tone(hz, ms, hz > 0 ? .9 : 0); }
static const uint8_t *tx_line(int y)
{
    if (img >= nimg) { get_line(y); return line; }
    uint8_t *r = (uint8_t *)src_get(y); put_overlay(r, y, tx_sw, tx_sh); return r;
}
static int tx_progress(int k, int n, const uint8_t *rgb, int y)            /* preview row, status, STOP          */
{
    int row = y * 192 / tx_sh;
    if (!V.half && row < 192) prev_row(row, rgb, tx_sw);
    if ((k & 7) == 7) { char t[48], *p = ps(t, "TX "); p = ps(p, SSTV_MODES[mode].name); p = ps(p, "  "); p = pu(p, (unsigned)(k + 1) * 100 / n); p = ps(p, " %"); *p = 0; status(t, (k + 1) * 256 / n); }
    if (k & 1) view_present(&V);
    return tn_abort;
}
static void send(void)
{
    if (img < nimg && !HEAP) { status("TX of card pictures needs the app heap", 0); view_present(&V); return; }
    int r = icap_tx_begin();
    if (r < 0) { status(r == ICAP_E_PERM ? "TX not allowed: BICAT.CFG tx=1, USB-D, DATA MOD = WLAN" : "TX refused (radio busy)", 0); view_present(&V); return; }
    rx_close_files();                                                   /* a picture being received ends here  */
    rx_on = 0; rx_view = 0; rx_msg[0] = 0;
    if (img < nimg) {                                                   /* the card picture at the mode's size: */
        tx_sw = sstv_out_w(mode); tx_sh = sstv_out_h(mode);              /* the whole heap (the receiver rests)  */
        const char *e = src_open(img, tx_sw, tx_sh, HEAP, HEAPN, 1);
        if (e) { icap_tx_end(); if (RX) sstv_rx_init(RX, rx_line, 0); char t[80]; ps(ps(t, "Not sent: "), e)[0] = 0; status(t, 0); view_present(&V); return; }
    } else { tx_sw = IW; tx_sh = IH; }                                  /* test images: 320 x 256 as in SSTV 0.4 */
    sending = 1; abort_req = 0; draw(0);
    {   char t[120], *p = ps(t, "TX SSTV "); p = ps(p, SSTV_MODES[mode].name); p = ps(p, " ");
        if (img >= nimg) p = ps(p, TEST_NAME[img - nimg]); else p = ps(p, imgn[img]);
        p = ps(p, " text '"); p = ps(p, overlay); p = ps(p, "'"); *p = 0; icap_decode_out(t); }   /* B-ICAT log  */
    tn_init(); tn_poll = tx_poll;
    if (r > 0) tn_tone(0, r, 0);
    if (!V.half) { gfx_fill(&S, 8, 30, 240, 192, GFX_ARGB(0xff, 0, 0, 0)); view_present(&V); }   /* the picture as it goes out */
    struct sstv_tx_cb cb = { tx_tone, tx_line, tx_progress, tx_sw, tx_sh };
    sstv_tx_send(mode, &cb);                                              /* ../common/sstv_tx.h (host-tested)  */
    if (!tn_abort) tn_flush();
    icap_tx_end();
    src_close();
    icap_decode_out(tn_abort ? "SSTV stopped" : "SSTV sent");
    if (!tn_abort) hist_add(img < nimg ? imgn[img] : TEST_NAME[img - nimg] + 6, mode, 1);
    sending = 0; prev_ok = 0;
    if (RX) sstv_rx_init(RX, rx_line, 0);                                 /* listen again from a clean state     */
    { int16_t ab[256]; while (icap_audio_read(ab, 256) > 0) { } }      /* drop what came in while sending      */
    draw(1);
    status(tn_abort ? "Stopped." : "Sent.", tn_abort ? 0 : 256); view_present(&V);
}

/* -Os turns array initialisers and struct copies into memset / memcpy calls: the two the compiler may emit (as B-BIT) */
void *memset(void *d, int c, unsigned n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, unsigned n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0 || V.half) { view_close(&V); icap_set_line(0, "SSTV: needs B-ICAT (API 12) and t2exec=1"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    txm_vf("@MYCALL", call, sizeof call); txm_vf("@MYLOC", loc, sizeof loc);
    if (!call[0]) ps(call, "N0CALL")[0] = 0;
    txm_load(&TM, tmbuf, sizeof tmbuf);
    for (int gi = 0; gi < TM.ng; gi++) if (TM.gname[gi][0] == 'S' && TM.gname[gi][1] == 'S' && TM.n[gi]) ovl_idx = 0;
    HEAP = (uint8_t *)icap_heap(); HEAPN = HEAP ? icap_heap_size() : 0;
    if (HEAP && HEAPN >= RX_SZ) { RX = (struct sstv_rx *)HEAP; sstv_rx_init(RX, rx_line, 0); }
    bicat_audio_set_rate(8000);
    cfg_load();
    if (HEAPN < RX_SZ + ((sizeof(struct jpge) + 15u) & ~15u) + jpge_need(SRX_WMAX)) save_fmt = 2;   /* (BMP needs no heap) */
    scan_images(); img = 0; make_cq();
    make_overlay();
    gfx_fill(&S, 0, 0, W, H, C_BG);
    draw(1);
    struct bicat_input e;
    while (!icap_should_stop()) {
        int b = -1;
        while (bicat_input_get(&e)) { int k = hit(&e); if (k >= 0) b = k; }
        if (page) {                                                     /* the mode lists                        */
            if (b == 20 || b == 9) { page = 0; prev_ok = 0; gfx_fill(&S, 0, 0, W, H, C_BG); draw(1); }
            else if (b == 21) { save_fmt = save_fmt % 3 + 1; cfg_save(); draw_page(); }
            else if (b == 22) { hist_load(); page = 3; draw_page(); }
            else if (b >= 200) {                                        /* HIST: that picture into the preview  */
                const char *l = hist_line(b - 200), *f = l; for (const char *q = l; *q; q++) if (*q == ' ') f = q + 1;
                scan_images(); int k = 0; while (k < nimg && !streq_line(imgn[k], f)) k++;
                page = 0; prev_ok = 0; rx_view = 0; gfx_fill(&S, 0, 0, W, H, C_BG);
                if (k < nimg) { img = k; draw(1); } else { draw(1); status("That file is no longer on the card.", 0); view_present(&V); }
            }
            else if (b >= 100 && b < 128) {
                int m = MODE_ORDER[b - 100];
                if (page == 1) { mode = m; cfg_save(); }
                else if (RX) { if (rx_on) sstv_rx_start(RX, -1); sstv_rx_start(RX, m); }   /* RX: start mode m now */
                page = 0; prev_ok = 0; gfx_fill(&S, 0, 0, W, H, C_BG); draw(1);
            }
        }
        else if (b == 0) { if (rx_view) rx_view = 0; else img = (img + 1) % (nimg + NTEST); prev_ok = 0; draw(1); }
        else if (b == 1) { page = 1; draw_page(); }
        else if (b == 2) { int n = 0; for (int gi = 0; gi < TM.ng; gi++) if (TM.gname[gi][0] == 'S' && TM.gname[gi][1] == 'S') n = TM.n[gi];
                           ovl_idx = n ? (ovl_idx + 1 >= n ? -1 : ovl_idx + 1) : -1; make_overlay(); prev_ok = 0; draw(1); }
        else if (b == 3) { page = 2; draw_page(); }
        else if (b == 4) send();
        else if (b == 5 || b == 9) break;
        else if (b == 7) bicat_rx_panel();
        else if (b == 10 || b == 11) { if (!view_open(&V, b == 11)) { S = V.s; prev_ok = 0; gfx_fill(&S, 0, 0, S.w, S.h, C_BG); draw(1); } }   /* FULL / HALF */
        else if (b == 8) {
            static const char *const L[] = { "28 modes RX+TX: Martin M1-M4, Scottie", "S1-S4/DX, Robot 12/24/36/72, B/W 8-24,", "PD 50-290, SC2-180, P3/5/7, AVT 90.",
                                             "RX: VIS or by hand; SRXnnn.JPG / BMP;", "RX > HIST: the last ten, touch to view.", "TX: any .JPG/.BMP in Apps, scaled.", "TX: tx=1, USB-D, DATA MOD = WLAN." };
            about_show(&S, "SSTV", "0.6", "sstv", L, 7); prev_ok = 0; gfx_fill(&S, 0, 0, W, H, C_BG); draw(1);
        }
        { static uint32_t t_last; uint32_t now = icap_ticks();            /* frequency / filter follow the radio  */
          if (now - t_last >= 1000u && !page) { t_last = now; title_radio(); view_present(&V); } }
        rx_poll();
        icap_sleep_ms(10);
    }
    rx_close_files();
    src_close();
    view_close(&V);
    return 0;
}
