/* B-ICAT SD card access through Icom's file-system task (the way Icom's own updater FUN_2006dab0 does it):
 * every wrapper queues a request and returns its id; fs_wait(req, 0x46, 0) blocks this RTX task until the FS task
 * answers (0 = OK). Only from task context, never from the audio hook. Paths are "C:\\IC-705\\Apps\\NAME.APP". */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                       /* Icom addresses of this firmware variant */
#include "bind_table_idx.h"
#include "sd.h"

#define SD_MOUNTED (*(volatile uint32_t *)(0x204e7000u + 0xe8cu))   /* 1 = card mounted (ICAP checks this) */

typedef int (*fs4)(uint32_t, uint32_t, uint32_t, uint32_t);
#define FS(idx) ((fs4)bicat_bind_addr(idx))

static int fs_wait(int req)
{
    return ((int (*)(int, uint32_t, uint32_t))bicat_bind_addr(BIND_IDX_FS_WAIT))(req, 0x46, 0);
}

int sd_ready(void)
{
    return (bicat_ctl.bind_ok & BIND_G_SD) && SD_MOUNTED == 1;
}

/* Card removed or not present: every call checks first and fails cleanly (no FS request is queued for a card that
 * is not there). Errors are counted in ctl.sd_errors / ctl.sd_nocard (owner requirement 2026-11-25: a missing or
 * ejected card must never crash anything; features that need the card just report "no card"). */
static int fail(int e) { if (e == SD_E_NOCARD) bicat_ctl.sd_nocard++; else bicat_ctl.sd_errors++; return e; }

int sd_open(const char *path, uint32_t *fh)
{
    uint8_t ctx[36];
    if (!sd_ready()) return fail(SD_E_NOCARD);
    return fs_wait(FS(BIND_IDX_SD_FILE_OPEN)((uint32_t)path, 0, (uint32_t)fh, (uint32_t)ctx)) ? fail(SD_E_IO) : 0;
}

int sd_seek(uint32_t fh, uint32_t off, uint32_t whence, uint32_t *pos)
{
    if (!sd_ready()) return fail(SD_E_NOCARD);
    return fs_wait(FS(BIND_IDX_SD_FILE_SEEK)(fh, off, whence, (uint32_t)pos)) ? fail(SD_E_IO) : 0;
}

int sd_read(uint32_t fh, void *buf, uint32_t len)
{
    uint32_t got = 0;
    if (!sd_ready()) return fail(SD_E_NOCARD);
    if (fs_wait(FS(BIND_IDX_SD_FILE_READ)(fh, (uint32_t)buf, len, (uint32_t)&got))) return fail(SD_E_IO);
    if (got > len) return fail(SD_E_IO);                  /* never trust a count larger than the request          */
    return (int)got;
}

/* ---- writing (FS request 0x12; Icom's QSO recorder / screen capture use the same calls, FUN_20067860) ---- */
#define SD_O_CREATE 0x8601u      /* as Icom: binary | truncate | create | write-only (newlib/BSD flag values)      */
static int writable(void) { return sd_ready() && (bicat_ctl.bind_ok & BIND_G_SDW); }

/* create (or truncate) a file for writing; if the open fails (a missing folder gives -8 or -5), create the folder
 * and retry, as Icom does (its own wrapper FUN_200666e8 maps -5 to -8) */
static int mkdir_icom(const char *dir);
/* Credit: a file opened with truncate on a full card may be written again up to its old clusters until it is closed
 * (a settings save must not lose the file; the ICAP decoders rewrite their capture files every period): the card
 * ends no fuller than it was. Per handle, 4 at a time; set on every open for write, so a reused handle starts at 0. */
static struct { uint32_t fh, bytes; } cr[4];
static uint32_t *credit(uint32_t fh, int take)          /* the handle's slot (take: a free one if it has none)    */
{
    for (int i = 0; i < 4; i++) if (cr[i].bytes && cr[i].fh == fh) return &cr[i].bytes;
    if (take) for (int i = 0; i < 4; i++) if (!cr[i].bytes) { cr[i].fh = fh; return &cr[i].bytes; }
    return 0;
}
int sd_create(const char *path, uint32_t *fh)
{
    uint8_t ctx[36]; uint32_t cb = 0;
    if (!sd_ready()) return fail(SD_E_NOCARD);
    if (!writable()) return fail(SD_E_IO);
    if (sd_room(0)) {                                     /* card full: only an existing file may be opened, because */
        uint32_t t, sz = 0;                               /* truncating it gives space back (BACKUP empties its files */
        if (sd_open(path, &t)) return SD_E_FULL;          /* this way); a new file is refused                         */
        sd_seek(t, 0, 2, &sz); sd_close(t);
        cb = (sz + 32767u) & ~32767u;                     /* its clusters (32 KiB), in bytes                          */
    }
    int r = fs_wait(FS(BIND_IDX_SD_FILE_OPEN)((uint32_t)path, SD_O_CREATE, (uint32_t)fh, (uint32_t)ctx));
    if (r) {                                              /* -8 or -5 (seen 2026-12-06 for a missing folder): make it */
        char dir[64]; int n = 0, last = -1;
        for (; path[n] && n < 63; n++) { dir[n] = path[n]; if (path[n] == '\\') last = n; }
        if (last <= 0) return fail(SD_E_IO);
        dir[last] = 0;
        if (mkdir_icom(dir)) return fail(SD_E_IO);
        r = fs_wait(FS(BIND_IDX_SD_FILE_OPEN)((uint32_t)path, SD_O_CREATE, (uint32_t)fh, (uint32_t)ctx));
    }
    bicat_ctl.sd_last_create = (uint32_t)r;
    if (r) return fail(SD_E_IO);
    { uint32_t *c = credit(*fh, cb != 0); if (c) *c = cb; }
    if (bicat_ctl.sd_full || bicat_ctl.sd_free < bicat_ctl.sd_used + bicat_ctl.sd_reserve * 2u)
        bicat_ctl.sd_ref_ms -= 60000u;                    /* tight: count what the truncation freed at the next write */
    return 0;
}

/* make a folder the way Icom's own folder set-up does (705E140 FUN_200669c4 -> FUN_200664b8): FS request 1,
 * FUN_201f2450(path, 0, zeroed 36-byte context), dir = full path of the new folder. 2026-12-06: until then this called
 * FUN_201f28f0, which is FS request 0x0E - it sets an existing entry's attributes from a 0x34-byte block (0 on an
 * existing folder, -5 on a missing one), so no folder was ever made (LOGS, BACKUP). Found with GDB on emulator 19. */
static int mkdir_icom(const char *dir)
{
    uint8_t ctx[36];
    for (int i = 0; i < 36; i++) ctx[i] = 0;
    return fs_wait(FS(BIND_IDX_SD_MKDIR)((uint32_t)dir, 0, (uint32_t)ctx, 0));
}

/* append (API 10): open for writing without truncating (created if missing), positioned at the end.
 * 0x8201 = binary | create | write-only; then seek to the end (whence 2). */
#define SD_O_APPEND 0x8201u
int sd_append(const char *path, uint32_t *fh, uint32_t *size)
{
    uint8_t ctx[36]; uint32_t pos = 0;
    if (!sd_ready()) return fail(SD_E_NOCARD);
    if (!writable()) return fail(SD_E_IO);
    if (sd_room(4096)) return SD_E_FULL;                  /* room for whole records (logs append < 4 KB per open) */
    int r = fs_wait(FS(BIND_IDX_SD_FILE_OPEN)((uint32_t)path, SD_O_APPEND, (uint32_t)fh, (uint32_t)ctx));
    if (r) {                                                  /* any failure: the folder may be missing (the code
                                                               differs from create's -8); make it, retry once    */
        char dir[64]; int n = 0, last = -1;
        for (; path[n] && n < 63; n++) { dir[n] = path[n]; if (path[n] == '\\') last = n; }
        if (last <= 0) return fail(SD_E_IO);
        dir[last] = 0;
        if (mkdir_icom(dir)) return fail(SD_E_IO);
        r = fs_wait(FS(BIND_IDX_SD_FILE_OPEN)((uint32_t)path, SD_O_APPEND, (uint32_t)fh, (uint32_t)ctx));
    }
    bicat_ctl.sd_last_create = (uint32_t)r;
    if (r) return fail(SD_E_IO);
    { uint32_t *c = credit(*fh, 0); if (c) *c = 0; }      /* a reused handle of a file never closed: no credit  */
    if (fs_wait(FS(BIND_IDX_SD_FILE_SEEK)(*fh, 0, 2, (uint32_t)&pos))) { sd_close(*fh); return fail(SD_E_IO); }
    if (size) *size = pos;
    return 0;
}

/* directory listing (API 12): FS requests 6 open / 9 read / 7 close (FUN_201f2608/2738/2660). Entry (0x34 bytes,
 * from Icom's own readers FUN_200645ac / FUN_20064300): +0x08 name buffer, +0x0c name buffer size in / length out,
 * +0x0e type, +0x14 size, +0x18 created, +0x1c modified (seconds, Icom's clock base), +0x24 attributes, +0x2c cursor in (= +0x30 of the previous entry). */
int sd_dir_list(const char *path, int (*cb)(void *u, const char *name, uint32_t size, uint32_t mtime, uint8_t attr), void *u)
{
    uint8_t ctx[36]; uint32_t dh = 0; int n = 0;
    if (!sd_ready()) return fail(SD_E_NOCARD);
    if (fs_wait(FS(BIND_IDX_SD_DIR_OPEN)((uint32_t)path, (uint32_t)&dh, (uint32_t)ctx, 0))) return fail(SD_E_IO);
    uint32_t cur = 0;                                         /* +0x2c in = +0x30 of the previous entry (cursor) */
    for (int guard = 0; guard < 400; guard++) {
        uint32_t e[13]; char nm[32];
        for (int i = 0; i < 13; i++) e[i] = 0;
        for (int i = 0; i < 32; i++) nm[i] = 0;
        e[2] = (uint32_t)nm; ((uint16_t *)e)[6] = 28; e[11] = cur;
        if (fs_wait(FS(BIND_IDX_SD_DIR_READ)(dh, (uint32_t)e, 0, 0))) break;
        cur = e[12];
        n++;
        if (cb(u, nm, e[5], e[7], (uint8_t)e[9])) break;
    }
    fs_wait(FS(BIND_IDX_SD_DIR_CLOSE)(dh, 0, 0, 0));
    return n;
}

uint32_t bicat_ms(void);
void bicat_stats_sd(uint32_t bytes, uint32_t ms, int err);
int sd_write(uint32_t fh, const void *buf, uint32_t len)
{
    uint32_t done = 0;
    if (!sd_ready()) return fail(SD_E_NOCARD);
    if (!writable()) return fail(SD_E_IO);
    uint32_t *c = credit(fh, 0);
    if (c && len <= *c) *c -= len;                          /* rewriting what a truncate just freed (sd_create)     */
    else if (sd_room(len)) return SD_E_FULL;              /* nothing written: the file stays as it was            */
    uint32_t t0 = bicat_ms();
    int e = fs_wait(FS(BIND_IDX_SD_FILE_WRITE)(fh, (uint32_t)buf, len, (uint32_t)&done));
    bicat_stats_sd(e ? 0 : done, bicat_ms() - t0, e);                     /* API 22: SD timing (stats.c)          */
    if (e || done > len) {                                /* the card filled under us (Icom wrote too)? look again */
        bicat_ctl.sd_ref_ms -= 60000u;
        return sd_room(0x10000u) ? SD_E_FULL : fail(SD_E_IO);
    }
    bicat_ctl.sd_written += done;
    bicat_ctl.sd_used += (done + 511u) >> 9;
    return (int)done;
}

void sd_close(uint32_t fh)
{
    uint32_t *c = credit(fh, 0); if (c) *c = 0;           /* unused credit goes back to the card                 */
    if (!sd_ready()) return;                              /* card gone: Icom's FS drops its handles on removal    */
    fs_wait(FS(BIND_IDX_SD_FILE_CLOSE)(fh, 0, 0, 0));
}

/* read exactly len bytes (in 16 KB requests, like ICAP); returns 0 or <0 */
int sd_read_all(uint32_t fh, void *buf, uint32_t len)
{
    uint8_t *p = buf;
    while (len) {
        uint32_t n = len > 0x4000 ? 0x4000 : len;
        int r = sd_read(fh, p, n);
        if (r != (int)n) return r < 0 ? r : SD_E_SHORT;
        p += n; len -= n;
    }
    return 0;
}

/* ---- card-full protection (docs/CARD_FULL.md) ----
 * Icom keeps the card's free space in RAM: FUN_20065240(drive) sends FS request 0x17 (the mounted drives, 128 bytes
 * each: +0x54 cluster bytes, +0x58 clusters, +0x60 free clusters) and stores free / total in 512-byte blocks at
 * 0x203802bc + 0x40 / + 0x44. Icom's own writers read that copy before they write (QSO recorder start 0x200ba73c:
 * "< 2 blocks" is card full; file writer FUN_20067860 compares it with the file size); SET > SD Card Info shows it.
 * Icom refreshes it only at mount, format and a few events of its own, so after B-ICAT has written it is too high.
 * B-ICAT calls the same function: its own figure is fresh and Icom's checks see the truth again.
 * Between refreshes B-ICAT counts what it wrote (rounded up to blocks) and keeps a cluster of slack per write. */
#define ICOM_FREE  (*(volatile const uint32_t *)0x203802fcu)
#define ICOM_TOTAL (*(volatile const uint32_t *)0x20380300u)
#define SLACK  64u                  /* one FAT32 cluster (32 KiB) the FS may take beyond the bytes written          */
#define RESUME 512u                 /* after a refusal, writing resumes only with 256 KiB more room (no flapping)   */
void rt_builtin_open(uint32_t id);
static int space_known(void)        /* SDF bound, and the function still stores where we read (its literal pool)    */
{
    return (bicat_ctl.bind_ok & BIND_G_SDF) && *(volatile const uint32_t *)ICOM_LIT_FS_CTX == 0x203802bcu;
}
static void refresh(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    int r = ((int (*)(int))bicat_bind_addr(BIND_IDX_SD_SPACE))(0);
    c->sd_ref_ms = bicat_ms(); c->sd_refreshes++; c->sd_used = 0;
    c->sd_free = ICOM_FREE; c->sd_total = r ? 0u : ICOM_TOTAL;           /* request failed: no figure            */
    uint32_t q = c->sd_total / 100u; c->sd_reserve = q > 8192u ? q : 8192u;
}
int sd_room(uint32_t len)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!space_known() || !sd_ready()) return 0;                          /* other firmware: unguarded, as before */
    uint32_t need = (len + 511u) / 512u + SLACK + (c->sd_full ? RESUME : 0u), age = bicat_ms() - c->sd_ref_ms;
    uint32_t f = c->sd_free > c->sd_used ? c->sd_free - c->sd_used : 0u;
    if (!c->sd_refreshes || age > 10000u || (f < c->sd_reserve + need && age > 1000u)) {
        refresh();
        f = c->sd_free;
    }
    if (c->sd_total < 2048u || f >= c->sd_reserve + need) { c->sd_full = 0; return 0; }   /* room: (resumed)    */
    c->sd_refused++;
    if (!c->sd_full) { c->sd_full = 1; if (!c->bi_screen) rt_builtin_open(6); }   /* one notice per full spell     */
    return SD_E_FULL;
}
void sd_truncate(const char *path)
{
    uint32_t t;
    if (!sd_create(path, &t)) sd_close(t);
}
void sd_space_tick(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    extern volatile uint32_t bicat_tx_active;
    if (space_known() && sd_ready() && !bicat_tx_active && (!c->sd_refreshes || bicat_ms() - c->sd_ref_ms > 30000u)) {
        refresh();
        if (c->sd_full && c->sd_total >= 2048u && c->sd_free >= c->sd_reserve + SLACK + RESUME) c->sd_full = 0;
    }
}
