/* Host test for the FRANKEN receiver (apps/common/dv_rx.h): runs every golden WAV through the receiver and prints the
 * checker's candidate entry (JSON lines). Usage: dv_host ID WAV [ID WAV ...] > cand.jsonl
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/dv_rx.h"

static const char *mname[] = { "", "dmr", "p25", "nxdn", "ysf", "m17" };
static FILE *out; static int nd, ni, nc; static char *buf; static size_t bl, bn;
static void ap(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void ap(const char *fmt, ...)
{
    va_list v; va_start(v, fmt);
    if (bn + 8192 > bl) { bl = bl ? bl * 2 : 1 << 20; buf = realloc(buf, bl); }
    bn += vsnprintf(buf + bn, bl - bn, fmt, v); va_end(v);
}
static char *dec_s, *id_s, *call_s; static size_t dec_n, id_n, call_n, dec_l, id_l, call_l;
static void app(char **s, size_t *n, size_t *l, const char *t)
{ size_t k = strlen(t); if (*n + k + 2 > *l) { *l = (*l + k) * 2 + 4096; *s = realloc(*s, *l); } memcpy(*s + *n, t, k + 1); *n += k; }
static void on_frame(void *ctx, const struct dv_frame *f)
{
    (void)ctx; char t[2048], *p = t;
    p += sprintf(p, "%s{\"mode\":\"%s\",\"pos\":%ld,\"air\":\"", nd++ ? "," : "", mname[f->mode], f->pos);
    for (int i = 0; i < f->nbits; i += 4) p += sprintf(p, "%x", f->air[i] << 3 | f->air[i + 1] << 2 | f->air[i + 2] << 1 | f->air[i + 3]);
    p += sprintf(p, "\",\"fields\":{");
    int k = 0;
#define FI(name, val) p += sprintf(p, "%s\"%s\":%d", k++ ? "," : "", name, (int)(val))
#define FU(name, val) p += sprintf(p, "%s\"%s\":%u", k++ ? "," : "", name, (unsigned)(val))
#define FS(name, val) p += sprintf(p, "%s\"%s\":\"%s\"", k++ ? "," : "", name, val)
    switch (f->mode) {
    case DV_MODE_DMR:
        if (f->has & DV_F_SYNC) FS("sync", f->sync == 1 ? "voice" : "data");
        if (f->has & DV_F_DT) FI("dt", f->dt);
        if (f->has & DV_F_SEQ) FI("seq", f->seq);
        if (f->has & DV_F_CC) FI("cc", f->cc);
        if (f->has & DV_F_LC) { FI("flco", f->flco); FU("src", f->src); FU("dst", f->dst); }
        break;
    case DV_MODE_P25:
        FI("nac", f->nac); FI("duid", f->duid);
        if (f->has & DV_F_LC) { FI("lcf", f->lcf); FU("src", f->src); FU("dst", f->dst); }
        break;
    case DV_MODE_NXDN:
        if (f->has & DV_F_SACCH) { FI("sr", f->sr); FI("ran", f->ran); }
        if (f->has & DV_F_VCALL) p += sprintf(p, "%s\"vcall\":{\"src\":%u,\"dst\":%u,\"group\":%d}", k++ ? "," : "", f->src, f->dst, f->group);
        break;
    case DV_MODE_YSF:
        FI("fi", f->fi); FI("fn", f->fn); FI("ft", f->ft); FI("dt", f->ysf_dt); FI("dgid", f->dgid);
        if (f->has & DV_F_CALLS) { FS("src", f->src_call); FS("dst", f->dst_call); }
        break;
    case DV_MODE_M17:
        if (f->ftype == DV_FT_M17_LSF) { FS("kind", "lsf"); FS("dst", f->dst_call); FS("src", f->src_call); FI("type", f->m17type); FI("can", f->can); }
        else { FS("kind", "stream"); FI("fn", f->fn); FI("last", f->last); FI("lich_cnt", f->lich_cnt); }
        break;
    }
    p += sprintf(p, "}}");
    app(&dec_s, &dec_n, &dec_l, t);
}
static void on_id(void *ctx, const struct dv_idline *l)
{
    (void)ctx; char t[256];
    if (l->numeric) sprintf(t, "%s{\"mode\":\"%s\",\"pos\":%ld,\"src\":\"%u\",\"dst\":\"%u\",\"group\":%s}", ni++ ? "," : "", mname[l->mode], l->pos, l->src, l->dst, l->group ? "true" : "false");
    else sprintf(t, "%s{\"mode\":\"%s\",\"pos\":%ld,\"src\":\"%s\",\"dst\":\"%s\"}", ni++ ? "," : "", mname[l->mode], l->pos, l->src_call, l->dst_call);
    app(&id_s, &id_n, &id_l, t);
}
static int g_rate;
static void on_call(void *ctx, const struct dv_callrec *c)
{
    (void)ctx; char t[512], s[16], d[16];
    if (c->numeric) { sprintf(s, "%u", c->src); sprintf(d, "%u", c->dst); } else { strcpy(s, c->src_call); strcpy(d, c->dst_call); }
    int fer = (c->frames + c->bad) ? 1000 * c->bad / (c->frames + c->bad) : 0;
    sprintf(t, "%s{\"mode\":\"%s\",\"src\":\"%s\",\"dst\":\"%s\",\"group\":%s,\"frames\":%d,\"bad\":%d,\"fer_permille\":%d,\"t0_ms\":%ld,\"dur_ms\":%ld}",
            nc++ ? "," : "", mname[c->mode], s, d, c->group ? "true" : "false", c->frames, c->bad, fer, c->t0 / 24, (c->t1 - c->t0) / 24);
    app(&call_s, &call_n, &call_l, t);
}
static int ds; static void on_dstar(void *ctx, long pos) { (void)ctx; (void)pos; ds = 1; }

int main(int argc, char **argv)
{
    static struct dv_rx rx; out = stdout;
    for (int a = 1; a + 1 < argc; a += 2) {
        FILE *fp = fopen(argv[a + 1], "rb"); if (!fp) { perror(argv[a + 1]); continue; }
        uint8_t h[44]; if (fread(h, 1, 44, fp) != 44) { fclose(fp); continue; }
        int rate = h[24] | h[25] << 8 | h[26] << 16 | h[27] << 24; g_rate = rate;
        dv_rx_init(&rx, rate);
        rx.sink.frame = on_frame; rx.sink.idline = on_id; rx.sink.call_end = on_call; rx.sink.dstar = on_dstar;
        nd = ni = nc = 0; ds = 0; dec_n = id_n = call_n = 0;
        if (dec_s) dec_s[0] = 0; if (id_s) id_s[0] = 0; if (call_s) call_s[0] = 0;
        int16_t s[4096]; size_t k;
        while ((k = fread(s, 2, 4096, fp)) > 0) dv_rx_process(&rx, s, (int)k);
        int16_t z[4096]; memset(z, 0, sizeof z); dv_rx_process(&rx, z, rate / 2 > 4096 ? 4096 : rate / 2);
        dv_rx_flush(&rx); fclose(fp);
        printf("{\"id\":\"%s\",\"decodes\":[%s],\"ids\":[%s],\"calls\":[%s],\"dstar\":%s,\"counters\":{", argv[a], dec_s ? dec_s : "", id_s ? id_s : "", call_s ? call_s : "", ds ? "true" : "false");
        for (int q = 0; q < 5; q++) printf("%s\"%s\":[%u,%u,%u]", q ? "," : "", mname[q + 1], rx.m[q].cnt.accepted, rx.m[q].cnt.rejected, rx.m[q].cnt.lost);
        printf("}}\n"); fflush(stdout);
    }
    return 0;
}
