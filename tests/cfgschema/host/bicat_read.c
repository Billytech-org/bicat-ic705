/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * bicat_read.c - B-ICAT's own BICAT.CFG reader (bicat/runtime/cfg.c, unchanged) on the PC.
 *   bicat_read FILE     prints what bicat_cfg_load() keeps, one "key=value" line each, as the wizard writes it.
 * Built twice: with -I bicat/bind/E140 (region= ignored) and -I bicat/bind/J140 (ICOM_FW_JAPAN: region= read).
 * The runtime defaults are set as task.c:69-70 and audio.c:69 set them before cfg.c runs; mycall / locator are cut
 * as digi.c's cpy() cuts them (D.call[12], D.loc[8]: up to a space, CR or LF).
 * API 35: read as SETTINGS > SAVE reads it (cfg_src 2), so tx= shows what the file arms; that txboot=off keeps it
 * disarmed at power-on is tests/runtime_rb's check. */
#include <stdio.h>
#include <string.h>
#include "../../../bicat/runtime/cfg.c"

static FILE *FD; static const char *PATHNAME;
int sd_ready(void) { return 1; }
int sd_open(const char *path, uint32_t *fh) { (void)path; FD = fopen(PATHNAME, "rb"); *fh = 1; return FD ? 0 : -1; }
int sd_read(uint32_t fh, void *buf, uint32_t len) { (void)fh; return (int)fread(buf, 1, len, FD); }
void sd_close(uint32_t fh) { (void)fh; fclose(FD); FD = 0; }
static char CALL[12], LOC[8];
static void cpy(char *d, const char *s, int n) { int i = 0; for (; s && s[i] && s[i] != '\r' && s[i] != '\n' && s[i] != ' ' && i < n - 1; i++) d[i] = s[i]; d[i] = 0; }
void bicat_digi_cfg(const char *key, const char *val) { if (key[0] == 'm') cpy(CALL, val, sizeof CALL); else cpy(LOC, val, sizeof LOC); }

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: bicat_read FILE\n"); return 2; }
    PATHNAME = argv[1];
    static struct bicat_ctl c;
    c.tx_gain = 32767; c.tx_max_s = 120; c.log_dec = c.log_tx = c.log_spots = 1; c.scope_al = 1; c.rate_req = 8000;
    c.tx_pwr = 100; c.cfg_src = 2;
    if (bicat_cfg_load(&c)) { fprintf(stderr, "bicat_cfg_load failed\n"); return 1; }
    static const char *const REG[4] = { "jp", "us", "eu", "jp" };
    printf("mycall=%s\nlocator=%s\ngpsloc=%u\ntx=%u\ntxmax=%u\ntxgain=%u\nrun=%s\nt2exec=%u\nhfview=%u\nrate=%u\n",
           CALL, LOC, c.gpsloc, c.tx_armed, c.tx_max_s, (c.tx_gain * 100u + 32766u) / 32767u, c.app_req, c.mod_t2exec,
           c.hf_full_cfg, c.rate_req);
    printf("txboot=%s\ntxpwr=%u\ntxidle=%u\nmiclisten=%u\n", c.tx_boot_off ? "off" : "keep", c.tx_pwr, c.tx_idle_min, c.mic_cfg);
    printf("uistyle=%u\noverlay=%u\nstrip=%u\nscopeal=%u\nlog=%u\ntxlog=%u\nspots=%u\nsysmon=%u\nregion=%s\nrxwide=%u\ndev=%u\n",
           c.ui_style, c.ov_req, c.strip == 2 ? 0u : 1u, c.scope_al, c.log_dec, c.log_tx, c.log_spots, c.sysmon_s,
           REG[c.region_st & 3], c.rx_wide, c.dev_armed);
    return 0;
}
