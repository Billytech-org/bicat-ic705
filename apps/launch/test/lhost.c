/* lhost.c - LAUNCH on the PC: the launcher (launch.c, unchanged) against a fake B-ICAT service table and a gfx stub that
 * records every text drawn, to test what the screens show without the emulator:
 *   - the UTILITIES tab: which tiles a card gets (a standard utility missing from the card is a greyed NOT ON CARD
 *     tile; a dev-only utility that is not on the card has no tile at all, docs/PUBLIC_RELEASE_PLAN.md D8);
 *   - SETTINGS: the Band plan row (region=) only on Icom's Japanese firmware (probe BICAT_F_RUNTIME, BICAT_CAPF_FW_JP),
 *     and SAVE adds region= only where the firmware reads it.
 *
 *   sh test/lhost.sh       (builds, runs every case, prints PASS / FAIL per check)
 *
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "../launch.c"
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- gfx stub: the texts drawn, in order */
static char TXT[8192]; static int txtn;
gfx_px gfx_from_argb8888(uint32_t c) { (void)c; return 0; }
void gfx_fill(struct gfx_surf *s, int x, int y, int w, int h, gfx_px c) { (void)s; (void)x; (void)y; (void)w; (void)h; (void)c; }
void gfx_frame(struct gfx_surf *s, int x, int y, int w, int h, gfx_px c) { (void)s; (void)x; (void)y; (void)w; (void)h; (void)c; }
void gfx_hline(struct gfx_surf *s, int x, int y, int w, gfx_px c) { (void)s; (void)x; (void)y; (void)w; (void)c; }
int gfx_text_w(const char *t, int font) { return (int)strlen(t) * (font == GFX_FONT_L ? 12 : 8); }
int gfx_text(struct gfx_surf *s, int x, int y, const char *t, int font, gfx_px c)
{
    (void)s; (void)y; (void)c; int k = (int)strlen(t);
    if (txtn + k + 2 < (int)sizeof TXT) { memcpy(TXT + txtn, t, (size_t)k); txtn += k; TXT[txtn++] = '\n'; TXT[txtn] = 0; }
    return x + gfx_text_w(t, font);
}
int gfx_bic_info(const void *b, uint32_t n, int *w, int *h) { (void)b; (void)n; (void)w; (void)h; return -1; }
int gfx_bic_draw(struct gfx_surf *s, int x, int y, const void *b, uint32_t n) { (void)s; (void)x; (void)y; (void)b; (void)n; return -1; }
char *gfx_utoa(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static int drawn(const char *line)                 /* a whole text drawn (one gfx_text call)                      */
{
    char k[64]; snprintf(k, sizeof k, "\n%s\n", line);
    char all[sizeof TXT + 2]; all[0] = '\n'; memcpy(all + 1, TXT, (size_t)txtn + 1);
    return strstr(all, k) != 0;
}

/* ---------------------------------------------------------------- the fake B-ICAT */
static const char *CARD[MAXA]; static int ncard;   /* *.APP files on the card                                    */
static char CFG[1024]; static int cfgn = -1;       /* BICAT.CFG (-1: no file)                                     */
static char WR[1024]; static int wrn, wr_open;     /* the last file written                                        */
static uint32_t FWFLAGS;                            /* BICAT_F_RUNTIME flags (BICAT_CAPF_FW_JP on J140 / J141)     */
static int f_open(const char *name, int mode)
{
    if ((mode & 15) == ICAP_O_READ) return !strcmp(name, "BICAT.CFG") && cfgn >= 0 ? 1 : -2;
    wrn = 0; wr_open = 1; return 2;
}
static int rpos;
static int f_read(int fd, void *b, uint32_t n) { if (fd != 1) return -1; int k = cfgn - rpos; if (k > (int)n) k = (int)n; if (k < 0) k = 0; memcpy(b, CFG + rpos, (size_t)k); rpos += k; return k; }
static int f_write(int fd, const void *b, uint32_t n) { if (fd != 2) return -1; memcpy(WR + wrn, b, n); wrn += (int)n; return (int)n; }
static int f_close(int fd) { if (fd == 1) rpos = 0; if (fd == 2 && wr_open) { wr_open = 0; } return 0; }
static int b_probe(uint32_t f, struct bicat_cap *c)
{
    memset(c, 0, sizeof *c);
    if (f == BICAT_F_RUNTIME) { c->value = 4; c->max = BICAT_API_VERSION; c->flags = FWFLAGS; return 0; }
    return ICAP_E_NOSYS;
}
static int b_list(struct bicat_appent *a, int m)
{
    int n = 0;
    for (; n < ncard && n < m; n++) { memset(&a[n], 0, sizeof a[n]); strncpy(a[n].name, CARD[n], 12); a[n].size = 1000; a[n].mtime = (uint32_t)n; }
    return n;
}
static void b_present(void) {}
static struct bicat_svc S_;
static void fake_init(void)
{
    struct icap_svc *s = &S_.icap;
    s->abi_version = 3; s->radio_id = 1; s->size = sizeof S_;
    s->f_open = f_open; s->f_read = f_read; s->f_write = f_write; s->f_close = f_close;
    S_.magic = BICAT_MAGIC; S_.api_version = BICAT_API_VERSION;
    S_.probe = b_probe; S_.app_list = b_list; S_.screen_present = b_present;
    icap_use(&S_.icap);
}

static int fails, checks;
#define CHECK(c, ...) do { checks++; printf("  %s ", (c) ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!(c)) fails++; } while (0)

/* the UTILITIES tab of a card: tiles as drawn */
static void utilities(const char *const *files, int n)
{
    ncard = 0; for (int i = 0; i < n; i++) CARD[ncard++] = files[i];
    tab = 1; page = 0; load_list(); nb = nbi(); txtn = 0; TXT[0] = 0; draw();
}
static int tile(const char *name) { for (int i = 0; i < napps; i++) if (same(apps[i].name, name)) return i; return -1; }

/* SETTINGS: every page drawn (DOWN pages by SROWS rows), the texts of all of them */
static void settings_pages(void)
{
    rows_init(); txtn = 0; TXT[0] = 0;
    for (ctop = 0; ctop < NSK; ctop += SROWS) sdraw();
    ctop = 0;
}

int main(void)
{
    fake_init();

    /* 1. UTILITIES: the release card (tools/mkrelease_prj.py: SYSMON ships, AUDMON does not, D8) */
    printf("== UTILITIES tab\n");
    static const char *const rel[] = { "LAUNCH.APP", "FT8.APP", "SYSMON.APP", "BACKUP.APP", "NIXIE.APP" };
    utilities(rel, 5);
    CHECK(tile("SYSMON.APP") >= 0 && !missing(tile("SYSMON.APP") + nb), "release card: SYSMON is a normal tile");
    CHECK(tile("AUDMON.APP") < 0 && !drawn("AUDMON"), "release card: no AUDMON tile (dev-only, not on the card)");
    CHECK(!drawn("NOT ON CARD"), "release card: no NOT ON CARD tile at all");
    static const char *const nosys[] = { "LAUNCH.APP", "FT8.APP", "BACKUP.APP" };
    utilities(nosys, 3);
    CHECK(tile("SYSMON.APP") >= 0 && missing(tile("SYSMON.APP") + nb) && drawn("NOT ON CARD") && drawn("SYSMON"),
          "card without SYSMON (it ships): greyed SYSMON tile, NOT ON CARD");
    CHECK(tile("AUDMON.APP") < 0 && !drawn("AUDMON"), "card without SYSMON: still no AUDMON tile");
    static const char *const dev[] = { "LAUNCH.APP", "SYSMON.APP", "AUDMON.APP", "CWBAYES.APP" };
    utilities(dev, 4);
    CHECK(tile("AUDMON.APP") >= 0 && !missing(tile("AUDMON.APP") + nb) && drawn("AUDMON") && !drawn("NOT ON CARD"),
          "dev card with AUDMON.APP: AUDMON is a normal tile");

    /* 2. SETTINGS: the Band plan row */
    printf("== SETTINGS: Band plan (region=)\n");
    const char *nocfg = "mycall=N0TEST\r\ntx=0\r\nt2exec=1\r\n";
    struct { uint32_t fl; const char *fw; int shown; } fw[] = {
        { 0, "E140", 0 }, { BICAT_CAPF_FW_141, "E141", 0 }, { BICAT_CAPF_FW_JP, "J140", 1 }, { BICAT_CAPF_FW_JP | BICAT_CAPF_FW_141, "J141", 1 } };
    for (int k = 0; k < 4; k++) {
        FWFLAGS = fw[k].fl;
        strcpy(CFG, nocfg); cfgn = (int)strlen(CFG); cfg_get(read_file("BICAT.CFG", cin, sizeof cin));
        settings_pages();
        CHECK(drawn("Band plan") == fw[k].shown, "%s: the Band plan row is %s", fw[k].fw, fw[k].shown ? "shown" : "not shown");
        CHECK(drawn("Japan") == fw[k].shown, "%s: \"Japan\" (the default value) %s", fw[k].fw, fw[k].shown ? "shown" : "nowhere on the screen");
        int o = cfg_build(cfgn, 1); cout[o > 0 ? o : 0] = 0;
        CHECK(o > 0 && (strstr(cout, "region=") != 0) == fw[k].shown, "%s: SAVE %s region= (file had none)", fw[k].fw, fw[k].shown ? "adds" : "does not add");
    }
    FWFLAGS = 0;                                   /* E140 with a region= line (a card moved from a J radio): kept */
    strcpy(CFG, "mycall=N0TEST\r\nregion=us\r\n"); cfgn = (int)strlen(CFG); cfg_get(read_file("BICAT.CFG", cin, sizeof cin)); rows_init();
    { int o = cfg_build(cfgn, 1); cout[o > 0 ? o : 0] = 0; CHECK(o > 0 && strstr(cout, "region=us\r\n"), "E140: a region= line already in the file is kept as it is"); }
    {   /* the rows that stay: every other key still has its row, the position counter counts the rows shown */
        FWFLAGS = 0; rows_init(); int keys = 0, all = 0; for (int v = 0; v < nrv; v++) keys += SK[RV[v]].key != 0;
        for (int i = 0; i < NSK; i++) all += SK[i].key != 0;
        CHECK(nrv == NSK - 1 && keys == all - 1, "E140: %d rows (%d keys), the region row left out", nrv, keys);
        FWFLAGS = BICAT_CAPF_FW_JP; rows_init();
        CHECK(nrv == NSK, "J140: all %d rows", nrv);
    }

    printf("\n%d checks, %d failed: %s\n", checks, fails, fails ? "FAIL" : "PASS");
    return fails != 0;
}
