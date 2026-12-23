/* B-ICAT full screen + forms (API 9).
 *
 * screen_open: a modal 480 x 256 ARGB4444 surface on GR3 below Icom's status bar (panel lines 20..271). 236 KB do
 * not fit the overlay buffer (112.5 KB), so the surface lives in the module region (tier 2, 0x20870000, 248 KB;
 * owner opt-in BICAT.CFG t2exec=1, the same switch the vocoder modules need): a loaded module is gone and the app
 * loads it again after screen_close (design: docs/FRANKEN_DATA_SETTINGS_DESIGN.md section 6, option 1 "reuse while
 * modal"). Icom's screen is covered only because the user opened this screen; touches and keys go to the app only
 * (input.c) and EXIT always closes it. GR3 is programmed by B-ICAT's task only (bicat_screen_tick), never by the app.
 *
 * form_poll: B-ICAT draws a list of fields and edits them with an on-screen keyboard, so apps carry no UI code. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "gfx.h"

#define VDC5      0xFCFF7400u
#define R(off)    (*(volatile uint32_t *)(VDC5 + (off)))
#define GR2       0x300u
#define GR3       0x380u
#define FLM_RD 0x04u
#define FLM1   0x08u
#define FLM2   0x0cu
#define FLM3   0x10u
#define FLM4   0x14u
#define FLM5   0x18u
#define FLM6   0x1cu
#define AB1    0x20u
#define AB2    0x24u
#define AB3    0x28u
#define FMT_ARGB4444 3u

#define SCR_BUF ((gfx_px *)0x20870000u)
#define SCR_W   480
#define SCR_H   BICAT_SCREEN_H                  /* 252: Icom's status bar (lines 0..19) stays visible (API 28) */
#define SCR_Y   BICAT_SCREEN_Y

int  rt_input_get(struct bicat_input *e);
void bicat_input_flush(void);

static uint32_t shown;
static const struct bicat_form *drawn_for;

static void gr3_screen_on(void)
{
    uint32_t vs = R(GR2 + AB2) >> 16 & 0x7ff, hs = R(GR2 + AB3) >> 16 & 0x7ff;
    R(GR3 + FLM_RD) = 0;
    R(GR3 + FLM1) = R(GR2 + FLM1);
    R(GR3 + FLM2) = (uint32_t)SCR_BUF;
    R(GR3 + FLM3) = (uint32_t)(SCR_W * 2) << 16;
    R(GR3 + FLM4) = 0;
    R(GR3 + FLM5) = (uint32_t)(SCR_H - 1) << 16 | (SCR_H - 1);
    R(GR3 + FLM6) = FMT_ARGB4444 << 28 | (uint32_t)(SCR_W - 1) << 16 | (R(GR2 + FLM6) & 0xffffu);
    R(GR3 + AB2)  = (vs + SCR_Y) << 16 | SCR_H;
    R(GR3 + AB3)  = hs << 16 | SCR_W;
    R(GR3 + AB1)  = (R(GR3 + AB1) & ~3u) | 3u;
    R(GR3 + FLM_RD) = 1;
    R(GR3 + 0x00u) = 0x111;                         /* UPDATE at the next vsync                         */
}

static void gr3_off(void)
{
    R(GR3 + AB1) = (R(GR3 + AB1) & ~3u) | 1u;
    R(GR3 + FLM_RD) = 0;
    R(GR3 + 0x00u) = 0x111;
}

void bicat_screen_reshow(void) { shown = 0; }               /* a pop-up used GR3: set the full screen up again       */
/* B-ICAT task, every tick before the overlay: 1 = the full screen owns GR3 (overlay idle) */
int bicat_screen_tick(struct bicat_ctl *c)
{
    int want = c->scr_on && !c->scr_hidden;                  /* long press hides it (input.c), the button restores */
    if (want && !shown) { gr3_screen_on(); shown = 1; c->ov_on = 0; c->menu_btn = 0; }
    else if (!want && shown) { gr3_off(); shown = 0; c->ov_on = 0; c->ov_clear = 0; }
    return (int)shown;
}

static void dcache_clean(uint32_t a, uint32_t end)          /* to the point of coherency: the VDC reads memory   */
{
    for (a &= ~31u; a < end; a += 32) __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a));   /* DCCMVAC */
    __asm__ volatile("dsb" ::: "memory");
}

int rt_screen_open(struct bicat_gfx *g)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!g) return ICAP_E_ARG;
    if (!c->mod_t2exec) return ICAP_E_PERM;
    if (c->tx_keyed || c->heap_t2) return ICAP_E_BUSY;
    c->mod_state = 0; c->mod_name[0] = 0;                    /* the module region is the screen now              */
    gfx_px bg = GFX_ARGB(0xff, 0x10, 0x14, 0x18);
    uint32_t v = (uint32_t)bg | (uint32_t)bg << 16, *p = (uint32_t *)SCR_BUF;
    for (uint32_t i = 0; i < SCR_W * SCR_H / 2; i++) p[i] = v;
    dcache_clean((uint32_t)SCR_BUF, (uint32_t)(SCR_BUF + SCR_W * SCR_H));
    g->px = SCR_BUF; g->w = SCR_W; g->h = SCR_H; g->stride = SCR_W; g->format = BICAT_GFX_ARGB4444; g->x = 0; g->y = SCR_Y;   /* format was 1 */
    drawn_for = 0;
    bicat_input_flush();
    c->in_listen = 1; c->in_alive = c->heartbeat;
    c->in_grab = 1;
    c->scr_on = 1;                                           /* B-ICAT's task shows it (<= 50 ms)                 */
    return 0;
}

void rt_screen_present(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!c->scr_on) return;
    dcache_clean((uint32_t)SCR_BUF, (uint32_t)(SCR_BUF + SCR_W * SCR_H));
    c->scr_frames++;
}

void rt_screen_close(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    c->in_grab = 0;
    c->scr_on = 0; c->scr_hidden = 0;
    drawn_for = 0;
}

/* ------------------------------------------------------------------------------------------------ forms --- */
#define C_BG     GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR    GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC    GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_SEL    GFX_ARGB(0xff, 0x28, 0x3c, 0x58)
#define C_TXT    GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM    GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN    GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_EDGE   GFX_ARGB(0xff, 0x60, 0x6c, 0x78)
#define C_HEAD   GFX_ARGB(0xff, 0x18, 0x1c, 0x22)
#define C_WARN   GFX_ARGB(0xff, 0xff, 0x50, 0x40)

#define TITLE_H 30
#define ROW_Y0  32
#define ROW_H   30
#define ROWS    6
#define BTN_Y   216
#define BTN_H   36
#define BTN_W   112
#define KEY_Y0  72
#define KEY_H   36
#define KEY_W   48

static const char *const keyrows[4] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL/", "ZXCVBNM-. " };

static struct gfx_surf scr(void) { struct gfx_surf s = { SCR_BUF, SCR_W, SCR_H, SCR_W }; return s; }


static int opt_count(const char *o) { int n = 1; for (; o && *o; o++) if (*o == '|') n++; return o ? n : 0; }
static void opt_name(const char *o, int idx, char *out, int max)
{
    int i = 0;
    while (o && *o && idx) { if (*o++ == '|') idx--; }
    while (o && *o && *o != '|' && i < max - 1) out[i++] = *o++;
    out[i] = 0;
}
static int atoi_s(const char *s) { int v = 0; while (s && *s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }

static void button(struct gfx_surf *s, int i, const char *t, int hot)
{
    int x = 4 + i * (BTN_W + 8);
    gfx_fill(s, x, BTN_Y, BTN_W, BTN_H, hot ? C_ACC : C_BTN);
    gfx_frame(s, x, BTN_Y, BTN_W, BTN_H, C_EDGE);
    int w = gfx_text_w(t, GFX_FONT_L);
    gfx_text(s, x + (BTN_W - w) / 2, BTN_Y + 6, t, GFX_FONT_L, hot ? C_BG : C_TXT);
}

static void title(struct gfx_surf *s, const char *t, const char *right, int warn)
{
    gfx_fill(s, 0, 0, SCR_W, TITLE_H, C_BAR);
    gfx_hline(s, 0, TITLE_H - 1, SCR_W, C_ACC);
    gfx_text(s, 8, 3, t ? t : "SETUP", GFX_FONT_L, C_ACC);
    if (right && *right) {
        int w = gfx_text_w(right, GFX_FONT_S);
        gfx_text(s, SCR_W - w - 8, 7, right, GFX_FONT_S, warn ? C_WARN : C_DIM);
    }
}

static void draw_list(struct bicat_form *f)
{
    struct gfx_surf s = scr();
    char tmp[40], *p;
    gfx_fill(&s, 0, 0, SCR_W, SCR_H, C_BG);
    if (f->status) title(&s, f->title, f->status, f->confirm);
    else {
        p = tmp; p = gfx_utoa(p, f->sel + 1u); *p++ = '/'; p = gfx_utoa(p, f->n); *p = 0;
        title(&s, f->title, tmp, 0);
    }
    for (int r = 0; r < ROWS; r++) {
        int i = f->top + r, y = ROW_Y0 + r * ROW_H;
        if (i >= f->n) break;
        struct bicat_field *d = &f->fld[i];
        if (d->kind == BICAT_FK_HEAD) {
            gfx_fill(&s, 0, y, SCR_W, ROW_H - 2, C_HEAD);
            gfx_text(&s, 8, y + 6, d->label, GFX_FONT_S, C_ACC);
            gfx_hline(&s, 0, y + ROW_H - 3, SCR_W, C_ACC);
            continue;
        }
        if (i == f->sel) gfx_fill(&s, 0, y, SCR_W, ROW_H - 2, C_SEL);
        gfx_text(&s, 12, y + 6, d->label, GFX_FONT_S, C_DIM);
        const char *v = d->val;
        if (d->kind == BICAT_FK_OPT) { opt_name(d->opts, atoi_s(d->val), tmp, sizeof tmp); v = tmp; }
        gfx_text(&s, 196, y + 2, (v && *v) ? v : "-", GFX_FONT_L, C_TXT);
        if (d->kind == BICAT_FK_OPT) gfx_text(&s, SCR_W - 60, y + 6, "<tap>", GFX_FONT_S, C_EDGE);
        gfx_hline(&s, 8, y + ROW_H - 2, SCR_W - 16, C_HEAD);
    }
    if (f->n > ROWS) {                                       /* scroll bar                                       */
        int h = ROWS * ROW_H, bh = h * ROWS / f->n, by = ROW_Y0 + h * f->top / f->n;
        gfx_fill(&s, SCR_W - 4, ROW_Y0, 3, h, C_HEAD);
        gfx_fill(&s, SCR_W - 4, by, 3, bh < 8 ? 8 : bh, C_EDGE);
    }
    button(&s, 0, "EXIT", 0);
    button(&s, 1, "UP", 0);
    button(&s, 2, "DOWN", 0);
    button(&s, 3, "SAVE", f->dirty);
}

static void draw_edit(struct bicat_form *f)
{
    struct gfx_surf s = scr();
    struct bicat_field *d = &f->fld[f->sel];
    char t[48], *p = t;
    for (const char *q = "Edit: "; *q; ) *p++ = *q++;
    for (const char *q = d->label; *q && p < t + 40; ) *p++ = *q++;
    *p = 0;
    gfx_fill(&s, 0, 0, SCR_W, SCR_H, C_BG);
    {
        char r[16], *q = r; q = gfx_utoa(q, f->klen); *q++ = '/'; q = gfx_utoa(q, d->max); *q = 0;
        title(&s, t, r, 0);
    }
    gfx_fill(&s, 8, 34, SCR_W - 16, 34, C_HEAD);
    gfx_frame(&s, 8, 34, SCR_W - 16, 34, C_ACC);
    f->kbuf[f->klen] = 0;
    int x = gfx_text(&s, 16, 39, f->kbuf, GFX_FONT_L, C_TXT);
    gfx_fill(&s, x + 1, 39, 2, 24, C_ACC);                   /* cursor                                           */
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 10; k++) {
            char ch[2] = { keyrows[r][k], 0 };
            int kx = k * KEY_W, ky = KEY_Y0 + r * KEY_H;
            int ok = !(d->kind == BICAT_FK_NUM && (ch[0] < '0' || ch[0] > '9'));
            gfx_fill(&s, kx + 2, ky + 2, KEY_W - 4, KEY_H - 4, ok ? C_BTN : C_HEAD);
            gfx_frame(&s, kx + 2, ky + 2, KEY_W - 4, KEY_H - 4, C_EDGE);
            if (ch[0] == ' ') { ch[0] = '_'; }
            int w = gfx_text_w(ch, GFX_FONT_L);
            gfx_text(&s, kx + (KEY_W - w) / 2, ky + 6, ch, GFX_FONT_L, ok ? C_TXT : C_EDGE);
        }
    button(&s, 0, "CANCEL", 0);
    button(&s, 1, "DEL", 0);
    button(&s, 2, "CLEAR", 0);
    button(&s, 3, "OK", 1);
}

static int exit_req(struct bicat_form *f)
{
    if (f->dirty && !f->confirm) {
        f->confirm = 1; f->status = "Not saved: EXIT again to discard";
        drawn_for = 0;
        return BICAT_FORM_NONE;
    }
    return BICAT_FORM_EXIT;
}

static int edit_touch(struct bicat_form *f, int x, int y)
{
    struct bicat_field *d = &f->fld[f->sel];
    if (y >= BTN_Y) {
        int b = (x - 4) / (BTN_W + 8);
        if (b == 0) { f->edit = 0; }                                         /* CANCEL                            */
        else if (b == 1) { if (f->klen) f->klen--; }                         /* DEL                               */
        else if (b == 2) { f->klen = 0; }                                    /* CLEAR                             */
        else if (b == 3) {                                                   /* OK                                */
            int i = 0;
            for (; i < f->klen && i < d->max; i++) d->val[i] = f->kbuf[i];
            d->val[i] = 0;
            f->edit = 0; f->dirty = 1;
            return BICAT_FORM_CHANGED;
        }
        return BICAT_FORM_NONE;
    }
    if (y >= KEY_Y0 && y < KEY_Y0 + 4 * KEY_H) {
        char ch = keyrows[(y - KEY_Y0) / KEY_H][x / KEY_W > 9 ? 9 : x / KEY_W];
        if (d->kind == BICAT_FK_NUM && (ch < '0' || ch > '9')) return BICAT_FORM_NONE;
        if (f->klen < d->max && f->klen < (int)sizeof f->kbuf - 1) f->kbuf[f->klen++] = ch;
    }
    return BICAT_FORM_NONE;
}

static int list_touch(struct bicat_form *f, int x, int y)
{
    if (y >= BTN_Y) {
        int b = (x - 4) / (BTN_W + 8);
        if (b == 0) return exit_req(f);
        if (b == 1) { f->top = f->top >= ROWS ? f->top - ROWS : 0; if (f->sel >= f->top + ROWS || f->sel < f->top) f->sel = f->top; }
        if (b == 2) { if (f->top + ROWS < f->n) f->top += ROWS; if (f->sel < f->top) f->sel = f->top; }
        if (b == 3 && f->dirty) { f->dirty = 0; f->status = "Saved"; return BICAT_FORM_SAVE; }
        return BICAT_FORM_NONE;
    }
    if (y < ROW_Y0 || y >= ROW_Y0 + ROWS * ROW_H) return BICAT_FORM_NONE;
    int i = f->top + (y - ROW_Y0) / ROW_H;
    if (i >= f->n) return BICAT_FORM_NONE;
    struct bicat_field *d = &f->fld[i];
    if (d->kind == BICAT_FK_HEAD) return BICAT_FORM_NONE;
    f->sel = (uint8_t)i;
    if (d->kind == BICAT_FK_OPT) {
        int n = opt_count(d->opts), v = (atoi_s(d->val) + 1) % (n ? n : 1);
        char *p = gfx_utoa(d->val, (uint32_t)v); *p = 0;
        f->dirty = 1;
        return BICAT_FORM_CHANGED;
    }
    f->klen = 0;
    for (int k = 0; d->val[k] && k < d->max && k < (int)sizeof f->kbuf - 1; k++) f->kbuf[f->klen++] = d->val[k];
    f->edit = 1;
    return BICAT_FORM_NONE;
}

int rt_form_poll(struct bicat_form *f)
{
    struct bicat_ctl *c = &bicat_ctl;
    struct bicat_input e;
    int ev = BICAT_FORM_NONE;
    if (!f || !f->fld || !f->n) return BICAT_FORM_EXIT;
    if (!c->scr_on) { rt_input_get(&e); return BICAT_FORM_EXIT; }   /* closed by B-ICAT (timeout)          */
    while (ev == BICAT_FORM_NONE && rt_input_get(&e)) {
        int r = BICAT_FORM_NONE, x = e.x, y = e.y - SCR_Y;
        int touch = e.type == BICAT_IN_TOUCH_DOWN && (e.flags & BICAT_INF_GRAB) && y >= 0;
        int key = e.type == BICAT_IN_KEY && !(e.flags & BICAT_INF_HOLD);
        if (e.type == BICAT_IN_CHAR) {                       /* PC / phone keyboard over CI-V (API 11)            */
            uint16_t ch = e.code;
            if (ch == 0x1b) { key = 1; e.code = BICAT_KEYC_EXIT; }          /* Esc = EXIT / CANCEL                */
            else if (f->edit) {
                struct bicat_field *d = &f->fld[f->sel];
                if (ch == 0x0d) r = edit_touch(f, 4 + 3 * (BTN_W + 8), BTN_Y + 1);   /* Enter = OK                    */
                else if (ch == 0x08) { if (f->klen) f->klen--; }
                else {
                    if (ch >= 'a' && ch <= 'z') ch = (uint16_t)(ch - 32);
                    int ok = d->kind == BICAT_FK_NUM ? (ch >= '0' && ch <= '9') :
                             ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '/' || ch == '-' || ch == '.' || ch == ' ');
                    if (ok && f->klen < d->max && f->klen < (int)sizeof f->kbuf - 1) f->kbuf[f->klen++] = (char)ch;
                }
                ev = r; drawn_for = 0; continue;
            } else if (ch == 0x0d) {                                         /* Enter on a row = touch it          */
                r = list_touch(f, 20, ROW_Y0 + (f->sel - f->top) * ROW_H + 1); ev = r; drawn_for = 0; continue;
            } else continue;
        }
        if (!touch && !key) continue;
        int is_exit = !f->edit && ((key && e.code == BICAT_KEYC_EXIT) ||
                                   (touch && y >= BTN_Y && (x - 4) / (BTN_W + 8) == 0));
        if (!is_exit && f->confirm) { f->confirm = 0; f->status = 0; }
        if (key) {
            if (e.code == BICAT_KEYC_EXIT) { if (f->edit) f->edit = 0; else r = exit_req(f); }
            else if (e.code == BICAT_KEYC_MULTI && f->edit) r = edit_touch(f, 4 + 3 * (BTN_W + 8), BTN_Y + 1);
        } else {
            if (f->status && !f->confirm) f->status = 0;      /* "Saved" etc. shown until the next touch          */
            r = f->edit ? edit_touch(f, x, y) : list_touch(f, x, y);
        }
        ev = r;
        drawn_for = 0;
    }
    if (drawn_for != f) {
        if (f->sel >= f->n) f->sel = 0;
        if (f->edit) draw_edit(f); else draw_list(f);
        rt_screen_present();
        drawn_for = f;
    }
    return ev;
}

