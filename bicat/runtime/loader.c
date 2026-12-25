/* B-ICAT app loader (M3): loads an ICAP .APP (sdk/icap.h header, mkapp.py format) from \IC-705\Apps into the app
 * window and runs it in its own RTX task with B-ICAT's service table. Same window and stack as ICAP
 * (0x20831000..0x20845000 image+bss, 16 KB stack at 0x20845000), so apps built for ICAP fit unchanged.
 * Checks: magic, header size, IC-705 model bit, ABI <= 3, size fits, every relocation inside the image, CRC32.
 * Runs only in the B-ICAT task (file-system calls block). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "bind_table_idx.h"
#include "sd.h"

#define APP_BASE   0x20831000u
#define APP_LIMIT  0x20845000u          /* image + bss must stay below (relocation scratch: the app heap)     */
#define APP_STACK  0x20845000u
#define APP_STACK_SIZE 0x4000u
#define HEAP_BASE  0x207f8000u          /* the app heap (svc.c heap_base/heap_size)                          */
#define HEAP_SIZE  0x18000u
#define T2_HEAP_BASE 0x20870000u         /* tier-2 region (mod.c T2_BASE..T2_END)                               */
#define T2_HEAP_END  0x208ae000u
#define STACK_MAX  0x10000u             /* largest stack an app may ask for (64 KB of the 96 KB heap)        */
#define RELOC_MAX  (HEAP_SIZE - STACK_MAX) /* relocation scratch at HEAP_BASE: below any big stack (32 KB)    */
#define STACK_PAINT 0xA5A5A5A5u
static uint32_t stk_lo, stk_size;
uint32_t bicat_app_limit = APP_LIMIT;   /* top of the running app's window (svc.c mem_info)                  */
#define APP_PRIO   10u

enum { LE_OK = 0, LE_NOCARD = -1, LE_OPEN = -2, LE_HDR = -3, LE_MODEL = -4, LE_ABI = -5, LE_SIZE = -6,
       LE_READ = -7, LE_CRC = -8, LE_RELOC = -9, LE_SPLIT = -10, LE_TASK = -11, LE_BUSY = -12 };

extern struct bicat_svc bicat_svc_table;

/* Load failed: tell the owner in the B-ICAT area instead of failing silently. */
static void say_failed(const char *name, int e)
{
    static const char *const why[] = { "", "no SD card", "file not found", "not an ICAP app", "not for the IC-705",
        "needs a newer runtime", "too big for the app window", "SD read error", "file damaged (CRC)",
        "bad relocation", "two-segment apps not supported yet", "no free task", "busy" };
    char *l0 = bicat_con[0], *l1 = bicat_con[1];
    const char *t = "B-ICAT: could not start ";
    int i = 0;
    for (; *t && i < CON_COLS; t++) l0[i++] = *t;
    for (int k = 0; name[k] && i < CON_COLS; k++) l0[i++] = name[k];
    l0[i] = 0;
    const char *w = (e < 0 && -e < (int)(sizeof why / sizeof why[0])) ? why[-e] : "error";
    i = 0; for (; *w && i < CON_COLS; w++) l1[i++] = *w; l1[i] = 0;
    for (int k = 2; k < CON_LINES; k++) bicat_con[k][0] = 0;
    /* FRNK (FRANKEN-Verter) lives on the card: say what the mode needs instead of a bare "file not found" */
    if ((e == LE_NOCARD || e == LE_OPEN) && name[0] == 'F' && name[1] == 'R' && name[2] == 'A' && name[3] == 'N') {
        static const char *const need[] = { "FRNK mode needs the SD card (\\IC-705\\Apps):",
            " FRANKEN.APP  FRNK decoder        (required)", " VOCDEC.MOD   voice audio         (optional)",
            " DMRID.BIN    call + name lookup  (optional)", " FRNK.CFG     your IDs            (optional)" };
        for (int k = 0; k < 5 && k + 2 < CON_LINES; k++) {
            int j = 0; for (const char *q = need[k]; *q && j < CON_COLS; q++) bicat_con[k + 2][j++] = *q;
            bicat_con[k + 2][j] = 0;
        }
    }
    bicat_con_gen++;
}
void bicat_svc_app_started(void);
void bicat_net_app_ended(void);                    /* net.c */
void bicat_scope_app_ended(void);                  /* scopeal.c */
void bicat_mic_app_ended(void);                    /* miclisten.c (API 35) */
void bicat_tune_app_ended(void);                   /* tune.c (API 35) */

uint32_t bicat_crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* make freshly written code visible to instruction fetch (we run in SYS mode, CP15 maintenance is allowed) */
void bicat_sync_icache(uint32_t a, uint32_t end)
{
    for (a &= ~31u; a < end; a += 32) __asm__ volatile("mcr p15, 0, %0, c7, c11, 1" :: "r"(a));   /* DCCMVAU */
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(0));                                     /* ICIALLU */
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 6" :: "r"(0));                                     /* BPIALL  */
    __asm__ volatile("dsb\n isb" ::: "memory");
}

static uint32_t app_entry;
uint32_t bicat_app_image;                          /* image bytes of the loaded app (mem_info)           */

/* The app's task: run the entry with r0 = service table; when app_main returns, note it and remove the task. */
/* everything an ended app leaves behind, in any task (normal return, crash, forced stop); state 3 ended, 4 failed */
void bicat_app_finish(uint32_t state)
{
    rt_tx_stop();                                 /* never leave the radio keyed               */
    rt_spk_stop();
    bicat_net_app_ended();                       /* the app's sockets: never left open for Icom's WLAN remote  */
    bicat_rec_app_ended();                       /* recording: flushed and closed by the B-ICAT task           */
    rt_icomrec_pause(0);                         /* Icom's QSO recorder free again                             */
    bicat_input_app_ended();                     /* full screen closed, input back to Icom                     */
    bicat_ctl.heap_t2 = 0; bicat_ctl.hf_mode = 0; bicat_ctl.ring_len = 8192u;
    bicat_digi_app_ended();                       /* the tier-2 region is free again                            */
    rt_spk_set_mute(0);                           /* receiver audio back to Icom alone          */
    bicat_ctl.scope_panel = 0; bicat_ctl.scr_hidden = 0;
    bicat_scope_app_ended();                      /* API 34: no more sweep copies; the user's scope settings back (task) */
    bicat_mic_app_ended();                        /* API 35: mic listen off (B-ICAT's task has Icom re-route)            */
    bicat_tune_app_ended();                       /* API 35: the saved frequency / mode / filter back (task)             */
    bicat_ctl.tx_hb_ms = 0;
    if (state == 3 && bicat_ctl.launch_from && !bicat_ctl.app_req[0] && bicat_ctl.launch_ok && bicat_ctl.launch_via < 4) {
        /* EXIT: back to HOMEBREW; an app picked from Icom's QUICK MENU or the held mode box goes back to Icom's screen */
        const char *l = "LAUNCH.APP"; for (int i = 0; i < 11; i++) bicat_ctl.app_req[i] = l[i];
    }
    bicat_ctl.launch_from = 0;
    bicat_ctl.app_state = state;
    bicat_ctl.gfx_owner = 0;                         /* the surface returns to B-ICAT            */
}
void bicat_app_exit_self(void)
{
    uint32_t self = ((uint32_t (*)(void))bicat_bind_addr(BIND_IDX_OSTHREADGETID))();
    ((uint32_t (*)(uint32_t))bicat_bind_addr(BIND_IDX_OSTHREADTERMINATE))(self);
    for (;;) bicat_os_delay(1000);                     /* not reached */
}
/* the app task's RTX entry: ARM (loader.c is Thumb-2; RTX starts a task in ARM state at this address) */
__attribute__((target("arm"))) static void app_trampoline(void *svc)
{
    ((void (*)(const void *))app_entry)(svc);
    bicat_app_finish(3);
    bicat_app_exit_self();
}

static int load(struct bicat_ctl *c, const char *name)
{
    char path[48]; int n = 0;
    for (const char *s = SD_APPS_DIR; *s; ) path[n++] = *s++;
    for (int i = 0; name[i] && i < 12; i++) path[n++] = name[i];
    path[n] = 0;
    if (!sd_ready()) return LE_NOCARD;
    uint32_t fh;
    if (sd_open(path, &fh)) return LE_OPEN;

    int err = LE_OK;
    struct icap_header h;
    c->app_caps = 0; c->app_txmax = 0;                                      /* no rights until a header grants them */
    uint8_t ext[32];
    if (sd_read_all(fh, &h, sizeof h)) { err = LE_READ; goto out; }
    if (h.magic != ICAP_MAGIC || (h.hdr_size != ICAP_HDR_SIZE && h.hdr_size != ICAP_HDR_SIZE_EXT)) { err = LE_HDR; goto out; }
    if (!(h.models & 1u)) { err = LE_MODEL; goto out; }                     /* ICAP_MODEL bit 0 = IC-705     */
    if (h.abi_version > 3) { err = LE_ABI; goto out; }
    if (h.flags & ICAP_FLAG_SPLIT) { err = LE_SPLIT; goto out; }            /* two-segment images: later      */
    if (h.flags & 0x80000000u) { err = LE_HDR; goto out; }                  /* a code module (.MOD), not an app */
    if (h.stack_size <= APP_STACK_SIZE) { stk_lo = APP_STACK; stk_size = APP_STACK_SIZE; }   /* ICAP's stack       */
    else if (h.stack_size <= STACK_MAX) {                                   /* big stack: top of the app heap  */
        stk_size = (h.stack_size + 0xFFFu) & ~0xFFFu; stk_lo = HEAP_BASE + HEAP_SIZE - stk_size;
    } else { err = LE_SIZE; goto out; }
    /* an app whose stack is carved from the heap also gets ICAP's stack area: window 0x20831000..0x20849000 (96 KB) */
    uint32_t limit = stk_lo == APP_STACK ? APP_LIMIT : APP_STACK + APP_STACK_SIZE;
    if (h.hdr_size == ICAP_HDR_SIZE_EXT && sd_read_all(fh, ext, sizeof ext)) { err = LE_READ; goto out; }
    uint32_t img = h.load_size, rel = h.reloc_count * 4u;
    if ((img & 3u) || h.entry_off >= img || img + h.bss_size > limit - APP_BASE ||
        h.reloc_count > RELOC_MAX / 4u) { err = LE_SIZE; goto out; }

    /* relocation table: scratch at the bottom of the app heap (2026-12-20, was the window's top: the window holds
     * image + bss only). No app runs while loading; the bound keeps it below the lowest big stack (a dying app's
     * included) and inside every heap the poll below zeroes before the app starts (a tier-2 heap leaves it stale,
     * unused until the next load). */
    uint8_t *base = (uint8_t *)APP_BASE;
    uint32_t *relocs = (uint32_t *)HEAP_BASE;
    bicat_app_limit = limit;
    if (sd_read_all(fh, base, img) || (rel && sd_read_all(fh, relocs, rel))) { err = LE_READ; goto out; }
    uint32_t crc = bicat_crc32(bicat_crc32(0, base, img), (const uint8_t *)relocs, rel);
    c->app_crc = crc;
    if (crc != h.crc32) { err = LE_CRC; goto out; }
    uint32_t bss_end = img + h.bss_size;
    for (uint32_t i = 0; i < h.reloc_count; i++) {                          /* R_ARM_ABS32 against the image  */
        uint32_t off = relocs[i];
        if ((off & 3u) || off + 4 > img) { err = LE_RELOC; goto out; }
        uint32_t *w = (uint32_t *)(base + off);
        if (*w > bss_end) { err = LE_RELOC; goto out; }
        *w += APP_BASE;
    }
    for (uint32_t i = img; i < bss_end; i++) base[i] = 0;                    /* bss                           */
    bicat_sync_icache(APP_BASE, APP_BASE + bss_end);
    c->app_size = bss_end;
    bicat_app_image = img;
    bicat_digi_app_loaded(ext, h.hdr_size == ICAP_HDR_SIZE_EXT);      /* ICAP decoder modes: @ files, decode list */
    c->app_caps = h.flags & BICAT_CAP_MASK;                                   /* API 31: e.g. BICAT_CAP_TUNE      */
    {   uint32_t t = h.rsv1 & 0xffffu;                                        /* API 35: the app's own TX limit, s */
        c->app_txmax = t > 600u ? 600u : t; }                                 /* (mkapp_own.py --txmax; 0 = none)  */
    for (int i = 0; i < 15; i++) c->app_name[i] = h.name[i];
    c->app_name[15] = 0;
    app_entry = APP_BASE + h.entry_off;
out:
    sd_close(fh);
    return err;
}

void bicat_app_poll(struct bicat_ctl *c)
{
    if (c->app_req[0] && (c->app_state == 0 || c->app_state >= 3) && c->app_state != 5) {
        char name[16];
        for (int i = 0; i < 16; i++) name[i] = c->app_req[i];
        name[15] = 0;
        c->app_req[0] = 0;
        c->app_state = 1; c->app_stop = 0; c->app_err = 0;
        int e = load(c, name);
        if (!e) {                                       /* API 12: current and previous app files     */
            int same = 1; for (int i = 0; i < 16; i++) if (c->app_file[i] != name[i]) { same = 0; break; }
            if (!same && c->app_file[0] && !(c->app_file[0] == 'L' && c->app_file[1] == 'A' && c->app_file[2] == 'U'))
                for (int i = 0; i < 16; i++) c->app_prev[i] = c->app_file[i];
            for (int i = 0; i < 16; i++) c->app_file[i] = name[i];
        }
        if (e) { c->app_err = e; c->app_state = 4; say_failed(name, e); return; }
        bicat_svc_app_started();
        /* heap: apps with ICAP's own stack (16 KB) get the tier-2 region (248 KB, cached) when the owner enabled it
         * (t2exec=1): the ICAP decoders (FT8 needs >= 96 KB of work area plus its call table). Big-stack apps keep
         * the 96 KB carve (their stack lives at its top) and the region stays free for modules / the full screen. */
        c->heap_t2 = 0; c->hf_mode = 0; c->ring_len = 8192u;    /* 16 KB RX ring; the TX ring is the next 16 KB */
        bicat_svc_table.icap.heap_base = HEAP_BASE;
        bicat_svc_table.icap.heap_size = stk_lo == APP_STACK ? HEAP_SIZE : HEAP_SIZE - stk_size;
        if (stk_lo == APP_STACK && c->hf_full_cfg && c->mod_t2exec && bicat_digi_on()) {
            /* view A (hfview=A): the ICAP decoder keeps the 248 KB region free for the full screen; its heap is the
             * carve from 0x207f4000 (112 KB); receive ring 8 KB, TX ring 8 KB at 0x207f2000 (tx.c) */
            c->ring_len = 4096u; c->hf_mode = 1;
            bicat_svc_table.icap.heap_base = 0x207f4000u;
            bicat_svc_table.icap.heap_size = HEAP_BASE + HEAP_SIZE - 0x207f4000u;
        } else if (stk_lo == APP_STACK && c->mod_t2exec && !c->scr_on && bicat_t2_prepare(c) == 0) {
            c->mod_state = 0; c->mod_name[0] = 0;
            bicat_svc_table.icap.heap_base = T2_HEAP_BASE;
            bicat_svc_table.icap.heap_size = T2_HEAP_END - T2_HEAP_BASE;
            c->heap_t2 = 1;
        }
        {   uint32_t *h = (uint32_t *)bicat_svc_table.icap.heap_base, *he = h + bicat_svc_table.icap.heap_size / 4;
            while (h < he) *h++ = 0; }                   /* clean heap: no stale data, and its use can be measured */
        c->heap_used = 0;
        c->app_stack_lo = stk_lo; c->app_stack_size = stk_size; c->app_stack_used = 0;
        for (uint32_t *w = (uint32_t *)stk_lo; w < (uint32_t *)(stk_lo + stk_size); w++) *w = STACK_PAINT;
        uint32_t id = bicat_rtx_svc4(bicat_bind_addr(BIND_IDX_RT_TSK_CREATE), (uint32_t)app_trampoline,
                                     APP_PRIO | stk_size << 8, stk_lo, (uint32_t)&bicat_svc_table);
        if (!id) { c->app_err = LE_TASK; c->app_state = 4; return; }
        c->app_task = id;
        c->app_state = 2;
        {   int l = name[0] == 'L' && name[1] == 'A' && name[2] == 'U' && name[3] == 'N';    /* LAUNCH.APP itself  */
            c->launch_from = !l && c->launch_pend; c->launch_pend = 0;
            if (!l) c->menu_close = 60; }                  /* close Icom's MENU behind the app (task.c, <= 3 s) */
    }
}

/* B-ICAT task, ~1 s: how deep the app's stack has been used (lowest word no longer holding the paint) */
void bicat_app_stack_watch(struct bicat_ctl *c)
{
    if (c->app_state != 2 || !c->app_stack_size) return;
    const uint32_t *w = (const uint32_t *)c->app_stack_lo + 4, *e = (const uint32_t *)c->app_stack_lo + c->app_stack_size / 4;   /* RTX check words at the bottom */
    while (w < e && *w == STACK_PAINT) w++;
    c->app_stack_used = (uint32_t)((const uint8_t *)e - (const uint8_t *)w);
    const uint32_t *b = (const uint32_t *)bicat_svc_table.icap.heap_base, *t = b + bicat_svc_table.icap.heap_size / 4;
    while (t > b && !t[-1]) t--;                       /* heap high-water: the highest word ever written non-zero */
    c->heap_used = (uint32_t)((const uint8_t *)t - (const uint8_t *)b);
}
