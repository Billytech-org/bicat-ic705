/* B-ICAT task (M2): started once from the audio hook, but only when the hook runs in task context (SYS/USR mode)
 * and the TASK binding verified. Created the way Icom's own osThreadCreate reaches the kernel: `svc 0` with the
 * kernel function in r12 (RTX's SVC dispatcher), here rt_tsk_create with B-ICAT's own stack in the Tier-0 carve.
 * The task (50 ms loop) does the slow work that does not belong in the audio path: the overlay redraw, and the probe self-test. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "bind_table_idx.h"
#include "sd.h"
#include "icom_addr.h"

#define TASK_STACK      0x2082f400u          /* 4 KB, Tier-0 carve (ends 0x20830400). High-water measured 904 B
                                                (2026-11-27, FT8 + launcher + HELL + logs); below it: console + log
                                                rings (0x2082e400), speaker ring (0x2082c400) */
#define TASK_STACK_SIZE 0x1000u
#define TASK_PRIO       11u                  /* API 35: one above the app (10). A spinning app at the same priority starved this task
                                                for up to 0.9 s on the emulator (RTX round robin), so the TX watchdog ran late
                                                (RUNTIME_RB.md 9.2). Icom's own tasks run at 44..252: unchanged against them */

int bicat_probe_impl(uint32_t feature, struct bicat_cap *out);

uint32_t bicat_cpu_mode(void)
{
    uint32_t m;
    __asm__ volatile("mrs %0, cpsr" : "=r"(m));
    return m & 0x1f;
}

/* svc 0 with the kernel function in r12 and up to 4 arguments: RTX runs it in SVC mode and returns r0. */
uint32_t bicat_rtx_svc4(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    register uint32_t r0 __asm__("r0") = a0;
    register uint32_t r1 __asm__("r1") = a1;
    register uint32_t r2 __asm__("r2") = a2;
    register uint32_t r3 __asm__("r3") = a3;
    register uint32_t r12 __asm__("r12") = fn;
    __asm__ volatile("svc 0" : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3), "+r"(r12) : : "lr", "memory", "cc");
    return r0;
}

uint32_t bicat_os_delay(uint32_t ms)
{
    return ((uint32_t (*)(uint32_t))bicat_bind_addr(BIND_IDX_OSDELAY))(ms);
}

static void self_test(struct bicat_ctl *c)
{
    for (uint32_t f = 1; f <= 11; f++) {
        struct bicat_cap cap = { 0, 0, 0, 0 };
        int r = bicat_probe_impl(f, &cap);
        c->probe_res[f][0] = r; c->probe_res[f][1] = (int32_t)cap.value; c->probe_res[f][2] = (int32_t)cap.cur;
        c->probe_res[f][3] = (int32_t)cap.max; c->probe_res[f][4] = (int32_t)cap.flags;
    }
}

int bicat_cfg_load(struct bicat_ctl *c);

void bicat_rxwide_task(struct bicat_ctl *c);
void bicat_region_task(struct bicat_ctl *c);
void bicat_cursor_task(struct bicat_ctl *c);
void bicat_builtin_tick(struct bicat_ctl *c);
void rt_builtin_open(uint32_t id);
void bicat_frnk_task(struct bicat_ctl *c);
void bicat_app_watchdog(struct bicat_ctl *c);
void bicat_stats_task(struct bicat_ctl *c);
void bicat_scopewin_tick(void);                  /* scopeal.c */
void bicat_mic_tick(struct bicat_ctl *c);        /* miclisten.c (API 35) */
void bicat_tune_tick(struct bicat_ctl *c);       /* tune.c (API 35) */
static void bicat_task(void *arg)
{
    struct bicat_ctl *c = arg;
    c->task_mode = bicat_cpu_mode();
    bicat_mem_probe(c);                                         /* read-only MMU attributes                */
    c->tx_rate = 8000; c->tx_gain = 32767; c->tx_max_s = 120;   /* TX defaults (BICAT.CFG may change)   */
    c->tx_pwr = 100;                                            /* API 35: txpwr= 100 % = no ceiling     */
    c->log_dec = c->log_tx = c->log_spots = 1;                  /* logging on unless BICAT.CFG says 0    */
    self_test(c);
    for (;;) {
        c->heartbeat++;
        if (!bicat_screen_tick(c)) bicat_overlay_tick(c);   /* full screen open: overlay idle */
        if (!c->scr_on || c->bi_screen) bicat_builtin_tick(c);   /* built-in pop-up (HOMEBREW without card, ABOUT, RX over a full screen) */
        bicat_cursor_task(c);                            /* after the overlay redraw: cursor stays on top   */
        bicat_input_task(c);
        bicat_frnk_task(c);                              /* FRNK on the MODE panel                          */
        bicat_log_task(c);
        bicat_stats_task(c);                             /* API 22: statistics, SYSMON.CSV                  */
        bicat_strip_tick(c);                             /* SYSMON strip in Icom's status row (strip.c)    */
        if (c->cfg_reload && sd_ready()) {               /* settings saved: re-read, but never re-run run= */
            char keep = c->app_req[0];
            bicat_cfg_load(c); c->cfg_reload = 0; c->cfg_src = 0;
            if (!keep) c->app_req[0] = 0;
        }
        if (c->launch_req) {                            /* HOMEBREW (MENU), B-ICAT (QUICK), held mode box: the launcher */
            c->launch_via = (uint8_t)c->launch_req;     /* LAUNCH.APP asks (probe BICAT_F_UI) to pick its page */
            c->launch_req = 0;
            if (c->launch_ok && sd_ready()) {
                const char *l = "LAUNCH.APP";
                for (int i = 0; i < 11; i++) c->app_req[i] = l[i];
                c->app_stop = 1;
            } else rt_builtin_open(1);              /* no card / no launcher: the built-in menu            */
        }
        bicat_digi_tick();
        bicat_digi_full_tick(c);
        if (c->cfg_state == 0 && sd_ready()) {          /* card present (now, or inserted later): read the  */
            int r = bicat_cfg_load(c);                  /* config once; no card = keep waiting, never block  */
            c->cfg_state = r == 0 ? 1 : 2;
            { uint32_t fh; if (!sd_open(SD_APPS_DIR "LAUNCH.APP", &fh)) { sd_close(fh); c->launch_ok = 1; } }
            { uint32_t fh; if (!sd_open(SD_APPS_DIR "FRANKEN.APP", &fh)) { sd_close(fh); c->frnk_ok = 1; } }
        }
        bicat_app_watchdog(c);                          /* app ignoring should_stop: ended after 3 s */
        if (c->menu_close) {                            /* an app started from HOMEBREW: Icom's MENU goes   */
            int bicat_icom_menu(void); void bicat_icom_key_force(uint8_t k);
            if (!bicat_icom_menu()) c->menu_close = 0;
            else if (--c->menu_close % 10u == 0u) bicat_icom_key_force(BICAT_KEYC_EXIT);
        }
        bicat_tune_tick(c);                             /* API 35: an ended app's tune restore, before the next app */
        bicat_app_poll(c);                              /* M3: load/start/stop apps        */
        if (bicat_operator_ptt()) c->op_ms = bicat_ms();   /* API 35: PTT held = the operator is there (txidle=) */
        rt_tx_watchdog();                               /* M4: TX limits, independent of the app */
        bicat_scopewin_tick();                          /* API 34: apply / restore the app's scope window  */
        bicat_mic_tick(c);                              /* API 35: mic listen: Icom's routing re-run       */
        if ((c->heartbeat % 100) == 0) bicat_t2_watch(c); /* tier-2 region, read-only, every ~5 s   */
        if ((c->heartbeat % 20) == 0) bicat_app_stack_watch(c);   /* app stack high-water, ~1 s   */
        if ((c->heartbeat % 20) == 10) bicat_rxwide_task(c);      /* rxwide=: receive list, ~1 s  */
#ifdef ICOM_FW_JAPAN
        if ((c->heartbeat % 20) == 5) bicat_region_task(c);       /* region=: J140 band plan, ~1 s  */
#endif
        bicat_rec_task(c);                                 /* recordings: RAM ring -> SD card (the one writer)   */
        bicat_icomrec_task(c);                             /* Icom's QSO recorder paused for the app             */
        if ((c->heartbeat & 31) == 0) self_test(c);     /* keep probe results live (rate changes etc.)     */
        bicat_os_delay(50);                                   /* 20 Hz: overlay guard; redraw every 2nd tick     */
    }
}

void bicat_task_try_start(struct bicat_ctl *c)
{
    uint32_t m = bicat_cpu_mode();
    c->hook_mode = m;
    if (c->task_id || !(c->bind_ok & BIND_G_TASK) || (m != 0x1f && m != 0x10) || c->task_tries >= 8) return;
    c->task_tries++;
    for (uint32_t *w = (uint32_t *)TASK_STACK; w < (uint32_t *)(TASK_STACK + TASK_STACK_SIZE); w++) *w = 0xA5A5A5A5u;   /* high-water */
    c->task_id = bicat_rtx_svc4(bicat_bind_addr(BIND_IDX_RT_TSK_CREATE), (uint32_t)bicat_task,
                          TASK_PRIO | TASK_STACK_SIZE << 8, TASK_STACK, (uint32_t)c);
}
