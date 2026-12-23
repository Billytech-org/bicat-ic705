/* B-ICAT digital-mode services for ICAP decoder apps (FT8, Q65, JT4, PI4, WSPR from sq6emm's icap-sdk, unchanged).
 *
 * ICAP's runtime gives these apps loader virtual files (icap-sdk README: "@MYCALL" ... "@QLOG") and its own DECODE
 * screen inside Icom's GUI. B-ICAT provides the same files here and a decode list in its overlay instead:
 *   read:  @MYCALL @MYLOC (BICAT.CFG mycall= locator=), @CLOCK (radio RTC; L=1), @FREQ (Icom's operating frequency
 *          0x203e20fc, found 2026-11-26 by RAM diff + main dial), @TX, @MODECFG, @QSO, @QTX0/@QTX1/@QTXC (grants),
 *          "@QLOG <record>" (appends to ICAPQSO.ADI)
 *   write: @SPOT (one decode per line; appended to SPOTS.TXT with UTC and dial; no network yet)
 * Rules kept from ICAP: a QSO transmission needs a grant, a grant needs a tap on a decode line made since the last
 * grant; a beacon only while the owner armed it; STOP aborts and latches owner=1 until the next tap or arm.
 * tx_begin of a decoder app is refused (ICAP_E_PERM) without a grant or an armed beacon. Owner TX arm (BICAT.CFG
 * tx=1) is still required on top. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                       /* Icom addresses of this firmware variant */
#include "bicat.h"
#include "sd.h"
#include "gfx.h"

#define FREQ_HZ (*(volatile const uint32_t *)0x203e20fcu)
int  bicat_clock(struct icap_time *t);
int  bicat_clock_utc(struct icap_time *t);
uint32_t bicat_ms(void);
int  rt_tx_gate(void);
void rt_tx_stop(void);
extern volatile uint32_t bicat_tx_active;

static struct {
    uint8_t  on;               /* a decoder app runs (header mode, not FRNK)                         */
    char     mode[6];
    uint16_t period;           /* s                                                                   */
    char     call[12], loc[8];
    uint8_t  cq, bcn, owner, cq_par;  /* cq_par: 2 = not chosen yet                                   */   /* armed by the owner on the overlay; owner = abort latched            */
    uint16_t taps, grant_taps; /* taps on decode lines; taps at the last grant                         */
    char     tap[64];
    uint8_t  grant;            /* 1 = one transmission allowed until grant_until                      */
    uint32_t grant_until, ntx;
    uint8_t  tap_pend; int16_t tap_x, tap_y;
    uint32_t sel;              /* highlighted line: its number since app start + 1 (0 = none)        */
    uint32_t sec_ms; uint8_t last_sec;
} D;

static uint8_t view, full, want_full, srcb;              /* HF views (below); srcb: full screen shows Icom's sweep (B) */
/* Decoder lines: NL x 64 B in the Tier-0 carve after the overlay buffer (0x20810000 + 480 x 120 x 2 = 0x2082c200),
 * before the speaker ring (0x2082c400). Was 16 lines at 0x20830a40 until 2026-12-07: that is Icom's exception-mode
 * stack area (SYS/IRQ/FIQ/ABT/UND, 0x20830a40-0x20830e40): lazy-VFP traps push onto the UND stack in lines 14-15
 * (docs/incident/HARDENING.md section 7, docs/MEMORY_MOVES.md). 8 lines: the widest view shows 6 (LAY below); a tag
 * tap finds its station among the last 8 decodes. tools/check_ram_rule.py FIXED has this buffer. */
#define NL 8
#define LINES_BASE 0x2082c200u
#define lines ((char (*)[64])LINES_BASE)
_Static_assert(NL * 64 <= 0x2082c400u - LINES_BASE, "decoder lines must end before the speaker ring (bicat_ctl.h carve map)");
_Static_assert(LINES_BASE >= 0x20810000u + 480u * 120u * 2u, "decoder lines must start after the overlay buffer (overlay.c, builtin.c: 115,200 B)");
static uint32_t nlines;

/* ---- vfiles: fd 4..7 ---- */
struct vf { uint8_t used, wr; uint16_t len, pos; char name[8]; char buf[160]; };
static struct vf V[4];
static char txtext[14];                                        /* JT4 free text (TEXT button, below)        */
static int is_jt4(void);

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static char *pi(char *p, int32_t v) { if (v < 0) { *p++ = '-'; v = -v; } return pu(p, (uint32_t)v); }
static int eqn(const char *a, const char *b) { while (*b) if (*a++ != *b++) return 0; return 1; }
static int eqx(const char *a, const char *b) { while (*b) if (*a++ != *b++) return 0; return *a == 0; }
static void cpy(char *d, const char *s, int n) { int i = 0; for (; s && s[i] && s[i] != '\r' && s[i] != '\n' && s[i] != ' ' && i < n - 1; i++) d[i] = s[i]; d[i] = 0; }

void bicat_digi_cfg(const char *key, const char *val)
{
    if (key[0] == 'm') cpy(D.call, val, sizeof D.call);
    else cpy(D.loc, val, sizeof D.loc);
}

void bicat_digi_app_loaded(const uint8_t *ext, int has_ext)
{
    D.on = 0; D.cq = D.bcn = D.owner = D.grant = D.tap_pend = 0; D.cq_par = 2; D.taps = D.grant_taps = 0; D.tap[0] = 0; D.sel = 0; nlines = 0;
    D.mode[0] = 0;                                         /* @SPOT of a non-decoder app (CWDX): no stale mode   */
    if (!has_ext || !ext[0]) return;
    for (int i = 0; i < 5; i++) D.mode[i] = (char)ext[i];
    D.mode[5] = 0;
    if (eqn(D.mode, "FRNK")) return;                       /* FRANKEN draws its own screen                     */
    full = 0; view = 0; want_full = 2;                       /* 2 = decide on the first tick (hf_mode)       */
    D.period = eqn(D.mode, "FT8") ? 15 : eqn(D.mode, "FT4") ? 8 : eqn(D.mode, "WSPR") ? 120 : 60;
    D.on = 1;
}
void bicat_digi_app_ended(void) { if (full) rt_screen_close(); full = 0; want_full = 0; D.on = 0; for (int i = 0; i < 4; i++) V[i].used = 0; }
int  bicat_digi_on(void) { return D.on; }

/* seconds of the day + ms within the second (RTC second edges timed with the audio clock by the task) */
static int now_ms_of_day(uint32_t *t)
{
    struct icap_time tm;
    if (bicat_clock(&tm)) return -1;
    uint32_t frac = bicat_ms() - D.sec_ms; if (frac > 999) frac = 999;
    *t = ((uint32_t)tm.hour * 3600u + tm.min * 60u + tm.sec) * 1000u + frac;
    return 0;
}
/* ms until the next period start of parity par (0 even, 1 odd, 2 any) */
static int32_t ms_to_period(int par, int *kpar)
{
    uint32_t t; if (now_ms_of_day(&t)) return -1;
    uint32_t P = D.period * 1000u, k = t / P + 1;
    if (par < 2 && (k & 1u) != (uint32_t)par) k++;
    if (kpar) *kpar = (int)(k & 1u);
    return (int32_t)(k * P - t);
}

static int gate_icap(void)          /* B-ICAT gate -> ICAP TXE_* numbers the apps print (beacon.h) */
{
    int g = rt_tx_gate();
    return g == 0 ? 0 : g == 3 || g == 4 ? 7 : g == 2 ? 3 : g == 5 || g == 6 ? 8 : 3;
}

int bicat_digi_tx_allowed(void)     /* s_tx_begin: 1 = may start (consumes a grant)                      */
{
    if (!D.on) return 1;
    if (D.owner) return 0;
    if (D.bcn) { D.ntx++; return 1; }
    if (D.grant && (int32_t)(bicat_ms() - D.grant_until) < 0) { D.grant = 0; D.ntx++; return 1; }
    return 0;
}

int bicat_digi_grant_pending(void) { return D.on && D.grant; }

/* ICAP keying for decoder apps: tx_begin (beacon) returns the ms to the period start and the radio keys there; after
 * a QSO grant the app only writes. tx_write blocks until every sample is queued, keying at the due time first. */
static uint8_t pend; static uint32_t pend_at;
int  rt_tx_begin(void);
int  rt_tx_write(const int16_t *b, int n);
uint32_t bicat_os_delay(uint32_t ms);
int bicat_digi_tx_begin(void)                                     /* <0 error, else ms until the radio keys     */
{
    if (!bicat_digi_tx_allowed()) return ICAP_E_PERM;
    if (gate_icap()) return ICAP_E_BUSY;
    int32_t r = ms_to_period(2, 0);
    if (r < 0) return ICAP_E_BUSY;
    pend = 1; pend_at = bicat_ms() + (uint32_t)r;
    return (int)r;
}
int bicat_digi_tx_write(const int16_t *b, int n)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!bicat_tx_active) {
        if (!pend && D.grant) {                                   /* QSO grant: the period it was granted for   */
            if (!bicat_digi_tx_allowed()) return ICAP_E_PERM;
            pend = 1; pend_at = D.grant_until - D.period * 1000u;
        }
        if (!pend) return ICAP_E_PERM;
        while ((int32_t)(bicat_ms() - pend_at) < 0) { if (c->app_stop || D.owner) { pend = 0; return ICAP_E_PERM; } bicat_os_delay(5); }
        pend = 0;
        if ((int32_t)(bicat_ms() - pend_at) > 300) return ICAP_E_BUSY;   /* first sample too late (ICAP rule)  */
        int r = rt_tx_begin();
        if (r < 0) return r;
    }
    int k = 0;
    while (k < n) {
        int w = rt_tx_write(b + k, n - k);
        if (w < 0) return k ? k : w;
        k += w;
        if (k < n) { if (!bicat_tx_active || c->app_stop || D.owner) break; bicat_os_delay(5); }
    }
    return k;
}
void bicat_digi_tx_end(void) { pend = 0; }

static void fill_read(struct vf *f, const char *name)
{
    char *p = f->buf;
    struct bicat_ctl *c = &bicat_ctl;
    if (eqn(name, "@MYCALL")) p = ps(p, D.call);
    else if (eqn(name, "@MYLOC")) p = ps(p, D.loc);
    else if (eqn(name, "@TXTEXT")) { if (is_jt4()) p = ps(p, txtext); }   /* JT4 free text (empty: CALL LOC4)     */
    else if (eqn(name, "@CLOCK")) {
        uint32_t t = 0; int ok = now_ms_of_day(&t) == 0;
        int32_t n = ok ? ms_to_period(2, 0) : 0;
        p = ps(p, "K=0 S="); p = pu(p, t / 1000u); p = ps(p, " L="); p = pu(p, ok ? 1u : 0u);
        p = ps(p, " P="); p = pu(p, D.period); p = ps(p, " O=0 N="); p = pi(p, n);
    } else if (eqn(name, "@FREQ")) {
        uint32_t f0 = FREQ_HZ; if (f0 < 30000u || f0 > 470000000u) f0 = 0;
        p = ps(p, "f="); p = pu(p, f0); p = ps(p, " usb=1 rx=main trv=0");
    } else if (eqn(name, "@TX")) {
        p = ps(p, "st="); p = pu(p, bicat_tx_active ? 1u : 0u); p = ps(p, " err="); p = pu(p, c->tx_gate);
        p = ps(p, " n="); p = pu(p, D.ntx); p = ps(p, " beacon="); p = pu(p, D.bcn); p = ps(p, " owner="); p = pu(p, D.owner);
        p = ps(p, " clk=1 gate="); p = pu(p, (uint32_t)gate_icap());
    } else if (eqn(name, "@MODECFG")) {
        p = ps(p, "mode="); p = ps(p, D.mode); p = ps(p, " pskr=0 gen=1");
    } else if (eqn(name, "@QSO")) {
        p = ps(p, "n="); p = pu(p, D.taps); p = ps(p, " cq="); p = pu(p, D.cq);
        p = ps(p, " q="); p = pu(p, (D.grant || bicat_tx_active) ? 1u : 0u); p = ps(p, " t="); p = ps(p, D.tap);
    } else if (eqn(name, "@QTX")) {                               /* @QTX0 / @QTX1 / @QTXC                     */
        char k = name[4]; int32_t r;
        int kp = 0;
        if (!c->tx_armed || D.bcn || D.owner || (k == 'C' ? !D.cq : D.taps == D.grant_taps)) r = ICAP_E_PERM;
        else if (gate_icap()) r = ICAP_E_BUSY;
        else {                                                    /* CQ: the first grant picks the parity        */
            r = ms_to_period(k == '0' ? 0 : k == '1' ? 1 : D.cq_par, &kp);
            if (r < 0) r = ICAP_E_BUSY;
            else {
                D.grant = 1; D.grant_until = bicat_ms() + (uint32_t)r + D.period * 1000u;
                if (k == 'C') D.cq_par = (uint8_t)kp; else D.grant_taps = D.taps;
            }
        }
        p = ps(p, "r="); p = pi(p, r);
    } else if (eqn(name, "@QLOG ")) {
        const char *rec = name + 6; int32_t r = 0;
        if (D.grant) r = ICAP_E_BUSY;
        else {
            uint32_t fh, size = 0;
            if (bicat_logs_append("ICAPQSO.ADI", &fh, &size)) r = ICAP_E_IO;
            else {
                static const char hdr[] = "B-ICAT QSO log\r\n<ADIF_VER:5>3.1.4 <PROGRAMID:6>B-ICAT <EOH>\r\n";
                int n = 0; while (rec[n] && n < 240) n++;
                if ((size == 0 && sd_write(fh, hdr, sizeof hdr - 1) < 0) || sd_write(fh, rec, (uint32_t)n) != n ||
                    sd_write(fh, "\r\n", 2) != 2) r = ICAP_E_IO;
                sd_close(fh);
            }
        }
        p = ps(p, "r="); p = pi(p, r);
    }
    *p = 0;
    f->len = (uint16_t)(p - f->buf); f->pos = 0;
}

int bicat_digi_vopen(const char *name, int mode)            /* fd, or <0                                       */
{
    static const char *const known[] = { "@MYCALL", "@MYLOC", "@CLOCK", "@FREQ", "@TX", "@MODECFG", "@QSO", "@QTX0",
                                         "@QTX1", "@QTXC", "@SPOT", "@TXTEXT" };
    int ok = eqn(name, "@QLOG ") && name[6];                       /* "@QLOG <record>"                           */
    for (unsigned i = 0; i < sizeof known / sizeof known[0]; i++) if (eqx(name, known[i])) ok = 1;
    if (!ok) return ICAP_E_NAME;
    int w = (mode & 0x0f) == ICAP_O_WRITE;
    if (w != eqn(name, "@SPOT")) return ICAP_E_ARG;
    for (int i = 0; i < 4; i++) if (!V[i].used) {
        struct vf *f = &V[i];
        f->used = 1; f->wr = (uint8_t)w; f->len = f->pos = 0;
        cpy(f->name, name, sizeof f->name);
        if (!w) fill_read(f, name);
        return 4 + i;
    }
    return ICAP_E_NOFD;
}
int bicat_digi_vread(int fd, void *b, uint32_t n)
{
    struct vf *f = &V[fd - 4];
    uint32_t k = (uint32_t)(f->len - f->pos); if (k > n) k = n;
    for (uint32_t i = 0; i < k; i++) ((char *)b)[i] = f->buf[f->pos + i];
    f->pos = (uint16_t)(f->pos + k);
    return (int)k;
}
int bicat_digi_vwrite(int fd, const void *b, uint32_t n)
{
    struct vf *f = &V[fd - 4];
    for (uint32_t i = 0; i < n && f->len < sizeof f->buf - 1; i++) f->buf[f->len++] = ((const char *)b)[i];
    return (int)n;
}
int bicat_digi_vclose(int fd)
{
    struct vf *f = &V[fd - 4];
    if (f->wr && f->len && bicat_ctl.log_spots) {                  /* @SPOT: one line -> SPOTS.TXT (spots=1)     */
        uint32_t fh, size; char pre[48], *p = pre; struct icap_time tm;
        if (!bicat_clock_utc(&tm)) {                               /* spots in UTC                                */
            p = pu(p, tm.year); *p++ = '-'; *p++ = (char)('0' + tm.mon / 10); *p++ = (char)('0' + tm.mon % 10); *p++ = '-';
            *p++ = (char)('0' + tm.day / 10); *p++ = (char)('0' + tm.day % 10); *p++ = ' ';
            *p++ = (char)('0' + tm.hour / 10); *p++ = (char)('0' + tm.hour % 10); *p++ = (char)('0' + tm.min / 10);
            *p++ = (char)('0' + tm.min % 10); *p++ = (char)('0' + tm.sec / 10); *p++ = (char)('0' + tm.sec % 10);
        }
        p = ps(p, " "); p = ps(p, D.mode); p = ps(p, " "); p = pu(p, FREQ_HZ); p = ps(p, " ");
        while (f->len && (f->buf[f->len - 1] == '\n' || f->buf[f->len - 1] == '\r')) f->len--;
        if (!bicat_logs_append("SPOTS.TXT", &fh, &size)) {
            sd_write(fh, pre, (uint32_t)(p - pre)); sd_write(fh, f->buf, f->len); sd_write(fh, "\r\n", 2); sd_close(fh);
        }
    }
    f->used = 0;
    return 0;
}

static void tag_line(const char *l);
void bicat_digi_decode_line(const char *s)
{
    tag_line(s);
    char *d = lines[nlines % NL]; int i = 0;
    for (; s[i] && i < 63; i++) d[i] = s[i];
    d[i] = 0; nlines++;
}

/* touch on the overlay (Icom's panel task: store only) */
void bicat_digi_touch(int x, int y) { if (D.on && !D.tap_pend) { D.tap_x = (int16_t)x; D.tap_y = (int16_t)y; D.tap_pend = 1; } }

#define ROWS 6
#define BTN_W 56
#define NBTN 5
static const char *const btn[NBTN] = { "BAND", "VIEW", "CQ", "BCN", "STOP" };
/* BAND (owner, 2026-11-29): short press = the next band of this mode, long press = the list; tunes through Icom's own
 * CI-V 05 set-frequency routine (freq.c). Dial frequencies in kHz x 10. */
static const uint32_t FT8_B[] = { 18400, 35730, 70740, 101360, 140740, 181000, 210740, 249150, 280740, 503130, 1441740 };
static const uint32_t WSPR_B[] = { 18366, 35686, 70386, 101387, 140956, 181046, 210946, 249246, 281246, 502930, 1444890 };
static const char *const BNAME[] = { "160m", "80m", "40m", "30m", "20m", "17m", "15m", "12m", "10m", "6m", "2m" };
#define NBAND 11
static uint8_t band_list, band_press; static uint32_t band_t0;
static const uint32_t *bands(void) { return D.mode[0] == 'F' ? FT8_B : D.mode[0] == 'W' ? WSPR_B : 0; }
/* JT4 free text (owner, 2026-11-29): TEXT (in BAND's place) opens a keyboard over the decode area; the text, 13
 * characters of JT4's set (0-9 A-Z space + - . / ?), goes to the app through "@TXTEXT" and BCN sends it
 * (tools/digi_patch: the JT4 beacon uses it instead of CALL LOC4). CLR empties it: the beacon is CALL LOC4 again. */
static uint8_t kbd_on;
static int is_jt4(void) { return D.mode[0] == 'J'; }
static const char KROW[4][11] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL/", "ZXCVBNM+-." };
static void kbd_key(int x, int y)                              /* y from the panel top                               */
{
    int r = (y - 20) / 20, n = 0; while (txtext[n]) n++;
    if (y < 20 || r > 4) return;
    if (r < 4) { if (n < 13) { txtext[n] = KROW[r][x / 48 > 9 ? 9 : x / 48]; txtext[n + 1] = 0; } return; }
    if (x < 48) { if (n < 13) { txtext[n] = '?'; txtext[n + 1] = 0; } }
    else if (x < 192) { if (n && n < 13 && txtext[n - 1] != ' ') { txtext[n] = ' '; txtext[n + 1] = 0; } }
    else if (x < 288) { if (n) txtext[n - 1] = 0; }
    else if (x < 384) txtext[0] = 0;
    else { kbd_on = 0; while (n && txtext[n - 1] == ' ') txtext[--n] = 0; }
}
int bicat_set_freq(uint32_t hz);
int bicat_touch_is_down(void);
static void band_next(void)
{
    const uint32_t *b = bands(); if (!b) return;
    uint32_t cur = FREQ_HZ, i = 0;
    while (i < NBAND && b[i] * 100u <= cur + 1000u) i++;
    bicat_set_freq(b[i < NBAND ? i : 0] * 100u);
}
static void wf_step(struct gfx_surf *s);
static void draw_tags(struct gfx_surf *s);

/* ---- views (docs/SCOPE_AND_OVERLAY.md section 7):
 *   0 LIST  half screen, 6 decode lines
 *   1 D     half screen, call tags + waterfall strip (0-3 kHz) + 4 lines
 *   2 C     half screen below Icom's scope (automatic while M.SCOPE is on): tags on the scope's scale + 5 lines
 *   3 A     full screen 480 x 252 (BICAT.CFG hfview=A: decoder apps then start with a 120 KB heap and an 8 KB
 *           receive ring so the 248 KB region is free for the screen): tags, 120-row waterfall, 5 lines, EXIT
 * The panel's VIEW cycles LIST -> D (-> A when available); A's HALF returns to D; EXIT (button or key) ends the app. */
struct lay { int16_t tag_y, wf_y, wf_h, list_y, list_rows, rowdiv; };
static const struct lay LAY[4] = { { -1, 0, 0, 20, 6, 0 }, { 18, 34, 20, 56, 4, 8 }, { 18, 0, 0, 36, 5, 0 }, { 18, 34, 116, 152, 5, 2 } };   /* A: ends 232, bar 234..252 */
_Static_assert(NL >= 6, "the decode ring must hold the most list rows a view shows (LIST: 6)");
#define DISP ((volatile const uint8_t *)0x203e84bfu)          /* Icom's display / scope state (SCOPE_AND_OVERLAY.md) */
static int ev(void) { return full ? 3 : DISP[0x14] ? 2 : view; } /* Icom's scope on: C, automatically             */
#define L (&LAY[ev()])
int bicat_digi_view(void) { return D.on ? ev() : 0; }
int bicat_digi_full_on(void) { return D.on && full; }
static int list_y(void) { return L->list_y; }
static int list_rows(void) { return L->list_rows; }
/* x on Icom's scope of RF = dial + off (Hz); -1 = off the visible span (API 20: also for apps, svc.c) */
int rt_scope_x(int32_t off)
{
    /* Icom's scope window (FUN_200ea67c computes it for every mode: Center, Fixed edges, Scroll-C / -F):
     * struct 0x203fefc0, +0x34 centre (Hz), +0x3c half width (Hz). Screen: centre at x 240, 238 px per half width. */
    int32_t cen = *(volatile int32_t *)0x203feff4u, half = *(volatile int32_t *)0x203feffcu;
    if (!DISP[0x46] && !DISP[0x90a]) {                         /* Center: the window struct stays 0 - dial +- span    */
        uint8_t k = DISP[0x47]; if (k > 7) return -1;
        cen = (int32_t)FREQ_HZ; half = (int32_t)((const uint32_t *)ICOM_SCOPE_SPAN_TABLE)[k];   /* span table 2.5k..500k */
    }
    if (half < 1000 || half > 4000000) return -1;
    int x = 240 + (int)((int32_t)(FREQ_HZ + (uint32_t)off) - cen) * 238 / half;
    return x < 0 || x > 470 ? -1 : x;
}
/* x of a decode at audio tone f (Hz); -1 = not on screen */
static int tag_x(int f)
{
    if (ev() != 2 && !(full && (srcb & 2))) return f * 480 / 3000;
    return rt_scope_x(f);                                       /* USB-D: signal = dial + tone                 */
}

/* waterfall: 256-point Q15 FFT of the newest receive audio, 10 per second, power summed over 0.75 s per row */
#include "wf_sin.h"
static int16_t fre[256], fim[256];
static uint32_t facc[128]; static uint8_t fcnt;
static void fft256(void)
{
    for (unsigned i = 1, j = 0; i < 256; i++) {                           /* bit reversal                         */
        unsigned b = 128; for (; j & b; b >>= 1) j ^= b; j |= b;
        if (i < j) { int16_t t = fre[i]; fre[i] = fre[j]; fre[j] = t; t = fim[i]; fim[i] = fim[j]; fim[j] = t; }
    }
    for (unsigned len = 2; len <= 256; len <<= 1) {
        unsigned half = len >> 1, step = 256 / len;
        for (unsigned i = 0; i < 256; i += len)
            for (unsigned k = 0; k < half; k++) {
                int c = wf_sin[(k * step + 64) & 255], sn = -wf_sin[k * step];
                int a = i + k, b2 = a + half;
                int tr = (fre[b2] * c - fim[b2] * sn) >> 15, ti = (fre[b2] * sn + fim[b2] * c) >> 15;
                fre[b2] = (int16_t)((fre[a] - tr) >> 1); fim[b2] = (int16_t)((fim[a] - ti) >> 1);
                fre[a] = (int16_t)((fre[a] + tr) >> 1); fim[a] = (int16_t)((fim[a] + ti) >> 1);
            }
    }
}
static gfx_px heat(int lv)                                                /* 0..15: navy - blue - cyan - yellow - white */
{
    static const uint16_t pal[16] = { 0xf102, 0xf113, 0xf125, 0xf137, 0xf149, 0xf16b, 0xf18c, 0xf1ad,
                                      0xf3cc, 0xf6da, 0xf9e8, 0xfce5, 0xfee3, 0xffe6, 0xfffa, 0xffff };
    return pal[lv < 0 ? 0 : lv > 15 ? 15 : lv];
}
static void wf_step(struct gfx_surf *s)
{
    struct bicat_ctl *c = &bicat_ctl;
    const int16_t *ring = (const int16_t *)c->ring_base;
    uint32_t wr = c->wr, m = c->ring_len - 1;
    for (int i = 0; i < 256; i++) {                                       /* Hann window                          */
        int w = (32767 - wf_sin[(i + 64) & 255]) >> 1;
        fre[i] = (int16_t)((ring[(wr - 256 + (uint32_t)i) & m] * w) >> 15); fim[i] = 0;
    }
    fft256();
    for (int k = 0; k < 128; k++) facc[k] += (uint32_t)(fre[k] * fre[k] + fim[k] * fim[k]);
    if (++fcnt < L->rowdiv) return;                                       /* D: 8 x 0.1 s per row, A: 2 x         */
    fcnt = 0;
    int wy = L->wf_y, wh = L->wf_h;
    for (int y = wy + wh - 1; y > wy; y--) {                              /* scroll down one row, 32-bit words     */
        uint32_t *d = (uint32_t *)(s->px + y * s->stride), *q = (uint32_t *)(s->px + (y - 1) * s->stride);
        for (int x = 0; x < 240; x++) d[x] = q[x];
    }
    uint32_t rate = c->rate ? c->rate : 8000;
    for (int x = 0; x < 480; x++) {
        uint32_t k = (uint32_t)x * 3000u * 256u / 480u / rate; if (k > 127) k = 127;
        uint32_t p = facc[k] / 8u + 1u; int lv = 0; while (p > 1 && lv < 31) { p >>= 1; lv++; }   /* log2         */
        s->px[wy * s->stride + x] = heat(lv - 6);
    }
    for (int k = 0; k < 128; k++) facc[k] = 0;
}

/* view B: Icom's own sweep (docs/SCOPE_AND_OVERLAY.md 3a): 475 processed points at 0x203ec308 (what Icom draws,
 * after its averaging, FUN_200ea874), new sweep = counter 0x203ff000 changes. Spectrum rows 34-73, waterfall 74-153. */
#define SWEEP ((volatile const uint8_t *)0x203ec308u)
#define SWEEP_N (*(volatile const uint8_t *)0x203ff000u)
static void sweep_step(struct gfx_surf *s)
{
    static uint8_t last;
    gfx_fill(s, 0, 34, 480, 40, GFX_ARGB(0xff, 0x05, 0x08, 0x12));
    for (int x = 0; x < 476; x++) {                                       /* trace: assumed range 0..160         */
        int v = SWEEP[x < 475 ? x : 474], h = v * 40 / 160; if (h > 40) h = 40;
        if (h) gfx_vline(s, x + 2, 74 - h, h, GFX_ARGB(0xff, 0x80, 0xc0, 0xff));
    }
    if (SWEEP_N == last) return;
    last = SWEEP_N;
    for (int y = 153; y > 74; y--) {
        uint32_t *d = (uint32_t *)(s->px + y * s->stride), *q = (uint32_t *)(s->px + (y - 1) * s->stride);
        for (int x = 0; x < 240; x++) d[x] = q[x];
    }
    for (int x = 0; x < 480; x++) { int i = x < 2 ? 0 : x - 2 > 474 ? 474 : x - 2; s->px[74 * s->stride + x] = heat(SWEEP[i] / 10); }
}

/* call-sign tags from the decode lines: "HHMMSS SNR DT FREQ ~ MSG" -> FREQ, sender */
#define NTAG 12
static struct { uint16_t f; uint8_t sel; char call[9]; uint32_t t; } tags[NTAG]; static uint8_t ntag_w;
static void tag_line(const char *l)
{
    const char *w[8]; int nw = 0;
    for (const char *p = l; *p && nw < 8; ) { while (*p == ' ') p++; if (!*p) break; w[nw++] = p; while (*p && *p != ' ') p++; }
    if (nw < 6) return;
    int f = 0; for (const char *p = w[3]; *p >= '0' && *p <= '9'; p++) f = f * 10 + (*p - '0');
    if (f < 100 || f > 3000) return;
    const char *cs = (w[5][0] == 'C' && w[5][1] == 'Q' && w[5][2] == ' ') ? (nw > 6 ? w[6] : 0) : w[6 < nw ? 6 : 5];
    if (!cs || cs[0] == '<') return;
    int i = ntag_w++ % NTAG, k = 0;
    while (cs[k] && cs[k] != ' ' && k < 8) { tags[i].call[k] = cs[k]; k++; }
    tags[i].call[k] = 0; tags[i].f = (uint16_t)f; tags[i].t = bicat_ctl.heartbeat; tags[i].sel = 0;
}
static void draw_tags(struct gfx_surf *s)
{
    int ty = L->tag_y;
    gfx_fill(s, 0, ty, 480, 16, GFX_ARGB(0xf8, 0x0a, 0x0d, 0x10));
    int used_end = -100;
    for (int pass = 0; pass < NTAG; pass++) {                             /* left to right, skip overlaps         */
        int best = -1;
        for (int i = 0; i < NTAG; i++) if (tags[i].call[0] && bicat_ctl.heartbeat - tags[i].t < 600u &&
            tag_x(tags[i].f) >= 0 && tag_x(tags[i].f) > used_end && (best < 0 || tags[i].f < tags[best].f)) best = i;
        if (best < 0) break;
        int x = tag_x(tags[best].f), w = gfx_text_w(tags[best].call, GFX_FONT_S);
        gfx_px c = tags[best].sel ? GFX_ARGB(0xff, 0x40, 0xe0, 0x60) : GFX_ARGB(0xff, 0xff, 0x9a, 0x2e);
        gfx_vline(s, x, ty, 16, c);
        gfx_text(s, x + 2, ty, tags[best].call, GFX_FONT_S, c);
        used_end = x + w + 4;
    }
}

void bicat_digi_tick(void)
{
    struct icap_time tm;
    if (!bicat_clock(&tm) && tm.sec != D.last_sec) { D.last_sec = tm.sec; D.sec_ms = bicat_ms(); }
    if (D.on && band_press) {                                     /* BAND: short = next band, long = the list  */
        if (!bicat_touch_is_down()) { band_press = 0; band_next(); }
        else if (bicat_ms() - band_t0 > 700u) { band_press = 0; band_list = 1; }
    }
    if (!D.on || !D.tap_pend) return;
    int x = D.tap_x, y = D.tap_y;
    D.tap_pend = 0;
    if (kbd_on && y >= 18) { kbd_key(x, y); return; }                  /* JT4 text keyboard                         */
    if (band_list) {                                               /* the band list: touch a band, or elsewhere */
        band_list = 0;
        const uint32_t *b = bands();
        int r = (y - 20) / 16, c = x >= 240, i = c * 6 + r;
        if (b && y >= 20 && r < 6 && i < NBAND) bicat_set_freq(b[i] * 100u);
        return;
    }
    if (y < 18) {                                                  /* title bar buttons                         */
        int b = (x - (480 - NBTN * (BTN_W + 4))) / (BTN_W + 4);
        if (x < 480 - NBTN * (BTN_W + 4) || b > NBTN - 1) return;
        if (b == 0) { if (bands()) { band_press = 1; band_t0 = bicat_ms(); } else if (is_jt4()) { kbd_on = !kbd_on; if (kbd_on && !full && bicat_ctl.hf_mode) want_full = 1; } return; }   /* BAND / TEXT (typing: full screen when it can) */
        b--;
        if (b == 0) {                                              /* VIEW / HALF                               */
            if (full) { full = 0; want_full = 0; view = 1; rt_screen_close(); bicat_ctl.in_listen = 0; }   /* the ICAP app reads no input */
            else if (view == 1 && bicat_ctl.hf_mode) want_full = 1;  /* D -> A (the task opens the screen)          */
            else view ^= 1;
            return;
        }
        b--;
        if (b == 0) { D.cq = !D.cq; D.cq_par = 2; if (D.cq) D.owner = 0; }
        else if (b == 1) { D.bcn = !D.bcn; if (D.bcn) D.owner = 0; }
        else { D.owner = 1; D.grant = 0; D.cq = 0; D.bcn = 0; if (bicat_tx_active) rt_tx_stop(); }
        return;
    }
    if (full && y >= 234 && x < 116) { bicat_ctl.app_stop = 1; return; }   /* A: EXIT ends the app        */
    if (full && y >= 234 && x >= 124 && x < 236) { srcb ^= 2; srcb |= 1; return; }   /* A <-> B; bit0 = clear */
    if (L->tag_y >= 0 && y >= L->tag_y && y < L->list_y) {         /* touch on a tag / the waterfall: station  */
        for (int i = 0; i < NTAG; i++) { int tx = tag_x(tags[i].f);
            if (tags[i].call[0] && tx >= 0 && x >= tx && x < tx + 70) {
                for (uint32_t l = nlines; l-- > 0 && nlines - l <= NL; ) {   /* its newest decode line          */
                    const char *q = lines[l % NL]; int m = 0;
                    for (const char *p = q; *p; p++) if (p[0] == tags[i].call[0] && p[1] == tags[i].call[1]) { m = 1; break; }
                    if (m) { int k = 0; for (; q[k] && k < 63; k++) D.tap[k] = q[k]; while (k && D.tap[k - 1] == ' ') k--; D.tap[k] = 0;
                             D.taps++; D.owner = 0; D.sel = l + 1; break; }
                }
                for (int j = 0; j < NTAG; j++) tags[j].sel = 0;
                tags[i].sel = 1; return;
            } }
        return;
    }
    int row = (y - list_y()) / 16;
    if (row < 0 || row >= list_rows()) return;
    uint32_t n = nlines < (uint32_t)list_rows() ? nlines : (uint32_t)list_rows(), first = nlines - n;
    if ((uint32_t)row >= n) return;
    uint32_t idx = first + (uint32_t)row;
    const char *s = lines[idx % NL];
    int i = 0; for (; s[i] && i < 63; i++) D.tap[i] = s[i];
    while (i && D.tap[i - 1] == ' ') i--;
    D.tap[i] = 0;
    D.taps++; D.owner = 0; D.sel = idx + 1;
}

void bicat_digi_draw(struct gfx_surf *s)
{
    gfx_px bg = GFX_ARGB(0xf8, 0x10, 0x14, 0x18), acc = GFX_ARGB(0xff, 0xff, 0x9a, 0x2e), txt = GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0);
    const struct lay *l = L;
    int h = full ? BICAT_SCREEN_H : 120;
    if (l->wf_h) { gfx_fill(s, 0, 0, 480, 18, bg); gfx_fill(s, 0, l->wf_y + l->wf_h, 480, h - l->wf_y - l->wf_h, bg); if (srcb & 1) { gfx_fill(s, 0, l->wf_y, 480, l->wf_h, GFX_ARGB(0xff, 0x05, 0x08, 0x12)); srcb &= 2; }
                   if (full && (srcb & 2)) sweep_step(s); else wf_step(s); }
    else gfx_fill(s, 0, 0, 480, h, bg);
    if (l->tag_y >= 0) draw_tags(s);
    if (full) {                                                    /* A: EXIT and the dial at the bottom         */
        gfx_fill(s, 4, 234, 112, 18, GFX_ARGB(0xff, 0x2c, 0x34, 0x40));
        gfx_text(s, 12, 235, "EXIT app", GFX_FONT_S, txt);
        gfx_fill(s, 124, 234, 112, 18, GFX_ARGB(0xff, 0x2c, 0x34, 0x40));
        gfx_text(s, 132, 235, (srcb & 2) ? "AUDIO WF" : "ICOM SCOPE", GFX_FONT_S, txt);           /* A <-> B                 */
        if (srcb & 2) { int dx = tag_x(0); if (dx >= 0) gfx_vline(s, dx, 34, 116, GFX_ARGB(0xff, 0x40, 0xe0, 0x60)); }  /* dial */
        char f[24], *q = f; uint32_t hz = FREQ_HZ; q = pu(q, hz / 1000u); *q++ = '.'; q = pu(q, hz % 1000u / 100u); q = ps(q, " kHz"); *q = 0;
        gfx_text(s, 250, 235, f, GFX_FONT_S, GFX_ARGB(0xff, 0x98, 0xa0, 0xa8));
    }
    gfx_hline(s, 0, 17, 480, acc);
    char t[40], *p = t;
    p = ps(p, D.mode); *p++ = ' '; { uint32_t hz = FREQ_HZ; p = pu(p, hz / 1000u); *p++ = '.'; p = pu(p, hz % 1000u / 100u); } *p = 0;
    int te = gfx_text(s, 4, 1, t, GFX_FONT_S, acc);                /* mode and the dial frequency (kHz)         */
    const char *st = bicat_tx_active ? "TX" : D.grant ? "TX armed" : D.owner ? "stopped" : "";
    if (is_jt4() && D.bcn && !bicat_tx_active && bicat_con[0][0] == 'b' && bicat_con[0][1] == 'e') {   /* "beacon: <why not>" */
        gfx_text(s, te + 8, 1, bicat_con[0], GFX_FONT_S, GFX_ARGB(0xff, 0xff, 0x40, 0x30));
    } else if (is_jt4() && (kbd_on || txtext[0]) && !bicat_tx_active) {      /* the free text BCN will send               */
        char k[20], *q = ps(k, "\""); q = ps(q, txtext); if (kbd_on) *q++ = '_'; *q++ = '"'; *q = 0; st = k;
        gfx_text(s, te + 8, 1, st, GFX_FONT_S, GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0));
    } else
    gfx_text(s, te + 8, 1, st, GFX_FONT_S, bicat_tx_active ? GFX_ARGB(0xff, 0xff, 0x40, 0x30) : acc);
    for (int b = 0; b < NBTN; b++) {
        int x = 480 - NBTN * (BTN_W + 4) + b * (BTN_W + 4), on = b == 2 ? D.cq : b == 3 ? D.bcn : b == 4 ? (int)bicat_tx_active : b == 0 ? band_list : 0;
        gfx_px c = on ? (b == 2 || b == 0 ? GFX_ARGB(0xff, 0x20, 0x90, 0x40) : GFX_ARGB(0xff, 0xc0, 0x30, 0x20)) : GFX_ARGB(0xff, 0x2c, 0x34, 0x40);
        if (b == 0 && !bands() && !is_jt4()) continue;             /* PI4: no band list, no text                */
        if (b == 0 && is_jt4()) c = kbd_on ? GFX_ARGB(0xff, 0x28, 0x3c, 0x58) : txtext[0] ? GFX_ARGB(0xff, 0x20, 0x90, 0x40) : c;
        gfx_fill(s, x, 0, BTN_W, 16, c);
        const char *bl = b == 1 && full ? "HALF" : b == 0 && is_jt4() ? "TEXT" : btn[b];
        int w = gfx_text_w(bl, GFX_FONT_S);
        gfx_text(s, x + (BTN_W - w) / 2, 0, bl, GFX_FONT_S, txt);
    }
    if (kbd_on && is_jt4()) {                                      /* JT4 text keyboard over the decode area    */
        gfx_px kc = GFX_ARGB(0xff, 0x34, 0x3c, 0x48), ke = GFX_ARGB(0xff, 0x60, 0x6c, 0x78);
        gfx_fill(s, 0, 18, 480, 102, GFX_ARGB(0xff, 0x14, 0x18, 0x1c));
        for (int r = 0; r < 4; r++) for (int k = 0; k < 10; k++) {
            char l[2] = { KROW[r][k], 0 }; int x = k * 48, y = 20 + r * 20;
            gfx_fill(s, x + 1, y, 46, 19, kc); gfx_frame(s, x + 1, y, 46, 19, ke); gfx_text(s, x + 20, y + 1, l, GFX_FONT_S, txt);
        }
        static const struct { int16_t x, w; const char *l; } K5[5] = { {0, 48, "?"}, {48, 144, "SPACE"}, {192, 96, "DEL"}, {288, 96, "CLR"}, {384, 96, "OK"} };
        for (int i = 0; i < 5; i++) {
            gfx_fill(s, K5[i].x + 1, 100, K5[i].w - 2, 19, i == 4 ? GFX_ARGB(0xff, 0x20, 0x90, 0x40) : kc); gfx_frame(s, K5[i].x + 1, 100, K5[i].w - 2, 19, ke);
            gfx_text(s, K5[i].x + (K5[i].w - gfx_text_w(K5[i].l, GFX_FONT_S)) / 2, 101, K5[i].l, GFX_FONT_S, txt);
        }
        if (full) {                                                /* full screen: the text large, the rules     */
            char k[20], *q = ps(k, txtext); *q++ = '_'; *q = 0;
            gfx_fill(s, 0, 122, 480, 110, GFX_ARGB(0xff, 0x10, 0x14, 0x18));
            gfx_text(s, 8, 130, "JT4 free text (BCN sends it):", GFX_FONT_S, GFX_ARGB(0xff, 0x98, 0xa0, 0xa8));
            gfx_text(s, 8, 152, k, GFX_FONT_L, acc);
            gfx_text(s, 8, 190, "13 characters: 0-9 A-Z space + - . / ?   CLR: CALL LOC4", GFX_FONT_S, GFX_ARGB(0xff, 0x98, 0xa0, 0xa8));
        }
        return;
    }
    if (band_list && bands()) {                                    /* the band list over the decode area        */
        const uint32_t *b = bands(); uint32_t cur = FREQ_HZ;
        gfx_fill(s, 0, 18, 480, 6 * 16 + 4, GFX_ARGB(0xff, 0x10, 0x14, 0x18));
        for (int i = 0; i < NBAND; i++) {
            int x = (i / 6) * 240, y = 20 + (i % 6) * 16;
            uint32_t f = b[i] * 100u; int here = cur + 1000u > f && cur < f + 1000u;
            if (here) gfx_fill(s, x, y, 236, 16, GFX_ARGB(0xff, 0x28, 0x3c, 0x58));
            char l[24], *q = ps(l, BNAME[i]); while (q < l + 6) *q++ = ' ';
            q = pu(q, f / 1000000u); *q++ = '.'; { uint32_t r = f % 1000000u / 100u; *q++ = (char)('0' + r / 1000); *q++ = (char)('0' + r / 100 % 10); *q++ = (char)('0' + r / 10 % 10); *q++ = (char)('0' + r % 10); }
            q = ps(q, " MHz"); *q = 0;
            gfx_text(s, x + 6, y, l, GFX_FONT_S, here ? acc : txt);
        }
        gfx_text(s, 248, 20 + 5 * 16, "touch a band", GFX_FONT_S, GFX_ARGB(0xff, 0x98, 0xa0, 0xa8));
        return;
    }
    uint32_t lr = (uint32_t)list_rows(), n = nlines < lr ? nlines : lr, first = nlines - n;
    for (uint32_t r = 0; r < n; r++) {
        uint32_t idx = (first + r) % NL;
        int y = list_y() + (int)r * 16;
        if (first + r + 1 == D.sel) gfx_fill(s, 0, y, 480, 16, GFX_ARGB(0xff, 0x28, 0x3c, 0x58));
        const char *l = lines[idx];
        gfx_text(s, 4, y, l, GFX_FONT_S, (l[0] == 'T' && l[1] == 'X') ? acc : txt);
    }
}

/* B-ICAT task, every tick: view A lives in the full screen (B-ICAT draws it; the ICAP app knows nothing of it) */
int  rt_screen_open(struct bicat_gfx *g);
void rt_screen_present(void);
void bicat_digi_full_tick(struct bicat_ctl *c)
{
    static struct gfx_surf fs;
    if (!D.on) return;
    if (want_full == 2) want_full = (uint8_t)c->hf_mode;         /* hfview=A: start in the full screen           */
    if (want_full && !full && !c->scr_on && c->hf_mode) {
        struct bicat_gfx g;
        if (rt_screen_open(&g) == 0) { fs.px = g.px; fs.w = g.w; fs.h = g.h; fs.stride = g.stride; full = 1; }
        want_full = 0;
    }
    if (!full) return;
    if (!c->scr_on) { full = 0; view = 1; c->in_listen = 0; return; }   /* closed elsewhere (timeout)           */
    c->in_alive = c->heartbeat;                                   /* B-ICAT itself reads the input of this screen */
    if (c->heartbeat & 1) return;                                 /* 10 Hz                                        */
    bicat_digi_draw(&fs);
    rt_screen_present();
}
