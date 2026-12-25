/* Spectrum scope auto level (API 33, BICAT.CFG scopeal=1 default; docs/rewrite/regionscope/DESIGN.md part B).
 *
 * Icom's sweep converter (E 0x201203b4 / J 0x201202d0, called once per sweep from the DSP comms handler, task
 * context) turns the 475 raw 9-bit levels at 0x20498f04 (238 words, bits 8..16 and 17..25, 0.5 dB per unit) into
 * display heights 0..160 at 0x204992bc: height = level + REF/5 - 80, REF = u16 at 0x203e1bb6 (0..400 = -20..+20 dB).
 * hook.S slot 0x48 replaces its one call. With scopeal=1 this file writes the same 475 bytes with its own offset:
 * the noise floor (scopeal.h: mode of a time-averaged level histogram) sits SAL_BASE units above the bottom at REF
 * 0 dB, and REF still moves the whole trace (2 units per dB). Frozen while transmitting, restarted when the scope's
 * window changes span or moves by more than half a span (band change, span change, Center / Fixed switch). With
 * scopeal=0 Icom's converter runs untouched.
 *
 * API 34 (runtime release RA, docs/RUNTIME_RA.md): scope_read copies each converted sweep into the app's buffer (on or
 * off), and the wide-scope window service (scope_win) moves Icom's Fixed-mode scope edges inside the dial's scope band
 * with Icom's own CI-V setters (27 1e, 27 14; freq.c bicat_civ_scope), always from B-ICAT's task: the app only queues
 * a window, and the task applies it, or puts the user's own mode, edge set and edges back (scope_win(0, 0), app end,
 * app fault, transmit, dial out of the band). While the service is active, auto level holds its floor line (event 3)
 * instead of restarting at every step. SCOPE_HOST_TEST: tests/scopewin (a model of Icom's RAM). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"
#include "scopeal.h"
#include "bicat.h"
#include "bind_table_idx.h"

#ifdef SCOPE_HOST_TEST                                     /* tests/scopewin: Icom's RAM is an array there       */
extern uint8_t T_ram[]; extern uint32_t T_span[];
#define IA(a) ((uintptr_t)T_ram + ((a) - 0x20380000u))
#define SPAN_TAB T_span
int scope_test_anymem;
#define APP_MEM(p) (scope_test_anymem || (uint32_t)(uintptr_t)(p) - 0x207f4000u <= 0xba000u - sizeof(struct bicat_sweep))
#else
#define IA(a) (a)
#define SPAN_TAB ((const uint32_t *)ICOM_SCOPE_SPAN_TABLE)
#define APP_MEM(p) ((uint32_t)(p) - 0x207f4000u <= 0xba000u - sizeof(struct bicat_sweep))   /* net.c's app region */
#endif
#define RAW      ((volatile const uint32_t *)IA(0x20498f04u))  /* Icom's raw sweep (238 words)                 */
#define OUT      ((volatile uint8_t *)IA(0x204992bcu))         /* Icom's display heights (475 bytes, raw + 0x3b8) */
#define REF      (*(volatile const uint16_t *)IA(0x203e1bb6u)) /* 0x203e1b30 + 0x86: REF level 0..400        */
#define TX_REQ   (*(volatile const uint8_t *)IA(0x203806f4u))  /* Icom's TX request / keyed bits (0xa0)        */
#define DISP     ((volatile const uint8_t *)IA(0x203e84bfu))   /* display / scope state (digi.c rt_scope_x)    */
#define FREQ_HZ  (*(volatile const uint32_t *)IA(0x203e20fcu))
#define EDGES(b, e) ((volatile const uint8_t *)IA(0x203eaec3u + (b) * 0x20u + (e) * 8u))   /* fixed edges low, high (Hz, u32, unaligned): SCOPE_AND_OVERLAY.md 3a */
extern volatile uint32_t bicat_tx_active;
int bicat_civ_scope(int sub, const uint8_t *d, int n);        /* freq.c: Icom's 27 xx set handler                  */

/* ---- API 34: scope_read and the window service (state: .bss, zero in the blob and at init) ---- */
static struct bicat_sweep *volatile sw_dst;                /* the app's sweep buffer, 0 = none                  */
static uint32_t sw_n;                                      /* sweeps converted                                  */
static volatile uint32_t sw_lo_req, sw_hi_req;             /* asked window edges (Hz, whole kHz)                */
static volatile uint8_t sw_req;                            /* 1 apply, 2 release (app task / app end -> task)   */
static volatile uint8_t sw_st;                             /* BICAT_SW_*                                         */
static uint8_t sw_on, sw_b, sw_e, sw_mode;                 /* window shown; the user's band, edge set, mode code */
static uint32_t sw_lo, sw_hi;                              /* the user's edges of that set                      */
static const uint16_t SBAND[BICAT_SCOPE_NBAND + 1] = BICAT_SCOPE_BANDS;
static int sband(uint32_t hz) { for (int b = 0; b < BICAT_SCOPE_NBAND; b++) if (hz >= SBAND[b] * 10000u && hz < SBAND[b + 1] * 10000u) return b; return -1; }
static int txing(void) { return bicat_tx_active || (TX_REQ & 0xa0u); }

static struct sal S;                                       /* .bss: cleared by bicat_runtime_init              */

int bicat_scope_conv(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    int32_t cen = *(volatile const int32_t *)IA(0x203feff4u), half = *(volatile const int32_t *)IA(0x203feffcu);
    if (!DISP[0x46] && !DISP[0x90a]) {                     /* Center: dial +- span (window struct stays 0)     */
        uint8_t k = DISP[0x47];
        cen = (int32_t)FREQ_HZ; half = k <= 7 ? (int32_t)SPAN_TAB[k] : 0;
    }
    int ev = txing() ? 1 : sw_on ? 3 : 0;                  /* 3: the window service steps: hold, no restart     */
    sw_n++;
    struct bicat_sweep *d = sw_dst;
    if (d) {                                               /* scope_read: the copy at conversion time (seqlock) */
        d->seq++;
        for (int i = 0; i < 238; i++) d->raw[i] = RAW[i];
        d->sweeps = sw_n; d->cen_hz = cen; d->half_hz = half; d->ref = REF; d->ev = (uint8_t)ev; d->win = sw_on;
        d->floor = c->scope_floor; d->n = SAL_N;
        d->seq++;
    }
    if (!c->scope_al) return 0;                            /* off: Icom's converter, exactly as stock          */
    if (!ev && (half != S.half || cen - S.cen > half || S.cen - cen > half)) { ev = 2; S.cen = cen; S.half = half; }
    sal_step(&S, RAW, ev == 3 ? 1 : ev);
    int off = S.seen ? sal_off(&S, REF) : (int)(REF / 5u) - 80;     /* after a restart the old line is kept  */
                                                           /* until the new band's snaps; none yet: Icom's offset */
    for (int i = 0; i < SAL_N; i++) {
        int v = (int)sal_lvl(RAW, i) + off;
        OUT[i] = (uint8_t)(v < 0 ? 0 : v > 160 ? 160 : v);
    }
    c->scope_ev = (uint8_t)ev;
    c->scope_floor = S.valid ? (int16_t)((S.f + 8) >> 4) : -1;
    c->scope_sweeps++;
    return 1;
}

/* scope_read (app task): register the app's buffer (aligned, in app memory); NULL stops the copies */
int rt_scope_read(struct bicat_sweep *s)
{
    if (!s) { sw_dst = 0; return 0; }
    if (((uintptr_t)s & 3u) || !APP_MEM(s)) return ICAP_E_ARG;
    sw_dst = s;
    return DISP[0x14] ? 0 : -2;                            /* scope not shown: no sweeps until it is            */
}
/* scope_win (app task): check and queue; the B-ICAT task applies it (bicat_scopewin_tick) */
int rt_scope_win(int32_t cen, int32_t half)
{
    if (half <= 0) { if (sw_on || sw_req) sw_req = 2; return 0; }    /* release                             */
    if (!(bicat_ctl.bind_ok & BIND_G_TUNE)) return ICAP_E_NOSYS;     /* Icom's setters not verified         */
    if (txing()) return ICAP_E_BUSY;
    int b = sband(FREQ_HZ);
    if (b < 0 || cen - half < 30000 || cen > 200000000 || half > 500000) return ICAP_E_ARG;
    uint32_t lo = ((uint32_t)(cen - half) + 500u) / 1000u * 1000u, hi = ((uint32_t)(cen + half) + 500u) / 1000u * 1000u;
    if (lo < SBAND[b] * 10000u || hi > SBAND[b + 1] * 10000u || hi - lo > BICAT_SCOPE_MAXW || hi - lo < 5000u) return ICAP_E_ARG;
    sw_lo_req = lo; sw_hi_req = hi; sw_st = BICAT_SW_PENDING; sw_req = 1;
    return 0;
}
int bicat_scopewin_state(void) { return sw_st; }
int bicat_scopewin_busy(void) { return sw_on || sw_req == 1; }            /* svc.c: tx_begin refused meanwhile    */
void bicat_scope_app_ended(void) { sw_dst = 0; if (sw_on || sw_req) sw_req = 2; }   /* loader.c bicat_app_finish */

struct u32p { uint32_t v; } __attribute__((packed));     /* Icom's edge words are unaligned (Cortex-A9: one ldr) */
static uint32_t rd(volatile const uint8_t *p) { return ((volatile const struct u32p *)p)->v; }
static void bcd(uint8_t *d, uint32_t v, int n) { for (int i = 0; i < n; i++, v /= 100u) d[i] = (uint8_t)((v / 10u % 10u) << 4 | v % 10u); }
static void set_edges(uint32_t lo, uint32_t hi)            /* 27 1e <range> <edge> <low 5 BCD> <high 5 BCD>       */
{
    uint8_t d[12]; bcd(d, sw_b + 1u, 1); bcd(d + 1, sw_e + 1u, 1); bcd(d + 2, lo, 5); bcd(d + 7, hi, 5);
    bicat_civ_scope(0x1e, d, 12);
}
static void set_mode(uint8_t m) { uint8_t d[2] = { 0, m }; bicat_civ_scope(0x14, d, 2); }   /* 27 14 00 <mode>   */
static void restore(uint8_t st)
{
    set_edges(sw_lo, sw_hi);
    if (sw_mode != 1) set_mode(sw_mode);                   /* only when we switched it to Fixed                 */
    sw_on = 0; sw_st = st;
}
/* B-ICAT task, every tick (50 ms): every Icom setter call of the service happens here */
void bicat_scopewin_tick(void)
{
    uint8_t r = sw_req;
    if (sw_on) {
        uint8_t st = txing() ? BICAT_SW_TX : sband(FREQ_HZ) != sw_b ? BICAT_SW_BAND : r == 2 ? 0x10u : 0;
        if (st) { sw_req = 0; restore(st & 7u); return; }   /* 0x10: released (BICAT_SW_OFF) */
    }
    if (!r) return;
    sw_req = 0;
    if (r == 2) { if (sw_st == BICAT_SW_PENDING) sw_st = BICAT_SW_OFF; return; }   /* released before it was shown */
    if (txing()) { sw_st = BICAT_SW_TX; return; }
    uint32_t lo = sw_lo_req, hi = sw_hi_req;
    int b = sband(FREQ_HZ);
    if (b < 0 || (sw_on && b != sw_b)) { sw_st = BICAT_SW_REFUSED; return; }   /* the edges: Icom checks them (read back) */
    if (!sw_on) {                                          /* first window: keep the user's own settings          */
        sw_b = (uint8_t)b; sw_e = DISP[0x48 + b] & 3u;
        sw_lo = rd(EDGES(sw_b, sw_e)); sw_hi = rd(EDGES(sw_b, sw_e) + 4);
        sw_mode = (uint8_t)(DISP[0x90a] ? (DISP[0x46] ? 3 : 2) : DISP[0x46] ? 1 : 0);
    }
    set_edges(lo, hi);
    if (rd(EDGES(sw_b, sw_e)) != lo || rd(EDGES(sw_b, sw_e) + 4) != hi) { sw_st = BICAT_SW_REFUSED; return; }   /* Icom: NG */
    if (!sw_on && sw_mode != 1) {
        set_mode(1);
        if (!DISP[0x46] || DISP[0x90a]) { restore(BICAT_SW_REFUSED); return; }
    }
    sw_on = 1; sw_st = BICAT_SW_ACTIVE;
}
