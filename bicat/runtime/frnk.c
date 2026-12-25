/* FRNK on Icom's MODE panel (API 18; docs/BOOT_AND_MODES_SPEC.md, docs/FRNK_MODE_SPEC.md).
 *
 * Touching the mode box (the blue "USB" box under the TX indicator) opens Icom's MODE panel: SSB CW RTTY AM / FM DV
 * WFM DATA and the back arrow; the slot above the back arrow is empty. B-ICAT recognises the panel from Icom's own
 * frame (grey buttons, the empty slot, the white "MODE" letters) and puts a FRANK button (FRNK mode) there as a small GR3
 * window (overlay.c: bicat_mode_panel, menu_btn 2). Nothing of Icom's GUI is patched.
 *
 * FRNK pressed (B-ICAT task, 20 Hz):
 *   card mounted and FRANKEN.APP present: the radio is set to FM-D through Icom's own buttons (FM, then the mode box
 *     and DATA - only the steps the current mode needs; the mode is read at 0x203e212f / 0x203e2130 as tx.c does),
 *     then FRANKEN-Verter starts. Leaving FRANKEN (EXIT, another app) leaves the radio in plain FM-D.
 *   otherwise: the MODE panel closes and the B-ICAT screen opens (it says what FRNK needs).
 *
 * D-STAR handoff (API 21): FRANKEN detects D-STAR (frank_dstar.h) and calls frnk_dv. B-ICAT ends FRANKEN, selects DV
 * with Icom's own button (MODE panel, DV at 140,237) - the IC-705 decodes D-STAR itself - and holds there while the
 * S-meter (raw, 0x203e1ea6) stays above 60 % of its level at the handoff. After 15 s below it: FM, DATA (FM-D) and
 * FRANKEN again. FRANK stays lit meanwhile; a mode change by the operator ends the hold; FRANK returns at once. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "sd.h"

#define MODE_CODE() ((uint32_t)((*(volatile uint8_t *)0x203e212fu & 0xf0u) | (*(volatile uint8_t *)0x203e2130u & 1u) << 8))
#define M_FMD 0x170u                                 /* FM + data (tx.c: 0x110 USB-D, 0x170 FM-D)               */

extern volatile int16_t bicat_inj_x, bicat_inj_y;
void bicat_icom_key_inject(uint8_t code);
void rt_builtin_open(uint32_t id);
int  bicat_mode_panel(void);

static int step, wait;
#define SMETER (*(volatile uint16_t *)0x203e1ea6u)          /* Icom's S-meter, raw 0..1023 (RAM diff, 2026-11-29)   */
#define M_DV   0x90u                                         /* mode byte high nibble 9 = DV                        */
static uint32_t dv_quiet, dv_try;
static void tap(int x, int y) { bicat_inj_x = (int16_t)x; bicat_inj_y = (int16_t)y; wait = 4; }

/* B-ICAT task, every tick */
void bicat_frnk_task(struct bicat_ctl *c)
{
    if (wait < 0) { wait++; return; }                                                          /* settle 0.6 s */
    if (wait) { if (--wait == 0) { bicat_inj_x = 9999; bicat_inj_y = 9999; wait = -12; } return; }   /* hold 0.2 s  */
    if (c->frnk_req) {
        c->frnk_req = 0; c->frnk_presses++; c->frnk_dv = 0; c->dv_app[0] = 0;   /* FRNK: always FRANKEN */
        if (!c->frnk_ok || !sd_ready()) { bicat_icom_key_inject(BICAT_KEYC_EXIT); rt_builtin_open(2); return; }
        step = 5; wait = -12;                                   /* the finger is still on FRNK: let it go first */
        return;
    }
    uint32_t m = MODE_CODE() & 0x1f0u;
    if (c->frnk_dv_req) {                                                      /* D-STAR heard: hand over to DV  */
        c->frnk_dv_req = 0; c->frnk_dv_count++; step = 0;
        uint32_t s = SMETER; c->frnk_dv_thr = s * 6u / 10u < 60u ? 60u : s * 6u / 10u;
        c->app_stop = 1; c->frnk_dv = 1; wait = -12; c->launch_from = 0;
        return;
    }
    switch (c->frnk_dv) {
    case 1: if (c->app_state == 2 || c->app_state == 5) return;            /* FRANKEN still ending             */
            tap(30, 40); c->frnk_dv = 2; return;                              /* open the MODE panel             */
    case 2: if (!bicat_mode_panel()) { c->frnk_dv = 0; return; }
            tap(140, 237); c->frnk_dv = 3; return;                            /* DV                              */
    case 3: c->frnk_dv = (m & 0xf0u) == M_DV ? 4 : 0; dv_quiet = c->heartbeat; return;
    case 4: if ((m & 0xf0u) != M_DV) { c->frnk_dv = 0; return; }           /* operator chose another mode      */
            if (SMETER >= c->frnk_dv_thr) dv_quiet = c->heartbeat;
            if (c->heartbeat - dv_quiet < 300u) return;                       /* 15 s at 20 Hz                   */
            tap(30, 40); c->frnk_dv = 5; return;
    case 5: tap(40, 237); c->frnk_dv = 6; return;                             /* FM                              */
    case 6: dv_try = 0; if (!bicat_mode_panel()) tap(30, 40); c->frnk_dv = 7; return;   /* panel may still be open */
    case 7: if ((m & 0xf0u) == 0x70u && (MODE_CODE() & 0x100u)) { c->frnk_dv = 8; return; }   /* already FM-D */
            if (bicat_mode_panel()) { tap(340, 237); c->frnk_dv = 8; return; }    /* DATA -> FM-D               */
            if (++dv_try > 3) { c->frnk_dv = 8; return; }
            tap(30, 40); return;                                              /* (re)open the panel, try again  */
    case 8: if (bicat_mode_panel()) { bicat_icom_key_inject(BICAT_KEYC_EXIT); wait = -12; }   /* from DV the panel */
            c->frnk_dv = 0; step = 4; return;                                 /* stays open; then the app (step 4) */
    }
    switch (step) {
    case 5:
        if (m == M_FMD) { bicat_icom_key_inject(BICAT_KEYC_EXIT); step = 4; }   /* already FM-D: close the panel   */
        else if ((m & 0xf0u) == (M_FMD & 0xf0u)) { tap(340, 237); step = 4; }  /* FM: DATA                       */
        else { tap(40, 237); step = 1; }                                       /* FM, then mode box, then DATA   */
        break;
    case 1: if (m == M_FMD) { step = 4; break; }          /* FM kept DATA: done             */
            tap(30, 40); step = 2; break;                                      /* reopen the MODE panel          */
    case 2: if (!bicat_mode_panel()) { step = 4; break; }                     /* panel did not open: start anyway */
            tap(340, 237); step = 4; break;                                    /* DATA                           */
    case 4: {
        step = 0;
        if (m != M_FMD) c->frnk_mode_err++;
        const char *a = c->dv_app[0] ? c->dv_app : "FRANKEN.APP";   /* API 35: the app that handed over to DV */
        int same = 1; for (int i = 0; a[i]; i++) if (c->app_file[i] != a[i]) same = 0;
        if (!(same && c->app_state == 2)) { for (int i = 0; i < 13; i++) c->app_req[i] = a[i]; c->app_stop = 1; }
        c->dv_app[0] = 0;
        break; }
    }
}
