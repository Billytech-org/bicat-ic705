/* BICAT.CFG (in \IC-705\Apps): read once when the SD card is ready. Lines "key=value", '#' comments.
 *   run=AUDMON.APP     app to start at boot
 *   overlay=1          show the B-ICAT overlay (console / FRANKEN-Verter UI), still under the guard
 *   rate=24000         initial audio rate (8000 / 24000 / 48000); apps may change it
 *   tx=1               owner arms transmit for apps (default 0 = apps cannot key the radio)
 *   txgain=100         app TX audio level, percent (1..100)
 *   txmax=120          hard limit per transmission, seconds (5..600)
 *   dev=0              1 = CI-V 12 2d may write RAM (developer link; reads 12 2e are always allowed)
 *   rxwide=0           receive coverage: 1 = VHF to 225 MHz, UHF to 510 MHz; 2 = also down to 10 kHz (rxwide.c)
 *   uistyle=0          where B-ICAT opens from: 0 MENU > HOMEBREW (launcher), 1 Icom's QUICK menu and a held mode box
 *                      (Icom-integrated), 2 both (docs/UI_STYLES.md); a missing key keeps 0, as before API 32
 *   scopeal=1          spectrum scope auto level (API 33, scopeal.c): 1 = the noise floor stays near the bottom and
 *                      REF sets its height (default), 0 = Icom's REF only
 *   region=jp          705J140 only: band plan jp (Japan, default), us (USA), eu (Europe); applied once per start
 *                      (region.c). 705E140 ignores it.
 * API 35 (runtime release RB, docs/RUNTIME_RB.md 4); a key left out of the file takes its default at every read:
 *   txboot=keep        off = transmit is off after every power-on whatever tx= says (the file is not changed); SETTINGS
 *                      > SAVE (a reload from LAUNCH.APP) arms it for this session. keep (default) = tx= as written
 *   txpwr=100          ceiling, % of Icom's RF POWER setting of the band: above it every app transmission is refused
 *                      (gate 18; B-ICAT never changes RF POWER). 100 = no ceiling
 *   txidle=0           minutes: program keying (not the operator's own PTT keying) is refused when nobody touched the
 *                      radio, pressed a key or the PTT for that long (gate 19). 0 = off (default)
 *   miclisten=0        1 = apps may use mic listen (miclisten.c; experimental until the radio check MC1)
 * Unknown keys are ignored; a missing file changes nothing. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "sd.h"
#include "icom_addr.h"
void bicat_digi_cfg(const char *key, const char *val);

static int eq(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }
static uint32_t num(const char *p) { uint32_t v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (uint32_t)(*p++ - '0'); return v; }

int bicat_cfg_load(struct bicat_ctl *c)
{
    static char buf[512];
    uint32_t fh;
    if (!sd_ready()) return -1;
    if (sd_open(SD_APPS_DIR "BICAT.CFG", &fh)) return -2;
    int n = sd_read(fh, buf, sizeof buf - 1);
    sd_close(fh);
    if (n <= 0) return -3;
    buf[n] = 0;
    int txv = -1;                                                       /* tx= of this file (applied at the end)   */
    c->tx_boot_off = 0; c->tx_pwr = 100; c->tx_idle_min = 0; c->mic_cfg = 0;   /* API 35 keys: defaults        */
    for (char *l = buf; *l; ) {
        char *e = l; while (*e && *e != '\n' && *e != '\r') e++;
        char save = *e; *e = 0;
        while (*l == ' ' || *l == '\t') l++;
        if (*l != '#') {
            if (eq(l, "run=", 4)) {
                int i = 0; for (char *v = l + 4; *v && *v != ' ' && i < 15; v++) c->app_req[i++] = *v;
                c->app_req[i] = 0;
            } else if (eq(l, "overlay=", 8)) c->ov_req = num(l + 8) ? 1 : 0;
            else if (eq(l, "t2exec=", 7)) c->mod_t2exec = num(l + 7) ? 1 : 0;   /* dev: module region in tier 2 */
            else if (eq(l, "tx=", 3)) txv = num(l + 3) ? 1 : 0;
            else if (eq(l, "txboot=", 7)) c->tx_boot_off = eq(l + 7, "off", 3);   /* API 35: off / keep          */
            else if (eq(l, "txpwr=", 6)) { uint32_t p = num(l + 6); if (p >= 1 && p <= 100) c->tx_pwr = (uint8_t)p; }
            else if (eq(l, "txidle=", 7)) { uint32_t t = num(l + 7); if (t <= 600) c->tx_idle_min = (uint16_t)t; }
            else if (eq(l, "miclisten=", 10)) c->mic_cfg = num(l + 10) == 1;
            else if (eq(l, "txgain=", 7)) { uint32_t g = num(l + 7); if (g >= 1 && g <= 100) c->tx_gain = g * 32767u / 100u; }
            else if (eq(l, "txmax=", 6)) { uint32_t m = num(l + 6); if (m >= 5 && m <= 600) c->tx_max_s = m; }
            else if (eq(l, "mycall=", 7)) bicat_digi_cfg("m", l + 7);        /* @MYCALL / @MYLOC for ICAP decoders */
            else if (eq(l, "locator=", 8)) bicat_digi_cfg("l", l + 8);
            else if (eq(l, "sysmon=", 7)) c->sysmon_s = num(l + 7);           /* API 22: SYSMON.CSV every N s   */
            else if (eq(l, "strip=", 6)) c->strip = num(l + 6) ? 1u : 2u;     /* SYSMON strip (2 = off)         */
            else if (eq(l, "gpsloc=", 7)) c->gpsloc = num(l + 7);             /* API 22: locator from GPS       */
            else if (eq(l, "log=", 4)) c->log_dec = num(l + 4) ? 1 : 0;      /* API 13 logging                   */
            else if (eq(l, "txlog=", 6)) c->log_tx = num(l + 6) ? 1 : 0;
            else if (eq(l, "spots=", 6)) c->log_spots = num(l + 6) ? 1 : 0;
            else if (eq(l, "hfview=", 7)) c->hf_full_cfg = (l[7] | 32) == 'a' || l[7] == '1';   /* view A: full screen */
            else if (eq(l, "dev=", 4)) c->dev_armed = num(l + 4) == 1;
            else if (eq(l, "rxwide=", 7)) { uint32_t w = num(l + 7); c->rx_wide = w <= 2 ? w : 0; }
            else if (eq(l, "uistyle=", 8)) { uint32_t u = num(l + 8); c->ui_style = (uint8_t)(u <= 2 ? u : 0); }
            else if (eq(l, "scopeal=", 8)) c->scope_al = num(l + 8) ? 1 : 0;   /* API 33: scope auto level   */
#ifdef ICOM_FW_JAPAN
            else if (eq(l, "region=", 7)) {                                  /* bits 0-1 only: region.c reads once */
                uint32_t r = eq(l + 7, "us", 2) ? 1u : eq(l + 7, "eu", 2) ? 2u : 0u;
                c->region_st = (uint8_t)((c->region_st & 0xf0u) | r);
            }
#endif
            else if (eq(l, "rate=", 5)) { uint32_t r = num(l + 5); if (r == 8000 || r == 24000 || r == 48000) c->rate_req = r; }
        }
        *e = save;
        l = *e ? e + 1 : e;
    }
    /* tx=: txboot=off never arms at power-on; afterwards only SETTINGS > SAVE (cfg_src 2) arms, any reload may disarm */
    if (txv >= 0) c->tx_armed = txv && (!c->tx_boot_off || c->cfg_src == 2 || c->tx_armed) ? 1u : 0u;
    return 0;
}
