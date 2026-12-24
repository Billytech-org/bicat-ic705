/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the modems in ../common/psk.h (G3PLX PSK31, RadCom 1998 / QEX 1999; ARRL PSK31 spec), rtty.h
 * (ITU-T S.2 / ITA2), morse.h (ITU-R M.1677-1), olivia.h (SP9VRC Olivia draft specification; Contestia after F6CTE),
 * mfsk.h (ZL1BPU MFSK16 specification, DominoEX / THOR technical notes; IZ8BLY varicode, FEC and interleaver);
 * everything here is user interface (docs/manual 3g, docs/manual/BBIT2_MANUAL.md). Band table starter: IARU Region 2
 * band plan (September 2020), ARRL band plan, common-usage lists (K3ASI chart, SV1GRB list, Olivia group's suggested
 * calling frequencies of 2023-07-07); ADIF 3.1.4 mode / submode names; QSO automation pieces from ../common/autoseq.h.
 *
 * B-BIT 2 -- B-ICAT keyboard-mode terminal: PSK31 / PSK63 / PSK125, QPSK31 / 63 / 125, RTTY (45.45 / 50 / 75 Bd),
 * CW, Olivia / Contestia, DominoEX, THOR, MFSK16 / 32. One full screen after the sBitx way of working: title (mode,
 * frequency, DCD, AFC, radio frequency, call, HALF, RX / TX), audio waterfall (touch = tune, snaps to the signal),
 * received text (sent text in amber), the TX line, six macro buttons from TXMEM.TXT, MODE / TX / CLR / GRP / option /
 * EXIT. PC / phone keyboard over CI-V: typing, Ctrl-T TX, Ctrl-R back to RX when sent, Esc stop or clear, F1-F6
 * macros, F7 next group, F8 memory editor, F9 TX, F10 RX, F11 settings, F12 CLR, wheel = fine tuning.
 * 2.2 (2026-12-09; each a setting, classic=1 = the 2.1 screen and behaviour):
 *   BAND   per-mode watering holes per band from BBITBAND.TXT (starter written if missing): tunes the radio (USB-D,
 *          B-ICAT API 31 tune right) and says plainly whether B-ICAT would let it transmit there (DATA MOD etc.)
 *   FREE   the quietest gap of the last 40 s of waterfall, as wide as the mode plus a guard: move RX + TX there, or
 *          TX only (split, second marker)
 *   CQ     repeating CQ (macro, listen window, count, scheduled windows, rest periods), touch a call in the text =
 *          {DX} and the QSO, worked-before marks, cooldown per call and band, one ADIF record per QSO (on 73 / SK or
 *          LOG) + a daily-log line, TX state strip with HALT, statistics
 *   MEM    TXMEM.TXT editor on the radio (on-screen or PC keyboard), safe two-file write
 *   SET    B-ICAT's form for all of the above (BBIT.CFG)
 * 2.3 (2026-12-09): QSO scripts (bbscr.h, BBITSCR.TXT): eight script slots map the QSO steps (cq, answer, reply,
 *        report, confirm, close, noans) to TXMEM macros, each step off / offer (highlighted, the operator taps it) /
 *        auto; the other station's over is followed (our call, their call after DE, CQ, report, 73 / SK, the over's end
 *        K / KN / BK / SK / AR or silence) so a script can run a whole QSO hands-free, with the attempt limit,
 *        cooldowns, HALT, the strip and the refusal reasons as before. Four beacon / ID slots (text, every N min,
 *        max count), the end-of-transmission ID ({CALL} at the end when the last ID is N minutes old: eid=, eidmin=).
 *        MEM > SCRIPTS edits them on the radio; safe two-file save (BBITSCR.NEW, read back), starter written if missing.
 * 2.4 (2026-12-09): measured report (bbrpt.h): {RST} = RST (RSQ for PSK / QPSK, rsq=1) of the signal on the RX marker,
 *        averaged over their last over (SNR in 2.5 kHz from the waterfall, readability from the decoder's quality
 *        figure, RSQ quality from the IMD sidebars); {SNR} in dB; rstmode=0 measured / 1 fixed (rstfix=599); RST_SENT
 *        = the report actually sent; the starter macros send UR {RST} {RST}.
 * Needs t2exec=1; TX needs tx=1, USB-D and DATA MOD = WLAN. Own code (docs/rewrite/bbit.md). */

#include "bicat.h"
#include "gfx.h"
/* the PSK AFC search and the RTTY AFC step run a few dozen times a second: Thumb-2 (window room, 2026-12-10);
 * the CW receiver's per-mark step and its AFC too (2026-12-23) */
#define PSK_COLD static __attribute__((target("thumb"), noinline))
#define RTTY_COLD static __attribute__((target("thumb"), noinline))
#define CW_COLD static __attribute__((target("thumb"), noinline))   /* CW: per mark and the AFC step (2026-12-23) */
#include "../common/psk.h"
#include "../common/rtty.h"
#include "../common/morse.h"
#include "../common/olivia.h"
#include "../common/mfsk.h"
#pragma GCC push_options
#pragma GCC target("thumb")
static void hist_line(const float *lp, float fl);        /* FREE: every waterfall line (wf.h hook)                  */
#pragma GCC pop_options
#define WF_LINE_HOOK(lp, fl) hist_line(lp, fl)
#define WF_STACK_FFT                                       /* the waterfall's FFT scratch (4 KB) on the stack       */
#include "../common/wf.h"
#include "../common/txmem.h"
#define QR_STACK                                           /* ABOUT's QR scratch (3.3 KB) on the 20 KB stack         */
#include "../common/about.h"
#include "../common/view.h"
#include "../common/osk.h"
#include "../common/autoseq.h"

/* -Os turns local array initialisers into memset calls: the freestanding one */
void *memset(void *d, int c, __SIZE_TYPE__ n);
__attribute__((used)) void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n);   /* 2.3: struct copies (the scripts page's undo copy)       */
__attribute__((used)) void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }

/* the app's own code from here on: Thumb-2 (window room); the modems, the waterfall FFT and app_main stay ARM */
#pragma GCC target("thumb")
#include "bb2core.h"                                       /* pure logic, host-tested (test/t_core.c)            */
#include "bbscr.h"                                         /* QSO scripts + beacons, host-tested (test/t_scr.c)  */
#include "bbrpt.h"                                         /* 2.4 measured report, host-tested (test/t_rpt.c)    */
#define iscall bb_iscall
#define isrst bb_isrst
#define isrstkey bb_isrstkey
#define rst_scan bb_rst_scan
#define ARM_FN __attribute__((target("arm")))

#define W 480
#define H BICAT_SCREEN_H
#define SCR_Y BICAT_SCREEN_Y
#define VERSION "2.4"

#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_GREY GFX_ARGB(0xff, 0x60, 0x68, 0x70)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_SEL  GFX_ARGB(0xff, 0x30, 0x58, 0x80)
#define C_EDGE GFX_ARGB(0xff, 0x60, 0x6c, 0x78)
#define C_RED  GFX_ARGB(0xff, 0xc0, 0x30, 0x20)
#define C_REDT GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define C_GRN  GFX_ARGB(0xff, 0x20, 0x90, 0x40)
#define C_GRNT GFX_ARGB(0xff, 0x40, 0xd0, 0x60)
#define C_WKD  GFX_ARGB(0xff, 0x50, 0xd0, 0xe0)     /* a call already in the log                                 */
#define C_DXC  GFX_ARGB(0xff, 0xff, 0xe0, 0x40)     /* the station of the QSO                                     */

/* layout (full screen, y from the screen top) */
#define Y_SCALE 20
#define Y_WF    28
#define WF_ROWS 60
#define Y_STRIP 90                                  /* 2.2: the TX state strip + HALT (not in classic)            */
#define Y_TEXT  92                                  /* classic: 6 text lines from here                            */
#define Y_TEXT2 107                                 /* 2.2: 5 lines under the strip                               */
#define NLINE   6
#define LINE_H  15
#define COLS    59
#define Y_TXL   184
#define Y_MAC   201
#define MAC_H   21
#define Y_BTN   224
#define BTN_H   27
#define BTN_W   78

enum { M_PSK31, M_PSK63, M_PSK125, M_QPSK31, M_QPSK63, M_QPSK125, M_RTTY, M_CW, M_OLIVIA, M_CONTEST, M_DEX, M_THOR,
       M_MFSK, M_N };
static const char *const MNAME[M_N] = { "PSK31", "PSK63", "PSK125", "QPSK31", "QPSK63", "QPSK125", "RTTY", "CW", "OLIVIA",
                                        "CONTEST", "DOMEX", "THOR", "MFSK" };
static int ispsk(int m) { return m <= M_QPSK125; }
static int isol(int m) { return m == M_OLIVIA || m == M_CONTEST; }
static int ismf(int m) { return m >= M_DEX; }
static const uint8_t OL_T[5] = { 8, 16, 32, 8, 4 }; static const uint16_t OL_BW[5] = { 250, 500, 1000, 500, 250 };
static const uint8_t IFK_S[6] = { 4, 5, 8, 11, 16, 22 };
static int pskbaud(int m) { int k = m % 3; return k == 0 ? 31 : k == 1 ? 63 : 125; }

static struct gfx_surf S;
static struct view V;
static struct wf WF;
union w1rx { struct psk_rx p; struct rtty_rx r; struct cw_rx c; };
static union w1rx *RXp;                              /* 2.2: in the app heap (was 3.6 KB of window bss)       */
#define RX (*RXp)
static union { struct psk_tx p; struct rtty_tx r; struct cw_tx c; } TX;
static struct txmem *TM; static char *tmbuf; static int16_t *snapbuf; static int snappos;   /* in the app heap */
#define SNAPN 4096
/* app heap: TXMEM | its text | one work area shared by the touch-snap buffer (PSK / RTTY / CW) and the wave-2
 * receiver (Olivia 53 KB, MFSK family 13 KB) | the wave-2 transmitter | 2.2: FREE history, station table, band table */
union w2rx { struct ol_rx o; struct mf_rx m; };
union w2tx { struct ol_tx o; struct mf_tx m; };
static union w2rx *R2; static union w2tx *T2;

/* settings (BBIT.CFG) */
static int mode = M_PSK31, rtty_baud = 45, rtty_shift = 170, wpm = 20, rev, afc = 1, sql = 1;
static int olsub, ctsub, dexsp = 4, thorsp = 4, mfsk32;    /* Olivia / Contestia submode, DominoEX / THOR speed index */
static float hz = 1000;
static char call[16], loc[12];
static int grp;
/* 2.2 settings: key, default, lowest, highest (the same keys as autoseq.h where they mean the same) */
enum { K_CLASSIC, K_BANDB, K_FREE, K_GUARD, K_HZLO, K_HZHI, K_CQN, K_CQGAP, K_CQMAC, K_SCHED, K_SLEN, K_RUN, K_REST,
       K_COOL, K_PERBAND, K_AUTOLOG, K_WKD, K_STRIP, K_STATS, K_QLINE, K_SCR, K_STRIES, K_SWAIT, K_EID, K_EIDMIN, K_RSTM,
       K_RSTF, K_RSQ, K_N };
static const struct { char k[8]; int16_t def, lo, hi; } KEYS[K_N] = {
    { "classic", 0, 0, 1 }, { "bandbtn", 1, 0, 1 }, { "free", 1, 0, 2 }, { "guard", 50, 0, 500 }, { "hzlo", 300, 200, 2800 },
    { "hzhi", 2700, 200, 2900 }, { "cqn", 5, 0, 99 }, { "cqgap", 30, 5, 600 }, { "cqmac", 0, 0, 12 }, { "sched", 0, 0, 240 },
    { "slen", 5, 1, 240 }, { "run", 0, 0, 240 }, { "rest", 5, 1, 60 }, { "cool", 1, 0, 3 }, { "band", 1, 0, 1 },
    { "autolog", 1, 0, 1 }, { "wkd", 1, 0, 1 }, { "strip", 1, 0, 1 }, { "stats", 1, 0, 1 }, { "qline", 1, 0, 1 },
    { "scr", 0, 0, BS_NSCR }, { "stries", 3, 1, 9 }, { "swait", 45, 10, 600 }, { "eid", 0, 0, 1 }, { "eidmin", 10, 1, 30 },
    { "rstmode", 0, 0, 1 }, { "rstfix", 599, 111, 599 }, { "rsq", 1, 0, 1 } };
static int SV[K_N];
#define CLASSIC SV[K_CLASSIC]

/* received text: NLINE lines, each character with its colour (0 received, 1 sent, 2 worked before, 3 the DX) */
static char tl[NLINE][COLS + 1]; static uint8_t tc[NLINE][COLS]; static int tn[NLINE];
static char logl[COLS + 1]; static int logn;
/* TX line */
static char txl[200]; static int txn, txq;          /* typed characters, how many handed to the transmitter       */
static int tx_on, tx_fin, tx_echo, tx_pre, tx_tail; /* transmitting, finishing, characters echoed, silence, tail */
static char txlog[160]; static int txlogn;
static int16_t txbuf[256]; static int txbn, txbp;
static char msg[80]; static uint32_t msg_t;
static int dirty_text = 1, dirty_all = 1, quit;
static int16_t ab[256];

/* 2.2 state */
enum { UI_MAIN, UI_BAND, UI_ED, UI_EDL, UI_SET, UI_SCR };
static int ui, page;                                 /* screen; bottom-row page (0: MODE..EXIT, 1: BAND..BACK)       */
static float txhz, txf;                              /* split: TX audio frequency (0 = transmit where we receive);
                                                        txf: the audio frequency of the last transmission         */
static struct autoseq A;                             /* autoseq's station table, cooldowns, band, statistics         */
static char dx[12]; static struct icap_time q_tm; static char rst_s[4], rst_r[4]; static int q_logged, q_tx;
static int cq_on, cq_k, tx_cq;                       /* CQ repeat running, CQs sent, this TX is a CQ                 */
static uint32_t cq_next, run_t0, rest_until, sched_t0, tx_t0, tx_ms, st_cq;
static char refusal[64]; static uint32_t ref_t;
static char coolcall[12]; static uint32_t cool_t;    /* second touch on a cooling call = call it anyway             */
static uint32_t band_chk;                            /* BAND: when to read B-ICAT's TX gate after tuning            */
static char band_lbl[24];
/* FREE: per waterfall bin the level above the floor (0.75 dB steps), mean over 2-s rows, HR rows = 40 s; FREE takes
 * the loudest row of each bin */
#define HR 20
#define HLINES 31
static uint8_t *HI; static int hrow, hlines, hrows;
/* band table (BBITBAND.TXT): dial frequency in 100 Hz units and an optional audio frequency, per mode row and band */
struct bandtab { uint32_t f[BT_ROWS][BT_BANDS]; uint16_t a[BT_ROWS][BT_BANDS]; };
static struct bandtab *BT;
/* 2.3: QSO scripts and beacons (bbscr.h): the file, the running script, the step of this transmission (-1 none,
 * -2 beacon), the offered macro, the beacon running, the end-of-transmission ID */
static struct bs_file SF; static struct bs_run SR; static int scr_ro, scr_com, scr_pend;
static int8_t tx_step = -1; static int offer_g = -1, offer_m, offer_step; static uint8_t scr_paused;
static int bcn = -1, bcn_k; static uint32_t bcn_next, last_id;
/* 2.4: the measured report (bbrpt.h) and the report this transmission carries ({RST} as expanded) */
static struct rp RPT; static char tx_rst[4];
static int is_ed(void) { return ui == UI_ED || ui == UI_EDL || ui == UI_SET || ui == UI_SCR; }
static int scr_cur(void);

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10u % 10u); *p++ = (char)('0' + v % 10u); return p; }
static char *pms(char *p, uint32_t ms) { uint32_t s = ms / 1000u; p = pu(p, s / 60u); *p++ = ':'; return p2(p, s % 60u); }
static int pi_(const char *s) { int v = 0, n = 0; if (*s == '-') { n = 1; s++; } while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return n ? -v : v; }
static int same(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }
static int up_(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static void say(const char *m) { as__cpy(msg, m, sizeof msg); msg_t = icap_ticks(); dirty_all = 1; }   /* bounded */
static int ifk_speed(void) { return mode == M_MFSK ? (mfsk32 ? 32 : 16) : IFK_S[mode == M_DEX ? dexsp : thorsp]; }
static int olsubm(void) { return mode == M_OLIVIA ? olsub : ctsub; }
static int mfkind(void) { return mode == M_MFSK ? MF_MFSK : mode == M_DEX ? MF_DEX : MF_THOR; }
/* the submode on its own (option button), and the mode with it (button, title, log): "8/250", "OLIVIA 8/250", "THOR16" */
static char *subtag(char *p)
{
    if (isol(mode)) { p = pu(p, OL_T[olsubm()]); *p++ = '/'; return pu(p, OL_BW[olsubm()]); }
    return pu(p, (uint32_t)ifk_speed());
}
static char *mtag(char *p, int sp)
{
    p = ps(p, MNAME[mode]);
    if (isol(mode)) { if (sp) *p++ = ' '; p = subtag(p); } else if (ismf(mode)) p = subtag(p);
    return p;
}

/* ------------------------------------------------------------------------------------------------ settings */
static void cfg_load(void)
{
    char b[640]; int fd = icap_open("BBIT.CFG", ICAP_O_READ);
    for (int i = 0; i < K_N; i++) SV[i] = KEYS[i].def;
    if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd);
    if (n <= 0) return;
    b[n] = 0;
    int psk = 31, q = 0, m = 0;
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        char *v = l; while (v < e && *v != '=') v++;
        if (v < e) {
            int k = (int)(v - l), x = (v[1] | 32) == 'f' ? 1 : pi_(v + 1);   /* 2.4: rstmode=fixed (or 1)         */
            #define K(s) (k == (int)sizeof s - 1 && same(l, s, k))
            if (K("mode")) m = x; else if (K("hz")) hz = (float)x; else if (K("wpm")) wpm = x; else if (K("rev")) rev = x;
            else if (K("afc")) afc = x; else if (K("sql")) sql = x; else if (K("psk")) psk = x; else if (K("qpsk")) q = x;
            else if (K("baud")) rtty_baud = x; else if (K("shift")) rtty_shift = x;
            else if (K("olivia")) olsub = x; else if (K("contestia")) ctsub = x; else if (K("mfsk")) mfsk32 = x == 32;
            else if (K("dex") || K("thor")) { int i = 0; while (i < 6 && IFK_S[i] != x) i++; if (i == 6) i = 4; if (k == 3) dexsp = i; else thorsp = i; }
            else for (int i = 0; i < K_N; i++) { int kn = 0; while (KEYS[i].k[kn]) kn++;
                if (k == kn && same(l, KEYS[i].k, k)) SV[i] = x < KEYS[i].lo ? KEYS[i].lo : x > KEYS[i].hi ? KEYS[i].hi : x; }
            #undef K
        }
        l = *e ? e + 1 : e;
    }
    mode = m == 1 ? M_RTTY : m == 2 ? M_CW : m >= 3 && m <= 7 ? M_OLIVIA + m - 3 : (q ? M_QPSK31 : M_PSK31) + (psk == 63 ? 1 : psk == 125 ? 2 : 0);
    if (olsub < 0 || olsub > 4) olsub = 0;
    if (ctsub < 0 || ctsub > 4) ctsub = 0;
    if (hz < 200 || hz > 2900) hz = 1000;
    if (wpm < 5 || wpm > 60) wpm = 20;
    if (rtty_baud != 50 && rtty_baud != 75) rtty_baud = 45;
    if (rtty_shift != 425 && rtty_shift != 850) rtty_shift = 170;
    if (sql < 0 || sql > 2) sql = 1;
    if (SV[K_HZHI] < SV[K_HZLO] + 300) SV[K_HZHI] = SV[K_HZLO] + 300;
}
static int cfg_save(void)
{
    char b[600], *p = b;
    p = ps(p, "mode="); p = pu(p, (uint32_t)(mode == M_RTTY ? 1 : mode == M_CW ? 2 : mode >= M_OLIVIA ? mode - M_OLIVIA + 3 : 0));
    p = ps(p, "\nhz="); p = pu(p, (uint32_t)(hz + 0.5f)); p = ps(p, "\nwpm="); p = pu(p, (uint32_t)wpm);
    p = ps(p, "\nrev="); p = pu(p, (uint32_t)rev); p = ps(p, "\nafc="); p = pu(p, (uint32_t)afc);
    p = ps(p, "\nsql="); p = pu(p, (uint32_t)sql);
    p = ps(p, "\npsk="); p = pu(p, (uint32_t)(ispsk(mode) ? pskbaud(mode) : 31));
    p = ps(p, "\nqpsk="); p = pu(p, (uint32_t)(mode >= M_QPSK31 && mode <= M_QPSK125));
    p = ps(p, "\nbaud="); p = pu(p, (uint32_t)rtty_baud); p = ps(p, "\nshift="); p = pu(p, (uint32_t)rtty_shift);
    p = ps(p, "\nolivia="); p = pu(p, (uint32_t)olsub); p = ps(p, "\ncontestia="); p = pu(p, (uint32_t)ctsub);
    p = ps(p, "\ndex="); p = pu(p, IFK_S[dexsp]); p = ps(p, "\nthor="); p = pu(p, IFK_S[thorsp]);
    p = ps(p, "\nmfsk="); p = pu(p, mfsk32 ? 32u : 16u);
    for (int i = 0; i < K_N; i++) { *p++ = '\n'; p = ps(p, KEYS[i].k); *p++ = '='; p = pu(p, (uint32_t)SV[i]); }
    *p++ = '\n';
    int fd = icap_open("BBIT.CFG", ICAP_O_WRITE), w = -3;
    if (fd >= 0) { w = icap_write(fd, b, (uint32_t)(p - b)); icap_close(fd); } else w = fd;
    return w == (int)(p - b) ? 0 : w < 0 ? w : -3;
}
static void cfg_apply(void)                            /* the settings autoseq's functions read                     */
{
    A.c.cool = (uint8_t)SV[K_COOL]; A.c.band = (uint8_t)SV[K_PERBAND];
    if (CLASSIC) { cq_on = 0; txhz = 0; page = 0; }
    if (SV[K_FREE] != 2) txhz = 0;
}

/* ------------------------------------------------------------------------------------------------ text */
static int nvis(void) { return CLASSIC ? NLINE : NLINE - 1; }
static int ytext(void) { return CLASSIC ? Y_TEXT : Y_TEXT2; }
static void text_scroll(void)
{
    for (int i = 0; i < NLINE - 1; i++) { for (int k = 0; k < COLS; k++) { tl[i][k] = tl[i + 1][k]; tc[i][k] = tc[i + 1][k]; } tn[i] = tn[i + 1]; }
    tn[NLINE - 1] = 0;
}
static void log_flush(void)
{
    if (!logn) return;
    char b[96], *p = b; p = mtag(p, 1); *p++ = ' '; p = pu(p, (uint32_t)(hz + 0.5f)); p = ps(p, "Hz: ");
    for (int i = 0; i < logn; i++) *p++ = logl[i];
    *p = 0; icap_decode_out(b); logn = 0;
}
/* the received word being built (call marks, RST, our call heard) */
static char wb[14], wo[14]; static int wbn, wbx = -1, rstw;   /* wo: the word as received (case); rstw: words left after UR / RST / RPT */
static void word_end(void)
{
    if (!wbn) return;
    wb[wbn] = 0; wo[wbn] = 0;
    if (!CLASSIC) {
        int lc = bb_lead_lc(wo); const char *w = wb + lc;   /* 2.3: "ooN0BIC": noise glued in front of a call     */
        if (dx[0] && rstw && isrst(w)) { bb_rst_put(rst_r, w); rstw = 0; }
        if (rstw) rstw--;
        if (isrstkey(w)) rstw = 3;
        if (SR.st) bs_word(&SR, w, A.me, bb_iscall, bb_mycall);   /* the script follows the other station's over    */
        if (iscall(w)) {
            int col = 0; if (wbx >= 0) wbx += lc; wbn -= lc;
            if (bb_mycall(w, A.me)) { if (cq_on) { cq_on = 0; if (SR.st) scr_paused = 1; else say("CQ paused: your call was heard - touch the caller"); } col = 3; }
            else if (dx[0] && as__eq(w, dx)) col = 3;
            else if (SV[K_WKD] && (as_flags(&A, w) & AS_F_WB)) col = 2;
            int l = NLINE - 1;
            if (col && wbx >= 0 && wbx + wbn <= tn[l]) for (int i = 0; i < wbn; i++) tc[l][wbx + i] = (uint8_t)col;
        }
    }
    wbn = 0; wbx = -1;
}
static void text_put(int c, int sent)
{
    if (c == '\r') return;
    int l = NLINE - 1;
    if (c == '\n' || tn[l] >= COLS) { if (!sent) word_end(); text_scroll(); wbx = -1; if (!sent) log_flush(); if (c == '\n') { dirty_text = 1; return; } }
    if (c < ' ' || c > '~') c = c == '\t' ? ' ' : '_';
    if (!sent) {
        int u = up_(c);
        if (SR.st) bs_char(&SR, icap_ticks());
        if ((u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == '/') { if (!wbn) wbx = tn[l]; if (wbn < 13) { wo[wbn] = (char)c; wb[wbn++] = (char)u; } }
        else word_end();
    }
    tl[l][tn[l]] = (char)c; tc[l][tn[l]] = (uint8_t)sent; tn[l]++;
    if (!sent && logn < COLS) logl[logn++] = (char)c;
    dirty_text = 1;
}
static void rx_put(void *ctx, int c) { (void)ctx; text_put(c, 0); }

/* ------------------------------------------------------------------------------------------------ modems */
static void rx_start(void)
{
    RPT.fresh = 1;                                     /* 2.4: after our TX (or a mode change) a new over         */
    if (snapbuf && !isol(mode) && !ismf(mode)) for (int i = 0; i < SNAPN; i++) snapbuf[i] = 0;   /* shared with R2 */
    if (isol(mode) || ismf(mode)) {
        if (!R2) { say("no app heap for this mode"); return; }
        if (isol(mode)) { ol_rx_init(&R2->o, mode == M_CONTEST, OL_T[olsubm()], OL_BW[olsubm()], hz); R2->o.rev = rev; }
        else mf_rx_init(&R2->m, mfkind(), ifk_speed(), hz);
        return;
    }
    if (ispsk(mode)) { psk_rx_init(&RX.p, pskbaud(mode), mode >= M_QPSK31, hz); RX.p.afc = afc; RX.p.sql = sql; }
    else if (mode == M_RTTY) { rtty_rx_init(&RX.r, rtty_baud, rtty_shift, hz); RX.r.rev = rev; RX.r.afc = afc; RX.r.sql = sql; }
    else cw_rx_init(&RX.c, hz, wpm);
}
static float rx_hz(void)
{
    if (isol(mode) || ismf(mode)) return !R2 ? hz : isol(mode) ? R2->o.hz : R2->m.hz;
    return ispsk(mode) ? RX.p.hz : mode == M_RTTY ? RX.r.hz : RX.c.hz;
}
static int rx_dcd(void)
{
    if (isol(mode) || ismf(mode)) return !R2 ? 0 : isol(mode) ? R2->o.dcd : R2->m.dcd;
    return ispsk(mode) ? RX.p.dcd : mode == M_RTTY ? RX.r.dcd : RX.c.wpm;
}
static void rx_feed(const int16_t *a, int n)
{
    if (isol(mode)) { if (R2) ol_rx_feed(&R2->o, a, n, rx_put, 0); }
    else if (ismf(mode)) { if (R2) mf_rx_feed(&R2->m, a, n, rx_put, 0); }
    else if (ispsk(mode)) psk_rx_feed(&RX.p, a, n, rx_put, 0);
    else if (mode == M_RTTY) rtty_rx_feed(&RX.r, a, n, rx_put, 0);
    else cw_rx_feed(&RX.c, a, n, rx_put, 0);
}
static int mode_bw(void);
static void tune(float f)
{
    f = md_clamp(f, 200.f, 2900.f);
    if (md_fabs(f - hz) * 2.f > (float)mode_bw()) rp_clear(&RPT);   /* 2.4: another signal                 */
    hz = f;
    if (isol(mode) || ismf(mode)) { if (R2) { if (isol(mode)) ol_rx_set_hz(&R2->o, hz); else mf_rx_set_hz(&R2->m, hz); } }
    else if (ispsk(mode)) psk_rx_set_hz(&RX.p, hz); else if (mode == M_RTTY) rtty_rx_set_hz(&RX.r, hz); else cw_rx_set_hz(&RX.c, hz);
    dirty_all = 1;
}
static void tx_put(int c)
{
    if (isol(mode)) ol_tx_put(&T2->o, c); else if (ismf(mode)) mf_tx_put(&T2->m, c);
    else if (ispsk(mode)) psk_tx_put(&TX.p, c); else if (mode == M_RTTY) rtty_tx_put(&TX.r, c); else cw_tx_put(&TX.c, c);
    if (txlogn < (int)sizeof txlog - 1) txlog[txlogn++] = (char)(c == '\n' ? ' ' : c);
}
static int tx_sent(void)
{
    if (isol(mode)) return T2->o.sent;
    if (ismf(mode)) return T2->m.sent;
    return ispsk(mode) ? TX.p.sent : mode == M_RTTY ? TX.r.sent : TX.c.sent;
}
static int tx_audio(int16_t *b, int n)
{
    if (isol(mode)) return ol_tx_audio(&T2->o, b, n);
    if (ismf(mode)) return mf_tx_audio(&T2->m, b, n);
    if (ispsk(mode)) return psk_tx_audio(&TX.p, b, n);
    if (mode == M_RTTY) return rtty_tx_audio(&TX.r, b, n);
    return cw_tx_audio(&TX.c, b, n);
}
/* the signal's width (Hz) for FREE: PSK 2 x baud, RTTY shift + 2 x baud, CW 100, Olivia its bandwidth, MFSK family
 * tones x spacing */
static int mode_bw(void)
{
    if (ispsk(mode)) return 2 * pskbaud(mode);
    if (mode == M_RTTY) return rtty_shift + 2 * rtty_baud;
    if (mode == M_CW) return 100;
    if (isol(mode)) return OL_BW[olsubm()];
    struct mf_mode m; mf_mode(mfkind(), ifk_speed(), &m);
    return (int)((float)m.ntones * m.baud * (float)m.spacing + 0.5f);
}

/* 2.4: the report now: {RST} (measured, or the fixed one: rstmode=1, or nothing heard yet) and {SNR} ("?" if none) */
static void rpt_now(char *r, char *sn)
{
    float snr, q, imd; int ok = rp_get(&RPT, &snr, &q, &imd), v = SV[K_RSTF];
    if (ok && !SV[K_RSTM]) rp_fmt(r, ispsk(mode) ? (mode >= M_QPSK31 ? RP_QPSK : RP_PSK) : mode == M_RTTY ? RP_RTTY : mode == M_CW ? RP_CW :
                                  isol(mode) ? RP_OL : RP_MF, SV[K_RSQ], snr, q, imd);
    else { if (v % 10 == 0 || v / 10 % 10 == 0) v = 599; *pu(r, (uint32_t)v) = 0; }   /* digits 1-9 only                */
    if (ok) rp_snr(sn, snr); else { sn[0] = '?'; sn[1] = 0; }
}
/* a macro expanded: {CALL} {LOC} {DX} (txmem.h), then {RST} {SNR}; send: this text goes out (its {RST} is RST_SENT) */
static int xp(const char *m, char *t, int max, int send)
{
    txm_expand(m, call, loc, dx, t, max);
    char r[4], sn[4], *w = t; rpt_now(r, sn);
    for (const char *p = t; *p; ) {
        int k = p[0] != '{' ? 0 : same(p + 1, "RST", 3) ? 1 : same(p + 1, "SNR", 3) ? 2 : 0;
        if (k && p[4] != '}') k = 0;
        if (!k) { *w++ = *p++; continue; }
        w = ps(w, k == 1 ? r : sn); p += 5;
        if (k == 1 && send) as__cpy(tx_rst, r, sizeof tx_rst);
    }
    *w = 0; return (int)(w - t);
}

/* ------------------------------------------------------------------------------------------------ drawing */
static void button(int x, int y, int w, int h, const char *l, gfx_px bg, gfx_px fg)
{
    gfx_fill(&S, x, y, w, h, bg); gfx_frame(&S, x, y, w, h, C_EDGE);
    char t[16]; int n = 0; while (l[n] && n < w / 8 - 1 && n < 15) { t[n] = l[n]; n++; } t[n] = 0;
    gfx_text(&S, x + (w - gfx_text_w(t, GFX_FONT_S)) / 2, y + (h - 16) / 2, t, GFX_FONT_S, fg);
}
static void freq_txt(char *p, uint32_t f)             /* 14.0700 (MHz, 100 Hz)                                     */
{
    p = pu(p, f / 1000000u); *p++ = '.'; uint32_t k = f % 1000000u / 100u;
    *p++ = (char)('0' + k / 1000); *p++ = (char)('0' + k / 100 % 10); *p++ = (char)('0' + k / 10 % 10); *p++ = (char)('0' + k % 10); *p = 0;
}
static void title(void)
{
    char t[64], *p = t; struct icap_radio rs;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "B-BIT", GFX_FONT_S, C_ACC);
    p = mtag(p, 1); *p++ = ' '; p = pu(p, (uint32_t)(rx_hz() + 0.5f)); p = ps(p, "Hz ");
    if (txhz > 0) { p = ps(p, "TX"); p = pu(p, (uint32_t)(txhz + 0.5f)); p = ps(p, "Hz"); }   /* split: no room for DCD */
    else if (mode == M_CW) { p = pu(p, (uint32_t)rx_dcd()); p = ps(p, "WPM"); }
    else if (isol(mode)) p = ps(p, R2 && R2->o.lock ? "LOCK" : "search");   /* (28 columns: CONTEST 32/1000 ...)  */
    else if (ismf(mode)) { if (R2 && R2->m.sig) p = ps(p, "SIG "); p = pu(p, (uint32_t)rx_dcd()); }
    else { p = ps(p, mode == M_RTTY ? "Q" : "DCD"); p = pu(p, (uint32_t)rx_dcd()); if (afc) p = ps(p, " AFC"); if (mode == M_RTTY && rev) p = ps(p, " REV"); }
    *p = 0; gfx_text(&S, 56, 2, t, GFX_FONT_S, C_TXT);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) { freq_txt(t, rs.freq_hz); gfx_text(&S, 282, 2, t, GFX_FONT_S, C_TXT); }
    gfx_text(&S, 344, 2, call, GFX_FONT_S, C_DIM);
    if (!V.half && !tx_on) { gfx_fill(&S, 398, 1, 38, 17, C_BTN); gfx_text(&S, 401, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 452, 2, tx_on ? "TX" : "RX", GFX_FONT_S, tx_on ? C_RED : C_GRNT);
    /* scale: the receive frequency; RTTY mark and space; the split TX frequency (red) */
    float f = rx_hz();
    wf_scale(&WF, Y_SCALE, f, C_BG, C_DIM, C_ACC);
    if (mode == M_RTTY) { gfx_fill(&S, wf_x(&WF, f - rtty_shift / 2.f), Y_SCALE + 3, 2, 5, C_TXT); gfx_fill(&S, wf_x(&WF, f + rtty_shift / 2.f), Y_SCALE + 3, 2, 5, C_TXT); }
    if (txhz > 0) { int x = wf_x(&WF, txhz); gfx_fill(&S, x - 2, Y_SCALE, 5, 8, C_REDT); gfx_vline(&S, x, Y_WF, 4, C_REDT); }
}
/* the TX state strip: what the automation does now, and HALT */
static const char *const STEPN_S[BS_NSTEP] = { "CQ", "answer", "reply", "report", "confirm", "close", "no-answer" };
static void strip_text(char *t)
{
    uint32_t now = icap_ticks(); char *p = t;
    if (now - ref_t < 10000u && refusal[0]) p = ps(p, refusal);
    else if (!SV[K_STRIP]) p = ps(p, tx_on ? "TX" : cq_on ? "CQ" : SR.st ? "SCRIPT" : "RX");
    else if (offer_g >= 0 && !tx_on && TM) {           /* 2.3: an offered step: tap the macro or this strip         */
        p = ps(p, "OFFER "); p = ps(p, STEPN_S[offer_step]); p = ps(p, ": "); char e[72]; xp(TM->m[offer_g][offer_m], e, 40, 0); p = ps(p, e);
    } else if (tx_on && tx_step >= 0) { p = ps(p, "TX "); p = ps(p, STEPN_S[tx_step]); if (dx[0]) { p = ps(p, " to "); p = ps(p, dx); } *p++ = ' '; p = pms(p, now - tx_t0); }
    else if (tx_on && tx_step == -2 && bcn >= 0) { p = ps(p, "TX BCN "); p = ps(p, SF.bc[bcn].name); *p++ = ' '; p = pms(p, now - tx_t0); }
    else if (!tx_on && SR.st == BR_WAIT) {
        p = ps(p, "SCR "); p = ps(p, SR.dx); *p++ = ' '; p = ps(p, STEPN_S[SR.step]); p = ps(p, " sent, wait ");
        uint32_t w = (uint32_t)SV[K_SWAIT] * 1000u, el = SR.t_wait == 0xffffffffu ? 0 : now - SR.t_wait; p = pms(p, el < w ? w - el : 0);
        *p++ = ' '; p = pu(p, (uint32_t)SR.tries + 1u); *p++ = '/'; p = pu(p, (uint32_t)SV[K_STRIES]);
    } else if (!tx_on && !cq_on && SR.st == BR_HUNT) { p = ps(p, "SCR "); p = ps(p, SF.sc[scr_cur()].name); p = ps(p, ": listening for a CQ"); }
    else if (!tx_on && !cq_on && bcn >= 0) {
        p = ps(p, "BCN "); p = ps(p, SF.bc[bcn].name); *p++ = ' '; p = pu(p, (uint32_t)bcn_k); if (SF.bc[bcn].max) { *p++ = '/'; p = pu(p, SF.bc[bcn].max); }
        p = ps(p, " next "); p = pms(p, (int32_t)(bcn_next - now) > 0 ? bcn_next - now : 0);
    }
    else if (tx_on) {
        p = ps(p, "TX ");
        if (tx_cq) { if (SR.st) { p = ps(p, "SCR "); } p = ps(p, "CQ "); p = pu(p, (uint32_t)cq_k); if (SV[K_CQN]) { *p++ = '/'; p = pu(p, (uint32_t)SV[K_CQN]); } }
        else if (dx[0]) { p = ps(p, "to "); p = ps(p, dx); }
        *p++ = ' '; p = pms(p, now - tx_t0);
    } else if (cq_on) {
        if (rest_until) { p = ps(p, "REST "); p = pms(p, rest_until - now < 0x80000000u ? rest_until - now : 0); p = ps(p, " receive only"); }
        else if (SV[K_SCHED] && (now - sched_t0) % ((uint32_t)SV[K_SCHED] * 60000u) >= (uint32_t)SV[K_SLEN] * 60000u) {
            uint32_t per = (uint32_t)SV[K_SCHED] * 60000u; p = ps(p, "CQ window in "); p = pms(p, per - (now - sched_t0) % per);
        } else {
            if (SR.st) { p = ps(p, "SCR "); }
            p = ps(p, "CQ "); p = pu(p, (uint32_t)cq_k); if (SV[K_CQN]) { *p++ = '/'; p = pu(p, (uint32_t)SV[K_CQN]); }
            p = ps(p, " listen "); p = pms(p, cq_next - now < 0x80000000u ? cq_next - now : 0);
        }
    } else if (dx[0]) {
        p = ps(p, "QSO "); p = ps(p, dx); if (as_flags(&A, dx) & AS_F_WB) p = ps(p, " wkd");
        if (rst_s[0] || rst_r[0]) { p = ps(p, " RST "); p = ps(p, rst_s[0] ? rst_s : "-"); *p++ = '/'; p = ps(p, rst_r[0] ? rst_r : "-"); }
        p = ps(p, q_logged ? " logged" : " (LOG or 73/SK logs)");
    } else if (SV[K_STATS]) {
        p = ps(p, "RX  QSO "); p = pu(p, A.n.qso); p = ps(p, " CQ "); p = pu(p, st_cq); p = ps(p, " TX "); p = pu(p, A.n.tx);
        *p++ = ' '; p = pms(p, tx_ms); p = ps(p, " rest "); p = pu(p, A.n.rests);
    } else p = ps(p, "RX");
    *p = 0;
}
static int now_red(void) { return icap_ticks() - ref_t < 10000u && refusal[0]; }
static void draw_strip(void)
{
    if (CLASSIC || V.half) return;
    char t[128]; strip_text(t); t[51] = 0;
    gfx_fill(&S, 0, Y_STRIP, 418, 16, C_BAR);
    gfx_text(&S, 4, Y_STRIP, t, GFX_FONT_S, now_red() ? C_REDT : offer_g >= 0 && !tx_on ? C_ACC : C_TXT);
    button(420, Y_STRIP, 60, 16, "HALT", tx_on || cq_on || SR.st || bcn >= 0 ? C_RED : C_BTN, C_TXT);
}
static void draw_text(void)
{
    int nv = nvis(), y0 = ytext();
    gfx_fill(&S, 0, y0, W, nv * LINE_H, C_BG);
    static const gfx_px TCOL[4] = { C_TXT, C_ACC, C_WKD, C_DXC };
    for (int i = 0; i < nv; i++) { int l = NLINE - nv + i;
        for (int k = 0; k < tn[l]; k++) { char s[2] = { tl[l][k], 0 }; gfx_text(&S, 4 + k * 8, y0 + i * LINE_H, s, GFX_FONT_S, TCOL[tc[l][k] & 3]); } }
    /* the TX line: sent part grey, waiting part amber */
    gfx_fill(&S, 0, Y_TXL, W, 16, C_BG);
    gfx_text(&S, 4, Y_TXL, ">", GFX_FONT_S, C_ACC);
    if (msg[0]) { char m[COLS + 1]; int n = 0; while (msg[n] && n < COLS - 1) { m[n] = msg[n]; n++; } m[n] = 0;
                  gfx_text(&S, 14, Y_TXL, m, GFX_FONT_S, C_RED); dirty_text = 0; return; }   /* a message has the line */
    int o = txn > COLS - 2 ? txn - (COLS - 2) : 0, sent = tx_on ? tx_echo : 0;
    for (int k = o; k < txn; k++) { char s[2] = { txl[k] == '\n' ? '|' : txl[k], 0 }; gfx_text(&S, 14 + (k - o) * 8, Y_TXL, s, GFX_FONT_S, k < sent ? C_GREY : C_ACC); }
    if (!tx_on || !tx_fin) gfx_fill(&S, 14 + (txn - o) * 8, Y_TXL + 1, 2, 14, C_ACC);
    dirty_text = 0;
}
static void band_draw(void);
static void draw(void)
{
    if (V.half) {                                      /* HALF: title, waterfall, the last received line        */
        title();
        gfx_fill(&S, 0, 92, W, 28, C_BG);
        int l = NLINE - 1; while (l > 0 && !tn[l]) l--;
        char t[COLS + 1]; int m = tn[l] > COLS ? COLS : tn[l] < 0 ? 0 : tn[l]; for (int k = 0; k < m; k++) t[k] = tl[l][k]; t[m] = 0;
        gfx_text(&S, 4, 96, tn[l] ? t : "touch for the full screen", GFX_FONT_S, tn[l] ? C_TXT : C_DIM);
        view_present(&V); dirty_all = dirty_text = 0; return;
    }
    title(); draw_strip(); draw_text();
    gfx_fill(&S, 0, Y_TXL + 16, W, Y_MAC - Y_TXL - 16, C_BG);
    char t[72];
    for (int b = 0; b < 6; b++) {                      /* macros: the group's first six messages               */
        int x = 1 + b * 80;
        if (TM && TM->ng && b < TM->n[grp]) { xp(TM->m[grp][b], t, sizeof t, 0); const char *l = t; while (*l == ' ') l++;
                                              int of = offer_g == grp && offer_m == b;   /* 2.3: the offered step      */
                                              button(x, Y_MAC, 78, MAC_H, l, of ? C_ACC : C_BTN, of ? C_BG : C_TXT); }
        else button(x, Y_MAC, 78, MAC_H, "", C_BTN, C_TXT);
    }
    const char *opt;
    char mb[16]; mtag(mb, 0)[0] = 0;
    if (mode == M_CW) { char *p = pu(t + 40, (uint32_t)wpm); ps(p, " WPM")[0] = 0; opt = t + 40; }
    else if (isol(mode) || ismf(mode)) { subtag(t + 40)[0] = 0; opt = t + 40; }
    else if (mode == M_RTTY) opt = rev ? "REV on" : "REV off";
    else opt = afc ? "AFC on" : "AFC off";
    if (CLASSIC) {                                     /* 2.1's row                                             */
        const char *lbl[6] = { isol(mode) ? MNAME[mode] : mb, tx_on ? "RX" : "TX", "CLR", TM && TM->ng ? TM->gname[grp] : "GRP", opt, "EXIT" };
        for (int b = 0; b < 6; b++) button(1 + b * 80, Y_BTN, BTN_W, BTN_H, lbl[b], b == 1 ? (tx_on ? C_RED : C_GRN) : C_BTN, C_TXT);
    } else if (!page) {
        const char *lbl[7] = { isol(mode) ? MNAME[mode] : mb, tx_on ? "RX" : "TX", "CLR", TM && TM->ng ? TM->gname[grp] : "GRP", opt, "MORE", "EXIT" };
        for (int b = 0; b < 7; b++) button(b * 68, Y_BTN, b == 6 ? 72 : 67, BTN_H, lbl[b], b == 1 ? (tx_on ? C_RED : C_GRN) : C_BTN, C_TXT);
    } else {
        const char *lbl[7] = { "BAND", txhz > 0 ? "SPLIT" : "FREE", SR.st ? "SCR ON" : cq_on ? "CQ ON" : SV[K_SCR] ? "SCRIPT" : "CQ", "LOG", "MEM", "SET", "BACK" };
        for (int b = 0; b < 7; b++) {
            int off = (b == 0 && !SV[K_BANDB]) || (b == 1 && !SV[K_FREE]) || (b == 3 && (!dx[0] || q_logged));
            button(b * 68, Y_BTN, b == 6 ? 72 : 67, BTN_H, lbl[b], b == 2 && (cq_on || SR.st) ? C_RED : b == 1 && txhz > 0 ? C_SEL : C_BTN, off ? C_GREY : C_TXT);
        }
    }
    if (ui == UI_BAND) band_draw();
    view_present(&V); dirty_all = 0;
}
static void view_to(int half)
{
    if (view_open(&V, half)) return;
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    wf_init(&WF, &S, 0, Y_WF, W, half ? 60 : WF_ROWS);
    dirty_all = 1;
}
static void redraw_all(void) { gfx_fill(&S, 0, 0, W, H, C_BG); wf_init(&WF, &S, 0, Y_WF, W, WF_ROWS); dirty_all = 1; }

/* ------------------------------------------------------------------------------------------------ tuning */
/* touch on the waterfall: the signal near the touch (power from the last half second, Goertzel per frequency) */
ARM_FN static float g_pow(float f)
{
    float w = MD_2PI * f / 8000.f, c = 2.f * md_cos(w), s1 = 0, s2 = 0;
    for (int i = 0; i < SNAPN; i++) { float s = snapbuf[(snappos + i) % SNAPN] * (1.f / 32768.f) + c * s1 - s2; s2 = s1; s1 = s; }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}
static float snap(float f0)
{
    if (!snapbuf || isol(mode) || ismf(mode)) return f0;   /* the MFSK receivers search around the touch themselves */
    float rng = mode == M_RTTY ? 125.f : 50.f, step = mode == M_RTTY ? 5.f : 2.f, best = -1, bf = f0;
    float half = mode == M_RTTY ? rtty_shift / 2.f : 0, wid = ispsk(mode) ? (float)pskbaud(mode) * 0.5f : 0;
    for (float f = f0 - rng; f <= f0 + rng; f += step) {
        float p;
        if (mode == M_RTTY) p = g_pow(f - half) + g_pow(f + half);
        else if (ispsk(mode)) { p = 0; for (float d = -wid; d <= wid; d += wid > 8 ? wid / 4 : 2) p += g_pow(f + d); }
        else p = g_pow(f);
        if (p > best) { best = p; bf = f; }
    }
    return bf;
}

/* ------------------------------------------------------------------------------------------------ FREE */
/* 2.4: every waterfall line, the signal on the RX marker while the decoder hears it (bbrpt.h) */
static void rpt_line(const float *lp)
{
    int g; float q, w = (float)mode_bw();
    if (isol(mode) || ismf(mode)) { if (!R2) return; g = isol(mode) ? R2->o.lock : R2->m.sig; q = (float)(isol(mode) ? R2->o.dcd : R2->m.dcd); }
    else if (ispsk(mode)) { g = RX.p.open; q = (float)RX.p.dcd; }
    else if (mode == M_RTTY) { g = RX.r.open; q = (float)RX.r.dcd; }
    else { g = RX.c.snr_ok; q = RX.c.pk > RX.c.nf ? 8.f * rp__db(RX.c.pk / RX.c.nf) : 0; }   /* 4 x the envelope dB   */
    rp_line(&RPT, lp, WF_NBIN, rx_hz() * (1.f / WF_HZ_PER_BIN), w * (0.5f / WF_HZ_PER_BIN), ispsk(mode) ? 2 + (int)(w * (1.f / 62.5f)) : 6, g, q);
}
/* FREE: each row = the mean level of its 31 lines (noise spreads about 1 dB, a signal on the air stands out) */
static void hist_line(const float *lp, float fl)
{
    if (tx_on) return;
    rpt_line(lp);
    if (!HI) return;
    uint16_t *acc = (uint16_t *)(HI + HR * WF_NBIN);
    for (int b = 0; b < WF_NBIN; b++) { float v = (lp[b] - fl) * 4.f; acc[b] = (uint16_t)(acc[b] + (v <= 0 ? 0 : v >= 255 ? 255 : (int)v)); }
    if (++hlines >= HLINES) {
        uint8_t *r = HI + hrow * WF_NBIN;
        for (int b = 0; b < WF_NBIN; b++) { r[b] = (uint8_t)(acc[b] / HLINES); acc[b] = 0; }
        hlines = 0; hrow = (hrow + 1) % HR; if (hrows < HR) hrows++;
    }
}
/* the quietest stretch of the audio window wide enough for the mode + 2 guards: lowest peak level over the history,
 * then the lowest sum, then the nearest to where we are; -1 = no history yet */
static float free_find(int *peak)
{
    if (!HI || !hrows) return -1;
    uint8_t occ[WF_NBIN];
    for (int b = 0; b < WF_NBIN; b++) { int m = 0; for (int r = 0; r < HR; r++) { int v = HI[r * WF_NBIN + b]; if (v > m) m = v; } occ[b] = (uint8_t)m; }
    int need = mode_bw() + 2 * SV[K_GUARD], nb = (int)((float)need / WF_HZ_PER_BIN + 0.999f); if (nb < 2) nb = 2;
    int bs = bb_free_scan(occ, WF_NBIN, nb, (int)((float)SV[K_HZLO] / WF_HZ_PER_BIN + 0.999f), (int)((float)SV[K_HZHI] / WF_HZ_PER_BIN),
                          (int)(rx_hz() / WF_HZ_PER_BIN), peak);
    return bs < 0 ? -1 : ((float)bs + (float)(nb - 1) * 0.5f) * WF_HZ_PER_BIN;
}
static void free_press(void)
{
    if (!SV[K_FREE]) { say("FREE is off (SET: FREE)"); return; }
    if (tx_on) { say("FREE: not while transmitting"); return; }
    if (SV[K_FREE] == 2 && txhz > 0) { txhz = 0; say("split off: TX on the RX frequency again"); return; }
    int pk; float f = free_find(&pk);
    if (f < 0) { say("FREE: listening first (no waterfall history yet)"); return; }
    char t[80], *p = t;
    if (SV[K_FREE] == 1) { tune(f); p = ps(p, "FREE: RX+TX to "); } else { txhz = f; p = ps(p, "FREE: TX at "); }
    p = pu(p, (uint32_t)(f + 0.5f)); p = ps(p, " Hz, "); p = pu(p, (uint32_t)mode_bw()); p = ps(p, " Hz + 2x"); p = pu(p, (uint32_t)SV[K_GUARD]);
    p = ps(p, pk > 4 ? " (no quiet gap: least busy)" : " clear"); *p = 0; say(t);
    char l[64]; p = ps(l, "FREE "); p = pu(p, (uint32_t)(f + 0.5f)); p = ps(p, SV[K_FREE] == 1 ? " Hz RX+TX" : " Hz TX split"); *p = 0; icap_decode_out(l);
}

/* ------------------------------------------------------------------------------------------------ transmit */
static void refuse(const char *why) { as__cpy(refusal, why, sizeof refusal); ref_t = icap_ticks(); say(why); }
static void cq_stop(const char *why) { if (!cq_on) return; cq_on = 0; rest_until = 0; if (why) say(why); dirty_all = 1; }
/* kind: 0 the operator, 1 the CQ repeat, 2 a script step or a beacon (2.3) */
static void tx_start2(int from_auto)
{
    if (tx_on) return;
    if (!from_auto) cq_stop(0);                        /* the operator takes over                                   */
    int r = icap_tx_begin();
    if (r < 0) { int g = as_gate(0); refuse(g > 0 ? as_why(g) : "TX refused by B-ICAT (busy)"); cq_stop(0);
                 bs_halt(&SR); bcn = -1; offer_g = -1; tx_step = -1; tx_rst[0] = 0; return; }   /* a refusal stops the automation */
    float f = txhz > 0 ? txhz : rx_hz(), f2 = txhz > 0 ? txhz : hz;
    txf = isol(mode) || ismf(mode) ? f2 : f;
    if ((isol(mode) || ismf(mode)) && !T2) { icap_tx_end(); say("no app heap for this mode"); return; }
    if (isol(mode)) { ol_tx_init(&T2->o, mode == M_CONTEST, OL_T[olsubm()], OL_BW[olsubm()], f2); T2->o.rev = rev; }
    else if (ismf(mode)) mf_tx_init(&T2->m, mfkind(), ifk_speed(), f2);
    else if (ispsk(mode)) psk_tx_init(&TX.p, pskbaud(mode), mode >= M_QPSK31, f);
    else if (mode == M_RTTY) rtty_tx_init(&TX.r, rtty_baud, rtty_shift, f, rev);
    else cw_tx_init(&TX.c, f, wpm);
    word_end();                                        /* 2.4: their last word counts now; left pending it glued onto
                                                          the first word of their next over ("KN" + "N0BIC")        */
    tx_on = 1; tx_fin = 0; tx_echo = 0; txq = 0; txlogn = 0; txbn = txbp = 0; tx_tail = 0; tx_cq = from_auto == 1; tx_t0 = icap_ticks();
    tx_pre = r > 0 ? r * 8 : 0;                        /* silence the runtime asks for (ms -> samples)         */
    for (; txq < txn; txq++) tx_put(txl[txq]);
    text_put('\n', 1); msg[0] = 0; refusal[0] = 0; dirty_all = 1;
}
static void tx_start(void) { tx_start2(0); }
static void qso_log(int manual);
/* now: 0 = finish (send what is queued, then the postamble), 1 = stop at once, 2 = the transmitter has finished */
static void tx_stop(int now)
{
    if (!tx_on) return;
    if (!now && !tx_fin) {
        tx_fin = 1;
        txlog[txlogn] = 0;                             /* 2.3 end-of-transmission ID: our call when the last is old */
        if (SV[K_EID] && call[0] && !bs__has(txlog, call) && (!last_id || icap_ticks() - last_id >= (uint32_t)SV[K_EIDMIN] * 60000u)) {
            char id[24], *p = ps(id, " DE "); p = ps(p, call); *p = 0;
            for (const char *q = id; *q && txn < (int)sizeof txl - 1; q++) txl[txn++] = *q;
            for (; txq < txn; txq++) tx_put(txl[txq]);
        }
        if (isol(mode)) ol_tx_finish(&T2->o); else if (ismf(mode)) mf_tx_finish(&T2->m);
        else if (ispsk(mode)) psk_tx_finish(&TX.p); else if (mode == M_RTTY) rtty_tx_finish(&TX.r); else cw_tx_finish(&TX.c);
        dirty_all = 1; return;
    }
    icap_tx_end();
    tx_on = 0; tx_fin = 0;
    uint32_t now_t = icap_ticks(); tx_ms += now_t - tx_t0;
    char b[200], *p = b; p = mtag(p, 1); *p++ = ' '; p = pu(p, (uint32_t)(txf + 0.5f)); p = ps(p, "Hz TX: ");
    txlog[txlogn] = 0; p = ps(p, txlog); if (now == 1) p = ps(p, " [stopped]"); *p = 0; icap_decode_out(b);
    if (now != 1) {                                    /* sent in full: statistics, RST, the CQ's listen window, 73 */
        A.n.tx++;
        if (tx_cq) { st_cq++; cq_next = now_t + (uint32_t)SV[K_CQGAP] * 1000u; }
        else if (dx[0] && !CLASSIC) {
            q_tx++; if (tx_rst[0]) as__cpy(rst_s, tx_rst, sizeof rst_s); else rst_scan(txlog, rst_s);   /* 2.4: {RST} as sent */
            int k = 0; for (const char *s = txlog; *s; s++) {   /* " 73" / " SK" as words: the QSO is complete       */
                if ((s == txlog || s[-1] == ' ') && ((s[0] == '7' && s[1] == '3') || (up_(s[0]) == 'S' && up_(s[1]) == 'K')) && (!s[2] || s[2] == ' ')) k = 1; }
            if (k && SV[K_AUTOLOG] && !q_logged) qso_log(0);
        }
        txlog[txlogn] = 0; if (call[0] && bs__has(txlog, call)) last_id = now_t;   /* the ID went out              */
        if (!CLASSIC && (SR.st == BR_WAIT || SR.st == BR_OFFER)) { int a = bs_sent(&SR, now_t, tx_step); if (a) scr_pend = a; }
        if (tx_step == -2 && bcn >= 0 && SF.bc[bcn].max && bcn_k >= SF.bc[bcn].max) { char m[48], *p = ps(m, "BCN "); p = ps(p, SF.bc[bcn].name); p = ps(p, ": done"); *p = 0; say(m); bcn = -1; }
    } else if (tx_cq) cq_stop(0);
    tx_cq = 0; tx_step = -1; tx_rst[0] = 0;
    /* what was sent leaves the TX line; anything not sent stays */
    int s = now == 1 ? tx_echo : txn, k = 0; for (int i = s; i < txn; i++) txl[k++] = txl[i];
    txn = k; txq = 0;
    text_put('\n', 1); rx_start(); dirty_all = 1;
}
static void tx_pump(void)
{
    for (int guard = 0; tx_on && guard < 64; guard++) {
        if (txbp >= txbn) {
            txbp = 0;
            if (tx_pre > 0) { txbn = tx_pre > 256 ? 256 : tx_pre; tx_pre -= txbn; for (int i = 0; i < txbn; i++) txbuf[i] = 0; }
            else if (tx_tail) { tx_stop(2); return; }
            else if ((txbn = tx_audio(txbuf, 256)) <= 0) { tx_tail = 1; tx_pre = 800; txbn = 0; continue; }   /* 100 ms of silence, then unkey */
        }
        int w = icap_tx_write(txbuf + txbp, txbn - txbp);
        if (w < 0) { tx_stop(1); return; }
        txbp += w;
        if (w == 0) break;                             /* the TX ring is full: back to the screen              */
    }
    int s = tx_sent();                                 /* echo what the transmitter has taken                  */
    while (tx_echo < s && tx_echo < txn) { text_put(txl[tx_echo], 1); tx_echo++; }
}
/* a text (expanded) onto the TX line, sent, back to RX when sent (a macro, a CQ) */
static void send_text(const char *t, int n, int from_auto)
{
    int o = 0;
    while (o < n && t[o] == ' ') o++;
    if (txn && txl[txn - 1] != ' ' && txl[txn - 1] != '\n' && txn < (int)sizeof txl - 1) txl[txn++] = ' ';
    for (int i = o; i < n && txn < (int)sizeof txl - 2; i++) txl[txn++] = t[i];
    txl[txn++] = ' ';
    if (!tx_on) tx_start2(from_auto); else if (!from_auto) cq_stop(0);
    if (tx_on) { for (; txq < txn; txq++) tx_put(txl[txq]); tx_stop(0); }   /* a macro returns to RX when sent     */
    dirty_all = 1;
}
static void scr_tap(void);
static void macro(int b)
{
    if (!TM || !TM->ng || b >= TM->n[grp]) return;
    if (offer_g == grp && offer_m == b && !tx_on) { scr_tap(); return; }   /* the macro the script offers          */
    char t[96]; int n = xp(TM->m[grp][b], t, sizeof t, 1);
    send_text(t, n, 0);
}

/* ------------------------------------------------------------------------------------------------ QSO + log */
static const char *const BANDN[16] = { "", "160m", "80m", "60m", "40m", "30m", "20m", "17m", "15m", "12m", "10m", "6m", "4m", "2m", "1.25m", "70cm" };
/* ADIF 3.1.4 MODE and SUBMODE */
static const char *adif_mode(void)
{
    if (ispsk(mode)) return "PSK";
    static const char *const M[] = { "RTTY", "CW", "OLIVIA", "CONTESTI", "DOMINO", "THOR", "MFSK" };
    return M[mode - M_RTTY];
}
static void adif_sub(char *p)
{
    if (ispsk(mode) || mode == M_MFSK || mode == M_THOR) p = mtag(p, 0);
    else if (mode == M_OLIVIA) p = mtag(p, 1);
    else if (mode == M_DEX) { p = ps(p, "DOM"); p = pu(p, (uint32_t)ifk_speed()); }
    *p = 0;
}
static char *hms(char *p, const struct icap_time *t) { p = p2(p, t->hour); p = p2(p, t->min); return p2(p, t->sec); }
static char *ymd(char *p, const struct icap_time *t) { p = pu(p, t->year); p = p2(p, t->mon); return p2(p, t->day); }
static char *khz(char *p, uint32_t f) { p = pu(p, f / 1000u); *p++ = '.'; uint32_t r = f % 1000u; *p++ = (char)('0' + r / 100u); return p2(p, r % 100u); }
static void qso_log(int manual)
{
    if (!dx[0]) { say("LOG: no QSO (touch the station's call in the text first)"); return; }
    if (q_logged) { if (manual) say("this QSO is already logged"); return; }
    struct icap_time t; struct icap_radio rs;
    if (icap_clock_now(&t)) { say("log: no clock, QSO not logged"); return; }
    uint32_t f = icap_radio_state(&rs) == 0 ? rs.freq_hz : 0; f += (uint32_t)((txf > 0 ? txf : rx_hz()) + 0.5f);   /* RF of our signal */
    char r[360], v[24], *p = r;
    p = as__adif(p, "CALL", dx); p = as__adif(p, "MODE", adif_mode()); adif_sub(v); p = as__adif(p, "SUBMODE", v);
    p = as__adif(p, "BAND", BANDN[as_band(f) & 15]);
    { char *q = pu(v, f / 1000000u); *q++ = '.'; uint32_t m = f % 1000000u; for (uint32_t d = 100000u; d; d /= 10u) *q++ = (char)('0' + m / d % 10u); *q = 0; }
    p = as__adif(p, "FREQ", v);
    p = as__adif(p, "RST_SENT", rst_s); p = as__adif(p, "RST_RCVD", rst_r);
    *ymd(v, &q_tm) = 0; p = as__adif(p, "QSO_DATE", v); *hms(v, &q_tm) = 0; p = as__adif(p, "TIME_ON", v);
    *ymd(v, &t) = 0; p = as__adif(p, "QSO_DATE_OFF", v); *hms(v, &t) = 0; p = as__adif(p, "TIME_OFF", v);
    p = as__adif(p, "STATION_CALLSIGN", A.me); p = as__adif(p, "MY_GRIDSQUARE", loc);
    p = ps(p, "<EOR>\r\n"); *p = 0;
    int fresh = 1, fd = icap_open(AS_LOG, ICAP_O_READ);
    if (fd >= 0) { char c; fresh = icap_read(fd, &c, 1) <= 0; icap_close(fd); }
    fd = icap_open(AS_LOG, ICAP_O_WRITE | AS_O_APPEND);
    int err = fd < 0 ? fd : 0;
    if (!err && fresh) { static const char hdr[] = "B-ICAT QSO log\r\n<ADIF_VER:5>3.1.4 <PROGRAMID:6>B-ICAT <EOH>\r\n";
        int w = icap_write(fd, hdr, sizeof hdr - 1); if (w != (int)sizeof hdr - 1) err = w < 0 ? w : -3; }
    if (!err) { int w = icap_write(fd, r, (uint32_t)(p - r)); if (w != (int)(p - r)) err = w < 0 ? w : -3; }
    if (fd >= 0) icap_close(fd);
    if (err) { say(err == ICAP_E_FULL ? "log: SD card full, QSO not logged" : "log: SD card error, QSO not logged"); return; }
    q_logged = 1; A.n.qso++;
    A.band = as_band(f); as_mark_call(&A, dx, AS_F_WT | AS_F_WB | AS_F_CD);   /* worked: cooldown from now        */
    if (SV[K_QLINE]) {
        char l[96], *q = ps(l, "QSO "); q = ps(q, dx); *q++ = ' '; q = mtag(q, 1); *q++ = ' '; q = ps(q, BANDN[as_band(f) & 15]);
        *q++ = ' '; q = khz(q, f); q = ps(q, " kHz"); if (rst_s[0]) { q = ps(q, " sent "); q = ps(q, rst_s); } if (rst_r[0]) { q = ps(q, " rcvd "); q = ps(q, rst_r); }
        *q++ = ' '; q = hms(q, &q_tm); *q++ = '-'; q = hms(q, &t); *q = 0; icap_decode_out(l);
    }
    char m[48], *q = ps(m, "QSO logged: "); q = ps(q, dx); q = ps(q, " (ICAPQSO.ADI)"); *q = 0; say(m);
}
/* the station of the QSO (a touch, or a script): {DX}, a new QSO record when it changes */
static void dx_set(const char *w)
{
    if (dx[0] && !q_logged && q_tx && !as__eq(w, dx)) { char m[48], *p = ps(m, "QSO with "); p = ps(p, dx); p = ps(p, " not logged"); *p = 0; icap_decode_out(m); }
    if (!as__eq(w, dx)) { as__cpy(dx, w, sizeof dx); rst_s[0] = rst_r[0] = 0; q_logged = 0; q_tx = 0; if (icap_clock_now(&q_tm)) q_tm.hour = q_tm.min = q_tm.sec = 0; }
    for (int l = 0; l < NLINE; l++) for (int k = 0; k < tn[l]; k++) if (tc[l][k] == 3) tc[l][k] = 0;   /* new DX marks    */
}
static int scr_cur(void) { return SV[K_SCR] >= 1 && SV[K_SCR] <= BS_NSCR ? SV[K_SCR] - 1 : 0; }
static void scr_act(int a);
/* a touch on the received text: the call sign there becomes {DX} and the QSO */
static void capture(int line, int col)
{
    if (line < 0 || line >= NLINE || col < 0 || col >= tn[line]) return;
    const char *s = tl[line]; int a = col, b = col;
    #define WC(c) ((up_(c) >= 'A' && up_(c) <= 'Z') || ((c) >= '0' && (c) <= '9') || (c) == '/')
    if (!WC(s[col])) return;
    while (a > 0 && WC(s[a - 1])) a--;
    while (b < tn[line] && WC(s[b])) b++;
    #undef WC
    { char o[14]; int k = 0; for (int i = a; i < b && k < 13; i++) o[k++] = s[i]; o[k] = 0; a += bb_lead_lc(o); }   /* 2.3: "ooK1ABC" */
    char w[12]; int n = 0; for (int i = a; i < b && n < 11; i++) w[n++] = (char)up_(s[i]); w[n] = 0;
    if (!iscall(w)) { say("not a call sign: touch the station's call"); return; }
    if (as__eq(w, A.me)) { say("that is your own call"); return; }
    uint32_t now = icap_ticks();
    if (as_cooling(&A, w) && !(as__eq(w, coolcall) && now - cool_t < 5000u)) {
        as__cpy(coolcall, w, sizeof coolcall); cool_t = now;
        char m[64], *p = ps(m, w); p = ps(p, SV[K_PERBAND] ? ": cooldown on this band" : ": cooldown"); p = ps(p, ", touch again to call"); *p = 0;
        refuse(m); return;
    }
    dx_set(w);
    cq_stop(0); coolcall[0] = 0;
    for (int k = a; k < b; k++) tc[line][k] = 3;
    char m[48], *p = ps(m, "{DX} = "); p = ps(p, dx); if (as_flags(&A, dx) & AS_F_WB) p = ps(p, " (worked before)"); *p = 0; say(m);
    if (SR.st) { scr_paused = 0; scr_act(bs_pick(&SR, &SF.sc[scr_cur()], dx)); }   /* 2.3: the script works this one   */
}

/* ------------------------------------------------------------------------------------------------ CQ repeat */
static const char *cq_text(void)
{
    int g, m; const struct bs_script *S = &SF.sc[scr_cur()];   /* 2.3: the running script's cq macro                  */
    if (SR.st && TM && !bs_resolve(TM, S->grp, S->s[BS_CQ].ref, grp, &g, &m)) return TM->m[g][m];
    if (TM && TM->ng) {
        if (SV[K_CQMAC] && SV[K_CQMAC] <= TM->n[grp]) return TM->m[grp][SV[K_CQMAC] - 1];
        for (int i = 0; i < TM->n[grp]; i++) { const char *m = TM->m[grp][i]; while (*m == ' ') m++; if (m[0] == 'C' && m[1] == 'Q') return TM->m[grp][i]; }
    }
    return "CQ CQ CQ DE {CALL} {CALL} {CALL} PSE K";
}
static int scr_start(void);
static void cq_press(void)
{
    if (CLASSIC) return;
    if (SR.st) { cq_stop(0); bs_halt(&SR); offer_g = -1; scr_paused = 0; say("script stopped"); return; }   /* 2.3    */
    if (cq_on) { cq_stop("CQ repeat stopped"); return; }
    if (tx_on) { say("CQ: not while transmitting"); return; }
    uint32_t now = icap_ticks();
    refusal[0] = 0; dx[0] = 0; q_logged = 0; msg[0] = 0; dirty_all = 1;
    if (SV[K_SCR] && scr_start() <= 0) return;          /* 2.3: a script (CQ, or listening for a CQ to answer)     */
    cq_on = 1; cq_k = 0; cq_next = now; run_t0 = now; sched_t0 = now; rest_until = 0;
}
static void cq_tick(void)
{
    if (!cq_on || tx_on || is_ed()) return;
    uint32_t now = icap_ticks();
    if (rest_until) { if ((int32_t)(now - rest_until) < 0) return; rest_until = 0; run_t0 = now; cq_next = now; icap_decode_out("CQ: rest over"); }
    if (SV[K_RUN] && now - run_t0 >= (uint32_t)SV[K_RUN] * 60000u) {
        rest_until = now + (uint32_t)SV[K_REST] * 60000u; A.n.rests++; icap_decode_out("CQ: rest (receive only)"); return; }
    if (SV[K_SCHED] && (now - sched_t0) % ((uint32_t)SV[K_SCHED] * 60000u) >= (uint32_t)SV[K_SLEN] * 60000u) return;
    if ((int32_t)(now - cq_next) < 0) return;
    if (SV[K_CQN] && cq_k >= SV[K_CQN]) { char m[48], *p = ps(m, "CQ: no answer after "); p = pu(p, (uint32_t)cq_k); p = ps(p, " calls"); *p = 0; cq_stop(m); icap_decode_out(m);
        if (SR.st == BR_CQ) { if (SF.sc[scr_cur()].s[BS_ANSWER].how != BS_OFF) SR.st = SR.home = BR_HUNT; else bs_halt(&SR); }   /* 2.3 */
        return; }
    if (SR.st == BR_CQ && SF.sc[scr_cur()].s[BS_CQ].how == BS_OFFER) {   /* 2.3: the CQ offered, the operator taps it */
        int g, m; if (offer_g < 0 && TM && !bs_resolve(TM, SF.sc[scr_cur()].grp, SF.sc[scr_cur()].s[BS_CQ].ref, grp, &g, &m)) { offer_g = g; offer_m = m; offer_step = BS_CQ; grp = g; dirty_all = 1; }
        return;
    }
    char t[96]; int n = xp(cq_text(), t, sizeof t, 1);
    cq_k++; cq_next = now + 600000u;                    /* the listen window starts when the CQ has gone out           */
    send_text(t, n, 1);
}
static void halt(void)
{
    if (tx_on) tx_stop(1);
    cq_stop(0); bs_halt(&SR); bcn = -1; offer_g = -1; scr_pend = 0; scr_paused = 0;
    say(CLASSIC ? "TX stopped" : "HALT: TX stopped, CQ repeat, script and beacon off");
}

/* ------------------------------------------------------------------------------------------------ 2.3 QSO scripts */
#define STEPN STEPN_S
static int scr_macro(int step, int *g, int *m) { const struct bs_script *S = &SF.sc[scr_cur()]; return !TM || bs_resolve(TM, S->grp, S->s[step].ref, grp, g, m); }
static const char *scr_refuse(const char *c) { return as_cooling(&A, c) ? (SV[K_PERBAND] ? "cooldown on this band" : "cooldown") : 0; }
static void scr_say(const char *a, const char *b, const char *c)
{
    char m[80], *p = ps(m, a); if (b) p = ps(p, b); if (c) p = ps(p, c); *p = 0; say(m); icap_decode_out(m);
}
static void scr_send(int step)                         /* the step's macro goes out now (the script's {DX})         */
{
    int g, m;
    if (scr_macro(step, &g, &m)) { scr_say("SCRIPT: no macro for ", STEPN[step], " (MEM > SCRIPTS)"); bs_halt(&SR); return; }
    if (step != BS_CQ && SR.dx[0]) dx_set(SR.dx);
    offer_g = -1; grp = g; cq_on = 0; scr_paused = 0;
    char t[96]; int n = xp(TM->m[g][m], t, sizeof t, 1);
    tx_step = (int8_t)step; send_text(t, n, 2);
}
static void scr_offer(int step)                        /* the step's macro highlighted: the operator taps it (or the strip) */
{
    int g, m;
    if (scr_macro(step, &g, &m)) { scr_say("SCRIPT: no macro for ", STEPN[step], " (MEM > SCRIPTS)"); bs_halt(&SR); return; }
    if (step != BS_CQ && SR.dx[0]) dx_set(SR.dx);
    offer_g = g; offer_m = m; offer_step = step; grp = g; cq_on = 0; scr_paused = 0; dirty_all = 1;
}
static void scr_tap(void)                              /* the offered macro: sent as that step                      */
{
    if (offer_g < 0 || tx_on) return;
    int step = offer_step, g = offer_g, m = offer_m; offer_g = -1;
    char t[96]; int n = xp(TM->m[g][m], t, sizeof t, 1);
    if (step == BS_CQ) { cq_k++; cq_next = icap_ticks() + 600000u; send_text(t, n, 1); return; }
    tx_step = (int8_t)step; send_text(t, n, 2);
}
static void scr_done(int gave_up)                      /* the QSO is complete or given up: log / cooldown, back home */
{
    uint32_t now = icap_ticks();
    if (gave_up) { if (SR.dx[0]) as_mark_call(&A, SR.dx, AS_F_CD); scr_say("SCRIPT: no answer from ", SR.dx, ", given up (cooldown)"); A.n.noans++; }
    else { if (dx[0] && as__eq(dx, SR.dx) && !q_logged) qso_log(0); scr_say("SCRIPT: QSO ", SR.dx, " complete"); }
    bs_end(&SR, now, !gave_up); offer_g = -1;
    if (SR.st == BR_CQ) { cq_on = 1; cq_k = 0; cq_next = now + (uint32_t)SV[K_CQGAP] * 1000u; rest_until = 0; }   /* CQ again */
    dirty_all = 1;
}
static void scr_act(int a)
{
    switch (a) {
    case BA_SEND: scr_send(SR.step); break;
    case BA_OFFER: scr_offer(SR.step); break;
    case BA_DONE: scr_done(0); break;
    case BA_GIVEUP: scr_done(1); break;
    case BA_IGNORE: say(SR.why); icap_decode_out(SR.why); break;
    }
}
/* CQ with a script (BBIT.CFG scr=N): every step's macro must exist; CQ repeat or listening for CQs */
static int scr_start(void)
{
    const struct bs_script *S = &SF.sc[scr_cur()]; int g, m;
    for (int k = 0; k < BS_NSTEP; k++) if (S->s[k].how != BS_OFF && scr_macro(k, &g, &m)) {
        char t[64], *p = ps(t, S->name); p = ps(p, ": no macro for "); p = ps(p, STEPN[k]); p = ps(p, " '"); p = ps(p, S->s[k].ref); *ps(p, "'") = 0; say(t); return -1; }
    if (bs_start(&SR, S)) { say("script: cq and answer are both off"); return -1; }
    char t[48], *p = ps(t, "SCRIPT "); p = ps(p, S->name); *ps(p, SR.st == BR_CQ ? ": CQ" : ": listening for a CQ") = 0; scr_say(t, 0, 0);
    return SR.st == BR_CQ;
}
static void scr_tick(void)
{
    if (CLASSIC || tx_on || is_ed()) return;
    uint32_t now = icap_ticks();
    if (scr_pend) { int a = scr_pend; scr_pend = 0; scr_act(a); return; }
    if (!SR.st) return;
    int slow = isol(mode) || ismf(mode);                /* Olivia / MFSK family print in blocks / late             */
    struct bs_cfg c = { (uint32_t)SV[K_SWAIT] * 1000u, slow ? 12000u : 6000u, (uint8_t)SV[K_STRIES] };
    scr_act(bs_tick(&SR, &SF.sc[scr_cur()], &c, now, A.me, scr_refuse));
    if (SR.st == BR_CQ && scr_paused && !SR.ov_n) {     /* our call was heard but it led to nothing: CQ goes on     */
        scr_paused = 0; cq_on = 1; if ((int32_t)(cq_next - now) < 0) cq_next = now + 3000u;
    }
}
/* beacons / ID: the slot's text every N minutes, up to max (0 = no limit); waits while CQ or a QSO runs */
static void bcn_tick(void)
{
    if (bcn < 0 || tx_on || cq_on || SR.st == BR_WAIT || SR.st == BR_OFFER || is_ed()) return;
    uint32_t now = icap_ticks();
    if ((int32_t)(now - bcn_next) < 0) return;
    const struct bs_beacon *B = &SF.bc[bcn];
    char t[96]; int n = xp(B->text, t, sizeof t, 1);
    bcn_k++; bcn_next = now + (uint32_t)B->every * 60000u; tx_step = -2;
    send_text(t, n, 2);
}

/* ------------------------------------------------------------------------------------------------ BAND */
static int bt_row(void) { return ispsk(mode) ? 0 : mode == M_RTTY ? 1 : mode == M_CW ? 2 : 3 + (mode - M_OLIVIA); }
#define bt_fmt bb_bt_fmt
static void bt_load(void)
{
    if (!BT) return;
    for (int r = 0; r < BT_ROWS; r++) for (int b = 0; b < BT_BANDS; b++) { BT->f[r][b] = BT_DEF[r][b]; BT->a[r][b] = BT_AUD[r]; }
    int fd = icap_open("BBITBAND.TXT", ICAP_O_READ);
    if (fd < 0) {                                      /* missing: write the starter (ignored if the card is full)   */
        fd = icap_open("BBITBAND.TXT", ICAP_O_WRITE); if (fd < 0) return;
        icap_write(fd, BT_HDR, sizeof BT_HDR - 1);
        for (int r = 0; r < BT_ROWS; r++) {
            char l[160]; int n = bb_bt_starter(l, r); icap_write(fd, l, (uint32_t)n);
        }
        icap_close(fd); return;
    }
    int n = icap_read(fd, tmbuf, 4095); icap_close(fd);
    if (n <= 0) return;
    tmbuf[n] = 0;
    for (char *l = tmbuf; *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        uint32_t f[BT_BANDS]; uint16_t a[BT_BANDS];
        int r0 = bb_bt_line(l, e, BT_NAME, BT_ROWS, f, a, 0);           /* which row, then its entries over the row's */
        if (r0 >= 0) { for (int b = 0; b < BT_BANDS; b++) { f[b] = BT->f[r0][b]; a[b] = BT->a[r0][b]; }
                       bb_bt_line(l, e, BT_NAME, BT_ROWS, f, a, BT_BANDS);
                       for (int b = 0; b < BT_BANDS; b++) { BT->f[r0][b] = f[b]; BT->a[r0][b] = a[b]; } }
        l = *e ? e + 1 : e;
    }
}
static void band_draw(void)
{
    gfx_fill(&S, 0, 107, W, 116, C_BG); gfx_frame(&S, 0, 107, W, 116, C_ACC);
    char t[72], *p = ps(t, "BAND for "); p = mtag(p, 1); p = ps(p, ": tunes the radio (USB-D). BBITBAND.TXT"); *p = 0;
    gfx_text(&S, 6, 108, t, GFX_FONT_S, C_ACC);
    int r = bt_row();
    for (int b = 0; b < 12; b++) {
        int x = 2 + (b % 6) * 79, y = 125 + (b / 6) * 49;
        if (b == 11) { button(x, y, 76, 46, "CANCEL", C_BTN, C_TXT); continue; }
        uint32_t f = BT ? BT->f[r][b] : 0;
        gfx_fill(&S, x, y, 76, 46, f ? C_BTN : C_BG); gfx_frame(&S, x, y, 76, 46, C_EDGE);
        gfx_text(&S, x + (76 - gfx_text_w(BANDN[b + 1], GFX_FONT_S)) / 2, y + 5, BANDN[b + 1], GFX_FONT_S, f ? C_TXT : C_GREY);
        p = bt_fmt(t, f, 0); *p = 0;
        if (f) gfx_text(&S, x + (76 - gfx_text_w(t, GFX_FONT_S)) / 2, y + 25, t, GFX_FONT_S, C_DIM);
    }
}
static void band_pick(int b)
{
    ui = UI_MAIN; dirty_all = 1;
    if (b < 0 || b > 10 || !BT) return;
    int r = bt_row(); uint32_t f = BT->f[r][b] * 100u; int a = BT->a[r][b];
    if (!f) { say("BAND: no frequency for this mode and band (BBITBAND.TXT)"); return; }
    if (tx_on) { say("BAND: not while transmitting"); return; }
    int e = bicat_tune(f, BICAT_TUNE_USBD);
    if (e == ICAP_E_PERM) { say("BAND: B-ICAT refused the tune right (needs API 31, BBIT2 2.2)"); return; }
    if (e < 0) { say(e == ICAP_E_NOSYS ? "BAND: this B-ICAT cannot tune (API 27+)" : "BAND: the radio did not take the frequency"); return; }
    if (a) tune((float)a);
    txhz = 0;
    char *p = ps(band_lbl, BANDN[b + 1]); *p++ = ' '; p = khz(p, f); *p = 0;
    char l[48]; p = ps(l, "BAND "); p = ps(p, band_lbl); p = ps(p, " kHz USB-D "); p = mtag(p, 1); *p = 0; icap_decode_out(l);
    say("BAND: tuning ..."); band_chk = icap_ticks() + 1200u;
}
static void band_check(void)                           /* after tuning: would B-ICAT let us transmit here?        */
{
    if (!band_chk || (int32_t)(icap_ticks() - band_chk) < 0) return;
    band_chk = 0;
    struct bicat_cap c; int g = bicat_probe(BICAT_F_TX_MODES, &c) == 0 ? (int)c.cur : -1;
    char m[80], *p = ps(m, band_lbl); p = ps(p, " USB-D: ");
    p = ps(p, g == 0 ? "ready to transmit" : g < 0 ? "TX state unknown" : as_why(g)); *p = 0;
    if (g > 0) refuse(m); else { refusal[0] = 0; say(m); }
}

/* ------------------------------------------------------------------------------------------------ memory editor */
static int ed_g, ed_m = -1, ed_dirty, ed_what, ed_n, ed_conf, ed_ro;   /* ed_ro: 1 too big, 2 comments inside groups */
static uint32_t ed_conf_t; static char ed_buf[TXM_LEN];
enum { EW_MAC = 1, EW_GRP, EW_NEWMAC, EW_NEWGRP, EW_SNAME, EW_SGRP, EW_SREF, EW_BNAME, EW_BTEXT, EW_BEVERY, EW_BMAX };
static int ed_ix, sp_list, sp_sel, scr_dirty;          /* 2.3 scripts page: the step being edited; beacons shown; slot */
static void scr_open(void); static void scr_draw(void); static void scr_touch(int x, int y); static void scr_edl_put(void);
/* what txm_load would lose: more than 8 groups / 12 macros, a line over 63 characters, a 4 KB file; comments inside */
static void ed_check(void) { ed_ro = bb_txm_check(tmbuf, 4096, TXM_GROUPS, TXM_PER, TXM_LEN); }
static void txm_reload(void)
{
    if (!TM) return;
    tmbuf[0] = 0;
    if (txm_load(TM, tmbuf, 4096) < 0) {               /* TXMEM.TXT missing or empty: the copy of the last save    */
        int fd = icap_open("TXMEM.NEW", ICAP_O_READ), n = 0;
        if (fd >= 0) { n = icap_read(fd, tmbuf, 4095); icap_close(fd); }
        if (n > 0) { fd = icap_open("TXMEM.TXT", ICAP_O_WRITE); if (fd >= 0) { icap_write(fd, tmbuf, (uint32_t)n); icap_close(fd); icap_decode_out("TXMEM.TXT restored from TXMEM.NEW"); } }
        tmbuf[0] = 0;
        if (txm_load(TM, tmbuf, 4096) < 0) TM->ng = 0;
    }
    ed_check();
    if (grp >= TM->ng) grp = 0;
}
/* the file in parts: 0 = the comment lines before the first group (as read), k = group k - 1 */
static int txm_part(int k, char *b, const char **out)
{
    if (!k) { int n = 0; for (int i = 0; tmbuf[i]; ) { int e = i; while (tmbuf[e] && tmbuf[e] != '\n') e++; if (tmbuf[i] != '#' && tmbuf[i] != '\r' && e > i) break; i = tmbuf[e] ? e + 1 : e; n = i; }
              *out = tmbuf; return n; }
    int g = k - 1; char *p = ps(b, "["); p = ps(p, TM->gname[g]); p = ps(p, "]\r\n");
    for (int i = 0; i < TM->n[g]; i++) { p = ps(p, TM->m[g][i]); p = ps(p, "\r\n"); }
    *out = b; return (int)(p - b);
}
static int txm_io(const char *name, int verify)
{
    int fd = icap_open(name, verify ? ICAP_O_READ : ICAP_O_WRITE); if (fd < 0) return fd;
    char b[TXM_PER * (TXM_LEN + 2) + 24], rb[128]; int err = 0;
    for (int k = 0; k <= TM->ng && !err; k++) {
        const char *s; int n = txm_part(k, b, &s);
        if (!verify) { if (n) { int w = icap_write(fd, s, (uint32_t)n); if (w != n) err = w < 0 ? w : -3; } }
        else for (int o = 0; o < n && !err; o += 128) { int c = n - o > 128 ? 128 : n - o; if (icap_read(fd, rb, (uint32_t)c) != c || !same(rb, s + o, c)) err = -100; }
    }
    if (verify && !err && icap_read(fd, rb, 1) > 0) err = -100;
    icap_close(fd);
    return err;
}
/* the safe save: TXMEM.NEW written and read back first, then TXMEM.TXT written and read back; 0, ICAP_E_FULL, -1 card
 * error before TXMEM.TXT was touched, -2 TXMEM.TXT not written (the memories are in TXMEM.NEW) */
static int txm_save(void)
{
    int e = txm_io("TXMEM.NEW", 0); if (!e) e = txm_io("TXMEM.NEW", 1);
    if (e) return e == ICAP_E_FULL ? e : -1;
    e = txm_io("TXMEM.TXT", 0); if (!e) e = txm_io("TXMEM.TXT", 1);
    return e ? -2 : 0;
}
static void ed_save(void)
{
    if (ed_ro == 1) { say("TXMEM.TXT is bigger than the editor holds: edit it on a PC"); return; }
    if (ed_ro == 2 && !(ed_conf == 100 && icap_ticks() - ed_conf_t < 5000u)) { ed_conf = 100; ed_conf_t = icap_ticks(); say("comments inside groups are not kept: SAVE again to save"); return; }
    int e = txm_save();
    if (e == ICAP_E_FULL || e == -1) { say(e == ICAP_E_FULL ? "SD card full: not saved (TXMEM.TXT unchanged)" : "SD card error: not saved (TXMEM.TXT unchanged)"); return; }
    if (e) { say("TXMEM.TXT not written: the memories are in TXMEM.NEW (restored at the next start)"); return; }
    ed_dirty = 0; ed_conf = 0; ed_ro = 0; say("saved: TXMEM.TXT (copy in TXMEM.NEW)"); icap_decode_out("TXMEM.TXT saved by the memory editor");
}
static void ed_open(void)
{
    if (!TM) { say("no app heap for the memory editor"); return; }
    if (tx_on) { say("MEM: not while transmitting"); return; }
    if (V.half) view_to(0);
    cq_stop(0); ui = UI_ED; ed_g = grp < TM->ng ? grp : 0; ed_m = -1; ed_conf = 0; msg[0] = 0;
    if (ed_ro == 1) say("TXMEM.TXT is bigger than the editor holds (8 groups x 12, 63 chr, 4 KB): read only");
    bs_halt(&SR); offer_g = -1; scr_paused = 0;        /* 2.3: the editor stops a running script (as the CQ repeat) */
    dirty_all = 1;
}
static void ed_draw(void)
{
    gfx_fill(&S, 0, 0, W, H, C_BG);
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    if (msg[0]) gfx_text(&S, 6, 2, msg, GFX_FONT_S, C_REDT);         /* a message has the title bar             */
    else gfx_text(&S, 6, 2, ed_dirty ? "MEMORY EDITOR  TXMEM.TXT  (not saved)" : "MEMORY EDITOR  TXMEM.TXT", GFX_FONT_S, C_ACC);
    for (int g = 0; g < TXM_GROUPS; g++) {
        int y = 22 + g * 22;
        if (g < TM->ng) button(0, y, 124, 21, TM->gname[g], g == ed_g ? C_SEL : C_BTN, C_TXT);
    }
    if (ed_g < TM->ng) for (int i = 0; i < TM->n[ed_g]; i++) {
        int y = 21 + i * 15; char t[46]; int n = 0; while (TM->m[ed_g][i][n] && n < 43) { t[n] = TM->m[ed_g][i][n]; n++; } t[n] = 0;
        if (i == ed_m) gfx_fill(&S, 128, y, 352, 15, C_SEL);
        gfx_text(&S, 130, y, t, GFX_FONT_S, C_TXT);
    }
    if (!TM->ng) gfx_text(&S, 130, 40, "no groups: + GROUP", GFX_FONT_S, C_DIM);
    static const char *const L1[6] = { "+ GROUP", "RENAME", "- GROUP", "+ MACRO", "EDIT", "- MACRO" };
    static const char *const L2[6] = { "UP", "DOWN", "SCRIPTS", "", "SAVE", "BACK" };
    for (int b = 0; b < 6; b++) { button(b * 80, 203, 79, 24, L1[b], C_BTN, C_TXT); button(b * 80, 228, 79, 24, L2[b], b == 4 && ed_dirty ? C_GRN : C_BTN, C_TXT); }
}
static const char *const EDL_L[7] = { "{CALL}", "{LOC}", "{DX}", "{RST}", "CLR", "CANCEL", "OK" };   /* 2.4: {RST} */
static void edl_draw(void)
{
    gfx_fill(&S, 0, 0, W, H, C_BG);
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    static const char *const EWT[] = { "SCRIPT NAME (15)", "SCRIPT GROUP: a TXMEM group (empty = the group shown)", "MACRO for ",
        "BEACON NAME (15)", "BEACON TEXT (63): {CALL} {LOC} work", "EVERY (minutes, 1-1440)", "MAX (transmissions, 0 = no limit)" };
    char t[72], *p = ps(t, ed_what >= EW_SNAME ? EWT[ed_what - EW_SNAME] : ed_what == EW_GRP || ed_what == EW_NEWGRP ? "GROUP NAME (15)" : "MACRO (63)  group ");
    if (ed_what == EW_MAC || ed_what == EW_NEWMAC) p = ps(p, TM->gname[ed_g]);
    if (ed_what == EW_SREF) { p = ps(p, STEPN[ed_ix]); p = ps(p, ": 3, Group:3 or a label"); }
    *p = 0; gfx_text(&S, 6, 2, t, GFX_FONT_S, C_ACC);
    gfx_fill(&S, 2, 24, 476, 20, C_BTN); gfx_frame(&S, 2, 24, 476, 20, C_EDGE);
    int o = ed_n > 56 ? ed_n - 56 : 0; char v[58]; int n = 0; for (int i = o; i < ed_n; i++) v[n++] = ed_buf[i]; v[n] = 0;
    gfx_text(&S, 6, 26, v, GFX_FONT_S, C_TXT); gfx_fill(&S, 6 + n * 8, 26, 2, 16, C_ACC);
    int mac = ed_what == EW_MAC || ed_what == EW_NEWMAC || ed_what == EW_BTEXT;
    for (int b = 0; b < 7; b++) button(b * 68, 52, b == 6 ? 72 : 67, 30, EDL_L[b], b == 6 ? C_GRN : C_BTN, b < 4 && !mac ? C_GREY : C_TXT);
    gfx_text(&S, 6, 84, "PC keyboard: type, Enter = OK, Esc = CANCEL", GFX_FONT_S, C_DIM);
    osk_draw(&S, 0, 102, 480, 150);
}
static void edl_open(int what, const char *init)
{
    ed_what = what; ed_n = 0; while (init && init[ed_n] && ed_n < TXM_LEN - 1) { ed_buf[ed_n] = init[ed_n]; ed_n++; }
    ui = UI_EDL; dirty_all = 1;
}
static void edl_close(int ok)
{
    ed_buf[ed_n] = 0;
    if (ed_what >= EW_SNAME) { if (ok) scr_edl_put(); ui = UI_SCR; dirty_all = 1; return; }   /* 2.3 scripts page  */
    int mac = ed_what == EW_MAC || ed_what == EW_NEWMAC;
    if (ok && mac && ed_n) { char *d = TM->m[ed_g][ed_m]; for (int i = 0; i <= ed_n; i++) d[i] = ed_buf[i]; ed_dirty = 1; }
    else if (ok && !mac && ed_n) { char *d = TM->gname[ed_g]; for (int i = 0; i <= ed_n && i < 16; i++) d[i] = ed_buf[i]; d[15] = 0; ed_dirty = 1; }
    else if (ed_what == EW_NEWMAC) { TM->n[ed_g]--; ed_m = -1; }          /* a new, empty or cancelled macro: gone  */
    else if (ed_what == EW_NEWGRP) { TM->ng--; ed_g = TM->ng ? TM->ng - 1 : 0; }
    ui = UI_ED; dirty_all = 1;
}
static void edl_key(int c)
{
    int mac = ed_what == EW_MAC || ed_what == EW_NEWMAC || ed_what == EW_BTEXT, num = ed_what == EW_BEVERY || ed_what == EW_BMAX;
    int max = mac ? TXM_LEN - 1 : num ? 4 : 15;
    if (c == 0x0d) { edl_close(1); return; }
    if (c == 0x1b) { edl_close(0); return; }
    if (c == 0x08) { if (ed_n) ed_n--; dirty_all = 1; return; }
    if (c < ' ' || c > '~' || (!mac && (c == '[' || c == ']')) || (num && (c < '0' || c > '9'))) return;
    if (ed_n < max) ed_buf[ed_n++] = (char)c;
    dirty_all = 1;
}
static void edl_insert(const char *s) { while (*s && ed_n < TXM_LEN - 1) ed_buf[ed_n++] = *s++; dirty_all = 1; }
static int ed_confirm(int id)                         /* a second touch within 4 s confirms                       */
{
    if (ed_conf == id && icap_ticks() - ed_conf_t < 4000u) { ed_conf = 0; return 1; }
    ed_conf = id; ed_conf_t = icap_ticks(); return 0;
}
static void ed_touch(int x, int y)
{
    msg[0] = 0; dirty_all = 1;
    if (ui == UI_SCR) { scr_touch(x, y); return; }
    if (ui == UI_EDL) {
        if (y >= 52 && y < 82) { int b = x / 68; int mac = ed_what == EW_MAC || ed_what == EW_NEWMAC || ed_what == EW_BTEXT;
            if (b > 6) b = 6;
            if (b < 4) { if (mac) edl_insert(EDL_L[b]); }
            else if (b == 4) ed_n = 0;
            else edl_close(b == 6);
            return; }
        int k = osk_hit(0, 102, 480, 150, x, y); if (k) edl_key(k);
        return;
    }
    int ro = ed_ro == 1;
    if (y >= 22 && y < 22 + TXM_GROUPS * 22 && x < 124) { int g = (y - 22) / 22; if (g < TM->ng) { ed_g = g; ed_m = -1; } return; }
    if (y >= 21 && y < 21 + TXM_PER * 15 && x >= 128) { int i = (y - 21) / 15; if (ed_g < TM->ng && i < TM->n[ed_g]) { if (i == ed_m && !ro) edl_open(EW_MAC, TM->m[ed_g][i]); else ed_m = i; } return; }
    if (y < 203) return;
    int b = x / 80 + (y >= 228 ? 6 : 0);
    if (ro && b != 11 && b != 8) { say("read only: TXMEM.TXT is bigger than the editor holds"); return; }
    switch (b) {
    case 0: if (TM->ng >= TXM_GROUPS) { say("8 groups at most"); break; } ed_g = TM->ng++; TM->n[ed_g] = 0; TM->gname[ed_g][0] = 0; ed_m = -1; edl_open(EW_NEWGRP, ""); break;
    case 1: if (ed_g < TM->ng) edl_open(EW_GRP, TM->gname[ed_g]); break;
    case 2: if (ed_g >= TM->ng) break;
            if (!ed_confirm(2)) { say("delete this group and its macros? touch - GROUP again"); break; }
            for (int g = ed_g; g < TM->ng - 1; g++) { for (int k = 0; k < 16; k++) TM->gname[g][k] = TM->gname[g + 1][k]; TM->n[g] = TM->n[g + 1];
                for (int i = 0; i < TXM_PER; i++) for (int k = 0; k < TXM_LEN; k++) TM->m[g][i][k] = TM->m[g + 1][i][k]; }
            TM->ng--; if (ed_g >= TM->ng && ed_g) ed_g--; ed_m = -1; ed_dirty = 1; break;
    case 3: if (ed_g >= TM->ng) { say("make a group first"); break; } if (TM->n[ed_g] >= TXM_PER) { say("12 macros per group at most"); break; }
            ed_m = TM->n[ed_g]++; TM->m[ed_g][ed_m][0] = 0; edl_open(EW_NEWMAC, ""); break;
    case 4: if (ed_m >= 0) edl_open(EW_MAC, TM->m[ed_g][ed_m]); else say("touch a macro first"); break;
    case 5: if (ed_m < 0) { say("touch a macro first"); break; }
            if (!ed_confirm(5)) { say("delete this macro? touch - MACRO again"); break; }
            for (int i = ed_m; i < TM->n[ed_g] - 1; i++) for (int k = 0; k < TXM_LEN; k++) TM->m[ed_g][i][k] = TM->m[ed_g][i + 1][k];
            TM->n[ed_g]--; ed_m = -1; ed_dirty = 1; break;
    case 6: case 7: { int j = ed_m + (b == 6 ? -1 : 1); if (ed_m < 0 || j < 0 || j >= TM->n[ed_g]) break;
            for (int k = 0; k < TXM_LEN; k++) { char c = TM->m[ed_g][ed_m][k]; TM->m[ed_g][ed_m][k] = TM->m[ed_g][j][k]; TM->m[ed_g][j][k] = c; }
            ed_m = j; ed_dirty = 1; break; }
    case 8: if (ed_dirty) { say("SAVE the macros first (or BACK to drop them)"); break; } scr_open(); break;
    case 10: ed_save(); break;
    case 11: if (ed_dirty && !ed_confirm(11)) { say("not saved: touch BACK again to drop the changes"); break; }
             if (ed_dirty) txm_reload();
             ed_dirty = 0; ui = UI_MAIN; if (grp >= TM->ng) grp = 0; redraw_all(); break;
    }
}

/* ------------------------------------------------------------------------------------------------ 2.3 SCRIPTS page */
static int scr_new;                                    /* the starter was written at this start                     */
/* BBITSCR.TXT: the standard header, then 8 scripts and 4 beacons; write, or read back and compare */
static int scr_io(const char *name, int verify)
{
    int fd = icap_open(name, verify ? ICAP_O_READ : ICAP_O_WRITE); if (fd < 0) return fd;
    char b[512], rb[128]; int err = 0;
    for (int k = 0; k <= BS_NSCR + BS_NBCN && !err; k++) {
        const char *s = b; int n;
        if (!k) { s = BS_HDR; n = (int)sizeof BS_HDR - 1; } else n = bs_section(&SF, k - 1, b);
        if (!verify) { int w = icap_write(fd, s, (uint32_t)n); if (w != n) err = w < 0 ? w : -3; }
        else for (int o = 0; o < n && !err; o += 128) { int c = n - o > 128 ? 128 : n - o; if (icap_read(fd, rb, (uint32_t)c) != c || !same(rb, s + o, c)) err = -100; }
    }
    if (verify && !err && icap_read(fd, rb, 1) > 0) err = -100;
    icap_close(fd);
    return err;
}
/* the text of BBITSCR.TXT (b: 4 KB) into SF; scr_ro: more than the editor holds; scr_com: comment lines of the user's
 * own (a save writes the standard header) */
static void scr_take(char *b, int n)
{
    if (n < 0) n = 0;
    b[n] = 0; scr_ro = bs_parse(&SF, b) || n >= 4095; scr_com = 0;
    for (char *l = b; *l; ) { char *e = l; while (*e && *e != '\n') e++;
        if (*l == '#') { char *r = e; while (r > l && (r[-1] == '\r' || r[-1] == ' ')) r--; char k = *r; *r = 0; if (!bs__has(BS_HDR, l)) scr_com = 1; *r = k; }
        l = *e ? e + 1 : e; }
}
static int scr_read(const char *name, char *b) { int fd = icap_open(name, ICAP_O_READ), n = 0; if (fd >= 0) { n = icap_read(fd, b, 4095); icap_close(fd); } return n; }
/* at the start: BBITSCR.TXT, or the copy of the last save (BBITSCR.NEW), or the starter (written once) */
static void scr_load(void)
{
    int n = scr_read("BBITSCR.TXT", tmbuf);
    if (n <= 0 && (n = scr_read("BBITSCR.NEW", tmbuf)) > 0) {
        int fd = icap_open("BBITSCR.TXT", ICAP_O_WRITE); if (fd >= 0) { icap_write(fd, tmbuf, (uint32_t)n); icap_close(fd); icap_decode_out("BBITSCR.TXT restored from BBITSCR.NEW"); }
    }
    if (n > 0) { scr_take(tmbuf, n); return; }
    bs_seed(&SF); scr_ro = scr_com = 0; scr_new = 1;   /* the starter (ignored if the card is full)                */
    if (scr_io("BBITSCR.TXT", 0) == 0) icap_decode_out("BBITSCR.TXT: starter scripts written");
}
/* the starter scripts use TXMEM.TXT's [Scripts] group: added once, with the safe save, when the file has room */
static int txm_save(void);
static void scr_group(void)
{
    if (!scr_new || !TM || ed_ro || TM->ng >= TXM_GROUPS) return;
    for (int g = 0; g < TM->ng; g++) if (bs__ieq(TM->gname[g], BS_GROUP)) return;
    int g = TM->ng++; ps(TM->gname[g], BS_GROUP)[0] = 0; TM->n[g] = 12;
    for (int i = 0; i < 12; i++) ps(TM->m[g][i], BS_MACROS[i])[0] = 0;
    if (txm_save() == 0) icap_decode_out("TXMEM.TXT: [Scripts] group added for the starter scripts (BBITSCR.TXT)");
    else { TM->ng--; icap_decode_out("TXMEM.TXT: [Scripts] group not added (SD card)"); }
}
static void scr_open(void) { scr_dirty = 0; ui = UI_SCR; dirty_all = 1; if (sp_sel >= (sp_list ? BS_NBCN : BS_NSCR)) sp_sel = 0; }
static void scr_save(void)
{
    if (scr_ro) { say("BBITSCR.TXT holds more than the editor (8 scripts, 4 beacons, 4 KB): edit it on a PC"); return; }
    if (scr_com && !(ed_conf == 101 && icap_ticks() - ed_conf_t < 5000u)) { ed_conf = 101; ed_conf_t = icap_ticks(); say("your own comment lines are not kept: SAVE again to save"); return; }
    int e = scr_io("BBITSCR.NEW", 0); if (!e) e = scr_io("BBITSCR.NEW", 1);
    if (e) { say(e == ICAP_E_FULL ? "SD card full: not saved (BBITSCR.TXT unchanged)" : "SD card error: not saved (BBITSCR.TXT unchanged)"); return; }
    e = scr_io("BBITSCR.TXT", 0); if (!e) e = scr_io("BBITSCR.TXT", 1);
    if (e) { say("BBITSCR.TXT not written: the scripts are in BBITSCR.NEW (restored at the next start)"); return; }
    scr_dirty = 0; scr_com = 0; ed_conf = 0; say("saved: BBITSCR.TXT (copy in BBITSCR.NEW)"); icap_decode_out("BBITSCR.TXT saved by the script editor");
}
static void scr_draw(void)
{
    static const gfx_px HC[3] = { C_GREY, C_ACC, C_GRNT };
    gfx_fill(&S, 0, 0, W, H, C_BG);
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    char t[96], *p;
    if (msg[0]) gfx_text(&S, 6, 2, msg, GFX_FONT_S, C_REDT);
    else { p = ps(t, sp_list ? "BEACONS" : "SCRIPTS"); p = ps(p, "  BBITSCR.TXT"); if (scr_ro) p = ps(p, "  read only"); else if (scr_dirty) p = ps(p, "  (not saved)");
           if (SV[K_SCR]) { p = ps(p, "  in use: "); p = ps(p, SF.sc[SV[K_SCR] - 1].name); } *p = 0; gfx_text(&S, 6, 2, t, GFX_FONT_S, C_ACC); }
    int n = sp_list ? BS_NBCN : BS_NSCR;
    for (int i = 0; i < n; i++) {
        p = t; if ((!sp_list && SV[K_SCR] == i + 1) || (sp_list && bcn == i)) *p++ = '*';
        p = ps(p, sp_list ? SF.bc[i].name : SF.sc[i].name); *p = 0;
        button(0, 22 + i * 22, 124, 21, t, i == sp_sel ? C_SEL : C_BTN, C_TXT);
    }
    if (!sp_list) {
        const struct bs_script *Sc = &SF.sc[sp_sel];
        p = ps(t, "group    "); p = ps(p, Sc->grp[0] ? Sc->grp : "(the group shown)"); *p = 0; gfx_text(&S, 130, 24, t, GFX_FONT_S, C_TXT);
        for (int k = 0; k < BS_NSTEP; k++) {
            int y = 24 + (k + 1) * 22, h = Sc->s[k].how % 3, g, m;
            gfx_text(&S, 130, y, STEPN[k], GFX_FONT_S, C_TXT);
            gfx_fill(&S, 208, y - 1, 44, 18, C_BTN); gfx_text(&S, 210, y, BS_HOW[h], GFX_FONT_S, HC[h]);
            p = ps(t, Sc->s[k].ref[0] ? Sc->s[k].ref : "-"); *p++ = ' '; *p = 0;
            int ok = TM && !bs_resolve(TM, Sc->grp, Sc->s[k].ref, grp, &g, &m);
            if (ok) { int c = 0; const char *q = TM->m[g][m]; while (*q && p < t + 27) { *p++ = *q++; c++; } *p = 0; }
            else if (h) *ps(p, "(no macro)") = 0;
            gfx_text(&S, 258, y, t, GFX_FONT_S, ok ? C_DIM : h ? C_REDT : C_GREY);
        }
        gfx_text(&S, 130, 24 + 8 * 22, Sc->anycall == 2 ? "anycall  2: + exchange without a call" : Sc->anycall ? "anycall  on: a lone call answers CQ" : "anycall  off", GFX_FONT_S, C_TXT);
    } else {
        const struct bs_beacon *B = &SF.bc[sp_sel];
        p = ps(t, "text   "); p = ps(p, B->text[0] ? B->text : "(empty)"); *p = 0; t[44] = 0; gfx_text(&S, 130, 24, t, GFX_FONT_S, C_TXT);
        p = ps(t, "every  "); p = pu(p, B->every); p = ps(p, " min"); *p = 0; gfx_text(&S, 130, 46, t, GFX_FONT_S, C_TXT);
        p = ps(t, "max    "); p = pu(p, B->max); p = ps(p, B->max ? " transmissions" : " (no limit)"); *p = 0; gfx_text(&S, 130, 68, t, GFX_FONT_S, C_TXT);
        if (bcn == sp_sel) { p = ps(t, "running: "); p = pu(p, (uint32_t)bcn_k); p = ps(p, " sent"); *p = 0; gfx_text(&S, 130, 90, t, GFX_FONT_S, C_GRNT); }
        gfx_text(&S, 130, 112, "RUN: from the main screen, while no CQ", GFX_FONT_S, C_DIM);
        gfx_text(&S, 130, 128, "or QSO runs. HALT stops it.", GFX_FONT_S, C_DIM);
    }
    const char *L[6] = { "RENAME", sp_list ? (bcn == sp_sel ? "STOP" : "RUN") : (SV[K_SCR] == sp_sel + 1 ? "UNUSE" : "USE"), sp_list ? "SCRIPTS" : "BEACONS", "MACROS", "SAVE", "BACK" };
    for (int b = 0; b < 6; b++) button(b * 80, 228, 79, 24, L[b], b == 4 && scr_dirty ? C_GRN : C_BTN, C_TXT);
}
static void scr_edl_put(void)
{
    struct bs_script *Sc = &SF.sc[sp_sel]; struct bs_beacon *B = &SF.bc[sp_sel]; int v = pi_(ed_buf);
    switch (ed_what) {
    case EW_SNAME: if (ed_n) as__cpy(Sc->name, ed_buf, 16); break;
    case EW_BNAME: if (ed_n) as__cpy(B->name, ed_buf, 16); break;
    case EW_SGRP: as__cpy(Sc->grp, ed_buf, 16); break;
    case EW_SREF: as__cpy(Sc->s[ed_ix].ref, ed_buf, BS_REFN); break;
    case EW_BTEXT: as__cpy(B->text, ed_buf, BS_TXTN); break;
    case EW_BEVERY: B->every = (uint16_t)(v < 1 ? 1 : v > 1440 ? 1440 : v); break;
    case EW_BMAX: B->max = (uint8_t)(v > 99 ? 99 : v); break;
    }
    scr_dirty = 1;
}
static void scr_leave(int to_main)
{
    if (scr_dirty && !ed_confirm(12)) { say("not saved: touch again to drop the changes"); return; }
    if (scr_dirty) { char b[4096]; int n = scr_read("BBITSCR.TXT", b); if (n > 0) scr_take(b, n); else bs_seed(&SF); }   /* drop: the file again */
    scr_dirty = 0;
    if (to_main) { ui = UI_MAIN; redraw_all(); } else { ui = UI_ED; dirty_all = 1; }
}
static void scr_touch(int x, int y)
{
    int n = sp_list ? BS_NBCN : BS_NSCR; char v[8];
    if (y >= 228) {
        switch (x / 80) {
        case 0: edl_open(sp_list ? EW_BNAME : EW_SNAME, sp_list ? SF.bc[sp_sel].name : SF.sc[sp_sel].name); break;
        case 1:
            if (scr_ro) { say("read only"); break; }
            if (!sp_list) { SV[K_SCR] = SV[K_SCR] == sp_sel + 1 ? 0 : sp_sel + 1; cfg_save(); bs_halt(&SR);
                            char m[64], *p = ps(m, SV[K_SCR] ? "in use: " : "no script: CQ is the plain CQ repeat"); if (SV[K_SCR]) { p = ps(p, SF.sc[sp_sel].name); p = ps(p, " (CQ starts it)"); } *p = 0; say(m); }
            else if (bcn == sp_sel) { bcn = -1; say("beacon stopped"); }
            else if (!SF.bc[sp_sel].text[0]) say("the beacon text is empty");
            else { bcn = sp_sel; bcn_k = 0; bcn_next = icap_ticks(); ui = UI_MAIN; redraw_all();
                   char m[64], *p = ps(m, "BCN "); p = ps(p, SF.bc[bcn].name); p = ps(p, ": every "); p = pu(p, SF.bc[bcn].every); p = ps(p, " min (HALT stops)"); *p = 0; say(m); }
            break;
        case 2: sp_list = !sp_list; sp_sel = 0; break;
        case 3: scr_leave(0); break;
        case 4: scr_save(); break;
        case 5: scr_leave(1); break;
        }
        return;
    }
    if (x < 124 && y >= 22) { int i = (y - 22) / 22; if (i < n) sp_sel = i; return; }
    if (x < 128 || y < 22 || y >= 220 || scr_ro) return;
    int r = (y - 22) / 22;
    if (sp_list) {
        struct bs_beacon *B = &SF.bc[sp_sel];
        if (r == 0) edl_open(EW_BTEXT, B->text);
        else if (r == 1) { *pu(v, B->every) = 0; edl_open(EW_BEVERY, v); }
        else if (r == 2) { *pu(v, B->max) = 0; edl_open(EW_BMAX, v); }
        return;
    }
    struct bs_script *Sc = &SF.sc[sp_sel];
    if (r == 0) edl_open(EW_SGRP, Sc->grp);
    else if (r <= BS_NSTEP) { int k = r - 1;
        if (x < 256) { Sc->s[k].how = (uint8_t)((Sc->s[k].how + 1) % 3); scr_dirty = 1; }
        else { ed_ix = k; edl_open(EW_SREF, Sc->s[k].ref); } }
    else { Sc->anycall = (uint8_t)((Sc->anycall + 1) % 3); scr_dirty = 1; }   /* off, on, on + call-less exchange */
}

/* ------------------------------------------------------------------------------------------------ SET (B-ICAT form) */
static const struct { const char *label; int8_t key; uint8_t kind, max; const char *opts; } FR[] = {
    { "STYLE", -1, BICAT_FK_HEAD, 0, 0 },
    { "Style", K_CLASSIC, BICAT_FK_OPT, 1, "B-BIT 2.2|Classic (2.1)" },
    { "BAND AND FREE", -1, BICAT_FK_HEAD, 0, 0 },
    { "BAND button", K_BANDB, BICAT_FK_OPT, 1, "Off|On" },
    { "FREE button", K_FREE, BICAT_FK_OPT, 1, "Off|Move RX+TX|TX offset only" },
    { "FREE guard (Hz)", K_GUARD, BICAT_FK_NUM, 3, 0 },
    { "Audio low (Hz)", K_HZLO, BICAT_FK_NUM, 4, 0 },
    { "Audio high (Hz)", K_HZHI, BICAT_FK_NUM, 4, 0 },
    { "CQ REPEAT", -1, BICAT_FK_HEAD, 0, 0 },
    { "CQ calls (0 = no limit)", K_CQN, BICAT_FK_NUM, 2, 0 },
    { "Listen between (s)", K_CQGAP, BICAT_FK_NUM, 3, 0 },
    { "CQ macro (0 = first CQ)", K_CQMAC, BICAT_FK_NUM, 2, 0 },
    { "CQ every (min, 0 off)", K_SCHED, BICAT_FK_NUM, 3, 0 },
    { "CQ window (min)", K_SLEN, BICAT_FK_NUM, 3, 0 },
    { "Run (min, 0 off)", K_RUN, BICAT_FK_NUM, 3, 0 },
    { "Rest (min, receive)", K_REST, BICAT_FK_NUM, 2, 0 },
    { "QSO AND LOG", -1, BICAT_FK_HEAD, 0, 0 },
    { "Cooldown after a QSO", K_COOL, BICAT_FK_OPT, 1, "Rest of day|10 min|30 min|60 min" },
    { "Cooldown / worked", K_PERBAND, BICAT_FK_OPT, 1, "Any band|Per band" },
    { "Log on 73 / SK", K_AUTOLOG, BICAT_FK_OPT, 1, "Off|On" },
    { "Worked-before marks", K_WKD, BICAT_FK_OPT, 1, "Off|On" },
    { "TX state strip", K_STRIP, BICAT_FK_OPT, 1, "Off|On" },
    { "Statistics", K_STATS, BICAT_FK_OPT, 1, "Off|On" },
    { "QSO line in daily log", K_QLINE, BICAT_FK_OPT, 1, "Off|On" },
    { "QSO SCRIPTS AND ID", -1, BICAT_FK_HEAD, 0, 0 },
    { "Script (0 off, 1-8)", K_SCR, BICAT_FK_NUM, 1, 0 },
    { "Script attempts", K_STRIES, BICAT_FK_NUM, 1, 0 },
    { "Script wait (s)", K_SWAIT, BICAT_FK_NUM, 3, 0 },
    { "End-of-TX ID", K_EID, BICAT_FK_OPT, 1, "Off|On" },
    { "ID every (min)", K_EIDMIN, BICAT_FK_NUM, 2, 0 },
    { "SIGNAL REPORT {RST}", -1, BICAT_FK_HEAD, 0, 0 },
    { "Report", K_RSTM, BICAT_FK_OPT, 1, "Measured|Fixed" },
    { "Fixed report", K_RSTF, BICAT_FK_NUM, 3, 0 },
    { "PSK / QPSK report", K_RSQ, BICAT_FK_OPT, 1, "RST|RSQ" } };
#define NFR (int)(sizeof FR / sizeof FR[0])
static char fv[NFR][6]; static struct bicat_field ff[NFR]; static struct bicat_form F;
static void set_open(void)
{
    if (tx_on) { say("SET: not while transmitting"); return; }
    if (V.half) view_to(0);
    cq_stop(0); bs_halt(&SR); offer_g = -1; scr_paused = 0;   /* 2.3: SET may change the script: it stops         */
    for (int i = 0; i < NFR; i++) {
        fv[i][0] = 0; if (FR[i].key >= 0) *pu(fv[i], (uint32_t)SV[FR[i].key]) = 0;
        ff[i].label = FR[i].label; ff[i].val = fv[i]; ff[i].max = FR[i].max; ff[i].kind = FR[i].kind; ff[i].rsv = 0; ff[i].opts = FR[i].opts;
    }
    for (unsigned i = 0; i < sizeof F; i++) ((char *)&F)[i] = 0;
    F.title = "B-BIT 2 SETTINGS (BBIT.CFG)"; F.fld = ff; F.n = (uint8_t)NFR; F.sel = 1;
    ui = UI_SET;
}
static void set_poll(void)
{
    int r = bicat_form_poll(&F);
    if (r == BICAT_FORM_SAVE) {
        for (int i = 0; i < NFR; i++) if (FR[i].key >= 0) { int k = FR[i].key, x = pi_(fv[i]); SV[k] = x < KEYS[k].lo ? KEYS[k].lo : x > KEYS[k].hi ? KEYS[k].hi : x; *pu(fv[i], (uint32_t)SV[k]) = 0; }
        if (SV[K_HZHI] < SV[K_HZLO] + 300) SV[K_HZHI] = SV[K_HZLO] + 300;
        cfg_apply(); int e = cfg_save();
        F.status = e == 0 ? "saved" : e == ICAP_E_FULL ? "SD card full: not saved" : "SD card: not saved"; if (e) F.dirty = 1; F.redraw = 1;
    }
    if (r == BICAT_FORM_EXIT) { ui = UI_MAIN; msg[0] = 0; redraw_all(); }
}

/* ------------------------------------------------------------------------------------------------ input */
static void set_mode(int m)
{
    if (tx_on) return;
    log_flush(); mode = (m + M_N) % M_N; txhz = 0; rp_clear(&RPT); rx_start(); dirty_all = 1;
}
static void type_char(int c)
{
    msg[0] = 0;
    if (c == 0x14) { tx_start(); return; }                                  /* Ctrl-T                              */
    if (c == 0x12) { tx_stop(0); return; }                                  /* Ctrl-R: back to RX once sent        */
    if (c == 0x1b) { if (tx_on || cq_on || SR.st || bcn >= 0) halt(); else txn = 0; dirty_all = 1; return; }
    if (c == 0x08) { if (txn > (tx_on ? txq : 0)) txn--; dirty_text = 1; return; }
    if (c == 0x0d) c = '\n';
    if ((c < ' ' || c > '~') && c != '\n') return;
    if (cq_on && !tx_on) cq_stop("CQ repeat stopped: you are typing");   /* the operator takes over            */
    if (txn < (int)sizeof txl - 1) txl[txn++] = (char)c;
    if (tx_on && !tx_fin) { if (tx_cq) { tx_cq = 0; cq_stop(0); } for (; txq < txn; txq++) tx_put(txl[txq]); }
    dirty_text = 1;
}
static void button_press(int b)
{
    msg[0] = 0;
    switch (b) {
    case 0: set_mode(mode + 1); break;
    case 1: if (tx_on) tx_stop(0); else tx_start(); break;
    case 2: for (int i = 0; i < NLINE; i++) tn[i] = 0; if (!tx_on) txn = 0; dirty_all = 1; break;
    case 3: if (TM && TM->ng) grp = (grp + 1) % TM->ng; dirty_all = 1; break;
    case 4:
        if (mode == M_CW) { if (!tx_on) wpm = wpm >= 40 ? 10 : wpm + 2; }
        else if (mode == M_RTTY) { rev = !rev; RX.r.rev = rev; }
        else if (isol(mode) || ismf(mode)) {          /* the submode / speed                                     */
            if (tx_on) break;
            if (mode == M_OLIVIA) olsub = (olsub + 1) % 5; else if (mode == M_CONTEST) ctsub = (ctsub + 1) % 5;
            else if (mode == M_DEX) dexsp = (dexsp + 1) % 6; else if (mode == M_THOR) thorsp = (thorsp + 1) % 6; else mfsk32 = !mfsk32;
            log_flush(); rp_clear(&RPT); rx_start();
        }
        else { afc = !afc; RX.p.afc = afc; if (!afc) psk_rx_set_hz(&RX.p, hz); }
        dirty_all = 1; break;
    case 5: if (tx_on) tx_stop(1); quit = 1; break;
    }
}
static void page2_press(int b)
{
    msg[0] = 0; dirty_all = 1;
    switch (b) {
    case 0: if (!SV[K_BANDB]) { say("BAND is off (SET: BAND button)"); break; } if (tx_on) { say("BAND: not while transmitting"); break; } ui = UI_BAND; break;
    case 1: free_press(); break;
    case 2: cq_press(); break;
    case 3: qso_log(1); break;
    case 4: ed_open(); break;
    case 5: set_open(); break;
    case 6: page = 0; break;
    }
}
static const char *const ABOUT_L[] = { "PSK, QPSK, RTTY, CW, Olivia, Contestia,", "DominoEX, THOR, MFSK16/32: RX and TX.",
    "BAND, FREE / split, CQ repeat, {DX} by", "touch, ADIF log, memory editor, QSO", "scripts, beacons, ID. Own code from the",
    "G3PLX, ITU, SP9VRC, ZL1BPU, IZ8BLY specs." };
static void handle(const struct bicat_input *e)
{
    if (ui == UI_ED || ui == UI_EDL || ui == UI_SCR) {
        if (e->type == BICAT_IN_CHAR) { if (ui == UI_EDL) edl_key(e->code); return; }
        if (e->type == BICAT_IN_KEY && !(e->flags & BICAT_INF_HOLD) && e->code == BICAT_KEYC_EXIT) { if (ui == UI_EDL) edl_close(0); else ed_touch(400, 240); return; }
        if (e->type == BICAT_IN_TOUCH_DOWN && (e->flags & BICAT_INF_GRAB)) ed_touch(e->x, e->y - SCR_Y);
        return;
    }
    if (e->type == BICAT_IN_CHAR) { if (V.half) view_to(0); type_char(e->code); return; }
    if (e->type == BICAT_IN_KEY) {
        if (e->flags & BICAT_INF_HOLD) return;
        int k = e->code;
        if (k == BICAT_KEYC_EXIT) { if (ui == UI_BAND) { ui = UI_MAIN; dirty_all = 1; } else if (tx_on || cq_on || SR.st || bcn >= 0) halt(); else quit = 1; }
        else if (k >= BICAT_KEYC_F1 && k < BICAT_KEYC_F1 + 6) macro(k - BICAT_KEYC_F1);
        else if (k == BICAT_KEYC_F1 + 6) button_press(3);
        else if (k == BICAT_KEYC_F1 + 7) ed_open();
        else if (k == BICAT_KEYC_F1 + 8) tx_start();
        else if (k == BICAT_KEYC_F1 + 9) tx_stop(0);
        else if (k == BICAT_KEYC_F1 + 10) set_open();
        else if (k == BICAT_KEYC_F1 + 11) button_press(2);
        return;
    }
    if (e->type == BICAT_IN_WHEEL) { if (!tx_on) tune(hz + (float)(int16_t)e->code * (ispsk(mode) ? 1.f : 5.f)); return; }
    if (e->type != BICAT_IN_TOUCH_DOWN) return;
    if (V.half) { if (e->flags & BICAT_INF_PANEL) view_to(0); return; }
    if (!(e->flags & BICAT_INF_GRAB)) return;
    int x = e->x, y = e->y - SCR_Y;
    if (ui == UI_BAND) {                               /* the band picker: a band, or anything else closes it    */
        if (y >= 125 && y < 222) { int b = (x - 2) / 79 + (y >= 174 ? 6 : 0); if (b > 11) b = 11; band_pick(b); }
        else { ui = UI_MAIN; dirty_all = 1; }
        return;
    }
    if (y < 20) {
        if (tx_on) return;
        if (x >= 396 && x < 440) { view_to(1); return; }                   /* HALF                                */
        about_show(&S, "B-BIT", VERSION, "bbit", ABOUT_L, 6);              /* title bar: ABOUT (every app)        */
        redraw_all(); return;
    }
    if (y >= Y_SCALE && y < Y_WF + WF_ROWS) { if (!tx_on) tune(snap((float)x * 3000.f / W)); return; }
    if (!CLASSIC && y >= Y_STRIP && y < Y_STRIP + 16) { if (x >= 420) halt(); else if (offer_g >= 0) scr_tap(); return; }
    if (!CLASSIC && y >= Y_TEXT2 && y < Y_TEXT2 + (NLINE - 1) * LINE_H) { capture(NLINE - nvis() + (y - Y_TEXT2) / LINE_H, (x - 4) / 8); return; }
    if (y >= Y_MAC && y < Y_MAC + MAC_H) { macro(x / 80); return; }
    if (y >= Y_BTN) {
        if (CLASSIC) { button_press(x / 80); return; }
        int b = x / 68; if (b > 6) b = 6;
        if (page) { page2_press(b); return; }
        if (b == 5) { page = 1; dirty_all = 1; return; }
        button_press(b == 6 ? 5 : b);
    }
}

static void audio_poll(void)
{
    static uint32_t last, last_t; int n, got = 0;
    int ed = is_ed();                                  /* B-ICAT's form or the editor owns the screen        */
    while ((n = icap_audio_read(ab, 256)) > 0 && got < 4096) {
        if (!ed) wf_feed(&WF, ab, n);
        if (snapbuf && !isol(mode) && !ismf(mode)) for (int i = 0; i < n; i++) { snapbuf[snappos] = ab[i]; snappos = (snappos + 1) % SNAPN; }
        if (!tx_on) rx_feed(ab, n);
        got += n;
    }
    uint32_t now = icap_ticks();
    if (msg[0] && now - msg_t > 8000u) { msg[0] = 0; dirty_text = 1; if (ui == UI_ED || ui == UI_SCR) dirty_all = 1; }
    if (ui == UI_SET) return;
    if (ui == UI_ED || ui == UI_EDL || ui == UI_SCR) { if (dirty_all) { if (ui == UI_ED) ed_draw(); else if (ui == UI_SCR) scr_draw(); else edl_draw(); view_present(&V); dirty_all = 0; } return; }
    int t = now - last_t >= 400u;
    if (t) { struct icap_radio rs; last_t = now; if (icap_radio_state(&rs) == 0) A.band = as_band(rs.freq_hz); title(); draw_strip(); WF.dirty = 1; }
    if (dirty_all) draw();
    else if ((WF.dirty || dirty_text) && now - last >= 120u) {
        WF.dirty = 0; last = now;
        if (!V.half && dirty_text && ui != UI_BAND) draw_text();
        view_present(&V);
    }
}

__attribute__((noinline)) static int bbit_main(void)
{
    if (!bicat_present() || view_open(&V, 0) != 0 || V.half) { view_close(&V); icap_set_line(0, "B-BIT: needs B-ICAT (API 12) and t2exec=1"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    txm_vf("@MYCALL", call, sizeof call); txm_vf("@MYLOC", loc, sizeof loc);
    if (!call[0]) ps(call, "N0CALL")[0] = 0;
    cfg_load();
    /* app heap: TX memories, the work area (snap buffer / wave-2 receiver), the wave-2 transmitter, then 2.2's FREE
     * history (3.8 KB), autoseq's station table (1 KB) and the band table (0.5 KB) */
    uint8_t *hp = (uint8_t *)icap_heap(); uint32_t hn = icap_heap_size(), tab = 0, ntab = 0;
    if (hp && hn >= sizeof(struct txmem) + 4096 + SNAPN * 2 + 16) {
        TM = (struct txmem *)hp; tmbuf = (char *)(hp + sizeof(struct txmem));
        uint32_t w = (sizeof(struct txmem) + 4096 + 7) & ~7u, wn = sizeof(union w2rx) > SNAPN * 2 ? sizeof(union w2rx) : SNAPN * 2;
        snapbuf = (int16_t *)(hp + w);
        if (w + wn + sizeof(union w2tx) + 8 <= hn) {
            R2 = (union w2rx *)(hp + w); uint32_t t2 = (w + wn + 7) & ~7u; T2 = (union w2tx *)(hp + t2);
            uint32_t e = (t2 + sizeof(union w2tx) + 7) & ~7u;
            RXp = (union w1rx *)(hp + e); e = (e + sizeof(union w1rx) + 7) & ~7u;
            if (e + HR * WF_NBIN + WF_NBIN * 2 + 1024 + sizeof(struct bandtab) <= hn) {
                HI = hp + e; e += HR * WF_NBIN + WF_NBIN * 2; tab = e; ntab = 1024; e += 1024; BT = (struct bandtab *)(hp + e);
            }
        }
        for (int i = 0; i < SNAPN; i++) snapbuf[i] = 0;
        bt_load();                                     /* (uses tmbuf before TXMEM does)                           */
        scr_load();                                    /* 2.3: BBITSCR.TXT (tmbuf too)                             */
        txm_reload();
        scr_group();
        for (int g = 0; g < TM->ng; g++) {                /* the [B-BIT] group first, if there is one             */
            const char *a = TM->gname[g], *b = "B-BIT"; int k = 0;
            while (a[k] && (a[k] == b[k] || a[k] - 32 == b[k])) k++;
            if (!a[k] && !b[k]) { grp = g; break; }
        }
    }
    if (!RXp) { view_close(&V); icap_set_line(0, "B-BIT: needs B-ICAT's 76 KB app heap (20 KB stack)"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    as_init(&A, "", call, loc, "", "", AS_FT, tab ? hp + tab : 0, ntab);   /* station table, worked-before scan */
    cfg_apply();
    rx_start();
    gfx_fill(&S, 0, 0, W, H, C_BG);
    wf_init(&WF, &S, 0, Y_WF, W, WF_ROWS);
    draw();
    struct bicat_input e;
    while (!quit && !icap_should_stop()) {
        if (ui == UI_SET) set_poll(); else while (bicat_input_get(&e)) handle(&e);
        if (tx_on) tx_pump();
        cq_tick(); band_check(); scr_tick(); bcn_tick();
        audio_poll();
        icap_sleep_ms(tx_on ? 5 : 20);
    }
    if (tx_on) tx_stop(1);
    log_flush();
    if (SV[K_STATS] && (A.n.tx || A.n.qso)) {
        char l[80], *p = ps(l, "B-BIT session: QSO "); p = pu(p, A.n.qso); p = ps(p, " CQ "); p = pu(p, st_cq); p = ps(p, " TX ");
        p = pu(p, A.n.tx); *p++ = ' '; p = pms(p, tx_ms); p = ps(p, " on air, rest "); p = pu(p, A.n.rests); *p = 0; icap_decode_out(l);
    }
    cfg_save();
    view_close(&V);
    return 0;
}
ARM_FN int app_main(const struct icap_svc *svc) { icap_use(svc); return bbit_main(); }
