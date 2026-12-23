/* B-ICAT read-only storage service, API 29 (raw_read): what BACKUP.APP needs to copy the radio's own storage to the
 * SD card. Design and evidence: docs/rewrite/backup/DESIGN.md. READ ONLY: nothing here writes flash or EEPROM.
 *
 *   dev 0 BICAT_RAW_FLASH   IC704 (IS25LP128F, 16 MiB) through SPIBSC0's memory-mapped read window at 0x18000000,
 *                           the way Icom's own code reads it (705E140 FUN_200693b0 compares flash at 0x18fc0000 with
 *                           memcmp). Icom leaves read mode only inside its flash writer (enter: FUN_200692f8 remaps
 *                           0x18000000-0x1BFFFFFF to "no access" (AP 00, XN) with IRQs off, then sets CMNCR.MD; leave:
 *                           FUN_20068f50 clears MD, reconfigures, then restores the read-only mapping (AP2:AP = 111)
 *                           with IRQs off; attributes built by FUN_20124c54). Each 1 KiB piece is copied with IRQs
 *                           off, and only when the translation entry for 0x18000000 is that readable section AND
 *                           CMNCR.MD = 0: on one core nothing can then switch the controller mid-copy. Otherwise the
 *                           piece waits (BUSY after ~2 s). Emulator, normal running: entry 0x1808dc06, CMNCR 0x017f7320.
 *   dev 1 BICAT_RAW_EEPROM  the settings EEPROM (two GT24C1024, 2 x 128 KiB) in Icom's logical address space
 *                           0..0x3FFFF, through Icom's own EEPROM request block at 0x20399f78 (state 1 = read, addr,
 *                           buffer, length). Icom's main task serves it once per loop (FUN_2005e8cc -> FUN_2005e3d8,
 *                           the read routine its settings code uses), so the read is serialised with every EEPROM
 *                           access Icom makes. Only state 1 (read) is ever posted.
 *   dev 2 BICAT_RAW_POWER   struct bicat_power: Icom's power source, its low-voltage flag, the battery voltage
 *                           (FUN_2000c330, 10 mV units) and the raw DC-in sense value.
 * Built Thumb -Os (cold code; the code gap is nearly full). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                    /* per firmware variant: ICOM_RAM_* moved in 1.41 (bicat/bind/fwaddr.py RAM) */
#include "bicat.h"
#include "bind_table_idx.h"

uint32_t bicat_os_delay(uint32_t ms);

#define XIP        0x18000000u
#define CMNCR      (*(volatile uint32_t *)0x3FEFA000u)   /* SPIBSC0 (R01UH0403 Table 17.2); MD = bit 31          */
#define MBOX       ((volatile uint32_t *)0x20399f78u)    /* Icom's EEPROM request block (FUN_2005e8cc)           */
#define PWR        ((volatile uint8_t *)ICOM_RAM_PWR_STATE)     /* Icom's power state (FUN_2000c6cc, FUN_2000d448)      */
#define DC_RAW     (*(volatile uint16_t *)0x203e1dd2u)   /* sub-CPU DC-in sense (0x203e1d30 + 0xa2, FUN_200b56c0) */

static int flash_piece(uint32_t off, uint32_t *dst, uint32_t n)
{
    uint32_t l1, cpsr, ok;
    __asm__ volatile("mrc p15, 0, %0, c2, c0, 0" : "=r"(l1));
    volatile uint32_t *d = (volatile uint32_t *)((l1 & ~0x3fffu) + (XIP >> 20) * 4u);
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(cpsr) :: "memory");
    ok = (*d & 0xfff00c03u) == (XIP | 0xc00u | 2u) && !(CMNCR >> 31);   /* section at 0x18000000, AP[1:0] = 11 */
    if (ok) { const volatile uint32_t *s = (const volatile uint32_t *)(XIP + off); for (n >>= 2; n; n--) *dst++ = *s++; }
    if (!(cpsr & 0x80u)) __asm__ volatile("cpsie i" ::: "memory");   /* IRQs back on only if they were on */
    return ok;
}

int rt_raw_read(uint32_t dev, uint32_t off, void *buf, uint32_t len)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!buf) return ICAP_E_ARG;
    if (dev == BICAT_RAW_FLASH) {
        if ((off | len | (uint32_t)buf) & 3u || len > 0x10000u || off >= BICAT_RAW_FLASH_SIZE || len > BICAT_RAW_FLASH_SIZE - off) return ICAP_E_ARG;
        for (uint32_t done = 0, tries = 0; done < len; ) {
            uint32_t n = len - done > 1024u ? 1024u : len - done;
            if (flash_piece(off + done, (uint32_t *)((uint8_t *)buf + done), n)) { done += n; tries = 0; continue; }
            if (++tries > 200u) return ICAP_E_BUSY;                 /* Icom is writing flash (~2 s): try later   */
            bicat_os_delay(10);
        }
        return (int)len;
    }
    if (dev == BICAT_RAW_EEPROM) {
        if (!(c->bind_ok & BIND_G_EE)) return ICAP_E_NOSYS;
        if (!len || len > 4096u || off >= BICAT_RAW_EEPROM_SIZE || len > BICAT_RAW_EEPROM_SIZE - off) return ICAP_E_ARG;
        int t = 0;
        while ((MBOX[0] & 0xffu) && t++ < 400) bicat_os_delay(5);  /* someone else's request still pending        */
        if (MBOX[0] & 0xffu) return ICAP_E_BUSY;
        MBOX[1] = off; MBOX[2] = (uint32_t)buf; MBOX[3] = len;
        __asm__ volatile("dsb" ::: "memory");
        *(volatile uint8_t *)MBOX = 1;                              /* 1 = read; never anything else             */
        for (t = 0; (MBOX[0] & 0xffu) && t < 1000; t++) bicat_os_delay(5);
        return (MBOX[0] & 0xffu) ? ICAP_E_BUSY : (int)len;          /* the main task did not get to it in 5 s     */
    }
    if (dev == BICAT_RAW_POWER) {
        struct bicat_power *p = buf;
        if (len < sizeof *p) return ICAP_E_ARG;
        p->source = PWR[0x34] == 2 ? 1 : PWR[7] == 5 ? 2 : 0;
        p->low = PWR[0x1a];
        p->batt_10mv = (c->bind_ok & BIND_G_PWR) && p->source == 1 ? ((uint16_t (*)(void))bicat_bind_addr(BIND_IDX_BATT_10MV))() : 0;
        p->dc_raw = DC_RAW;
        return (int)sizeof *p;
    }
    return ICAP_E_ARG;
}

/* API 29: icap_open("BACKUP\\<folder>\\<file>") opens below \IC-705\BACKUP (not the Apps folder), one or two levels,
 * every segment 1..15 characters, read, write or append. Called first by svc.c s_f_open: 0 = not a BACKUP name,
 * > 0 = the full path's length (path[] filled), < 0 = refused. sd_create() makes the leaf folder; write a file in
 * BACKUP\ first so that BACKUP itself exists. */
int rt_backup_path(const char *name, char *path)
{
    static const char P[] = "C:\\IC-705\\BACKUP\\";
    int n = 0, sl = 0, seg = 0;
    if (!name) return 0;
    for (int i = 0; i < 6; i++) if ((name[i] | 32) != "backup"[i]) return 0;
    if (name[6] != '\\' && name[6] != '/') return 0;
    for (; P[n]; n++) path[n] = P[n];
    for (name += 7; *name; name++) {
        char ch = *name == '/' ? '\\' : *name;
        if (ch == '\\') { if (++sl > 1 || !seg) return ICAP_E_NAME; seg = 0; }
        else if (++seg > 15 || ch == ':' || ch == '*' || ch == '?') return ICAP_E_NAME;
        if (n >= 47) return ICAP_E_NAME;
        path[n++] = ch;
    }
    if (!seg) return ICAP_E_NAME;
    path[n] = 0;
    return n;
}
