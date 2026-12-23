/* B-ICAT input over CI-V (API 11): keyboard, front keys and mouse from a PC or phone, over the USB cable or a
 * Bluetooth SPP link (the IC-705 has no USB host and no Bluetooth HID; docs/HOMEBREW.md "Keyboard and mouse").
 *
 * Hook: Icom's CI-V dispatcher FUN_2001b648 hands every command without a table entry to its NG sender with
 * "bl 0x2001afec" at 0x2001b6ec (HellMon v1-v4 used the same call). B-ICAT slot 0x30 takes command 0x12 with
 * sub-codes 0x20-0x22 and passes everything else on to Icom's NG sender unchanged:
 *   12 20 c1 c2 ...      typed characters 0x01-0x7e (0x08 backspace, 0x0d enter, 0x1b escape, other control codes =
 *                        Ctrl-letters, e.g. 0x14 Ctrl-T); reply 12 20 <n>
 *   12 21 k              a front key by Icom's key code (BICAT_KEYC_*, e.g. 09 EXIT); reply 12 21 01
 *   12 22 xh xl yh yl d  touch / mouse: x = xh<<7|xl, y = yh<<7|yl (panel 480 x 272), d 1 = down, 0 = up;
 *                        Icom's GUI sees it as a real touch (unless an app holds the full screen); reply 12 22 01
 *   12 23 n1 n2 ...      start an app by its 8.3 file name in \IC-705\Apps (ASCII, e.g. "BBIT.APP"); the running app
 *                        ends and the loader starts it, exactly as app_start() (API 12); reply 12 23 01, 00 = bad name
 *   12 24                which app is running: reply 12 24 <8.3 name, ASCII> (empty while none runs)   (API 14)
 *   12 25 dx dy b w ...  mouse, relative (API 15): groups of 4 bytes, dx/dy/wheel + 64 (signed -64..63), b = buttons
 *                        (1 left, 2 right, 4 middle); B-ICAT draws a cursor (cursor.c); reply 12 25 <groups>
 *   12 23 [name]         start app NAME.APP; with no name: stop the running app (API 16)
 *   12 2e a7..a0 n       DEV (API 16): read n (1..32) bytes at address a (8 nibbles, high first); reply 12 2e + 2n nibbles
 *                        (high, low per byte). Only RAM 0x20000000-0x209fffff and the VDC5 registers 0xfcff7000-
 *                        0xfcff8fff (read without side effects); anything else -> reply 12 2e with no data (refused)
 *   12 2d a7..a0 d..     DEV: write bytes (2 nibbles each, up to 24) to RAM only, and only with BICAT.CFG dev=1;
 *                        reply 12 2d <bytes written>
 *   12 2f                status: reply 12 2f <API> <grab> <listen>
 * All values stay below 0x80 (no FD/FE in a frame). Replies are built with Icom's own helpers (as HellMon did). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                    /* per firmware variant: ICOM_RAM_* moved in 1.41 (bicat/bind/fwaddr.py RAM) */
#include "bicat.h"
#include "bind_table_idx.h"

#define WORK   ((volatile uint8_t *)ICOM_RAM_CIV_WORK)   /* [1] command, [2] sub-command, ... (HellMon)                       */
#define REPLY  ICOM_RAM_CIV_REPLY
#define FLEN   (*(volatile uint8_t *)0x203800c5u) /* frame length from the "to" address to FD (LESSONS_LEARNED 2026-11-23) */

volatile int16_t bicat_inj_x = 9999, bicat_inj_y = 9999;  /* injected touch, read by the touch filter (input.c)           */
void bicat_input_inject(uint8_t type, uint16_t code);     /* input.c                                                    */
void bicat_mouse_rel(int dx, int dy, uint32_t buttons, int wheel);   /* cursor.c                                   */
void bicat_mouse_abs(int x, int y);

static uint8_t *reply_start(uint8_t cmd)
{
    return ((uint8_t *(*)(uint32_t, uint32_t, uint32_t))bicat_bind_addr(BIND_IDX_CIV_HDR))(REPLY, cmd, 0xff);
}
static void reply_end(uint8_t *p)
{
    uint32_t r = ((uint32_t (*)(uint8_t *))bicat_bind_addr(BIND_IDX_CIV_FD))(p);
    ((void (*)(uint32_t))bicat_bind_addr(BIND_IDX_CIV_READY))(r);
}

/* 1 = handled (reply sent), 0 = not ours: Icom's NG sender runs */
uint32_t bicat_civ(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!(c->bind_ok & BIND_G_CIV) || WORK[1] != 0x12) return 0;
    int n = (int)FLEN - 4;                                   /* bytes after the command (FLEN counts to, from, cmd, */
    if (n < 1 || n > 64) return 0;                           /* data, FD; the buffer keeps stale bytes, no FD)      */
    uint8_t sub = WORK[2];
    if (sub < 0x20 || sub > 0x30) return 0;                  /* 0x12 00-1f: HellMon's (NG on B-ICAT images)       */
    uint8_t ack = 1;
    if (sub == 0x20) {
        ack = 0;
        for (int i = 1; i < n && i < 64; i++) {
            uint8_t ch = WORK[2 + i];
            if (ch >= 0x01 && ch < 0x7f) { bicat_input_inject(BICAT_IN_CHAR, ch); ack++; }
        }
    } else if (sub == 0x21 && n >= 2) bicat_input_inject(BICAT_IN_KEY, WORK[3]);
    else if (sub == 0x22 && n >= 6) {
        int x = WORK[3] << 7 | WORK[4], y = WORK[5] << 7 | WORK[6];
        if (WORK[7] && x < 480 && y < 272) { bicat_inj_x = (int16_t)x; bicat_inj_y = (int16_t)y; }
        else { bicat_inj_x = 9999; bicat_inj_y = 9999; }
        if (x < 480 && y < 272) bicat_mouse_abs(x, y);
    } else if (sub == 0x25) {
        ack = 0;
        for (int i = 1; i + 3 < n + 1 && i + 3 <= 63; i += 4) {
            bicat_mouse_rel((int)WORK[2 + i] - 64, (int)WORK[3 + i] - 64, WORK[4 + i] & 7u, (int)WORK[5 + i] - 64);
            ack++;
        }
    } else if (sub == 0x23) {                                /* start an app: same request path as app_start()   */
        int k = 0;
        for (int i = 1; i < n && k < 12; i++) {
            uint8_t ch = WORK[2 + i];
            if (ch < 0x21 || ch > 0x7e) break;
            c->app_req[k++] = (char)ch;
        }
        if (k > 0) { for (int i = k; i < 16; i++) c->app_req[i] = 0; }
        else c->app_req[0] = 0;                              /* 12 23 with no name: stop the running app         */
        c->launch_from = 0; c->launch_pend = 0;
        c->app_stop = 1; ack = 1;
    } else if (sub == 0x2e || sub == 0x2d) {                 /* DEV link: memory read / gated write              */
        if (n < 9) return 0;
        uint32_t a = 0; for (int i = 0; i < 8; i++) a = a << 4 | (WORK[3 + i] & 15u);
        c->civ_cmds++;
        uint8_t *p = reply_start(0x12); *p++ = sub;
        if (sub == 0x2e) {
            uint32_t len = n >= 10 ? WORK[11] : 1; if (len > 32) len = 32;
            int ram = a >= 0x20000000u && a + len <= 0x20a00000u, vdc = a >= 0xfcff7000u && a + len <= 0xfcff9000u;
            if (len && (ram || vdc)) for (uint32_t i = 0; i < len; i++) { uint8_t v = ((volatile uint8_t *)a)[i]; *p++ = v >> 4; *p++ = v & 15; }
        } else {
            uint32_t k = 0;
            if (c->dev_armed) for (int i = 11; i <= n && k < 24; i += 2, k++) {        /* data WORK[11 .. n+1] */
                uint32_t t = a + k;
                if (t < 0x20000000u || t >= 0x20a00000u) break;
                *(volatile uint8_t *)t = (uint8_t)((WORK[i] & 15u) << 4 | (WORK[i + 1] & 15u));
            }
            *p++ = (uint8_t)k;
        }
        reply_end(p);
        return 1;
    } else if (sub == 0x30) {                                /* API 23: SYSMON.CSV logging, seconds (0 off); no   */
        if (n >= 3) c->sysmon_s = (uint32_t)(WORK[3] & 0x7fu) << 7 | (WORK[4] & 0x7fu);   /* data = query      */
        c->civ_cmds++;
        uint8_t *p = reply_start(0x12); *p++ = 0x30;
        *p++ = (uint8_t)(c->sysmon_s >> 7 & 0x7fu); *p++ = (uint8_t)(c->sysmon_s & 0x7fu);
        reply_end(p);
        return 1;
    } else if (sub != 0x24 && sub != 0x2f) return 0;
    c->civ_cmds++;
    uint8_t *p = reply_start(0x12);
    *p++ = sub;
    if (sub == 0x2f) { *p++ = BICAT_API_VERSION; *p++ = (uint8_t)c->in_grab; *p++ = (uint8_t)c->in_listen; }
    else if (sub == 0x24) {
        for (int i = 0; i < 12 && c->app_file[i] > 0x20 && c->app_file[i] < 0x7f; i++) *p++ = (uint8_t)c->app_file[i];
    } else *p++ = ack;
    reply_end(p);
    return 1;
}
