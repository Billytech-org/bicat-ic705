/* B-ICAT input service (API 9): touches and keys for apps.
 *
 * Icom's panel input dispatcher FUN_2007f06c (panel task) reads the calibrated touch with FUN_20108634 (x, y, or 9999
 * = no touch; found with a read watchpoint on the panel record 0x203e1f1b+9 during a tap) and key events with the key
 * scanner FUN_2007ef78 and the hold scanner FUN_2007ee08 (code also left at 0x2038042c+5). B-ICAT hooks the three
 * calls (hook.S slots 0x24/0x28/0x2c):
 *   - always: a touch down/up is queued for the app if it reads input (Icom handles the touch as usual);
 *   - while the app holds the full screen (in_grab): Icom sees no touch and no key; the app gets them.
 * The grab ends if the app stops calling input_get for 3 s, or when it ends: the radio can never be locked up.
 * The hooks run in Icom's panel task: queue only, nothing else. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "bind_table_idx.h"

#define NEV        32u
#define ICOM_KEYEV 0x2038042cu                /* +4 key index, +5 key code (FUN_2007ef78)                         */
#define GRAB_TIMEOUT_TICKS 60u                 /* B-ICAT task ticks (50 ms): 3 s                                    */

static struct bicat_input q[NEV];
static volatile uint32_t q_wr, q_rd;
static int16_t t_x = 9999, t_y = 9999;
static uint8_t t_down, t_flags;

static void push(uint8_t type, uint8_t flags, uint16_t code, int16_t x, int16_t y)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!c->in_listen) return;
    uint32_t w = q_wr;
    if (w - q_rd >= NEV) { c->in_dropped++; return; }
    struct bicat_input *e = &q[w & (NEV - 1)];
    e->type = type; e->flags = flags; e->code = code; e->x = x; e->y = y;
    __asm__ volatile("dmb" ::: "memory");
    q_wr = w + 1;
    c->in_events++;
}

extern volatile int16_t bicat_inj_x, bicat_inj_y;
void bicat_icom_key_inject(uint8_t code);
int  bicat_mode_box(void);
void bicat_builtin_touch(int x, int y);
void bicat_builtin_close(void);          /* civ.c: touch from a PC / phone mouse (API 11) */

/* keyboard / key from CI-V (API 11): to the app's queue (Icom never sees typed characters) */
void bicat_input_inject(uint8_t type, uint16_t code)
{
    push(type, (uint8_t)(BICAT_INF_REMOTE | (bicat_ctl.in_grab ? BICAT_INF_GRAB : 0)), code, 0, 0);
}

int bicat_touch_is_down(void) { return t_down; }

/* Icom's screen saver under a full screen (found by BI1BIF on J140, 2026-11; E140 FUN_20090558, called by Icom's own
 * input handler FUN_2007d628): a touch or key the app takes never reached Icom, so the idle timer ran out while the
 * owner was using the app, and a touch on the dark screen woke nothing. Now every grabbed touch / key is reported as
 * activity; if the saver was on, that press only wakes the screen (the app does not get it). */
#define ICOM_SAVER (*(volatile uint8_t *)0x20380721u)
static int icom_activity(void)                    /* 1 = the screen saver was on (this press only wakes it)        */
{
    int was = ICOM_SAVER != 0;
    if (bicat_ctl.bind_ok & BIND_G_WAKE) ((void (*)(void))bicat_bind_addr(BIND_IDX_ICOM_ACTIVITY))();
    bicat_ctl.in_wakes += (uint32_t)was;
    return was;
}                 /* digi.c BAND long press                 */
/* hook slot 0x24: after Icom's FUN_20108634 filled *px, *py */
void bicat_touch_filter(uint16_t *px, uint16_t *py)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (bicat_inj_x != 9999 && *px == 9999 && *py == 9999) { *px = (uint16_t)bicat_inj_x; *py = (uint16_t)bicat_inj_y; }
    int16_t x = (int16_t)*px, y = (int16_t)*py;
    int down = !(x == 9999 && y == 9999);
    c->in_touch_calls++;
    if (down && !t_down) c->op_ms = bicat_ms();   /* API 35: the operator is there (txidle=)                     */
    static uint8_t t_eat;                         /* a press on the HOMEBREW button: Icom never sees it      */
    if (down && !t_down) { int b = bicat_menu_btn_hit(x, y);
        if (b) { t_eat = 1; if (b == 2) c->frnk_req = 1; else if (b == 3) { c->scr_hidden = 0; c->in_grab = 1; }
                 else { c->launch_req = (uint32_t)b; if (b == 4) bicat_icom_key_inject(BICAT_KEYC_EXIT); } } }   /* 1 HOMEBREW, 4 QUICK (closed: Icom's own items close it too) */
    {   static uint32_t t0; static uint8_t fired, onbox;        /* long presses                                   */
        if (down && !t_down) { t0 = c->heartbeat; fired = 0;     /* API 32: on Icom's mode box (Icom-integrated / both) */
            onbox = c->ui_style && x < 86 && y >= 24 && y < 54 && !c->in_grab && !c->scr_on && !c->bi_screen && bicat_mode_box(); }
        if (down && t_down && !fired) {
            uint32_t held = c->heartbeat - t0;
            if (c->scr_on && !c->scr_hidden && held >= 40u) {    /* 2 s on a full screen: hide it (apps use 0.7 s)    */
                fired = 1; c->scr_hidden = 1; c->in_grab = 0; t_eat = 1;  /* the rest of this press is no one's      */
            } else if (onbox && held >= 16u) {                    /* 0.8 s on the mode box: the digital-mode apps; the  */
                fired = 1; t_eat = 1; c->launch_req = 5;          /* MODE panel Icom opened for the touch closes again  */
                bicat_icom_key_inject(BICAT_KEYC_EXIT);
            }
        }
    }
    if (down && !t_down && !t_eat && (c->in_grab || (c->scr_on && !c->scr_hidden)) && icom_activity()) t_eat = 1;
    if (t_eat) { if (!down) t_eat = 0; *px = 9999; *py = 9999; t_down = (uint8_t)down; return; }
    static uint8_t bi_hold;                       /* a press that began on the pop-up stays hidden until released,  */
    if (c->bi_screen || bi_hold) {                /* even after the pop-up closed on its touch-down (EXIT button)   */
        if (down && !t_down && c->bi_screen) { bicat_builtin_touch(x, y); bi_hold = 1; }
        if (!down) bi_hold = 0;
        t_down = (uint8_t)down; t_flags = 0; *px = 9999; *py = 9999; return;
    }
    if (down) {
        if (!t_down) {
            uint8_t f = 0;
            if (c->in_grab) f |= BICAT_INF_GRAB;
            else if (c->ov_on && y >= (int)c->ov_y && y < (int)c->ov_y + 120) f |= BICAT_INF_PANEL;
            t_down = 1; t_flags = f;
            c->in_last = (uint32_t)(uint16_t)x << 16 | (uint16_t)y;
            push(BICAT_IN_TOUCH_DOWN, f, 0, x, y);
            if ((f & BICAT_INF_PANEL) && !c->in_listen) bicat_digi_touch(x, y - (int)c->ov_y);   /* decode list */
            else if ((f & BICAT_INF_GRAB) && bicat_digi_full_on()) bicat_digi_touch(x, y - BICAT_SCREEN_Y);   /* view A        */
        }
        t_x = x; t_y = y;
    } else if (t_down) {
        t_down = 0;
        push(BICAT_IN_TOUCH_UP, t_flags, 0, t_x, t_y);
    }
    /* a press that began while an app held the screen stays hidden from Icom until it is released, even if the grab
     * ends in between (a launcher tile starts an app on touch-down: Icom must not get the rest of that press) */
    if (c->in_grab || (t_down && (t_flags & BICAT_INF_GRAB))) { *px = 9999; *py = 9999; }
}

/* a key for Icom's own GUI (mouse right button = EXIT): delivered as if the key scanner had found it */
static volatile uint8_t icom_inj_key, icom_inj_force;
void bicat_icom_key_inject(uint8_t code) { icom_inj_key = code; }
void bicat_icom_key_force(uint8_t code) { icom_inj_force = 1; icom_inj_key = code; }   /* also under a full screen */

/* hook slots 0x28 / 0x2c: r0 = Icom's result (non-zero: key event ready, code at ICOM_KEYEV+5) */
uint32_t bicat_key_filter(uint32_t r, uint32_t hold)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (r && !hold) c->op_ms = bicat_ms();        /* API 35: a key press is the operator (txidle=)                  */
    if (r && c->bi_screen) {                      /* built-in pop-up: keys are its own; EXIT closes it       */
        volatile uint8_t *e = (volatile uint8_t *)ICOM_KEYEV;
        if (!hold && e[5] == BICAT_KEYC_EXIT) bicat_builtin_close();
        e[5] = 0; return 0;
    }
    if (!r && !hold && icom_inj_key && (!c->in_grab || icom_inj_force)) {
        ((volatile uint8_t *)ICOM_KEYEV)[5] = icom_inj_key; icom_inj_key = 0; icom_inj_force = 0; c->in_icom_keys++;
        return 1;
    }
    /* EXIT stops a panel app (half screen, no grab) when the B-ICAT panel is up on Icom's main screen with the scope
     * off. With Icom's scope or a menu open, EXIT is Icom's (closes it); the next EXIT then stops the app. Icom still
     * gets the key (harmless on the main screen). */
    if (r && !hold && !c->in_grab && c->app_state == 2 && c->ov_on && ((volatile uint8_t *)ICOM_KEYEV)[5] == BICAT_KEYC_EXIT
        && *(volatile uint8_t *)(0x203e84bfu + 0x14u) == 0) { c->app_req[0] = 0; c->app_stop = 1; c->panel_exits++; }
    if (!r || !c->in_grab) return r;
    if (bicat_digi_full_on() && ((volatile uint8_t *)ICOM_KEYEV)[5] == BICAT_KEYC_EXIT) c->app_stop = 1;   /* A: EXIT ends the app */
    volatile uint8_t *ev = (volatile uint8_t *)ICOM_KEYEV;
    uint8_t code = ev[5];
    if (code && !hold && icom_activity()) { ev[5] = 0; return 0; }   /* the screen saver was on: this key only wakes */
    c->in_key_calls++;
    c->in_last = 0x80000000u | code | (hold ? 0x100u : 0u);
    if (code) push(BICAT_IN_KEY, BICAT_INF_GRAB | (hold ? BICAT_INF_HOLD : 0), code, 0, 0);
    ev[5] = 0;                                 /* nothing left for Icom's dispatcher                                */
    return 0;
}

int rt_input_get(struct bicat_input *e)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!c->in_listen) { q_rd = q_wr; c->in_listen = 1; }    /* start with an empty queue                         */
    c->in_alive = c->heartbeat;
    uint32_t r = q_rd;
    if (r == q_wr || !e) return 0;
    __asm__ volatile("dmb" ::: "memory");
    *e = q[r & (NEV - 1)];
    q_rd = r + 1;
    return 1;
}

void bicat_input_flush(void) { q_rd = q_wr; }

/* B-ICAT task, 20 Hz: a grab nobody reads any more is ended (app hung or busy elsewhere) */
void bicat_input_task(struct bicat_ctl *c)
{
    if (c->in_grab && c->heartbeat - c->in_alive > GRAB_TIMEOUT_TICKS) {
        c->in_expired++;
        rt_screen_close();
    }
}

void bicat_input_app_ended(void)
{
    rt_screen_close();
    bicat_ctl.in_listen = 0;
}
