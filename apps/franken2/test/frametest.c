/* Frame-level host test: decode the golden truth frames (air bits) with the dv_* modules and print what they hold.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include "../../common/dv_dmr.h"
#include "../../common/dv_p25.h"
#include "../../common/dv_nxdn.h"
#include "../../common/dv_ysf.h"
#include "../../common/dv_m17.h"
static int hex2bits(const char *h, uint8_t *b) { int n = 0; for (; *h && *h != '\n'; h++) { int v = *h <= '9' ? *h - '0' : (*h | 32) - 'a' + 10; for (int k = 3; k >= 0; k--) b[n++] = (v >> k) & 1; } return n; }
static void dmr(const char *type, const uint8_t *b, int i)
{
    static uint8_t frag[4][32]; static int nf;
    int cc, dt, e = dmr_slot_type_get(b, &cc, &dt);
    uint64_t sync = dv_bits_get64(b + 108, 48);
    printf("{\"i\":%d,\"type\":\"%s\",\"sync\":\"%012llx\",\"st_cc\":%d,\"st_dt\":%d,\"st_err\":%d", i, type, (unsigned long long)sync, cc, dt, e);
    int ecc, pi, lcss, ee = dmr_emb_get(b, &ecc, &pi, &lcss);
    printf(",\"emb_cc\":%d,\"pi\":%d,\"lcss\":%d,\"emb_err\":%d", ecc, pi, lcss, ee);
    if (lcss == 1) nf = 0;
    if (lcss && nf < 4) dv_copy(frag[nf++], b + 116, 32);
    if (lcss == 2 && nf == 4) { uint8_t lc[9]; int r = dmr_emblc_dec(frag, lc); struct dmr_lc l; dmr_lc_unpack(&l, lc);
        printf(",\"emblc_ok\":%d,\"emb_flco\":%d,\"emb_src\":%u,\"emb_dst\":%u", r == 0, l.flco, l.src, l.dst); }
    uint8_t info[96]; int be = dmr_bptc_dec(b, info);
    uint8_t by[12]; dv_bits_to_bytes(by, info, 96);
    printf(",\"bptc\":%d,\"bytes\":\"", be); for (int k = 0; k < 12; k++) printf("%02x", by[k]); printf("\"");
    if (dt == 1 || dt == 2) { uint8_t c[12]; memcpy(c, by, 12); int r = dmr_lc_rs_dec(c, dt == 1 ? DMR_MASK_VOICE_LC : DMR_MASK_TERM_LC);
        struct dmr_lc l; dmr_lc_unpack(&l, c); printf(",\"rs\":%d,\"flco\":%d,\"src\":%u,\"dst\":%u", r, l.flco, l.src, l.dst); }
    if (dt == 3 || dt == 6) printf(",\"crc_ok\":%d", dmr_crc16(by, 10, dt == 3 ? DMR_MASK_CSBK : DMR_MASK_DATA_HDR) == (by[10] << 8 | by[11]));
    printf("}\n");
}
static void p25(const char *type, const uint8_t *raw, int n, int i)
{
    static uint8_t d[1728]; int nd = n * 70 / 72; p25_strip_status(raw, nd, d);
    int nac, duid, e = p25_nid_dec(d + 48, -1, &nac, &duid);
    printf("{\"i\":%d,\"type\":\"%s\",\"n\":%d,\"fs\":\"%012llx\",\"nac\":%d,\"duid\":%d,\"nid_err\":%d,\"st\":\"", i, type, n,
           (unsigned long long)dv_bits_get64(d, 48), nac, duid, e);
    for (int k = 70; k < n; k += 72) printf("%d%d", raw[k], raw[k+1]); printf("\"");
    if (duid == 5 || duid == 10) { uint8_t o[12]; int he; int r = p25_ldu_lcs_dec(d, duid == 10, o, &he);
        printf(",\"rs\":%d,\"ham\":%d,\"lcs\":\"", r, he); for (int k = 0; k < (duid == 10 ? 12 : 9); k++) printf("%02x", o[k]); printf("\""); }
    if (duid == 0) { uint8_t o[15]; int r = p25_hdu_dec(d, o); printf(",\"rs\":%d,\"hdr\":\"", r); for (int k = 0; k < 15; k++) printf("%02x", o[k]); printf("\""); }
    printf("}\n");
}
static void nxdn(const char *type, const uint8_t *raw, int i)
{
    uint8_t f[384]; dv_copy(f, raw, 384); nxdn_scramble(f);
    struct nxdn_lich l; int lp = nxdn_lich_get(f, &l);
    printf("{\"i\":%d,\"type\":\"%s\",\"fsw\":\"%05x\",\"lich_ok\":%d,\"rfct\":%d,\"fct\":%d,\"option\":%d,\"dir\":%d", i, type, dv_bits_get(f, 20), lp == 0, l.rfct, l.fct, l.option, l.dir);
    float s[160]; uint8_t info[100], by[12]; float m;
    for (int k = 0; k < 60; k++) s[k] = f[36 + k] ? 1.f : -1.f;
    int r = nxdn_cc_dec(&nxdn_sacch_cc, s, info, &m);
    printf(",\"sacch_ok\":%d,\"sr\":%d,\"ran\":%d,\"sacch\":\"%05x\"", r == 0, dv_bits_get(info, 2), dv_bits_get(info + 2, 6), dv_bits_get(info + 8, 18));
    for (int h = 0; h < 2; h++) {
        for (int k = 0; k < 144; k++) s[k] = f[96 + 144 * h + k] ? 1.f : -1.f;
        r = nxdn_cc_dec(&nxdn_facch1_cc, s, info, &m);
        dv_bits_to_bytes(by, info, 80); struct nxdn_l3 q; nxdn_l3_get(by, &q);
        printf(",\"f%d_ok\":%d,\"f%d\":\"", h, r == 0, h); for (int k = 0; k < 10; k++) printf("%02x", by[k]); printf("\"");
    }
    printf("}\n");
}
static void ysf(const char *type, const uint8_t *b, int i)
{
    float s[960]; for (int k = 0; k < 960; k++) s[k] = b[k] ? 1.f : -1.f;
    uint8_t f4[4]; float m; int r = ysf_fich_decode(s + 40, f4, &m); struct ysf_fich f; ysf_fich_unpack(&f, f4);
    printf("{\"i\":%d,\"type\":\"%s\",\"fich_ok\":%d,\"fich\":\"%02x%02x%02x%02x\",\"fi\":%d,\"fn\":%d,\"ft\":%d,\"dt\":%d,\"dgid\":%d", i, type, r == 0, f4[0], f4[1], f4[2], f4[3], f.fi, f.fn, f.ft, f.dt, f.dgid);
    uint8_t d[24];
    if (f.fi != 1 || f.dt == 1) { for (int h = 0; h < 2; h++) { r = ysf_dch_decode(s, 72 * h, 72, d, &m); printf(",\"d%d_ok\":%d,\"d%d\":\"%.20s\"", h, r == 0, h, (char *)d); } }
    else if (f.dt == 0) { r = ysf_dch_decode(s, 0, 72, d, &m); printf(",\"d_ok\":%d,\"d\":\"%.20s\"", r == 0, (char *)d); }
    else if (f.dt == 2) { r = ysf_dch_decode(s, 0, 40, d, &m); printf(",\"d_ok\":%d,\"d\":\"%.10s\",\"ambe\":[", r == 0, (char *)d);
        for (int k = 0; k < 5; k++) { uint8_t a[49]; ysf_vd2_voice_decode(s, k, a); printf("%s\"", k ? "," : ""); for (int j = 0; j < 49; j++) printf("%d", a[j]); printf("\""); } printf("]"); }
    printf("}\n");
}
static void m17(const char *type, const uint8_t *b, int i)
{
    float s[368]; for (int k = 0; k < 368; k++) s[k] = b[16 + k] ? 1.f : -1.f;
    uint16_t sync = dv_bits_get(b, 16); float m;
    printf("{\"i\":%d,\"type\":\"%s\",\"sync\":\"%04x\"", i, type, sync);
    if (sync == M17_SYNC_LSF) { uint8_t l[30]; int r = m17_lsf_decode(s, l, &m); char d[12], c[12]; m17_call_decode(l, d); m17_call_decode(l + 6, c);
        printf(",\"crc_ok\":%d,\"dst\":\"%s\",\"src\":\"%s\",\"type_\":%d,\"m\":%.0f", r == 0, d, c, l[12] << 8 | l[13], m); }
    else { uint8_t l6[6], p[16]; uint16_t fn; int le; int g = m17_stream_decode(s, l6, &fn, p, &m, &le);
        printf(",\"golay\":%d,\"cnt\":%d,\"lich\":\"%02x%02x%02x%02x%02x\",\"fn\":%d,\"last\":%d,\"payload\":\"", g, l6[5] >> 5, l6[0], l6[1], l6[2], l6[3], l6[4], fn & 0x7fff, fn >> 15);
        for (int k = 0; k < 16; k++) printf("%02x", p[k]); printf("\",\"m\":%.0f", m); }
    printf("}\n");
}
int main(int argc, char **argv)
{
    char line[8192], prog[32], mode[16], type[32], hex[4096]; int i; static uint8_t b[4096];
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "%31s %d %15s %31s %4095s", prog, &i, mode, type, hex) != 5) continue;
        if (argc > 1 && strcmp(mode, argv[1])) continue;
        int n = hex2bits(hex, b);
        if (!strcmp(mode, "dmr")) dmr(type, b, i);
        if (!strcmp(mode, "p25")) p25(type, b, n, i);
        if (!strcmp(mode, "nxdn")) nxdn(type, b, i);
        if (!strcmp(mode, "ysf")) ysf(type, b, i);
        if (!strcmp(mode, "m17")) m17(type, b, i);
        (void)n;
    }
    return 0;
}
