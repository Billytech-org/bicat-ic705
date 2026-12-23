/* B-ICAT recording service (API 6): apps append bytes to a RAM ring without ever waiting for the SD card; B-ICAT's own
 * task flushes the ring to the file in chunks (>= 4 KB, at the latest every 2 s, and on close). One writer for
 * recordings, so app real-time code (receive, decode, transmit) never touches the card (docs/SIZE_AND_STORAGE.md 4c).
 * Single producer (the app task) / single consumer (the B-ICAT task): data before index, no locks. Original code. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "sd.h"
#include "bind_table_idx.h"

#define REC_LEN 4096u                      /* power of two                                                      */
#define REC_CHUNK 4096u
static uint8_t ring[REC_LEN];
static volatile uint32_t wr, rd;
static volatile uint8_t active, close_req;
static uint32_t fh, last_flush;

static uint32_t now(void) { return (uint32_t)(((uint64_t)bicat_ctl.in_samples) / 48u); }   /* ms, from the 48 kHz audio clock */

/* app task: create the file (this call blocks until Icom's FS task answers) */
int rt_rec_open(const char *name)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (active) return -16;                                  /* ICAP_E_BUSY-like: one recording at a time          */
    char path[48]; int n = 0;
    for (const char *s = SD_APPS_DIR; *s; ) path[n++] = *s++;
    for (int i = 0; name && name[i] && i < 12; i++) { if (name[i] == '\\' || name[i] == '/') return -3; path[n++] = name[i]; }
    path[n] = 0;
    int r = sd_create(path, &fh);
    if (r) { c->rec_errors++; return r == SD_E_FULL ? -13 : -5; }   /* -13 = ICAP_E_FULL (card full, API 30)     */
    for (int i = 0; i < 48; i++) SD_PATHS[4][i] = path[i];   /* to empty it if the card fills (sd_truncate)      */
    wr = rd = 0; close_req = 0; last_flush = now(); active = 1;
    c->rec_files++;
    return 0;
}
/* app task, any time: bytes taken (all or nothing per call, so records never split); 0 = ring full (counted) */
int rt_rec_write(const void *buf, uint32_t len)
{
    if (!active || close_req) return -1;
    if (len > REC_LEN - (wr - rd)) { bicat_ctl.rec_dropped += len; return 0; }
    const uint8_t *s = buf;
    for (uint32_t i = 0; i < len; i++) ring[(wr + i) & (REC_LEN - 1)] = s[i];
    wr += len;
    return (int)len;
}
void rt_rec_close(void) { if (active) close_req = 1; }       /* the task flushes the rest and closes               */

/* B-ICAT task, every 50 ms */
void bicat_rec_task(struct bicat_ctl *c)
{
    if (!active) return;
    uint32_t fill = wr - rd, t = now();
    if (!(fill >= REC_CHUNK || (fill && t - last_flush >= 2000u) || close_req)) return;
    while (fill) {                                            /* contiguous pieces of the ring                       */
        uint32_t off = rd & (REC_LEN - 1), n = REC_LEN - off;
        if (n > fill) n = fill;
        int w = sd_write(fh, ring + off, n);
        if (w != (int)n) {                                    /* card gone / full: stop cleanly                 */
            c->rec_errors++; active = 0; sd_close(fh);
            if (w == SD_E_FULL || w >= 0) sd_truncate(SD_PATHS[4]);   /* full: no half-written recording remains   */
            return;
        }
        rd += n; fill -= n; c->rec_bytes += n;
    }
    last_flush = t;
    if (close_req) { sd_close(fh); active = 0; close_req = 0; }
}
/* app ended: whatever it recorded is still flushed and the file closed (by the next task passes) */
void bicat_rec_app_ended(void) { rt_rec_close(); }
int  bicat_rec_busy(void) { return active; }

/* ---- Icom QSO recorder pause (API 7; owner's decision: in FRNK mode Icom's recorder is paused, with a notice) ---- */
int rt_icomrec_pause(uint32_t on)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!(c->bind_ok & BIND_G_REC)) return -1;               /* other firmware: not offered                       */
    c->icomrec_pause = on ? 1u : 0u;                          /* the start hook reads this                         */
    return 0;
}
/* B-ICAT task: while paused, a running recording (started before the pause) is stopped with Icom's own function */
void bicat_icomrec_task(struct bicat_ctl *c)
{
    if (!c->icomrec_pause || !(c->bind_ok & BIND_G_REC)) return;
    static uint32_t last;
    uint32_t t = now();
    if (t - last < 2000u) return;                             /* one attempt per 2 s at most                         */
    if (((int (*)(int))bicat_bind_addr(BIND_IDX_ICOM_REC_ACTIVE))(0)) {
        /* exactly what the menu's <<REC Stop>> does (FUN_200fb1b8): the stop, then the "recorder on" byte that
         * FUN_200baf34 reports (0x203eaa49 + 0x6ab, main receiver) */
        ((void (*)(int))bicat_bind_addr(BIND_IDX_ICOM_REC_STOP))(0);
        *(volatile uint8_t *)(0x203eaa49u + 0x6abu) = 0;
        c->icomrec_stops++;
        last = t;
    }
}
