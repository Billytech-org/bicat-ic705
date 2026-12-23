/* TX host test: logical inputs -> frames with dv_tx.h, printed as the checker's candidate JSON.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../../common/dv_tx.h"
static int ncase;
static void emit(const struct dv_txframe *f, int *nf)
{
    static const char *tn[] = { "header", "voice", "terminator", "lsf" };
    const char *t = tn[f->type];
    static const char *dl = "ABCDEF"; char vt[16];
    if (f->mode == DV_MODE_DMR && f->type == DV_TXF_VOICE) { snprintf(vt, sizeof vt, "voice_%c", dl[f->seq]); t = vt; }
    printf("%s{\"type\":\"%s\",\"hex\":\"", (*nf)++ ? "," : "", t);
    for (int i = 0; i < f->nbits; i += 4) printf("%x", f->bits[i] << 3 | f->bits[i + 1] << 2 | f->bits[i + 2] << 1 | f->bits[i + 3]);
    printf("\",\"dibits\":\"");
    for (int i = 0; i < f->nbits; i += 2) putchar('0' + (f->bits[i] << 1 | f->bits[i + 1]));
    printf("\"}");
}
static void bits_of(const char *s, uint8_t *b, int hex) { int n = 0; for (; *s && *s != '\n'; s++) { if (hex) { int v = *s <= '9' ? *s - '0' : (*s | 32) - 'a' + 10; for (int k = 3; k >= 0; k--) b[n++] = (v >> k) & 1; } else b[n++] = *s - '0'; } }
int main(void)
{
    char line[4096], name[64], mode[16], call[16] = "", to[16] = ""; static char voice[64][1400]; int nv = 0;
    long p_cc = 0, p_src = 0, p_dst = 0, p_nac = 0, p_ran = 0;
    printf("{\"app\":\"franken\",\"schema\":1,\"kind\":\"tx\",\"cases\":[");
    while (fgets(line, sizeof line, stdin)) {
        char k[16], v[1400];
        if (sscanf(line, "case %63s %15s", name, mode) == 2) { nv = 0; continue; }
        long x;
        if (sscanf(line, "p %15s %ld", k, &x) == 2) { if (!strcmp(k, "cc")) p_cc = x; if (!strcmp(k, "src")) p_src = x; if (!strcmp(k, "dst")) p_dst = x; if (!strcmp(k, "nac")) p_nac = x; if (!strcmp(k, "ran")) p_ran = x; continue; }
        if (sscanf(line, "s %15s %15s", k, v) == 2) { if (!strcmp(k, "call")) strcpy(call, v); else strcpy(to, v); continue; }
        if (sscanf(line, "v %1399s", v) == 1) { strcpy(voice[nv++], v); continue; }
        if (strncmp(line, "end", 3)) continue;
        printf("%s{\"name\":\"%s\",\"mode\":\"%s\",\"frames\":[", ncase++ ? "," : "", name, mode);
        struct dv_tx t; static struct dv_txframe f; int nf = 0; static uint8_t vb[1400];
        if (!strcmp(mode, "dmr")) {
            dv_tx_dmr_begin(&t, (int)p_cc, (uint32_t)p_src, (uint32_t)p_dst); dv_tx_dmr_lc(&t, 0, &f); emit(&f, &nf);
            for (int i = 0; i < nv; i++) { bits_of(voice[i], vb, 0); dv_tx_dmr_voice(&t, vb, &f); emit(&f, &nf); }
            dv_tx_dmr_lc(&t, 1, &f); emit(&f, &nf);
        } else if (!strcmp(mode, "p25")) {
            dv_tx_p25_begin(&t, (int)p_nac, (uint32_t)p_src, (uint32_t)p_dst);
            for (int i = 0; i < nv; i++) { bits_of(voice[i], vb, 0); const uint8_t *vc[9]; for (int j = 0; j < 9; j++) vc[j] = vb + 144 * j; dv_tx_p25_ldu(&t, vc, &f); emit(&f, &nf); }
        } else if (!strcmp(mode, "nxdn")) {
            dv_tx_nxdn_begin(&t, (int)p_ran, (uint32_t)p_src, (uint32_t)p_dst);
            for (int i = 0; i < nv; i++) { bits_of(voice[i], vb, 0); dv_tx_nxdn_voice(&t, vb, &f); emit(&f, &nf); }
        } else if (!strcmp(mode, "ysf")) {
            dv_tx_ysf_begin(&t, call, to); dv_tx_ysf_hdr(&t, 0, &f); emit(&f, &nf);
            for (int i = 0; i < nv; i++) { bits_of(voice[i], vb, 0); const uint8_t *a[5]; for (int j = 0; j < 5; j++) a[j] = vb + 49 * j; dv_tx_ysf_voice(&t, a, &f); emit(&f, &nf); }
            dv_tx_ysf_hdr(&t, 1, &f); emit(&f, &nf);
        } else if (!strcmp(mode, "m17")) {
            dv_tx_m17_begin(&t, call, to, 0); dv_tx_m17_lsf(&t, &f); emit(&f, &nf);
            for (int i = 0; i < nv; i++) { uint8_t by[16]; bits_of(voice[i], vb, 1); dv_bits_to_bytes(by, vb, 128); dv_tx_m17_stream(&t, by, 0, &f); emit(&f, &nf); }
            dv_tx_m17_stream(&t, 0, 1, &f); emit(&f, &nf);
        }
        printf("]}");
    }
    printf("]}\n");
    return 0;
}
