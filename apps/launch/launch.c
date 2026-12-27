/* LAUNCH -- B-ICAT HOMEBREW launcher (API 12). Opened from the HOMEBREW button B-ICAT puts on Icom's MENU screen;
 * since API 32 also from the B-ICAT button on Icom's QUICK MENU and by holding the mode box (UI style "Icom-integrated"
 * or "both", BICAT.CFG uistyle=, docs/UI_STYLES.md): then it opens as an Icom-style list ("B-ICAT: FT8", ...) instead of
 * the tile grid. SETTINGS edits every BICAT.CFG key with help on screen and writes the file safely (BICAT.SAV first).
 * Full screen like Icom's MENU: title bar, 5 x 2 app tiles per page, page dots, back button. Tiles show NAME.BIC
 * (40 x 40 / tile icon, docs/GRAPHICS_PLAN.md) when the card has one, else a coloured monogram. Sort: A-Z or newest
 * first (the title-bar button; kept in LAUNCH.CFG). Touch a tile = start that app; back / EXIT = the app that ran
 * before. Needs B-ICAT API 12 and t2exec=1 (the full screen). SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"

#define W 480
#define H BICAT_SCREEN_H                     /* 252 (API 28) */
#define SCR_Y BICAT_SCREEN_Y
#define MAXA 64
#define COLS 5
#define ROWS 2
#define PER (COLS * ROWS)
#define TW 88
#define TH 86

/* ---- catalog: display name, tab, RX/TX for every known app (docs/APP_INVENTORY.md). Unknown files: APPS tab. ---- */
struct cat { const char *file, *name; char tab; const char *rxtx; };
static const struct cat CAT[] = {
    { "FT8.APP", "FT8", 'A', "RX+TX" }, { "FT4.APP", "FT4", 'A', "RX+TX" }, { "JS8.APP", "JS8", 'A', "RX+TX" }, { "Q65.APP", "Q65", 'A', "RX+TX" }, { "JT4.APP", "JT4", 'A', "RX+TX" }, { "PI4.APP", "PI4", 'A', "RX+TX" },
    { "JT65.APP", "JT65", 'A', "RX+TX" }, { "JT9.APP", "JT9", 'A', "RX+TX" },   /* 2026-12-25 (work/jtk): G4 JT65 / JT9 */
    { "WSPR.APP", "WSPR", 'A', "RX+TX" }, { "BBIT.APP", "B-BIT", 'A', "RX+TX" }, { "BBIT2.APP", "B-BIT 2", 'A', "RX+TX" }, { "CWDX.APP", "CWDX", 'A', "RX" },
    { "FRANKEN.APP", "FRANKEN", 'A', "RX+TX" }, { "HELL.APP", "HELL", 'A', "TX" }, { "NAVTEX.APP", "NAVTEX", 'A', "RX" }, { "WEFAX.APP", "WEFAX", 'A', "RX" }, { "FREEDV.APP", "FREEDV", 'A', "RX" }, { "POCSAG.APP", "POCSAG", 'A', "RX" }, { "SSTV.APP", "SSTV", 'A', "TX" },
    { "BEAST.APP", "BEAST", 'A', "RX" }, { "NIXIE.APP", "NIXIE", 'A', "CLOCK" }, { "SCOPE3D.APP", "SCOPE3D", 'A', "RX" },
    { "DTMF.APP", "DTMF", 'A', "RX" }, { "POTA.APP", "POTA/SOTA", 'A', "LOG" }, { "CONTEST.APP", "CONTEST", 'A', "LOG" }, { "DXCLUS.APP", "DX CLUS", 'A', "NET" },   /* 2026-12-24: DTMF, POTA; 2026-12-25 (w1log): SOTA, CONTEST, DX cluster */
    { "MAIL.APP", "MAIL", 'A', "RX+TX" },          /* 2026-12-24: packet mailbox + Winlink telnet */
    { "HOTSPOT.APP", "HOTSPOT", 'A', "NET" },     /* 2026-12-25: M17 reflector listener over Wi-Fi (never RF) */
    { "BILLYSPT.APP", "BILLYSPOT", 'A', "NET+RF" },   /* 2026-12-25 (work/billyspot): DMR / YSF / P25 / NXDN / M17 hotspot and bridge */
    { "WX.APP", "WEATHER", 'A', "NET" }, { "SWLIST.APP", "SW LIST", 'A', "RX" },   /* 2026-12-25 (work/bfgap): G56 EiBi broadcast list */          /* 2026-12-25 (work/bfgap): G45 weather over plain HTTP (Open-Meteo) */
    { "SAT.APP", "SAT", 'A', "RX" }, { "FOX.APP", "FOX", 'A', "RX" }, { "SCOUT.APP", "SCOUT", 'A', "RX" }, { "MORSE.APP", "MORSE", 'A', "TRAIN" },   /* 2026-12-25: wave 1 receive apps */
    { "SYSMON.APP", "SYSMON", 'U', "TOOL" }, { "AUDMON.APP", "AUDMON", 'U', "TOOL" }, { "BACKUP.APP", "BACKUP", 'U', "TOOL" },
    { "CWMF.APP", "CW MF", 'U', "LAB" }, { "CWFIT.APP", "CW FIT", 'U', "LAB" }, { "CWSKIM.APP", "CW SKIM", 'U', "LAB" },
    { "CWBAYES.APP", "CW BAYES", 'U', "LAB" }, { "CWNN.APP", "CW NN", 'U', "LAB" },
    { "PARROT.APP", "PARROT", 'U', "TEST" }, { "VOXTEST.APP", "VOXTEST", 'U', "TEST" }, { "PTTSCAN.APP", "PTTSCAN", 'U', "TEST" },
    { "TXTEST.APP", "TXTEST", 'U', "TEST" }, { "SDWTEST.APP", "SDWTEST", 'U', "TEST" },
    { "FRNKTEST.APP", "FRNKTEST", 'U', "TEST" }, { "SVCDUMP.APP", "SVCDUMP", 'U', "TEST" },
    { "CRASHD.APP", "CRASH D", 'U', "TEST" }, { "CRASHP.APP", "CRASH P", 'U', "TEST" }, { "CRASHU.APP", "CRASH U", 'U', "TEST" },
    { "HANG.APP", "HANG", 'U', "TEST" },
    { "LAUNCH.APP", 0, 'H', 0 }, { "CWDXSET.APP", 0, 'H', 0 },     /* hidden: this launcher; CWDX's SET form      */
    { "AUTOSET.APP", 0, 'H', 0 }, { "JS8C.APP", 0, 'H', 0 },       /* hidden: the auto-sequence form; JS8's
                                                                      compressed-text decoder (JS8 > SET > Decoder) */
};
#define NCAT (int)(sizeof CAT / sizeof CAT[0])
static const char *const STD_UTIL[] = { "SYSMON.APP" };   /* ships (mkrelease_prj.py): greyed when missing; AUDMON etc. (D8): only when on the card */
static int tab;                                                         /* 0 APPS, 1 UTILITIES                      */
static char msg[64];
static struct bicat_appent apps[MAXA];
static int napps, page, sort_date;
static char prev[16];
static uint8_t bic[6144];
static struct gfx_surf S;

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int scmp(const char *a, const char *b) { while (*a && (*a | 32) == (*b | 32)) { a++; b++; } return (*a | 32) - (*b | 32); }
static int same(const char *a, const char *b) { return scmp(a, b) == 0; }

static void sort_apps(void)
{
    for (int i = 1; i < napps; i++) {
        struct bicat_appent t = apps[i]; int j = i - 1;
        while (j >= 0 && (sort_date ? apps[j].mtime < t.mtime : scmp(apps[j].name, t.name) > 0)) { apps[j + 1] = apps[j]; j--; }
        apps[j + 1] = t;
    }
}

static int scmp(const char *a, const char *b);
static const struct cat *cat_of(const char *f) { for (int i = 0; i < NCAT; i++) if (scmp(CAT[i].file, f) == 0) return &CAT[i]; return 0; }
static char tab_of(const char *f) { const struct cat *c = cat_of(f); return c ? c->tab : 'A'; }
static int missing(int a);
static void load_list(void)
{
    struct bicat_appent tmp[MAXA];
    int n = bicat_app_list(tmp, MAXA);
    napps = 0;
    for (int i = 0; i < n && napps < MAXA; i++) if (tab_of(tmp[i].name) == (tab ? 'U' : 'A')) apps[napps++] = tmp[i];
    if (tab) for (int k = 0; k < (int)(sizeof STD_UTIL / sizeof STD_UTIL[0]) && napps < MAXA; k++) {   /* standard utilities not on the card */
        int have = 0; for (int i = 0; i < n; i++) if (scmp(tmp[i].name, STD_UTIL[k]) == 0) have = 1;
        if (!have) { const char *f = STD_UTIL[k]; int j = 0; for (; f[j] && j < 15; j++) apps[napps].name[j] = f[j]; apps[napps].name[j] = 0;
                     apps[napps].size = 0; apps[napps].mtime = 0; napps++; }
    }
    sort_apps();
}

static void cfg_load(void)
{
    char b[64]; int fd = icap_open("LAUNCH.CFG", ICAP_O_READ);
    if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd);
    if (n > 0) { b[n] = 0; for (int i = 0; i + 9 < n; i++) if (b[i] == 's' && b[i + 1] == 'o' && b[i + 4] == '=') { sort_date = b[i + 5] == 'd'; break; } }
}
/* MAIL.APP keeps its unread count in LOGS\MAILNEW.TXT (one number): the MAIL tile shows it as a badge */
static int mail_new;
static void mail_new_load(void)
{
    char b[8]; int fd = icap_open("LOGS\\MAILNEW.TXT", ICAP_O_READ); mail_new = 0;
    if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd);
    for (int i = 0; i < n && b[i] >= '0' && b[i] <= '9' && mail_new < 1000; i++) mail_new = mail_new * 10 + (b[i] - '0');
}
static void cfg_save(void)
{
    int fd = icap_open("LAUNCH.CFG", ICAP_O_WRITE);
    if (fd < 0) return;
    const char *t = sort_date ? "sort=date\r\n" : "sort=name\r\n";
    icap_write(fd, t, (uint32_t)slen(t)); icap_close(fd);
}

#define C_BG    GFX_ARGB(0xff, 0x00, 0x00, 0x00)
#define C_BAR   GFX_ARGB(0xff, 0x40, 0x3c, 0x39)
#define C_TILE  GFX_ARGB(0xff, 0x24, 0x27, 0x2b)
#define C_TILE2 GFX_ARGB(0xff, 0x30, 0x34, 0x39)
#define C_EDGE  GFX_ARGB(0xff, 0x5a, 0x5e, 0x64)
#define C_TXT   GFX_ARGB(0xff, 0xff, 0xff, 0xff)
#define C_DIM   GFX_ARGB(0xff, 0x90, 0x96, 0x9c)
#define C_ACC   GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)

static int tile_x(int col) { return 8 + col * (TW + 6); }
static int tile_y(int row) { return 32 + row * (TH + 8); }
/* the built-in screens (in the firmware, B-ICAT API 17) come first, then the card's apps */
#define NB 3
static const char *const BI_NAME[NB] = { "B-ICAT", "STATUS", "ABOUT" };
static int nbi(void) { return !tab || bicat_builtin_open(0) == ICAP_E_NOSYS ? 0 : NB; }   /* UTILITIES tab only    */
static int nb;
static int total(void) { return nb + napps; }
static const char *tile_name(int a) { return a < nb ? BI_NAME[a] : apps[a - nb].name; }
static const char *disp_name(int a) { if (a < nb) return BI_NAME[a]; const struct cat *c = cat_of(apps[a - nb].name); return c && c->name ? c->name : apps[a - nb].name; }
static int missing(int a) { return a >= nb && apps[a - nb].size == 0; }
static int pages(void) { return total() ? (total() + PER - 1) / PER : 1; }

/* icon: NAME.BIC from the card, else a monogram in a colour taken from the name */
static void icon(int x, int y, const char *name, const char *dn)
{
    char f[16]; int k = 0;
    while (name[k] && name[k] != '.' && k < 8) { f[k] = name[k]; k++; }
    f[k++] = '.'; f[k++] = 'B'; f[k++] = 'I'; f[k++] = 'C'; f[k] = 0;
    int fd = icap_open(f, ICAP_O_READ), n = 0;
    if (fd >= 0) { n = icap_read(fd, bic, sizeof bic); icap_close(fd); }
    int iw, ih;
    if (n > 0 && gfx_bic_info(bic, (uint32_t)n, &iw, &ih) == 0 && iw <= 64 && ih <= 40) { gfx_bic_draw(&S, x + (TW - iw) / 2, y + 18 + (40 - ih) / 2, bic, (uint32_t)n); return; }
    uint32_t h = 2166136261u; for (const char *p = name; *p && *p != '.'; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    static const gfx_px pal[6] = { GFX_ARGB(0xff, 0xd9, 0x77, 0x1f), GFX_ARGB(0xff, 0x2f, 0x7d, 0xc4), GFX_ARGB(0xff, 0x2e, 0x9a, 0x5b),
                                   GFX_ARGB(0xff, 0xb0, 0x3a, 0x48), GFX_ARGB(0xff, 0x7a, 0x55, 0xc0), GFX_ARGB(0xff, 0x2a, 0x9d, 0xa3) };
    gfx_fill(&S, x + 22, y + 18, 44, 40, pal[h % 6]);
    gfx_frame(&S, x + 22, y + 18, 44, 40, C_TXT);
    char m[3] = { dn[0], dn[1] && dn[1] != '.' && dn[1] != '-' ? dn[1] : dn[1] == '-' && dn[2] ? dn[2] : 0, 0 };
    int w = gfx_text_w(m, GFX_FONT_L);
    gfx_text(&S, x + (TW - w) / 2, y + 26, m, GFX_FONT_L, C_TXT);
}

static void draw(void)
{
    gfx_fill(&S, 0, 0, W, H, C_BG);
    gfx_fill(&S, 0, 0, W, 24, C_BAR);
    for (int t = 0; t < 2; t++) {                                       /* tabs: APPS | UTILITIES           */
        int x = t ? 240 : 120, w = t ? 120 : 104;
        gfx_fill(&S, x, 2, w, 20, t == tab ? C_ACC : C_TILE2); gfx_frame(&S, x, 2, w, 20, C_EDGE);
        const char *l = t ? "UTILITIES" : "APPS";
        gfx_text(&S, x + (w - gfx_text_w(l, GFX_FONT_S)) / 2, 4, l, GFX_FONT_S, t == tab ? C_BG : C_TXT);
    }
    gfx_fill(&S, 392, 2, 84, 20, C_TILE2); gfx_frame(&S, 392, 2, 84, 20, C_EDGE);       /* sort toggle            */
    gfx_text(&S, 400, 4, sort_date ? "NEWEST" : "A - Z", GFX_FONT_S, C_ACC);
    gfx_fill(&S, 2, 2, 92, 20, C_TILE2); gfx_frame(&S, 2, 2, 92, 20, C_EDGE);           /* settings              */
    gfx_text(&S, 10, 4, "SETTINGS", GFX_FONT_S, C_TXT);
    if (!total()) gfx_text(&S, 60, 110, "No apps (*.APP) in \\IC-705\\Apps", GFX_FONT_S, C_DIM);
    for (int i = 0; i < PER; i++) {
        int a = page * PER + i; if (a >= total()) break;
        const char *tn = tile_name(a), *dn = disp_name(a);
        int x = tile_x(i % COLS), y = tile_y(i / COLS);
        gfx_fill(&S, x, y, TW, TH, C_TILE); gfx_fill(&S, x + 1, y + 1, TW - 2, TH / 2, C_TILE2);
        gfx_frame(&S, x, y, TW, TH, a < nb ? GFX_ARGB(0xff, 0x2f, 0x7d, 0xc4) : same(tn, prev) ? C_ACC : C_EDGE);
        if (!missing(a)) icon(x, y, tn, dn);
        if (mail_new && a >= nb && same(tn, "MAIL.APP")) {                  /* unread mail                    */
            char b[5]; int k = 0, v = mail_new > 99 ? 99 : mail_new; if (v >= 10) b[k++] = (char)('0' + v / 10); b[k++] = (char)('0' + v % 10); b[k] = 0;
            int bw = gfx_text_w(b, GFX_FONT_S) + 8;
            gfx_fill(&S, x + TW - bw - 2, y + 16, bw, 18, C_ACC); gfx_text(&S, x + TW - bw + 2, y + 17, b, GFX_FONT_S, C_BG); }
        char nm[11]; int k = 0; while (dn[k] && dn[k] != '.' && k < 10) { nm[k] = dn[k]; k++; } nm[k] = 0;
        int w = gfx_text_w(nm, GFX_FONT_S);
        gfx_text(&S, x + (TW - w) / 2, y + TH - 22, nm, GFX_FONT_S, missing(a) ? C_DIM : C_TXT);
        {   const struct cat *c = a < nb ? 0 : cat_of(tn);                  /* tag: RX / TX / ..., firmware      */
            const char *tg = a < nb ? "FIRMWARE" : missing(a) ? "NOT ON CARD" : c && c->rxtx ? c->rxtx : "";
            gfx_text(&S, x + 3, y + 1, tg, GFX_FONT_S, a < nb ? GFX_ARGB(0xff, 0x6f, 0xb0, 0xf0) : C_DIM); }
    }
    int np = pages();                                                   /* page dots, as Icom's MENU     */
    for (int p = 0; p < np && p < 6; p++) {
        int cx = W / 2 - (np - 1) * 22 + p * 44;
        gfx_fill(&S, cx - 12, 218, 24, 24, p == page ? C_TXT : GFX_ARGB(0xff, 0x40, 0x40, 0x40));
        char d[2] = { (char)('1' + p), 0 };
        gfx_text(&S, cx - 4, 222, d, GFX_FONT_S, p == page ? C_BG : C_TXT);
    }
    gfx_fill(&S, 400, 214, 72, 34, C_TILE2); gfx_frame(&S, 400, 214, 72, 34, C_EDGE);   /* back                   */
    gfx_text(&S, 420, 223, "EXIT", GFX_FONT_S, C_TXT);
    if (msg[0]) gfx_text(&S, 8, 246 - 16, msg, GFX_FONT_S, C_ACC);
    bicat_screen_present();
}

/* ---- SETTINGS (API 13; every key and on-screen help since API 32): the owner never has to edit BICAT.CFG, and a file
 * edited on a PC still works (the screen reads it and keeps every line it does not know). One row per key: touch it
 * once to read its help, again to change it. SAVE writes the whole file to BICAT.SAV, reads it back, and only then
 * rewrites BICAT.CFG the same way (docs/UI_STYLES.md section 4). Defaults are the runtime's own (cfg.c). ---- */
enum { K_HEAD, K_TEXT, K_NUM, K_OPT, K_APP };
struct sk { const char *key, *label; uint8_t kind, max; uint16_t lo, hi; const char *opts, *vals, *def, *help; uint8_t fw; };
#define FW_J 1                                       /* sk.fw: only Icom's Japanese firmware (J140 / J141) reads it */
static const struct sk SK[] = {
    { 0, "STATION", K_HEAD, 0, 0, 0, 0, 0, 0, 0 },
    { "mycall", "Call sign", K_TEXT, 10, 0, 0, 0, 0, "",
      "Your call sign. FT8, FT4, JS8, WSPR, Q65 and the logs send and record it. Example: N0CALL." },
    { "locator", "Locator", K_TEXT, 6, 0, 0, 0, 0, "",
      "Your Maidenhead grid square, 4 or 6 characters (EM73 or EM73AB). FT8 and WSPR messages carry it." },
    { "gpsloc", "Locator from GPS", K_OPT, 1, 0, 0, "Off|On", 0, "0",
      "On: the locator follows the radio's own GPS fix (GPS must be on). Off: the locator above is used." },
    { 0, "TRANSMIT", K_HEAD, 0, 0, 0, 0, 0, 0, 0 },
    { "tx", "Transmit allowed", K_OPT, 1, 0, 0, "Off|On", 0, "0",
      "Apps may key the radio (USB-D or FM-D, DATA MOD = WLAN). Use a dummy load first. Off: no app can transmit." },
    { "txmax", "TX time limit (s)", K_NUM, 3, 5, 600, 0, 0, "120",
      "B-ICAT unkeys any app transmission after this many seconds, whatever the app does. 5 to 600." },
    { "txgain", "TX audio level (%)", K_NUM, 3, 1, 100, 0, 0, "100",
      "Level of the app audio sent to the transmitter, 1 to 100 %. Lower it if the ALC meter rises." },
    { "txboot", "Transmit at power-on", K_OPT, 4, 0, 0, "Keep tx|Off at power-on", "keep|off", "keep",
      "Off at power-on: no app transmits after switch-on until you SAVE here (arms it until switch-off). Keep: "
      "Transmit allowed holds from power-on." },
    { "txpwr", "TX power ceiling (%)", K_NUM, 3, 1, 100, 0, 0, "100",
      "Apps may not transmit while Icom's RF POWER is above this. B-ICAT never changes RF POWER. 100 = no ceiling." },
    { "txidle", "Idle operator (min)", K_NUM, 3, 0, 600, 0, 0, "0",
      "Refuse transmissions an app starts by itself when nobody touched the radio, a key or the PTT for this long. "
      "0 = off." },
    { 0, "APPS AND MEMORY", K_HEAD, 0, 0, 0, 0, 0, 0, 0 },
    { "run", "Start at power-on", K_APP, 12, 0, 0, 0, 0, "",
      "App started when the radio powers on with this card. None: the radio starts like stock." },
    { "t2exec", "Module region", K_OPT, 1, 0, 0, "Off|On", 0, "0",
      "Needed for FRANKEN voice and CWDX engines, FT8 / WSPR decoders and every full screen, this one too. Off: "
      "this screen will not open again (edit BICAT.CFG on a PC)." },
    { "hfview", "HF apps start in", K_OPT, 1, 0, 0, "Half screen|Full screen", 0, "0",
      "FT8, JT4, PI4, WSPR: the decode list under Icom's screen, or the full screen (needs the module region)." },
    { "rate", "Audio rate at start", K_OPT, 5, 0, 0, "8 kHz|24 kHz|48 kHz", "8000|24000|48000", "8000",
      "Receive audio rate before an app chooses its own. Apps set what they need; leave 8 kHz." },
    { 0, "SCREEN", K_HEAD, 0, 0, 0, 0, 0, 0, 0 },
    { "uistyle", "UI style", K_OPT, 1, 0, 0, "B-ICAT launcher|Icom-integrated|Both", 0, "0",
      "Launcher: MENU > HOMEBREW. Icom-integrated: QUICK > B-ICAT, and hold the mode box for the digital modes. "
      "Both: all of them." },
    { "overlay", "B-ICAT panel", K_OPT, 1, 0, 0, "Off|On", 0, "0",
      "The 120-line app panel on Icom's main screen (app text, decode lists). It always steps aside for Icom." },
    { "strip", "SYSMON strip", K_OPT, 1, 0, 0, "Off|On", 0, "1",
      "One line of CPU, card and app state in Icom's top row. It steps aside whenever Icom draws there." },
    { "scopeal", "Scope auto level", K_OPT, 1, 0, 0, "Off|On", 0, "1",
      "On: the scope keeps the noise floor near the bottom on every band, REF sets its height. Off: Icom's REF only." },
    { 0, "LOGGING  (LOGS folder, one file per day)", K_HEAD, 0, 0, 0, 0, 0, 0, 0 },
    { "log", "Decoded messages", K_OPT, 1, 0, 0, "Off|On", 0, "1",
      "Every decode of every app goes to LOGS\\YYMMDD.TXT with time and frequency." },
    { "txlog", "Transmissions", K_OPT, 1, 0, 0, "Off|On", 0, "1",
      "Each transmission (start, end, length, why it ended) goes into the same daily log." },
    { "spots", "Spots", K_OPT, 1, 0, 0, "Off|On", 0, "1",
      "Stations the decoders hear go to LOGS\\SPOTS.TXT (call, mode, frequency, time)." },
    { "sysmon", "SYSMON log (s)", K_NUM, 4, 0, 9999, 0, 0, "0",
      "Every N seconds a line of system state (CPU, memory, card) to LOGS\\SYSMON.CSV. 0 = off." },
    { 0, "EXPERT", K_HEAD, 0, 0, 0, 0, 0, 0, 0 },
    { "region", "Band plan", K_OPT, 2, 0, 0, "Japan|USA|Europe", "jp|us|eu", "jp",
      "Japanese radio (J140 / J141) only: the USA or Europe band plan Icom ships for those versions (no out-of-band "
      "TX). Power the radio off and on after SAVE. Not shown on E140 / E141 (they ignore it).", FW_J },
    { "rxwide", "Extended receive", K_OPT, 1, 0, 0, "Off|VHF/UHF wide|Wide + LF", 0, "0",
      "Experimental: receive 200-225 and 470-510 MHz (Wide + LF: also down to 10 kHz). Receive only." },
    { "dev", "Developer link", K_OPT, 1, 0, 0, "Off|On", 0, "0",
      "Lets a PC write radio memory over CI-V (12 2d). Development only: keep it Off." },
    { "miclisten", "Mic listen for apps", K_OPT, 1, 0, 0, "Off|On", 0, "0",
      "Experimental: apps may hear the hand mic while the radio receives (never transmits for it). Not yet checked "
      "on a real radio: keep it Off." },
};
#define NSK (int)(sizeof SK / sizeof SK[0])
#define CFG_MAX 511                                  /* the runtime reads the first 511 bytes of BICAT.CFG (cfg.c)  */
static char cin[1024], cout[1024], cchk[1024], sv[NSK][16], ival[16];
static int csel = 1, ctop, cdirty, cover;           /* selected row, first row shown (positions in RV), unsaved,  */
                                                    /* file too long                                              */
/* the rows this radio shows (SK indexes): a FW_J key only on Icom's Japanese firmware (B-ICAT says which in probe
 * BICAT_F_RUNTIME, BICAT_CAPF_FW_JP); on E140 / E141 the runtime does not read it, so the screen neither shows it nor
 * adds it on SAVE (a line already in the file is kept as it is) */
static uint8_t RV[NSK]; static int nrv, fw_jp;
static int row_off(int i) { return SK[i].fw == FW_J && !fw_jp; }
static void rows_init(void)
{
    struct bicat_cap c;
    fw_jp = bicat_probe(BICAT_F_RUNTIME, &c) == 0 && (c.flags & BICAT_CAPF_FW_JP);
    nrv = 0; for (int i = 0; i < NSK; i++) if (!row_off(i)) RV[nrv++] = (uint8_t)i;
}
static const char *cmsg;                            /* status line (title bar, right)                             */
static int cmsg_bad;

static int read_file(const char *f, char *b, int max)   /* bytes read; -1 = no such file                            */
{
    int fd = icap_open(f, ICAP_O_READ), n = 0;
    if (fd < 0) return -1;
    n = icap_read(fd, b, (uint32_t)(max - 1)); icap_close(fd);
    if (n < 0) n = 0;
    b[n] = 0; return n;
}
static int keyat(const char *l, int e, const char *k) { int j = 0; while (k[j] && l[j] == k[j]) j++; return !k[j] && j < e && l[j] == '='; }
static void cfg_get(int n)
{
    cover = n > CFG_MAX;
    for (int i = 0; i < NSK; i++) {
        sv[i][0] = 0; if (!SK[i].key) continue;
        int k = 0; for (const char *d = SK[i].def; d[k]; k++) sv[i][k] = d[k]; sv[i][k] = 0;
        for (int a = 0; a < n; ) { int e = a; while (e < n && cin[e] != '\n') e++;
            if (keyat(cin + a, e - a, SK[i].key) && a < CFG_MAX) {           /* the radio sees the first 511 bytes */
                int v = a + slen(SK[i].key) + 1, o = 0;
                while (v < e && cin[v] != '\r' && cin[v] != ' ' && cin[v] != '\t' && o < 15) sv[i][o++] = cin[v++]; sv[i][o] = 0;
                if (SK[i].key[0] == 'h' && (sv[i][0] | 32) == 'a') { sv[i][0] = '1'; sv[i][1] = 0; } }   /* hfview=A = full */
            a = e + 1; }
    }
}
/* the file: the user's lines in their order (known keys get the screen's value, a repeated key is dropped), then the
 * known keys the file did not have. Over 511 bytes: comment lines are left out. Returns the length or -1. */
static int cfg_build(int n, int comments)
{
    int o = 0; uint8_t done[NSK]; for (int i = 0; i < NSK; i++) done[i] = 0;   /* a loop: an initialiser of 40+ bytes is a memset call */
    for (int a = 0; a < n; ) {
        int e = a; while (e < n && cin[e] != '\n') e++;
        int le = e; while (le > a && (cin[le - 1] == '\r' || cin[le - 1] == ' ')) le--;
        int hit = -1; for (int i = 0; i < NSK; i++) if (SK[i].key && keyat(cin + a, le - a, SK[i].key)) { hit = i; break; }
        int skip = (hit >= 0 && done[hit]) || (!comments && cin[a] == '#') || le == a;
        if (!skip) {
            if (o + (le - a) + 24 > (int)sizeof cout) return -1;
            if (hit >= 0) { const char *k = SK[hit].key; while (*k) cout[o++] = *k++; cout[o++] = '='; for (const char *v = sv[hit]; *v; ) cout[o++] = *v++; done[hit] = 1; }
            else for (int j = a; j < le; j++) cout[o++] = cin[j];
            cout[o++] = '\r'; cout[o++] = '\n';
        }
        a = e + 1;
    }
    for (int i = 0; i < NSK; i++) if (SK[i].key && !done[i] && !row_off(i)) {
        if (o + 24 > (int)sizeof cout) return -1;
        const char *k = SK[i].key; while (*k) cout[o++] = *k++; cout[o++] = '='; for (const char *v = sv[i]; *v; ) cout[o++] = *v++;
        cout[o++] = '\r'; cout[o++] = '\n'; }
    return o;
}
/* write a whole file and read it back: 0, or the error (ICAP_E_FULL: the card is full, B-ICAT refused the write) */
static int write_verify(const char *f, const char *b, int n)
{
    int fd = icap_open(f, ICAP_O_WRITE);
    if (fd < 0) return fd;
    int w = icap_write(fd, b, (uint32_t)n); int c = icap_close(fd);
    if (w != n) return w < 0 ? w : ICAP_E_IO;
    if (c < 0) return c;
    int r = read_file(f, cchk, sizeof cchk);
    if (r != n) return ICAP_E_IO;
    for (int i = 0; i < n; i++) if (cchk[i] != b[i]) return ICAP_E_IO;
    return 0;
}
/* SAVE: 1. the new file goes completely to BICAT.SAV (a new file is refused on a full card: nothing changed);
 * 2. read back; 3. only then BICAT.CFG is rewritten in place (its own clusters: allowed on a full card) and read back;
 * a torn BICAT.CFG (power lost in step 3) is put back from BICAT.SAV the next time this app opens (cfg_repair). */
static int bcfg_save(void)
{
    int n = read_file("BICAT.CFG", cin, sizeof cin); if (n < 0) n = 0;
    int o = cfg_build(n, 1);
    if (o < 0 || o > CFG_MAX) o = cfg_build(n, 0);                    /* too long for the radio: drop the comments  */
    if (o < 0 || o > CFG_MAX) { cmsg = "Too many lines: not saved (511 bytes max)"; return -1; }
    int r = write_verify("BICAT.SAV", cout, o);
    if (r == ICAP_E_FULL) { cmsg = "SD card full: nothing changed"; return -1; }
    if (r) { cmsg = "SD card error: nothing changed"; return -1; }
    r = write_verify("BICAT.CFG", cout, o);
    if (r) r = write_verify("BICAT.CFG", cout, o);                    /* once more                                  */
    if (r) { cmsg = "BICAT.CFG not written: BICAT.SAV has it"; return -1; }
    bicat_cfg_reload();
    cmsg = "Saved"; cover = 0;
    return 0;
}
static int cfg_repair(void)                                           /* 1 = BICAT.CFG was put back                 */
{
    if (read_file("BICAT.CFG", cin, sizeof cin) != 0) return 0;       /* present with content (or deleted on a PC)  */
    int m = read_file("BICAT.SAV", cout, sizeof cout);
    if (m <= 0 || write_verify("BICAT.CFG", cout, m)) return 0;
    bicat_cfg_reload();
    return 1;
}

/* value shown for row i */
static int opt_idx(int i)
{
    if (!SK[i].vals) { int v = 0; for (const char *p = sv[i]; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0'; return v; }
    int k = 0; const char *p = SK[i].vals;
    for (;;) { int j = 0; while (p[j] && p[j] != '|' && sv[i][j] == p[j]) j++;
               if ((!p[j] || p[j] == '|') && !sv[i][j]) return k;
               while (*p && *p != '|') p++;
               if (!*p) return -1;
               p++; k++; }
}
static void nth(const char *o, int k, char *out, int max)          /* k-th "A|B|C" part                             */
{
    while (*o && k) if (*o++ == '|') k--;
    int i = 0; while (*o && *o != '|' && i < max - 1) out[i++] = *o++;
    out[i] = 0;
}
static int nopts(const char *o) { int n = 1; for (; *o; o++) if (*o == '|') n++; return n; }
static void shown(int i, char *out, int max)
{
    const struct sk *k = &SK[i];
    if (k->kind == K_OPT) { int x = opt_idx(i); if (x < 0 || x >= nopts(k->opts)) { nth(sv[i], 0, out, max); return; } nth(k->opts, x, out, max); return; }
    if (k->kind == K_APP && !sv[i][0]) { nth("None", 0, out, max); return; }
    nth(sv[i][0] ? sv[i] : "-", 0, out, max);
}

#define SROWS 5
#define SROW_H 28
#define SROW_Y 26
#define HELP_Y (SROW_Y + SROWS * SROW_H + 2)
#define SBTN_Y 218
static void sbutton(int i, const char *t, int hot)
{
    int x = 4 + i * 120;
    gfx_fill(&S, x, SBTN_Y, 112, 32, hot ? C_ACC : C_TILE2); gfx_frame(&S, x, SBTN_Y, 112, 32, C_EDGE);
    gfx_text(&S, x + (112 - gfx_text_w(t, GFX_FONT_S)) / 2, SBTN_Y + 8, t, GFX_FONT_S, hot ? C_BG : C_TXT);
}
static void help_text(const char *t, gfx_px col)                    /* word-wrapped, 3 lines of 58 characters        */
{
    char l[60]; int y = HELP_Y + 4;
    while (*t && y < SBTN_Y - 14) {
        int n = 0, cut = 0;
        while (t[n] && n < 58) { if (t[n] == ' ') cut = n; n++; }
        if (t[n] && cut) n = cut;
        for (int i = 0; i < n; i++) l[i] = t[i];
        l[n] = 0;
        gfx_text(&S, 10, y, l, GFX_FONT_S, col);
        t += n; while (*t == ' ') t++;
        y += 16;
    }
}
static void sdraw(void)
{
    char t[40], *p;
    gfx_fill(&S, 0, 0, W, H, C_BG);
    gfx_fill(&S, 0, 0, W, 24, C_BAR);
    gfx_text(&S, 8, 4, "B-ICAT SETTINGS", GFX_FONT_S, C_ACC);
    if (cmsg) gfx_text(&S, W - 8 - gfx_text_w(cmsg, GFX_FONT_S), 4, cmsg, GFX_FONT_S, cmsg_bad ? GFX_ARGB(0xff, 0xff, 0x50, 0x40) : C_TXT);
    else { p = t; p = gfx_utoa(p, (uint32_t)csel + 1u); *p++ = '/'; p = gfx_utoa(p, (uint32_t)nrv); *p = 0;
           gfx_text(&S, W - 8 - gfx_text_w(t, GFX_FONT_S), 4, t, GFX_FONT_S, C_DIM); }
    for (int r = 0; r < SROWS; r++) {
        int v = ctop + r, y = SROW_Y + r * SROW_H;
        if (v >= nrv) break;
        int i = RV[v];
        if (SK[i].kind == K_HEAD) {
            gfx_text(&S, 8, y + 7, SK[i].label, GFX_FONT_S, C_ACC);
            gfx_hline(&S, 0, y + SROW_H - 3, W, C_ACC);
            continue;
        }
        if (v == csel) gfx_fill(&S, 0, y, W, SROW_H - 2, GFX_ARGB(0xff, 0x2a, 0x5a, 0x80));
        gfx_text(&S, 14, y + 6, SK[i].label, GFX_FONT_S, v == csel ? C_TXT : C_DIM);
        shown(i, t, 24);
        gfx_text(&S, 214, y + 2, t, GFX_FONT_L, C_TXT);
        if (v == csel) gfx_text(&S, W - 60, y + 6, SK[i].kind == K_OPT ? "<tap>" : "<edit>", GFX_FONT_S, C_ACC);
        gfx_hline(&S, 8, y + SROW_H - 2, W - 16, C_TILE2);
    }
    {   int h = SROWS * SROW_H, bh = h * SROWS / nrv, by = SROW_Y + h * ctop / nrv;  /* scroll bar                */
        gfx_fill(&S, W - 4, SROW_Y, 3, h, C_TILE); gfx_fill(&S, W - 4, by, 3, bh < 8 ? 8 : bh, C_EDGE); }
    gfx_fill(&S, 0, HELP_Y, W, SBTN_Y - HELP_Y - 2, GFX_ARGB(0xff, 0x14, 0x1a, 0x22));
    gfx_frame(&S, 0, HELP_Y, W, SBTN_Y - HELP_Y - 2, C_TILE2);
    if (cover) help_text("BICAT.CFG is longer than 511 bytes: the radio reads only the start. SAVE writes it shorter.", GFX_ARGB(0xff, 0xff, 0x50, 0x40));
    else if (SK[RV[csel]].kind != K_HEAD) {
        int c = RV[csel], warn = SK[c].key[0] == 't' && SK[c].key[1] == '2' && sv[c][0] == '0';   /* module region off */
        help_text(SK[c].help, warn ? GFX_ARGB(0xff, 0xff, 0x50, 0x40) : C_TXT);
    }
    sbutton(0, "EXIT", 0); sbutton(1, "UP", 0); sbutton(2, "DOWN", 0); sbutton(3, "SAVE", cdirty);
    bicat_screen_present();
}

/* text / number: B-ICAT's own keyboard (form_poll with one field, opened in edit mode); two forms in turn, because
 * form_poll redraws only for a form it did not draw last */
static void sedit(int i)
{
    static struct bicat_form fa, fb; static int which;
    struct bicat_form *f = which ? &fb : &fa; which ^= 1;
    struct bicat_field fl = { SK[i].label, ival, SK[i].max, SK[i].kind == K_NUM ? BICAT_FK_NUM : BICAT_FK_TEXT, 0, 0 };
    for (unsigned k = 0; k < sizeof *f; k++) ((char *)f)[k] = 0;
    int n = 0; while (sv[i][n] && n < SK[i].max) { ival[n] = sv[i][n]; f->kbuf[n] = sv[i][n]; n++; }
    ival[n] = 0; f->klen = (uint8_t)n;
    f->title = "B-ICAT SETTINGS"; f->fld = &fl; f->n = 1; f->edit = 1;
    for (;;) {
        int r = bicat_form_poll(f);
        if (r == BICAT_FORM_CHANGED) {
            if (SK[i].kind == K_NUM) {                                    /* keep it inside the key's range            */
                uint32_t v = 0; for (char *p = ival; *p; p++) v = v * 10 + (uint32_t)(*p - '0');
                if (!ival[0] || v < SK[i].lo || v > SK[i].hi) { cmsg = "Out of range: not changed"; cmsg_bad = 1; break; }
            }
            int k = 0; for (; ival[k] && k < 15; k++) sv[i][k] = ival[k]; sv[i][k] = 0;
            cdirty = 1; break;
        }
        if (r == BICAT_FORM_EXIT || !f->edit || icap_should_stop()) break;
        icap_sleep_ms(20);
    }
}

/* ---- Icom-style list (QUICK MENU look): 4 rows of 57 px, the right column ^ / v / back. Used for the QUICK entry
 * list, the digital modes (mode box held) and the run= picker. ---- */
#define QX 52
#define QW 304
#define QROW_Y 26
#define QROW_H 56
#define QBX 368
#define C_QSEL GFX_ARGB(0xff, 0x5a, 0xa1, 0xcd)
#define C_QBTN GFX_ARGB(0xff, 0x4a, 0x48, 0x4a)
struct qitem { const char *file; char text[28]; const char *tag; };
static struct qitem qi[MAXA + 4];
static int nq, qtop, qsel;
static const char *qtitle;
static void tri(int cx, int cy, int up)                              /* a filled arrow, 20 px wide                   */
{
    for (int r = 0; r < 10; r++) { int w = up ? r * 2 + 1 : 19 - r * 2; gfx_hline(&S, cx - w / 2, cy - 5 + r, w, C_TXT); }
}
static void qdraw(const char *title)
{
    char t[16], *p;
    if (title) qtitle = title; else title = qtitle;
    gfx_fill(&S, 0, 0, W, H, C_BG);
    for (int x = QX; x < 424; x += 4) {                                /* title bar: Icom's grey gradient             */
        int d = x < 240 ? x - QX : 424 - x, v = 0x10 + d * 0x30 / 190;
        gfx_fill(&S, x, 0, 4, 24, GFX_ARGB(0xff, v, v, v + 2));
    }
    gfx_text(&S, 240 - gfx_text_w(title, GFX_FONT_S) / 2, 4, title, GFX_FONT_S, C_TXT);
    int np = nq ? (nq + 3) / 4 : 1;
    p = t; p = gfx_utoa(p, (uint32_t)(qtop / 4 + 1)); *p++ = '/'; p = gfx_utoa(p, (uint32_t)np); *p = 0;
    gfx_text(&S, 410 - gfx_text_w(t, GFX_FONT_S), 4, t, GFX_FONT_S, C_TXT);
    for (int r = 0; r < 4; r++) {
        int i = qtop + r, y = QROW_Y + r * QROW_H;
        gfx_hline(&S, QX, y + QROW_H - 1, QW, C_TILE2);
        if (i >= nq) continue;
        if (i == qsel) gfx_fill(&S, QX, y, QW, QROW_H - 1, C_QSEL);
        gfx_text(&S, QX + 12, y + 16, qi[i].text, GFX_FONT_L, C_TXT);
        if (qi[i].tag) gfx_text(&S, QX + QW - 8 - gfx_text_w(qi[i].tag, GFX_FONT_S), y + 4, qi[i].tag, GFX_FONT_S, i == qsel ? C_TXT : C_DIM);
    }
    gfx_fill(&S, QX + QW, QROW_Y, 4, 4 * QROW_H, C_TILE);              /* scroll bar                                   */
    if (nq > 4) gfx_fill(&S, QX + QW, QROW_Y + 4 * QROW_H * qtop / nq, 4, 4 * QROW_H * 4 / nq, C_TXT);
    for (int b = 0; b < 3; b++) {                                      /* ^  v  back                                   */
        int y = QROW_Y + 4 + b * 76;
        gfx_fill(&S, QBX, y, 56, 68, C_QBTN); gfx_frame(&S, QBX, y, 56, 68, C_EDGE);
        if (b < 2) tri(QBX + 28, y + 34, b == 0);
        else { gfx_frame(&S, QBX + 16, y + 26, 22, 14, C_TXT); gfx_hline(&S, QBX + 12, y + 40, 8, C_TXT); tri(QBX + 16, y + 40, 1); }
    }
    bicat_screen_present();
}
/* touch -> 1..: chosen item + 1; 0 nothing; -1 back / EXIT */
static int qtouch(int x, int y)
{
    if (x >= QBX - 4) {
        int b = (y - QROW_Y) / 76;
        if (b == 0) { if (qtop >= 4) qtop -= 4; qsel = qtop; return 0; }
        if (b == 1) { if (qtop + 4 < nq) qtop += 4; qsel = qtop; return 0; }
        return y >= QROW_Y + 152 ? -1 : 0;
    }
    if (x < QX || y < QROW_Y) return 0;
    int i = qtop + (y - QROW_Y) / QROW_H;
    if (i >= nq) return 0;
    qsel = i; qdraw(0);                                                /* Icom shows the cursor on the row it opens   */
    return i + 1;
}
static int qrun(const char *title)                                     /* the item chosen, or -1                       */
{
    struct bicat_input e;
    qtop = qsel - qsel % 4; qdraw(title);
    for (;;) {
        while (bicat_input_get(&e)) {
            if ((e.type == BICAT_IN_KEY && (e.code == BICAT_KEYC_EXIT || e.code == BICAT_KEYC_QUICK)) || (e.type == BICAT_IN_CHAR && e.code == 0x1b)) return -1;
            if (e.type != BICAT_IN_TOUCH_DOWN || !(e.flags & BICAT_INF_GRAB)) continue;
            int r = qtouch(e.x, e.y - SCR_Y);
            if (r < 0) return -1;
            if (r > 0) return r - 1;
            qdraw(title);
        }
        if (icap_should_stop()) return -1;
        icap_sleep_ms(30);
    }
}
static void qadd(const char *file, const char *pre, const char *name, const char *tag)
{
    struct qitem *q = &qi[nq++]; int k = 0;
    q->file = file; q->tag = tag;
    while (*pre && k < 27) q->text[k++] = *pre++;
    while (*name && *name != '.' && k < 27) q->text[k++] = *name++;
    q->text[k] = 0;
}
static int on_card(struct bicat_appent *a, int n, const char *f) { for (int i = 0; i < n; i++) if (same(a[i].name, f)) return 1; return 0; }
static void picker(int i)                                             /* run=: None or an app on the card            */
{
    static struct bicat_appent a[MAXA];
    int n = bicat_app_list(a, MAXA); if (n < 0) n = 0;
    nq = 0; qsel = 0; qadd(0, "", "None (start like stock)", 0);
    for (int k = 0; k < n && nq < MAXA; k++) { const struct cat *c = cat_of(a[k].name); if (c && c->tab == 'H') continue;
        if (same(a[k].name, sv[i])) qsel = nq;
        qadd(a[k].name, "", a[k].name, c ? c->rxtx : 0); }
    for (int k = 0; k < nq; k++) if (qi[k].file) { int m = slen(qi[k].text); const char *x = ".APP"; while (*x && m < 27) qi[k].text[m++] = *x++; qi[k].text[m] = 0; }
    int r = qrun("START AT POWER-ON");
    if (r < 0) return;
    int k = 0; if (qi[r].file) for (; qi[r].file[k] && k < 15; k++) sv[i][k] = qi[r].file[k];
    sv[i][k] = 0; cdirty = 1;
}
static void settings(void)
{
    int n = read_file("BICAT.CFG", cin, sizeof cin);
    cfg_get(n < 0 ? 0 : n);
    rows_init(); if (csel >= nrv) csel = 1; if (ctop >= nrv) ctop = 0;
    cdirty = 0; cmsg = 0; cmsg_bad = 0;
    sdraw();
    struct bicat_input e;
    for (;;) {
        int redraw = 0, leave = 0;
        while (bicat_input_get(&e)) {
            int ex = (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) || (e.type == BICAT_IN_CHAR && e.code == 0x1b);
            int x = e.x, y = e.y - SCR_Y;
            if (!ex && (e.type != BICAT_IN_TOUCH_DOWN || !(e.flags & BICAT_INF_GRAB))) continue;
            ex |= y >= SBTN_Y && x < 120;
            int confirm = cmsg_bad == 2;
            if (cmsg) { cmsg = 0; cmsg_bad = 0; redraw = 1; }
            if (ex) {                                                   /* EXIT: twice when not saved                  */
                if (cdirty && !confirm) { cmsg = "Not saved: EXIT again to discard"; cmsg_bad = 2; redraw = 1; continue; }
                leave = 1; break;
            }
            if (y >= SBTN_Y) {
                int b = x / 120;
                if (b == 1) { ctop = ctop >= SROWS ? ctop - SROWS : 0; csel = ctop + (SK[RV[ctop]].kind == K_HEAD); }
                if (b == 2) { if (ctop + SROWS < nrv) ctop += SROWS; csel = ctop + (SK[RV[ctop]].kind == K_HEAD); }
                if (b == 3 && (cdirty || cover)) { if (bcfg_save() == 0) cdirty = 0; else cmsg_bad = 1; }
                redraw = 1; continue;
            }
            if (y < SROW_Y || y >= SROW_Y + SROWS * SROW_H) continue;
            int v = ctop + (y - SROW_Y) / SROW_H;
            if (v >= nrv || SK[RV[v]].kind == K_HEAD) continue;
            int i = RV[v];
            if (v != csel) { csel = v; redraw = 1; continue; }          /* first touch: select and show the help       */
            if (SK[i].kind == K_OPT) {                                  /* again: change it                            */
                int v = (opt_idx(i) + 1) % nopts(SK[i].opts); if (v < 0) v = 0;
                if (SK[i].vals) nth(SK[i].vals, v, sv[i], 16); else { char *p = gfx_utoa(sv[i], (uint32_t)v); *p = 0; }
                cdirty = 1;
            } else if (SK[i].kind == K_APP) picker(i);
            else sedit(i);
            redraw = 1;
        }
        if (leave || icap_should_stop()) break;
        if (redraw) sdraw();
        icap_sleep_ms(30);
    }
}

/* ---- QUICK (Icom-integrated UI style): Icom's QUICK MENU > B-ICAT, or the mode box held (digital modes only) ---- */
static int quick(int modes)                                           /* 1 = the grid was asked for (All apps)       */
{
    static struct bicat_appent a[MAXA];
    int n = bicat_app_list(a, MAXA); if (n < 0) n = 0;
    nq = 0; qsel = 0;
    for (int k = 0; k < NCAT; k++) {                                  /* catalog order: the modes first, then tools  */
        const struct cat *c = &CAT[k];
        if (!c->name || (modes && (c->tab != 'A' || c->rxtx[0] == 'C')) || (!modes && c->tab == 'U' && c->rxtx[0] != 'T') || !on_card(a, n, c->file)) continue;
        if (modes || c->tab == 'A' || c->rxtx[1] == 'O') qadd(c->file, "B-ICAT: ", c->name, c->rxtx);
    }
    if (!modes) { qadd("*", "B-ICAT: ", "All apps", "HOMEBREW"); qadd("!", "B-ICAT: ", "Settings", "BICAT.CFG"); }
    for (int k = 0; k < nq; k++) if (prev[0] && qi[k].file && same(qi[k].file, prev)) qsel = k;
    for (;;) {
        int r = qrun(modes ? "B-ICAT  DIGITAL MODES" : "QUICK MENU  B-ICAT");
        if (r < 0) return 0;
        if (qi[r].file[0] == '*') return 1;
        if (qi[r].file[0] == '!') { settings(); if (modes) return 0; nq = 0; return quick(modes); }
        bicat_app_start(qi[r].file);
        return 0;
    }
}

static int quit;
static void go_back(void) { quit = 1; }                                /* EXIT: back to Icom's screen       */

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    struct bicat_gfx g;
    if (!bicat_present() || bicat_screen_open(&g) != 0) {
        icap_set_line(0, "LAUNCH: needs B-ICAT API 12 and t2exec=1");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    S.px = g.px; S.w = g.w; S.h = g.h; S.stride = g.stride;
    if (bicat_app_prev(prev, sizeof prev) != 0) prev[0] = 0;
    if (cfg_repair()) { const char *t = "BICAT.CFG was empty: put back from BICAT.SAV"; int k = 0; while (t[k]) { msg[k] = t[k]; k++; } msg[k] = 0; }
    {   struct bicat_cap u;                                              /* API 32: opened from QUICK / the mode box  */
        int via = bicat_probe(BICAT_F_UI, &u) == 0 ? (int)u.cur : 0;
        if ((via == BICAT_VIA_QUICK || via == BICAT_VIA_MODE) && !quick(via == BICAT_VIA_MODE)) { bicat_screen_close(); return 0; }
    }
    cfg_load(); mail_new_load();
    if (prev[0] && tab_of(prev) == 'U') tab = 1;
    load_list(); nb = nbi();
    for (int i = 0; i < napps; i++) if (same(apps[i].name, prev)) { page = (i + nb) / PER; break; }
    draw();
    struct bicat_input e;
    while (!quit && !icap_should_stop()) {
        int redraw = 0;
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) { go_back(); break; }
            if (e.type == BICAT_IN_CHAR && e.code == 0x1b) { go_back(); break; }
            if (e.type != BICAT_IN_TOUCH_DOWN || !(e.flags & BICAT_INF_GRAB)) continue;
            int x = e.x, y = e.y - SCR_Y;
            if (y < 24 && x < 96) { settings(); draw(); continue; }
            if (y < 24 && x >= 392) { sort_date = !sort_date; sort_apps(); page = 0; cfg_save(); redraw = 1; continue; }
            if (y < 24 && x >= 120 && x < 360) { int t = x >= 240; if (t != tab) { tab = t; page = 0; msg[0] = 0; load_list(); nb = nbi(); } redraw = 1; continue; }
            if (y >= 214 && x >= 400) { go_back(); break; }
            if (y >= 214 && y < 246) {                                  /* page dots: left / right half  */
                int np = pages(); page = x < W / 2 ? (page + np - 1) % np : (page + 1) % np; redraw = 1; continue;
            }
            for (int i = 0; i < PER; i++) {
                int a = page * PER + i; if (a >= total()) break;
                int tx = tile_x(i % COLS), ty = tile_y(i / COLS);
                if (x >= tx && x < tx + TW && y >= ty && y < ty + TH) {
                    if (a < nb) { bicat_builtin_open(BICAT_BI_BICAT + a); quit = 1; }   /* built-in pop-up        */
                    else if (missing(a)) {                                  /* not on the card: say so         */
                        char *p = msg; const char *f = apps[a - nb].name; while (*f) *p++ = *f++;
                        for (const char *t = " is not on the SD card (\\IC-705\\Apps)"; *t; ) *p++ = *t++; *p = 0; redraw = 1;
                    } else bicat_app_start(apps[a - nb].name);
                    break;
                }
            }
        }
        if (redraw) draw();
        icap_sleep_ms(30);
    }
    bicat_screen_close();
    return 0;
}
