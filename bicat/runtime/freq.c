/* Tuning from B-ICAT's own screens (BAND button of the decoder views, digi.c). Apps still cannot change the frequency
 * (docs/APP_RULES.md): only B-ICAT, at the operator's touch.
 *
 * Done the way Icom's CI-V 05 handler (FUN_200233ac) does it: the five BCD bytes (LSB first, as in the CI-V frame)
 * go to the data part of Icom's CI-V frame buffer (literal 0x2001da80 -> 0x203892da), then
 *     FUN_2001d4e4(receiver 0, number of bytes 5, flag, 2)          flag = bit 0 of *(literal 0x200228d8 -> 0x203ebc2e)
 * The routine copies the bytes from that buffer itself; its second argument is a COUNT, not a pointer (passing a
 * pointer there smashed B-ICAT's stack, 2026-11-29). Bound and checked: bind group TUNE plus both literals; another
 * firmware -> the button does nothing. Main receiver only; never while transmitting. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bind_table_idx.h"
#include "icom_addr.h"                    /* per firmware variant (E140 addresses in the comments) */

extern volatile uint32_t bicat_tx_active;
#define LIT_FRAME (*(volatile uint32_t *)ICOM_LIT_CIV_FRAME)
#define LIT_FLAG  (*(volatile uint32_t *)ICOM_LIT_CIV_FLAG)

int bicat_set_freq(uint32_t hz)
{
    if (!(bicat_ctl.bind_ok & BIND_G_TUNE) || LIT_FRAME != ICOM_RAM_CIV_FRAME || LIT_FLAG != 0x203ebc2eu) return -1;
    if (hz < 30000u || hz > 470000000u || bicat_tx_active || (*(volatile uint8_t *)0x203806f4u & 0xa0u)) return -1;
    volatile uint8_t *d = (volatile uint8_t *)ICOM_RAM_CIV_FRAME;
    uint8_t keep[5];
    uint32_t v = hz;
    for (int i = 0; i < 5; i++) {
        keep[i] = d[i];
        uint32_t lo = v % 10u; v /= 10u; uint32_t hi = v % 10u; v /= 10u;
        d[i] = (uint8_t)(hi << 4 | lo);
    }
    uint32_t flag = *(volatile uint8_t *)0x203ebc2eu & 1u;
    int r = (int)((uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t))bicat_bind_addr(BIND_IDX_CIV_SET_FREQ))(0, 5, flag, 2);
    for (int i = 0; i < 5; i++) d[i] = keep[i];                 /* leave Icom's last frame as it was                */
    return r;
}

/* Any CI-V "set" command run inside the radio, at the operator's touch on B-ICAT's own controls (filter, PBT, width;
 * owner's A7). Icom's tables (docs/BICAT.md): entry 0x202daa00 + cmd * 8 = (code, sub-command list); code & 0xff = the
 * first handler record (0x202dab48 + index * 16, word 1 = set handler), bit 8 = sub-commands, one record each in
 * list order. Every set handler takes the number of bytes after the command and reads the frame buffer 0x203892d8
 * ([1] command, [2] sub-command, data after). Nothing is sent back on the CI-V port (the dispatcher is not involved). */
typedef int (*civ_fn)(uint32_t);
static civ_fn civ_handler(uint8_t cmd, int sub)
{
    const volatile uint32_t *e = (const volatile uint32_t *)(ICOM_CIV_CMD_TABLE + cmd * 8u);
    uint32_t code = e[0], idx = code & 0xffu;
    if (sub >= 0) {
        const volatile uint8_t *l = (const volatile uint8_t *)e[1];
        if (!(code & 0x100u) || (uint32_t)l < 0x20005000u || (uint32_t)l > 0x20400000u) return 0;
        int k = 0; while (k < 40 && l[k] != 0xfdu && l[k] != (uint8_t)sub) k++;
        if (k >= 40 || l[k] != (uint8_t)sub) return 0;
        idx += (uint32_t)k;
    } else if (code & 0x100u) return 0;
    uint32_t h = *(const volatile uint32_t *)(ICOM_CIV_HANDLER_RECS + idx * 16u + 4u);
    return h >= 0x20005000u && h < 0x20300000u ? (civ_fn)h : 0;
}
static int civ_run(uint8_t cmd, int sub, const uint8_t *d, int n, uint32_t cnt)
{
    if (!(bicat_ctl.bind_ok & BIND_G_TUNE) || LIT_FRAME != ICOM_RAM_CIV_FRAME || n < 0 || n > 12) return -1;
    civ_fn h = civ_handler(cmd, sub); if (!h) return -1;
    volatile uint8_t *f = (volatile uint8_t *)ICOM_RAM_CIV_WORK;
    uint8_t keep[16]; int o = sub >= 0 ? 3 : 2;
    for (int i = 0; i < o + n; i++) keep[i] = f[i];
    f[1] = cmd; if (sub >= 0) f[2] = (uint8_t)sub;
    for (int i = 0; i < n; i++) f[o + i] = d[i];
    int r = h(cnt);
    for (int i = 0; i < o + n; i++) f[i] = keep[i];
    return r;
}
int bicat_civ_set(uint8_t cmd, int sub, const uint8_t *d, int n)
{
    if (bicat_tx_active || (*(volatile uint8_t *)0x203806f4u & 0xa0u)) return -1;
    return civ_run(cmd, sub, d, n, (uint32_t)(n + (sub >= 0)));
}
/* API 34 window service (scopeal.c): Icom's own scope setters (27 14 mode, 27 1e fixed edges, up to 12 data bytes),
 * also while transmitting: the user's scope settings are put back when a transmission starts. The scope moves no RF.
 * The 27 handlers count the data bytes AFTER the sub-command (27 1e: "cmp r4, #0xc", E 0x20023b40): n, not n + 1.
 * Returns the handler's result: 0 = FB, 2 = NG. */
int bicat_civ_scope(int sub, const uint8_t *d, int n) { return civ_run(0x27, sub, d, n, (uint32_t)n); }
/* API 35 (miclisten.c): 1A 05 <item hi> <item lo> <value>. Icom's 1A 05 handler (E 0x20021c74 -> 0x200203b8) also counts
 * the bytes after the sub-command (value length = count - 2): with n + 1 it read a 2-byte value and did nothing (found on
 * the emulator: the routing never re-ran). Never while transmitting. */
int bicat_civ_set1a05(const uint8_t *d, int n)
{
    if (bicat_tx_active || (*(volatile uint8_t *)0x203806f4u & 0xa0u)) return -1;
    return civ_run(0x1a, 0x05, d, n, (uint32_t)n);
}
