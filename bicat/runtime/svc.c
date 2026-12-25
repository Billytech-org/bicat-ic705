/* B-ICAT service table: ICAP ABI 3 (sdk/icap.h, unchanged layout) followed by the B-ICAT extensions (sdk/bicat.h).
 * M3 implements what decoder/monitor apps need: text, time, audio at 8/24/48 kHz, read-only files, stop request.
 * Everything else returns ICAP_E_NOSYS (or 0 where the SDK expects a count), so apps degrade instead of crashing. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                       /* Icom addresses of this firmware variant */
#include "bicat.h"
#include "sd.h"
#include "gfx.h"
int  bicat_digi_vopen(const char *name, int mode);
int  bicat_digi_vread(int fd, void *b, uint32_t n);
int  bicat_digi_vwrite(int fd, const void *b, uint32_t n);
int  bicat_digi_vclose(int fd);
void bicat_digi_decode_line(const char *s);
int  bicat_digi_tx_allowed(void);
int  bicat_digi_grant_pending(void);
int  bicat_digi_on(void);
int  bicat_digi_tx_begin(void);
int  bicat_digi_tx_write(const int16_t *b, int n);
void bicat_digi_tx_end(void);
extern volatile uint32_t bicat_tx_active;

volatile uint32_t bicat_con_gen;
static uint32_t con_next;                       /* print(): next line to write                               */

int bicat_probe_impl(uint32_t feature, struct bicat_cap *out);
extern uint32_t bicat_app_image;
#define C (&bicat_ctl)
#define CALL() (C->svc_calls++)

static void put_line(int line, const char *s)
{
    if (line < 0 || line >= CON_LINES) return;
    int i = 0;
    if (s) for (; s[i] && s[i] != '\n' && i < CON_COLS; i++) bicat_con[line][i] = s[i];
    bicat_con[line][i] = 0;
    bicat_con_gen++;
}

static void s_set_line(int line, const char *s) { CALL(); put_line(line, s); }
static void s_clear(void) { CALL(); for (int i = 0; i < CON_LINES; i++) bicat_con[i][0] = 0; con_next = 0; bicat_con_gen++; }
static void s_print(const char *s)
{
    CALL();
    if (con_next >= CON_LINES) {                                  /* scroll                                  */
        for (int i = 1; i < CON_LINES; i++)
            for (int k = 0; k <= CON_COLS; k++) bicat_con[i - 1][k] = bicat_con[i][k];
        con_next = CON_LINES - 1;
    }
    put_line((int)con_next++, s);
}

/* ---- files: app folder, 4 handles; read (existing file) or write (create/truncate, since 2026-11-26) ---- */
static uint32_t fh_tab[4]; static uint8_t fh_used[4], fh_wr[4];
static const void *const gfx_tab_[BICAT_GFX_N] = {                  /* API 26: order = BICAT_GFX_* */
    (const void *)gfx_from_argb8888, (const void *)gfx_fill, (const void *)gfx_blend_px, (const void *)gfx_frame,
    (const void *)gfx_hline, (const void *)gfx_vline, (const void *)gfx_line, (const void *)gfx_text, (const void *)gfx_text_w,
    (const void *)gfx_bic_info, (const void *)gfx_bic_draw, (const void *)gfx_utoa };
int rt_backup_path(const char *name, char *path);
int rt_raw_read(uint32_t dev, uint32_t off, void *buf, uint32_t len);
static int is_maps(const char *d) { return (d[0] | 32) == 'm' && (d[1] | 32) == 'a' && (d[2] | 32) == 'p' && (d[3] | 32) == 's'; }
static int s_f_open(const char *name, int mode)
{
    CALL();
    if (name && name[0] == '@') return bicat_digi_vopen(name, mode);   /* ICAP loader virtual files (digi.c) */
    int m = mode & 0x0F;
    if (m != ICAP_O_READ && m != ICAP_O_WRITE) return ICAP_E_ARG;
    int app = (mode & BICAT_O_APPEND) && m == ICAP_O_WRITE;         /* API 10: append                           */
    if (mode & ~(0x0F | BICAT_O_APPEND)) return ICAP_E_NOSYS;                         /* ROOT / RADIO folders: not offered (yet)  */
    char path[48]; int n = rt_backup_path(name, path);         /* API 29: BACKUP\\<folder>\\<file> (backup.c) */
    if (n < 0) return n;
    if (n) name = 0; else for (const char *s = SD_APPS_DIR; *s; ) path[n++] = *s++;
    if (name && (name[0] | 32) == 'l' && (name[1] | 32) == 'o' && (name[2] | 32) == 'g' && (name[3] | 32) == 's' &&
        (name[4] == '\\' || name[4] == '/')) {                    /* API 13: the LOGS folder (one level)        */
        for (const char *s = "LOGS\\"; *s; ) path[n++] = *s++;
        name += 5;
    }
    int maps = name && is_maps(name) && (name[4] == '\\' || name[4] == '/');
    if (maps) {                                                   /* API 25: MAPS\<folder>\<8.3>, read-only (map packs) */
        if (m != ICAP_O_READ) return ICAP_E_PERM;
        int sl = 0, seg = 0;
        for (int i = 0; name[i]; i++) {
            char c = name[i]; if (c == '/') c = '\\';
            if (c == '\\') { if (++sl > 2 || seg == 0) return ICAP_E_NAME; seg = 0; } else if (++seg > 12 || c == ':') return ICAP_E_NAME;
            if (n >= (int)sizeof path - 1) return ICAP_E_NAME;
            path[n++] = c;
        }
        if (sl != 2 || seg == 0) return ICAP_E_NAME;
        name = 0;
    }
    for (int i = 0; name && name[i] && i < 12; i++) { if (name[i] == '\\' || name[i] == '/') return ICAP_E_NAME; path[n++] = name[i]; }
    path[n] = 0;
    for (int fd = 0; fd < 4; fd++) if (!fh_used[fd]) {
        int r = app ? sd_append(path, &fh_tab[fd], 0) : m == ICAP_O_WRITE ? sd_create(path, &fh_tab[fd]) : sd_open(path, &fh_tab[fd]);
        if (r) return r == SD_E_FULL ? ICAP_E_FULL : ICAP_E_IO;
        fh_used[fd] = 1; fh_wr[fd] = (uint8_t)(app ? 2 : m == ICAP_O_WRITE);   /* 1 truncate, 2 append, 3 spoiled */
        if (fh_wr[fd] == 1) for (int i = 0; i < 48; i++) SD_PATHS[fd][i] = path[i];   /* to empty it after a refusal */
        return fd;
    }
    return ICAP_E_NOFD;
}
static int s_f_read(int fd, void *buf, uint32_t len)
{
    CALL();
    if (fd >= 4 && fd < 8) return buf ? bicat_digi_vread(fd, buf, len) : ICAP_E_ARG;
    if (fd < 0 || fd > 3 || !fh_used[fd]) return ICAP_E_ARG;
    int r = sd_read(fh_tab[fd], buf, len);
    if (r == SD_E_NOCARD) { fh_used[fd] = 0; return ICAP_E_IO; }   /* card gone: the handle is dead, free the slot */
    return r < 0 ? ICAP_E_IO : r;
}
static int s_f_write(int fd, const void *b, uint32_t l)
{
    CALL();
    if (fd >= 4 && fd < 8) return b ? bicat_digi_vwrite(fd, b, l) : ICAP_E_ARG;
    if (fd < 0 || fd > 3 || !fh_used[fd] || !fh_wr[fd] || (!b && l)) return ICAP_E_ARG;
    int r = sd_write(fh_tab[fd], b, l);
    if (r == SD_E_NOCARD) { fh_used[fd] = 0; return ICAP_E_IO; }   /* card gone: the handle is dead             */
    if (fh_wr[fd] == 1 && (r == SD_E_FULL || (uint32_t)r < l)) fh_wr[fd] = 3;   /* half-written: emptied at close */
    return r == SD_E_FULL ? ICAP_E_FULL : r < 0 ? ICAP_E_IO : r;
}
/* API 8: absolute seek in a file opened for reading (Icom FS request 0x13, whence 0 = from the start) */
static int x_f_seek(int fd, uint32_t off)
{
    CALL();
    if (fd < 0 || fd > 3 || !fh_used[fd]) return ICAP_E_ARG;
    uint32_t pos = 0;
    int r = sd_seek(fh_tab[fd], off, 0, &pos);
    if (r == SD_E_NOCARD) { fh_used[fd] = 0; return ICAP_E_IO; }
    return (r < 0 || pos != off) ? ICAP_E_IO : 0;
}
static int s_f_close(int fd)
{
    CALL();
    if (fd >= 4 && fd < 8) return bicat_digi_vclose(fd);
    if (fd < 0 || fd > 3 || !fh_used[fd]) return ICAP_E_ARG;
    sd_close(fh_tab[fd]); fh_used[fd] = 0;
    if (fh_wr[fd] == 3) sd_truncate(SD_PATHS[fd]);             /* card full mid-file: no half-written file remains */
    return 0;
}

/* ---- time ---- */
static void s_sleep_ms(uint32_t ms) { CALL(); bicat_os_delay(ms ? ms : 1); }
static void s_yield(void) { CALL(); bicat_os_delay(1); }
static uint32_t s_tick_ms(void) { return (uint32_t)(((uint64_t)C->in_samples) / 48u); }   /* 48 kHz audio clock */

static int s_mem_info(struct icap_meminfo *mi)
{
    CALL();
    if (!mi) return ICAP_E_ARG;
    mi->app_base = 0x20831000u; mi->app_limit = bicat_app_limit;
    mi->image_end = 0x20831000u + bicat_app_image;
    mi->bss_end = 0x20831000u + C->app_size;
    mi->stack_lo = C->app_stack_lo; mi->stack_hi = C->app_stack_lo + C->app_stack_size;
    mi->free_lo = (mi->bss_end + 7u) & ~7u;                     /* the rest of the window is the app's       */
    mi->free_hi = bicat_app_limit;                               /* 0x20845000, or 0x20849000 with a big stack */
    return 0;
}
/* radio state (API 4): transmit = Icom's TX-request byte 0x203806f4 (bit 0x20 written by tx_set() for every TX source,
 * 0x80 while keyed; emulator: 0x00 -> 0xa0 on CI-V 1C 00 01), mode = Icom's mode code (as tx.c). Frequency: not yet
 * located (0). */
static int s_radio_state(struct icap_radio *rs)
{
    CALL();
    if (!rs) return ICAP_E_ARG;
    uint8_t t = *(volatile uint8_t *)0x203806f4u;
    rs->freq_hz = *(volatile uint32_t *)0x203e20fcu; rs->sub_freq_hz = 0;      /* VFO, Hz (RAM diff 2026-11-29) */
    rs->mode = (uint8_t)((*(volatile uint8_t *)0x203e212fu & 0xf0u) | (*(volatile uint8_t *)0x203e2130u & 1u));
    rs->is_tx = (t & 0xa0u) ? 1 : 0;
    {   uint32_t r = bicat_tx_reasons();                         /* B-ICAT: which source keys (docs/BICAT.md)    */
        rs->reserved[0] = (uint8_t)(0x80u | ((r & 0x400u) || bicat_mic_ptt() ? 1u : 0u) | (r & 0x200u ? 2u : 0u) |
                                    (r & 0x20u ? 4u : 0u) | (r & 0x8000u ? 8u : 0u) | (r & 0x4000u ? 16u : 0u)); }
    rs->reserved[1] = 0;
    return 0;
}
static int s_should_stop(void) { return C->app_stop != 0; }
static uint32_t s_task_id(void) { return C->app_task; }

/* ---- audio: B-ICAT ring at the selected rate ---- */
volatile uint32_t bicat_audio_reads;                               /* stats.c: is the app reading audio?    */
static int s_audio_read(int16_t *buf, int nsamp)
{
    if (!buf || nsamp <= 0) return ICAP_E_ARG;
    bicat_audio_reads++;
    const int16_t *ring = (const int16_t *)C->ring_base;
    uint32_t mask = C->ring_len - 1, wr = C->wr, rd = C->rd;
    if (wr - rd > C->ring_len) { C->rd = wr; return ICAP_E_OVERRUN; }
    uint32_t n = wr - rd;
    if (n > (uint32_t)nsamp) n = (uint32_t)nsamp;
    for (uint32_t i = 0; i < n; i++) buf[i] = ring[(rd + i) & mask];
    C->rd = rd + n;
    return (int)n;
}
static int s_audio_rate(void) { return (int)C->rate; }
static void s_decode_out(const char *s) { if (s) { bicat_digi_decode_line(s); bicat_log_decode(s); } s_print(s); }
/* radio clock (RTC as set by the owner), plain binary bytes at 0x20380653..59 (E140; found 2026-11-25 against the
 * clock on screen): year-2000, month, day, ?, hour, minute, second. Trusted only when every binding verified. */
#define RTC ((volatile const uint8_t *)0x20380653u)
static int s_clock_now(struct icap_time *t)
{
    CALL();
    if (!t) return ICAP_E_ARG;
    if ((C->bind_ok & 0x1fu) != 0x1fu) return ICAP_E_NOSYS;      /* the five core groups (later groups may fail alone) */
    uint8_t a[7], b[7];
    for (int tries = 0; tries < 4; tries++) {                    /* two equal reads = no rollover in between */
        for (int i = 0; i < 7; i++) a[i] = RTC[i];
        for (int i = 0; i < 7; i++) b[i] = RTC[i];
        int same = 1; for (int i = 0; i < 7; i++) if (a[i] != b[i]) same = 0;
        if (same) break;
    }
    if (b[1] < 1 || b[1] > 12 || b[2] < 1 || b[2] > 31 || b[4] > 23 || b[5] > 59 || b[6] > 59) return ICAP_E_IO;
    t->year = (uint16_t)(2000 + b[0]); t->mon = b[1]; t->day = b[2]; t->hour = b[4]; t->min = b[5]; t->sec = b[6];
    {   /* weekday, Sakamoto */
        static const uint8_t k[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
        int y = t->year - (t->mon < 3);
        t->wday = (uint8_t)((y + y / 4 - y / 100 + y / 400 + k[t->mon - 1] + t->day) % 7);
    }
    return 0;
}
int bicat_clock(struct icap_time *t) { return s_clock_now(t); }
/* UTC = local - offset (gps.c learns the offset from GPS); without a known offset, the local clock */
int bicat_utc_offset(int32_t *off);
int bicat_clock_utc(struct icap_time *t)
{
    int r = s_clock_now(t); int32_t off;
    if (r || bicat_utc_offset(&off) || !off) return r;
    int32_t sod = (int32_t)t->hour * 3600 + t->min * 60 + t->sec - off, dd = 0;
    while (sod < 0) { sod += 86400; dd--; }
    while (sod >= 86400) { sod -= 86400; dd++; }
    t->hour = (uint8_t)(sod / 3600); t->min = (uint8_t)(sod / 60 % 60); t->sec = (uint8_t)(sod % 60);
    if (dd) {
        static const uint8_t ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        int y = t->year, leap = (y % 4 == 0 && y % 100) || y % 400 == 0, n = ml[t->mon - 1] + (t->mon == 2 && leap);
        if (dd > 0) { if (++t->day > n) { t->day = 1; if (++t->mon > 12) { t->mon = 1; t->year++; } } }
        else if (--t->day < 1) { if (--t->mon < 1) { t->mon = 12; t->year--; } t->day = (uint8_t)(ml[t->mon - 1] + (t->mon == 2 && leap)); }
        t->wday = (uint8_t)((t->wday + 7 + dd) % 7);
    }
    return 0;
}
static int s_clock_app(struct icap_time *t) { return bicat_digi_on() ? bicat_clock_utc(t) : s_clock_now(t); }   /* decoders: UTC (ADIF) */
uint32_t bicat_ms(void) { return s_tick_ms(); }
int bicat_scopewin_busy(void); int rt_scope_read(struct bicat_sweep *s); int rt_scope_win(int32_t c, int32_t h);   /* scopeal.c */
void rt_tx_abort(void); int rt_tx_heartbeat(uint32_t ms);                 /* tx.c, API 35 */
static int x_tx_heartbeat(uint32_t ms) { return rt_tx_heartbeat(ms); }
static void x_tx_abort(void) { CALL(); bicat_digi_tx_end(); rt_tx_abort(); }
static int s_tx_begin(void)                         /* decoder apps: ICAP keying; API 34: never while a scope window is shown */
{
    CALL();
    if (bicat_scopewin_busy() || C->mic_state) return ICAP_E_BUSY;       /* API 35: and never while mic listen is on */
    return bicat_digi_on() ? bicat_digi_tx_begin() : rt_tx_begin();
}
static int s_tx_audio_write(const int16_t *b, int n)
{
    if (!b || n < 0) return ICAP_E_ARG;
    if (bicat_digi_on()) return bicat_digi_tx_write(b, n);       /* ICAP decoder: period-aligned, blocking       */
    return rt_tx_write(b, n);
}
static void s_tx_end(void) { CALL(); bicat_digi_tx_end(); rt_tx_end(); }
int net_status(void); int net_open(const char *, uint32_t, uint32_t, uint32_t); int net_send(int, const void *, uint32_t, uint32_t);
int net_recv(int, void *, uint32_t, uint32_t); int net_close(int); int net_error(void);   /* net.c */
int net_listen(uint32_t, uint32_t); int net_accept(int, uint32_t);                         /* net.c, API 34 */
static int x_net_listen(uint32_t p, uint32_t f) { CALL(); return net_listen(p, f); }
static int x_net_accept(int h, uint32_t t) { CALL(); return net_accept(h, t); }
static int x_scope_read(struct bicat_sweep *s) { CALL(); return rt_scope_read(s); }
static int x_scope_win(int32_t c, int32_t h) { CALL(); return rt_scope_win(c, h); }
static int s_net_status(void) { CALL(); return net_status(); }
static int s_net_open(const char *h, uint32_t p, uint32_t f, uint32_t t) { CALL(); return net_open(h, p, f, t); }
static int s_net_send(int h, const void *b, uint32_t l, uint32_t t) { return net_send(h, b, l, t); }
static int s_net_recv(int h, void *b, uint32_t l, uint32_t t) { return net_recv(h, b, l, t); }
static int s_net_close(int h) { CALL(); return net_close(h); }
static int s_net_error(void) { return net_error(); }
static int s_popup(const char *t) { s_print(t); return 0; }                      /* shown in the console     */
static int s_remove(const char *n, int f) { (void)n; (void)f; return ICAP_E_NOSYS; }
static int s_mode(char *b, int m) { if (b && m > 0) b[0] = 0; return 0; }

/* ---- B-ICAT extensions ---- */
static int x_probe(uint32_t f, struct bicat_cap *o) { CALL(); return o ? bicat_probe_impl(f, o) : ICAP_E_ARG; }
static int x_audio_set_rate(uint32_t hz)
{
    CALL();
    if (hz != 8000 && hz != 24000 && hz != 48000) return ICAP_E_ARG;
    C->rate_req = hz;
    for (int i = 0; i < 100 && C->rate != hz; i++) bicat_os_delay(2);           /* applied at the next block */
    C->rd = C->wr;                                                              /* drop old-rate samples     */
    return C->rate == hz ? (int)hz : ICAP_E_BUSY;
}
int rt_mic_listen(int on);                                                /* miclisten.c (API 35)         */
static int x_audio_set_stream(uint32_t s)
{
    CALL();
    uint32_t l = s & BICAT_MICF_LISTEN; s &= ~BICAT_MICF_LISTEN;
    if ((s & (s - 1)) || !(s & (BICAT_STREAM_RX_AF | BICAT_STREAM_MIC | BICAT_STREAM_MIC_DIRECT | BICAT_STREAM_NETMIC))) return ICAP_E_NOSYS;  /* one known bit */
    if ((s & (BICAT_STREAM_MIC | BICAT_STREAM_MIC_DIRECT)) && !C->mic_blocks) return ICAP_E_NOSYS;   /* mic hook not running */
    if (l && s != BICAT_STREAM_MIC_DIRECT) return ICAP_E_ARG;                /* listen: ring B only               */
    int r = rt_mic_listen(l != 0);                                           /* on: may refuse; off: ends it      */
    if (r) return r;
    C->stream_sel = s; C->rd = C->wr;                                      /* ring restarts with the new source  */
    return 0;
}
static int x_tx_set_rate(uint32_t hz) { CALL(); return rt_tx_set_rate(hz); }
static int x_tx_set_keying(uint32_t m) { CALL(); return rt_tx_set_keying(m); }   /* IMMEDIATE (default) or EXTERNAL (PTT) */
static void *x_alloc(uint32_t n) { (void)n; return 0; }
static void x_free(void *p) { (void)p; }
static int x_gfx_open(struct bicat_gfx *g)
{
    CALL();
    if (!g) return ICAP_E_ARG;
    g->px = (uint16_t *)0x20810000u; g->w = 480; g->h = 120; g->stride = 480; g->format = BICAT_GFX_ARGB4444;
    g->x = 0; g->y = (uint16_t)C->ov_y;
    C->gfx_owner = 1; C->gfx_frames = 0; C->ov_req = 1;
    return 0;
}
static void x_gfx_present(void) { C->gfx_frames++; }
static void x_gfx_close(void) { CALL(); C->gfx_owner = 0; }
extern int (*const bicat_mod_load_fn)(const char *, void **, void **, uint32_t *);
static int x_spk_write(const int16_t *b, int n) { return (b && n >= 0) ? rt_spk_write(b, n) : ICAP_E_ARG; }
static int x_spk_room(void) { return rt_spk_room(); }
static void x_spk_stop(void) { CALL(); rt_spk_stop(); }
static int x_spk_set_mute(uint32_t m) { CALL(); return rt_spk_set_mute(m); }
#include "frank_ui.h"
static int x_rec_open(const char *n) { CALL(); return n ? rt_rec_open(n) : ICAP_E_ARG; }
static int x_rec_write(const void *b, uint32_t l) { return (b || !l) ? rt_rec_write(b, l) : ICAP_E_ARG; }
static void x_rec_close(void) { CALL(); rt_rec_close(); }
static int x_icomrec_pause(uint32_t on) { CALL(); return rt_icomrec_pause(on); }
static int x_ui_frank_draw(const void *s, const void *u, uint32_t n)
{
    if (!s || !u || n != sizeof(struct frank_ui)) return ICAP_E_ARG;
    if (C->menu_btn) return 0;                        /* the MENU button borrows the panel's last rows */
    frank_ui_draw((struct gfx_surf *)s, (const struct frank_ui *)u);
    return 0;
}
static int x_mod_load(const char *n, void **e, void **m, uint32_t *ms) { CALL(); return (n && e && m && ms) ? bicat_mod_load_fn(n, e, m, ms) : ICAP_E_ARG; }

/* ---- API 12: apps on the card, start another app ---- */
/* API 12 app_list and API 25 dir_list: "" = Apps, "MAPS" or "MAPS\\XX" (map packs). Entries: name, size, time,
 * rsv[0] = FAT attributes (0x10 = folder). app_list keeps only *.APP files. Count or < 0. */
struct dl { struct bicat_appent *a; int max, n, apps; };
static int dl_cb(void *u, const char *nm, uint32_t size, uint32_t mtime, uint8_t attr)
{
    struct dl *l = u; int k = 0;
    while (nm[k]) k++;
    if (k < 1 || k > 12 || nm[0] == '.') return 0;
    if (l->apps) { const char *x = nm + k - 4;                        /* folders, odd names, not .APP: skip       */
        if (attr & 0x10 || k < 5 || !(x[0] == '.' && (x[1] | 32) == 'a' && (x[2] | 32) == 'p' && (x[3] | 32) == 'p')) return 0; }
    struct bicat_appent *e = &l->a[l->n];
    for (int i = 0; i < 13; i++) e->name[i] = i < k ? nm[i] : 0;
    e->rsv[0] = attr; e->size = size; e->mtime = mtime;
    return ++l->n >= l->max;
}
static int dir_list(const char *dir, struct bicat_appent *a, int max, int apps)
{
    if (!a || max <= 0 || !dir) return ICAP_E_ARG;
    char path[48]; int n = 0;
    for (const char *s = SD_APPS_DIR; *s; ) path[n++] = *s++;
    if (dir[0]) {
        if (!is_maps(dir) || (dir[4] && dir[4] != '\\' && dir[4] != '/')) return ICAP_E_PERM;   /* Apps or the MAPS tree */
        for (int i = 0, sl = 0; dir[i]; i++) { char c = dir[i] == '/' ? '\\' : dir[i];
            if ((c == '\\' && ++sl > 1) || c == ':' || n >= 36) return ICAP_E_NAME;
            path[n++] = c; }
        path[n++] = '\\';
    }
    path[n++] = '*'; path[n++] = '.'; path[n++] = '*'; path[n] = 0;
    struct dl l = { a, max, 0, apps };
    int r = sd_dir_list(path, dl_cb, &l);
    if (r <= 0 && l.n == 0) { path[n - 4] = 0; r = sd_dir_list(path, dl_cb, &l); }   /* Icom's open may want the folder */
    return r < 0 && l.n == 0 ? ICAP_E_IO : l.n;
}
static int x_app_list(struct bicat_appent *a, int max) { CALL(); return dir_list("", a, max, 1); }
static int x_dir_list(const char *d, struct bicat_appent *a, int max) { CALL(); return dir_list(d, a, max, 0); }
int bicat_set_freq(uint32_t hz); int bicat_civ_set(uint8_t cmd, int sub, const uint8_t *d, int n);
int rt_tune_mode(uint32_t civ_mode, uint32_t data, uint32_t fil); int rt_tune_save(void); int rt_tune_restore(void);   /* tune.c */
/* fmd -> CI-V 26 mode and data flag (API 27 / 31 / 35): FM-D, USB-D, AM, USB, LSB, CW, FM, LSB-D, AM-D, CW-R */
static const uint8_t TUNE_CIV[BICAT_TUNE_MODES] = { 0x15, 0x11, 0x02, 0x01, 0x00, 0x03, 0x05, 0x10, 0x12, 0x07 };
static int x_tune(uint32_t hz, int fmd)        /* API 27; API 31: apps whose header carries BICAT_CAP_TUNE (was: BEAST.APP by name) */
{
    CALL();
    if (!(C->app_caps & BICAT_CAP_TUNE)) return ICAP_E_PERM;
    if ((uint32_t)fmd == BICAT_TUNE_RESTORE && !hz) return rt_tune_restore();          /* API 35 */
    uint32_t m = (uint32_t)fmd & 0xffu;
    if (((uint32_t)fmd & ~(0xffu | BICAT_TUNE_SAVE)) || m > BICAT_TUNE_MODES) return ICAP_E_ARG;
    if (((uint32_t)fmd & BICAT_TUNE_SAVE) && rt_tune_save() < 0) return ICAP_E_BUSY;   /* API 35: once per app run */
    /* CI-V 26 00 <mode> <data> <filter>, selected VFO, FIL1: FM-D (05 01), USB-D (01 01), AM (02 00: airband receive) */
    if (hz && bicat_set_freq(hz) < 0) return ICAP_E_IO;
    if (!m) return 0;
    uint32_t v = TUNE_CIV[m - 1];                                                      /* mode | data << 4 */
    return rt_tune_mode(v & 0xfu, v >> 4, 1) < 0 ? ICAP_E_IO : 0;
}
static int x_app_start(const char *name)
{
    CALL();
    if (!name || !name[0]) return ICAP_E_ARG;
    for (int i = 0; i < 15; i++) { C->app_req[i] = name[i]; if (!name[i]) break; }
    C->app_req[15] = 0;
    {   const char *l = "LAUNCH.APP"; int me = 1; for (int i = 0; l[i]; i++) if (C->app_file[i] != l[i]) me = 0;
        C->launch_pend = (uint32_t)me; }                   /* started from HOMEBREW: EXIT goes back there      */
    C->app_stop = 1;                                   /* the running app (the caller too) ends; the loader starts it */
    return 0;
}
static int is_file(const char *a) { for (int i = 0; a[i]; i++) if (C->app_file[i] != a[i]) return 0; return 1; }
/* API 35: a reload from LAUNCH.APP (SETTINGS > SAVE) may arm tx= under txboot=off; any other app's reload never arms */
static int x_cfg_reload(void) { CALL(); C->cfg_src = is_file("LAUNCH.APP") ? 2u : 1u; C->cfg_reload = 1; return 0; }
void rt_builtin_open(uint32_t id);
static int x_builtin_open(int id) { CALL(); if (id < 2 || id > 4) return ICAP_E_ARG; rt_builtin_open((uint32_t)id); return 0; }
static int x_app_prev(char *b, int max)
{
    CALL();
    if (!b || max < 13) return ICAP_E_ARG;
    for (int i = 0; i < 13; i++) b[i] = C->app_prev[i];
    b[12] = 0;
    return b[0] ? 0 : ICAP_E_IO;
}
int  rt_input_get(struct bicat_input *e);
int  rt_screen_open(struct bicat_gfx *g);
void rt_screen_present(void);
int  rt_form_poll(struct bicat_form *f);
static int x_screen_open(struct bicat_gfx *g) { CALL(); return rt_screen_open(g); }
/* API 20: a signal heard at tone (Hz) on Icom's scope, by the radio's mode (0x203e212f high nibble, AUDIO_PATHS.md) */
int rt_scope_x(int32_t off);
static int x_scope_x(int tone, int pitch)
{
    if (!*(volatile uint8_t *)(0x203e84bfu + 0x14)) return -2;                   /* scope not shown            */
    uint32_t m = *(volatile uint8_t *)0x203e212fu >> 4;
    int32_t off = m == 2 ? tone - pitch : m == 3 ? pitch - tone : (m == 0 || m == 4) ? -tone : tone;
    return rt_scope_x(off);
}
static void x_scope_panel(int on) { C->scope_panel = on ? 1u : 0u; }
static const struct bicat_stats *x_stats(void) { return (const struct bicat_stats *)BICAT_STATS_ADDR; }
/* API 23: SYSMON.CSV logging on / off at run time (debug); s < 0 only asks. BICAT.CFG sysmon= stays the saved default */
void rt_builtin_open(uint32_t id);
static void x_rx_panel(void) { rt_builtin_open(5); }
static int x_sysmon_log(int s) { int old = (int)C->sysmon_s; if (s >= 0) C->sysmon_s = (uint32_t)(s > 9999 ? 9999 : s); return old; }
/* API 21: only FRANKEN-Verter may hand a D-STAR signal to DV (apps never change the mode otherwise; frnk.c) */
/* API 35: also apps whose header carries BICAT_CAP_DV; B-ICAT starts that app again (in FM-D) when D-STAR has gone */
static int x_frnk_dv(void)
{
    if (!is_file("FRANKEN.APP") && !(C->app_caps & BICAT_CAP_DV)) return ICAP_E_PERM;
    for (int i = 0; i < 16; i++) C->dv_app[i] = C->app_file[i];
    C->frnk_dv_req = 1;
    return 0;
}
static void x_screen_close(void) { CALL(); rt_screen_close(); }

struct bicat_svc bicat_svc_table = {             /* writable: heap_size follows the app's stack request (loader) */
    .icap = {
        .abi_version = ICAP_ABI_VERSION, .radio_id = ICAP_RADIO_IC705, .fw_build = ICOM_FW_BUILD,
        .size = sizeof(struct bicat_svc),
        .print = s_print, .set_line = s_set_line, .clear = s_clear,
        .f_open = s_f_open, .f_read = s_f_read, .f_write = s_f_write, .f_close = s_f_close,
        .sleep_ms = s_sleep_ms, .yield = s_yield, .tick_ms = s_tick_ms,
        .mem_info = s_mem_info, .radio_state = s_radio_state, .should_stop = s_should_stop, .task_id = s_task_id,
        .heap_base = 0x207f8000u, .heap_size = 0x18000u,     /* 96 KB app heap (Tier-0 carve, after the RX ring) */
        .clock_now = s_clock_app, .audio_read = s_audio_read, .audio_rate = s_audio_rate, .decode_out = s_decode_out,
        .tx_begin = s_tx_begin, .tx_audio_write = s_tx_audio_write, .tx_end = s_tx_end,
        .net_status = s_net_status, .net_open = s_net_open, .net_send = s_net_send, .net_recv = s_net_recv,
        .net_close = s_net_close, .net_error = s_net_error, .popup = s_popup, .remove = s_remove, .mode = s_mode,
    },
    .magic = BICAT_MAGIC, .api_version = BICAT_API_VERSION,
    .probe = x_probe, .audio_set_rate = x_audio_set_rate, .audio_set_stream = x_audio_set_stream,
    .tx_set_rate = x_tx_set_rate, .tx_set_keying = x_tx_set_keying, .mem_alloc = x_alloc, .mem_free = x_free,
    .gfx_open = x_gfx_open, .gfx_present = x_gfx_present, .gfx_close = x_gfx_close,
    .mod_load = x_mod_load,
    .spk_write = x_spk_write, .spk_room = x_spk_room, .spk_stop = x_spk_stop, .spk_set_mute = x_spk_set_mute,
    .ui_frank_draw = x_ui_frank_draw,
    .rec_open = x_rec_open, .rec_write = x_rec_write, .rec_close = x_rec_close,
    .icomrec_pause = x_icomrec_pause,
    .f_seek = x_f_seek,
    .input_get = rt_input_get, .screen_open = x_screen_open, .screen_present = rt_screen_present,
    .screen_close = x_screen_close, .form_poll = rt_form_poll,
    .app_list = x_app_list, .app_start = x_app_start, .app_prev = x_app_prev, .cfg_reload = x_cfg_reload,
    .builtin_open = x_builtin_open,
    .scope_x = x_scope_x, .scope_panel = x_scope_panel, .frnk_dv = x_frnk_dv,
    .stats = x_stats, .sysmon_log = x_sysmon_log, .rx_panel = x_rx_panel, .dir_list = x_dir_list, .gfx_tab = gfx_tab_, .tune = x_tune,
    .raw_read = rt_raw_read,
    .scope_read = x_scope_read, .scope_win = x_scope_win, .net_listen = x_net_listen, .net_accept = x_net_accept,   /* API 34 */
    .tx_heartbeat = x_tx_heartbeat, .tx_abort = x_tx_abort,                                                          /* API 35 */
};

/* called by the loader before the app task starts: fresh console, ICAP-compatible 8 kHz, ring read from now */
void bicat_svc_app_started(void)
{
    for (int i = 0; i < CON_LINES; i++) bicat_con[i][0] = 0;
    con_next = 0; bicat_con_gen++;
    for (int fd = 0; fd < 4; fd++) fh_used[fd] = 0;
    C->rate_req = 8000;
    C->rd = C->wr;
    C->svc_calls = 0;
    C->gfx_owner = 0;
    C->tx_rate = 8000;                                          /* ICAP-compatible default         */
    C->stream_sel = BICAT_STREAM_RX_AF;
    rt_spk_stop();
    rt_tx_set_keying(BICAT_KEY_IMMEDIATE_);
    C->tx_hb_ms = 0;                                            /* API 35: no heartbeat until the app asks for one */
    rt_spk_set_mute(2);                                         /* default: mute the receiver while app speech plays */
}
