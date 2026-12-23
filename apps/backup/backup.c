/* BACKUP -- copy the radio's own storage to the SD card, read-only (docs/rewrite/backup/DESIGN.md).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Facts about Icom's storage come from our own disassembly of 705E140 (cited in DESIGN.md); Curium-3391's
 * MIT backup firmware was read for facts only, none of its code is used.
 *
 * Writes \IC-705\BACKUP\<YYYYMMDD>_<unit>\ with
 *   FLASH.BIN    the IC704 serial flash, 16 MiB (bootstrap, slot A, slot B, slot marker, resources)
 *   EEPROM.BIN   the settings EEPROM, 256 KiB, in Icom's logical address space
 *   SHA256.TXT   "<sha256>  <file>" lines (sha256sum -c format)
 *   MANIFEST.TXT what was read, both passes, slot marker, running slot, firmware, power, timing, result
 * and appends one line to \IC-705\BACKUP\INDEX.TXT. Every region is read twice: pass 1 streams to the card while
 * hashing; pass 2 reads the radio again and compares it byte for byte with the file read back from the card.
 * Nothing on the radio is written: B-ICAT's raw_read service (API 29) has no write counterpart.
 * Tools: tools/verify_backup.py checks a backup on a PC against the official 705E140.dat. */
#include "bicat.h"
#include "gfx.h"
#include "gfx_shared.h"
#include "view.h"
#include "sha256.h"

#define VER        "0.1"
#define FLASH_SZ   BICAT_RAW_FLASH_SIZE
#define EE_SZ      BICAT_RAW_EEPROM_SIZE
#define CH         0x8000u                 /* flash chunk: 32 KiB per read / write                               */
#define EE_REQ     1024u                   /* EEPROM request: Icom's main task serves one per loop pass           */
#define MARK_AT    0xBF0000u               /* Icom's A/B slot marker (docs/rewrite/patcher/SPEC.md 5.4)           */
#define BATT_MIN   720u                    /* refuse below 7.20 V on battery (BP-272 is 7.4 V nominal)            */
#define DC_MIN     1050u                   /* refuse below 10.50 V on external DC (13.8 V nominal)                */
#define EE_TRIES   3                       /* EEPROM is live: re-read when a setting changed between the passes   */

#define C_BG   GFX_ARGB(0xff, 0x00, 0x00, 0x00)
#define C_BAR  GFX_ARGB(0xff, 0x40, 0x3c, 0x39)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_EDGE GFX_ARGB(0xff, 0x70, 0x78, 0x84)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_OK   GFX_ARGB(0xff, 0x40, 0xd0, 0x60)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)

static uint32_t bufa[CH / 4], bufb[CH / 4];   /* 2 x 32 KiB (app window, big-stack layout)                       */
static struct view V;
static struct gfx_surf S;
static char folder[24], unit[8], why[64], msg[6][96];   /* 60 characters fit a line */
static uint8_t marker[16];
static int stop_req;

/* ---------------------------------------------------------------- small text helpers (no libc) */
static int sl(const char *s) { int n = 0; while (s[n]) n++; return n; }
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *pu2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10u % 10u); *p++ = (char)('0' + v % 10u); *p = 0; return p; }
static char *phex(char *p, const uint8_t *b, int n) { static const char X[] = "0123456789abcdef"; for (int i = 0; i < n; i++) { *p++ = X[b[i] >> 4]; *p++ = X[b[i] & 15]; } *p = 0; return p; }
static char *pv(char *p, uint32_t v10mv) { p = pu(p, v10mv / 100u); *p++ = '.'; return pu2(p, v10mv % 100u); }
static int mcmp(const void *a, const void *b, uint32_t n) { const uint32_t *x = a, *y = b; for (n >>= 2; n; n--) if (*x++ != *y++) return 1; return 0; }

/* ---------------------------------------------------------------- power (Icom's own readings, API 29) */
/* DC-in sense -> 10 mV, with the constants of Icom's own conversion (705E140 FUN_2000c940) */
static uint32_t dc_10mv(uint32_t raw)
{
    uint32_t v = raw * 0x2010cu / 0x10fbcu;
    v = (v & 0xffffu) * 0x8bdd0u / 0x618u;
    v = v * 10u / 0x21u;
    return (v + 50u) / 100u;
}
/* 0 = OK; else why[] says what is wrong. txt gets "DC 13.80 V" / "battery 7.31 V" */
static int power_check(char *txt)
{
    struct bicat_power pw;
    int r = bicat_raw_read(BICAT_RAW_POWER, 0, &pw, sizeof pw);
    char *p = txt;
    if (r < 0) { ps(txt, "power: unknown"); ps(why, "cannot read the power state"); return 1; }
    if (pw.source == 1) { p = ps(p, "battery "); p = pv(p, pw.batt_10mv); ps(p, " V"); }
    else if (pw.source == 2) { p = ps(p, "DC "); p = pv(p, dc_10mv(pw.dc_raw)); ps(p, " V"); }
    else { ps(txt, "power source unknown"); }
    if (pw.low) { ps(why, "low voltage: connect DC power"); return 1; }
    if (pw.source == 1 && pw.batt_10mv < BATT_MIN) { ps(why, "battery below 7.20 V: charge or use DC"); return 1; }
    if (pw.source == 2 && dc_10mv(pw.dc_raw) < DC_MIN) { ps(why, "DC supply below 10.50 V"); return 1; }
    if (pw.source == 0) { ps(why, "power source unknown: connect DC power"); return 1; }
    return 0;
}

/* ---------------------------------------------------------------- screen */
static const char *phase = ""; static uint32_t prog, total, t_start; static int state;   /* 0 intro 1 running 2 done */
static int result_good;
static int card_full;                                    /* a short write: empty the partial files again          */
static int ee_uniform; static uint8_t ee_val;          /* EEPROM.BIN is one repeated byte (read path failed)  */
static void button(int i, const char *t, gfx_px bg)
{
    int x = i * 240, y = S.h - 28;
    gfx_fill(&S, x + 4, y, 232, 26, bg); gfx_frame(&S, x + 4, y, 232, 26, C_EDGE);
    gfx_text(&S, x + 120 - gfx_text_w(t, GFX_FONT_S) / 2, y + 5, t, GFX_FONT_S, C_TXT);
}
static void draw(void)
{
    int top = V.half ? 0 : 20, lh = 16;
    gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    gfx_fill(&S, 0, 0, S.w, 18, C_BAR);
    gfx_text(&S, 6, 1, "BACKUP  radio storage -> SD card", GFX_FONT_S, C_ACC);
    gfx_text(&S, S.w - 6 - gfx_text_w("v" VER, GFX_FONT_S), 1, "v" VER, GFX_FONT_S, C_DIM);
    int y = top + (V.half ? 20 : 4);
    for (int i = 0; i < 6 && y < S.h - 30 - lh; i++, y += lh + (V.half ? 0 : 4))
        gfx_text(&S, 8, y, msg[i], GFX_FONT_S, i == 0 && state == 2 ? (result_good ? (ee_uniform ? C_ACC : C_OK) : C_BAD) : C_TXT);
    if (state == 1 && total) {                                   /* progress bar                          */
        int w = S.w - 16, f = (int)((uint64_t)prog * (uint32_t)w / total);
        int by = S.h - 30 - 14;
        gfx_frame(&S, 8, by, w, 12, C_EDGE); gfx_fill(&S, 9, by + 1, f > 2 ? f - 2 : 0, 10, C_ACC);
    }
    if (state == 0) { button(0, "START", C_BTN); button(1, "EXIT", C_BTN); }
    else if (state == 1) button(1, "CANCEL", C_BTN);
    else { button(0, "BACK", C_BTN); button(1, "EXIT", C_BTN); }
    view_present(&V);
}
static void line(int i, const char *a, const char *b) { char *p = ps(msg[i], a); if (b) ps(p, b); }

/* poll input while working: EXIT key or CANCEL = stop after the current chunk; redraw ~4 times a second */
static uint32_t last_draw;
static void poll(void)
{
    struct bicat_input e;
    while (bicat_input_get(&e)) {
        if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) stop_req = 1;
        if (e.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&V, &e); if (y >= S.h - 30 && e.x >= 240) stop_req = 1; }
    }
    if (icap_should_stop()) stop_req = 1;
    icap_sleep_ms(1);                                            /* let B-ICAT's own task (same priority) run */
    if (icap_ticks() - last_draw >= 250u) {
        last_draw = icap_ticks();
        char *p = ps(msg[1], phase); p = ps(p, "  "); p = pu(p, total ? (uint32_t)((uint64_t)prog * 100u / total) : 0); ps(p, " %");
        p = ps(msg[5], "elapsed "); p = pu(p, (icap_ticks() - t_start) / 1000u); ps(p, " s   EXIT = cancel");
        draw();
    }
}

/* ---------------------------------------------------------------- files */
static char path[48];
static const char *fpath(const char *f) { char *p = ps(path, "BACKUP\\"); p = ps(p, folder); *p++ = '\\'; ps(p, f); return path; }
static int put(int fd, const char *s) { int n = sl(s); return icap_write(fd, s, (uint32_t)n) == n ? 0 : -1; }

/* ---------------------------------------------------------------- one region: two passes */
struct region { const char *file; uint32_t dev, size, step; uint8_t sha1[32], sha2[32]; uint32_t ms1, ms2, diff, first, tries; int ok, p2; };
static struct region RF = { "FLASH.BIN", BICAT_RAW_FLASH, FLASH_SZ, CH, {0}, {0}, 0, 0, 0, 0, 0, 0, 0 };
static struct region RE = { "EEPROM.BIN", BICAT_RAW_EEPROM, EE_SZ, EE_REQ, {0}, {0}, 0, 0, 0, 0, 0, 0, 0 };

static int rd(struct region *r, uint32_t off, void *buf, uint32_t n)      /* n bytes from the radio, in r->step pieces */
{
    for (uint32_t d = 0; d < n; d += r->step) {
        int k, t = 0;
        while ((k = bicat_raw_read(r->dev, off + d, (uint8_t *)buf + d, r->step)) == ICAP_E_BUSY && t++ < 3) icap_sleep_ms(200);
        if (k != (int)r->step) { ps(why, k == ICAP_E_BUSY ? "radio busy writing its flash, try later" : "read error from the radio"); return -1; }
    }
    return 0;
}

static int pass1(struct region *r, const char *ph)
{
    struct sha256 h; sha256_init(&h);
    int fd = icap_open(fpath(r->file), ICAP_O_WRITE);
    if (fd < 0) { ps(why, fd == ICAP_E_FULL ? "card full (needs 17 MiB free)" : "cannot create the file on the card"); card_full = fd == ICAP_E_FULL; return -1; }
    uint32_t t0 = icap_ticks(); phase = ph; total = r->size; prog = 0; r->diff = 0; ee_uniform = 1;
    int rc = 0;
    for (uint32_t off = 0; off < r->size && !rc; off += CH) {
        uint32_t n = r->size - off < CH ? r->size - off : CH;
        if (rd(r, off, bufa, n)) { rc = -1; break; }
        if (r->dev == BICAT_RAW_FLASH && off <= MARK_AT && MARK_AT < off + n) {
            uint32_t k = MARK_AT - off; __asm__("" : "+r"(k));   /* keep bufa + k a run-time sum (no relocated constant) */
            for (int i = 0; i < 16; i++) marker[i] = ((const uint8_t *)bufa)[k + (uint32_t)i];
        }
        sha256_update(&h, bufa, n);
        if (r->dev == BICAT_RAW_EEPROM) {                          /* all one value = the read path returned nothing */
            const uint8_t *b = (const uint8_t *)bufa;
            if (!off) ee_val = b[0];
            for (uint32_t i = 0; i < n && ee_uniform; i++) if (b[i] != ee_val) ee_uniform = 0;
        }
        int w = icap_write(fd, bufa, n);
        if (w != (int)n) { ps(why, w == ICAP_E_FULL ? "card full (needs 17 MiB free)" : "card full? (needs 17 MiB free)"); rc = -1; card_full = 1; }
        prog = off + n; poll();
        if (stop_req) { ps(why, "cancelled"); rc = -1; }
    }
    icap_close(fd);
    sha256_final(&h, r->sha1); r->ms1 = icap_ticks() - t0;
    return rc;
}

/* pass 2: read the radio again and compare it with the file read back from the card */
static int pass2(struct region *r, const char *ph)
{
    struct sha256 h; sha256_init(&h);
    int fd = icap_open(fpath(r->file), ICAP_O_READ);
    if (fd < 0) { ps(why, "cannot read the file back from the card"); return -1; }
    uint32_t t0 = icap_ticks(); phase = ph; total = r->size; prog = 0; r->diff = 0; r->first = 0xffffffffu;
    int rc = 0;
    for (uint32_t off = 0; off < r->size && !rc; off += CH) {
        uint32_t n = r->size - off < CH ? r->size - off : CH, got = 0;
        if (rd(r, off, bufa, n)) { rc = -1; break; }
        sha256_update(&h, bufa, n);
        while (got < n) { int k = icap_read(fd, (uint8_t *)bufb + got, n - got); if (k <= 0) break; got += (uint32_t)k; }
        if (got != n) { ps(why, "the file on the card is short"); rc = -1; break; }
        if (mcmp(bufa, bufb, n)) {
            const uint8_t *a = (const uint8_t *)bufa, *b = (const uint8_t *)bufb;
            for (uint32_t i = 0; i < n; i++) if (a[i] != b[i]) { if (!r->diff) r->first = off + i; r->diff++; }
        }
        prog = off + n; poll();
        if (stop_req) { ps(why, "cancelled"); rc = -1; }
    }
    icap_close(fd);
    sha256_final(&h, r->sha2); r->ms2 = icap_ticks() - t0; r->p2 = !rc;
    if (!rc && r->diff) { ps(why, r->dev == BICAT_RAW_FLASH ? "flash: second read differs from the file" : "EEPROM changed between the reads"); rc = -1; }
    return rc;
}

static int region(struct region *r, const char *p1, const char *p2, int tries)
{
    for (r->tries = 1; ; r->tries++) {
        if (pass1(r, p1) == 0 && pass2(r, p2) == 0) { r->ok = 1; return 0; }
        if (stop_req || r->diff == 0 || (int)r->tries >= tries) return -1;     /* only a live EEPROM change retries */
    }
}

/* ---------------------------------------------------------------- manifest */
static char pwtxt[32];
static struct icap_time T0;
static void date_str(char *p, const struct icap_time *t, int sep)
{
    p = pu(p, t->year); if (sep) *p++ = '-'; p = pu2(p, t->mon); if (sep) *p++ = '-'; p = pu2(p, t->day);
    if (sep) { *p++ = ' '; p = pu2(p, t->hour); *p++ = ':'; p = pu2(p, t->min); *p++ = ':'; pu2(p, t->sec); }
}
static void put_region(int fd, struct region *r, const char *k)
{
    char l[160], *p;
    if (!r->tries) return;                                       /* not reached in this run                      */
    p = ps(l, k); p = ps(p, ".file="); p = ps(p, r->file); p = ps(p, "\r\n"); put(fd, l);
    p = ps(l, k); p = ps(p, ".size="); p = pu(p, r->size); p = ps(p, "\r\n"); put(fd, l);
    p = ps(l, k); p = ps(p, ".sha256="); p = phex(p, r->sha1, 32); p = ps(p, "\r\n"); put(fd, l);
    p = ps(l, k); p = ps(p, ".pass2_sha256="); p = phex(p, r->sha2, 32); p = ps(p, "\r\n"); put(fd, l);
    p = ps(l, k); p = ps(p, ".pass2="); p = ps(p, r->ok ? "identical" : r->diff ? "DIFFERENT" : "not completed"); p = ps(p, " (radio read again, compared byte for byte with the file read back)\r\n"); put(fd, l);
    if (r->diff) { p = ps(l, k); p = ps(p, ".pass2_diff_bytes="); p = pu(p, r->diff); p = ps(p, "\r\n"); put(fd, l); }
    p = ps(l, k); p = ps(p, ".attempts="); p = pu(p, r->tries); p = ps(p, "\r\n"); put(fd, l);
    p = ps(l, k); p = ps(p, ".ms="); p = pu(p, r->ms1); *p++ = ','; p = pu(p, r->ms2); p = ps(p, "\r\n"); put(fd, l);
}
static int manifest_ok;
static void write_manifest(int good, uint32_t ms)
{
    int fd = icap_open(fpath("MANIFEST.TXT"), ICAP_O_WRITE);
    manifest_ok = 0;
    if (fd < 0) return;
    char l[160], *p;
    put(fd, "# B-ICAT radio backup: a read-only copy of the radio's own storage (docs/rewrite/backup/DESIGN.md)\r\n");
    put(fd, "format=1\r\ntool=BACKUP.APP " VER "\r\n");
    p = ps(l, "runtime_api="); p = pu(p, BICAT__S->api_version); p = ps(p, "\r\nfirmware=705E140 (fw_build 0x");
    { uint32_t b = icap__svc->fw_build; for (int s = 28; s >= 0; s -= 4) *p++ = "0123456789ABCDEF"[(b >> s) & 15u]; *p = 0; }
    p = ps(p, ")\r\n"); put(fd, l);
    p = ps(l, "date="); date_str(p, &T0, 1); p += sl(p); p = ps(p, " (radio clock)\r\n"); put(fd, l);
    p = ps(l, "unit="); p = ps(p, unit); p = ps(p, " (SHA-256 of EEPROM 0x3FF00-0x3FFFF, first 2 bytes; a fingerprint, not the serial number)\r\n"); put(fd, l);
    p = ps(l, "folder=BACKUP\\"); p = ps(p, folder); p = ps(p, "\r\npower="); p = ps(p, pwtxt); p = ps(p, "\r\n"); put(fd, l);
    int set = 1; for (int i = 0; i < 16; i++) if (marker[i] != (uint8_t)"SX4075 V0.10-000"[i]) set = 0;
    int erased = 1; for (int i = 0; i < 16; i++) if (marker[i] != 0xff) erased = 0;
    p = ps(l, "slot_marker="); p = phex(p, marker, 16); p = ps(p, set ? " (SX4075 V0.10-000)" : erased ? " (erased)" : " (UNEXPECTED)"); p = ps(p, "\r\n"); put(fd, l);
    p = ps(l, "running_slot="); p = ps(p, set ? "B (flash 0x600000; marker set: Icom's loader boots slot B)" : erased ? "A (flash 0x010000; marker erased: Icom's loader boots slot A)" : "unknown"); p = ps(p, "\r\n"); put(fd, l);
    put_region(fd, &RF, "flash");
    put(fd, "eeprom.layout=logical (Icom's EEPROM address space; 64-byte stripes alternate IC705 / IC706, verify_backup.py --split)\r\n");
    put_region(fd, &RE, "eeprom");
    put(fd, "radio_storage_writes=0\r\n");
    p = ps(l, "total_ms="); p = pu(p, ms); p = ps(p, "\r\nresult=");
    if (good && ee_uniform) { p = ps(p, "FLASH_ONLY: EEPROM read as all 0x"); p = phex(p, &ee_val, 1); }
    else { p = ps(p, good ? "GOOD" : "FAILED: "); if (!good) p = ps(p, why); } p = ps(p, "\r\n");
    manifest_ok = put(fd, l) == 0;
    icap_close(fd);
    if (!good) return;
    fd = icap_open(fpath("SHA256.TXT"), ICAP_O_WRITE);
    if (fd < 0) return;
    p = phex(l, RF.sha1, 32); p = ps(p, "  FLASH.BIN\r\n"); put(fd, l);
    p = phex(l, RE.sha1, 32); p = ps(p, "  EEPROM.BIN\r\n"); put(fd, l);
    icap_close(fd);
}

/* ---------------------------------------------------------------- the backup */
static int run(void)
{
    char *p;
    stop_req = 0; why[0] = 0; card_full = 0; t_start = last_draw = icap_ticks(); state = 1;
    for (int i = 0; i < 6; i++) msg[i][0] = 0;
    struct region *rr[2] = { &RF, &RE };                           /* nothing from an earlier run in this manifest */
    for (int k = 0; k < 2; k++) { rr[k]->ok = 0; rr[k]->tries = 0; rr[k]->diff = 0; rr[k]->ms1 = rr[k]->ms2 = 0; rr[k]->p2 = 0;
        for (int i = 0; i < 32; i++) rr[k]->sha1[i] = rr[k]->sha2[i] = 0; }
    for (int i = 0; i < 16; i++) marker[i] = 0;
    if (power_check(pwtxt)) return -1;
    {   const struct bicat_stats *st = bicat_stats();            /* API 30: free space above B-ICAT's card reserve */
        if (st && st->version >= 3 && st->sd_total_mb && st->sd_free_mb < st->sd_reserve_mb + 17u) {
            p = ps(why, "card full: needs 17 MiB, "); p = pu(p, st->sd_free_mb > st->sd_reserve_mb ? st->sd_free_mb - st->sd_reserve_mb : 0u);
            ps(p, " MiB usable"); return -1; } }
    if (icap_clock_now(&T0) != 0) { T0.year = 2000; T0.mon = T0.day = 1; T0.hour = T0.min = T0.sec = 0; }
    /* unit fingerprint from the EEPROM's top 256 bytes (touch calibration area): folder name */
    if (bicat_raw_read(BICAT_RAW_EEPROM, EE_SZ - 256u, bufa, 256) != 256) { ps(why, "cannot read the settings EEPROM"); return -1; }
    { struct sha256 h; uint8_t d[32]; sha256_init(&h); sha256_update(&h, bufa, 256); sha256_final(&h, d); phex(unit, d, 2);
      for (int i = 0; unit[i]; i++) if (unit[i] >= 'a') unit[i] = (char)(unit[i] - 32); }
    /* BACKUP\ first (sd_create makes one folder level), then a free <date>_<unit>[_n] */
    { int fd = icap_open("BACKUP\\INDEX.TXT", ICAP_O_WRITE | BICAT_O_APPEND);
      if (fd == ICAP_E_FULL) { ps(why, "card full (needs 17 MiB free)"); return -1; }
      if (fd < 0) { p = ps(why, "cannot write \\IC-705\\BACKUP (code "); *p++ = '-'; p = pu(p, (uint32_t)-fd); ps(p, ")"); return -1; }
      icap_close(fd); }
    for (int k = 1; k <= 9; k++) {
        p = folder; date_str(p, &T0, 0); p += sl(p); *p++ = '_'; p = ps(p, unit);
        if (k > 1) { *p++ = '_'; *p++ = (char)('0' + k); *p = 0; }
        int fd = icap_open(fpath("MANIFEST.TXT"), ICAP_O_READ);
        if (fd < 0) break;
        icap_close(fd);
        if (k == 9) { ps(why, "9 backups today: move some off the card"); return -1; }
    }
    line(0, "Writing to \\IC-705\\BACKUP\\", folder);
    line(2, "Power: ", pwtxt);
    line(3, "Firmware flash 16 MiB, then settings EEPROM 256 KiB.", 0);
    line(4, "Every region is read twice and compared.", 0);
    if (region(&RF, "1/4 reading flash", "2/4 checking flash", 1)) return -1;
    if (power_check(pwtxt)) return -1;
    if (region(&RE, "3/4 reading EEPROM", "4/4 checking EEPROM", EE_TRIES)) return -1;
    return 0;
}

static void finish(int good)
{
    uint32_t ms = icap_ticks() - t_start;
    if (!good && card_full && folder[0])                         /* give the space back (no delete service: truncate) */
        for (int k = 0; k < 2; k++) { int fd = icap_open(fpath(k ? "EEPROM.BIN" : "FLASH.BIN"), ICAP_O_WRITE); if (fd >= 0) icap_close(fd); }
    if (folder[0]) write_manifest(good, ms);
    if (folder[0]) {                                              /* one line per backup in BACKUP\INDEX.TXT      */
        int fd = icap_open("BACKUP\\INDEX.TXT", ICAP_O_WRITE | BICAT_O_APPEND);
        if (fd >= 0) { char l[128], *p = l; date_str(p, &T0, 1); p += sl(p); p = ps(p, "  "); p = ps(p, folder); p = ps(p, !good ? "  FAILED: " : ee_uniform ? "  FLASH ONLY (EEPROM read blank)" : "  GOOD"); if (!good) p = ps(p, why); ps(p, "\r\n"); put(fd, l); icap_close(fd); }
    }
    state = 2; result_good = good;
    for (int i = 0; i < 6; i++) msg[i][0] = 0;
    if (good) {
        line(0, ee_uniform ? "FLASH ONLY  \\IC-705\\BACKUP\\" : "GOOD BACKUP  \\IC-705\\BACKUP\\", folder);
        char *p = ps(msg[1], "flash  "); p = phex(p, RF.sha1, 6); ps(p, "...  pass 2 identical");
        p = ps(msg[2], "EEPROM "); p = phex(p, RE.sha1, 6); ps(p, ee_uniform ? "...  ALL ONE VALUE: not usable" : "...  pass 2 identical");
        p = ps(msg[3], "slot marker: "); ps(p, marker[0] == 'S' ? "set (running slot B)" : marker[0] == 0xff ? "erased (running slot A)" : "unexpected");
        p = ps(msg[4], "time "); p = pu(p, ms / 1000u); ps(p, " s.  Copy the folder to a PC and keep it.");
        line(5, "On a PC: verify_backup.py <folder> --dat 705E140.dat", 0);
    } else {
        line(0, "BACKUP FAILED: ", why);
        line(1, folder[0] ? "Files so far are in \\IC-705\\BACKUP\\" : "No backup files were written.", folder[0] ? folder : 0);
        if (folder[0]) line(2, manifest_ok ? "MANIFEST.TXT says FAILED; do not rely on these files." : "No MANIFEST.TXT: these files are not a backup.", 0);
        line(3, card_full ? "The partial files were emptied to free the card." : "Nothing on the radio was changed.", 0);
        if (card_full) line(4, "Nothing on the radio was changed.", 0);
    }
    draw();
}

static void intro(void)
{
    state = 0; folder[0] = 0;
    for (int i = 0; i < 6; i++) msg[i][0] = 0;
    line(0, "Copies the firmware flash (16 MiB) and the settings", 0);
    line(1, "EEPROM (256 KiB) to \\IC-705\\BACKUP on the SD card,", 0);
    line(2, "reads both twice, writes SHA-256 sums. Read-only.", 0);
    line(3, "Needs 17 MiB free on the card. Do not remove it.", 0);
    char *p = ps(msg[4], "Power: "); int bad = power_check(p);
    if (bad) { p = msg[4] + sl(msg[4]); p = ps(p, " - "); ps(p, why); }
    line(5, bad ? "START will refuse until the power is OK." : "Touch START. EXIT leaves.", 0);
    draw();
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || !BICAT_HAS(raw_read) || !BICAT_HAS(gfx_tab)) {
        icap_set_line(0, "BACKUP needs B-ICAT API 29 (raw_read)");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    if (view_open(&V, 0) != 0) { icap_set_line(0, "BACKUP: no screen"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    intro();
    struct bicat_input e; int quit = 0; uint32_t last = icap_ticks();
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) quit = 1;
            if (e.type != BICAT_IN_TOUCH_DOWN) continue;
            int y = view_y(&V, &e);
            if (y < S.h - 30) continue;
            if (e.x >= 240) quit = 1;
            else if (state == 0) { int ok = run() == 0; finish(ok); }
            else intro();
        }
        if (state == 0 && icap_ticks() - last > 2000u) { last = icap_ticks(); intro(); }   /* power line stays live */
        icap_sleep_ms(30);
    }
    view_close(&V);
    return 0;
}
