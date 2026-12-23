/* fkhost.c - FRANKEN2 on the PC: the app (franken2.c, unchanged) against a fake B-ICAT service table, to test what
 * the radio cannot show without being on the air: the channel plan (FRNKCH.CSV), the transmit route, the placeholder
 * refusal, DMR repeater slot timing, DG-ID / CAN on transmit, encryption muting and the heard-list columns.
 *
 * The fake follows B-ICAT where timing matters (bicat/runtime/tx.c, svc.c): one clock, the 48 kHz audio clock;
 * tick_ms = audio samples / 48 (whole ms); receive audio arrives in 0.75 ms blocks (18 samples at 24 kHz) and
 * audio_read returns what has arrived; sleep_ms lets time pass. Transmit: the first sample written after tx_begin
 * goes on the air at the true time of the write (empty ring), the rest follow back to back.
 * Air signals are made with dv_tx.h / dv_mod (a repeater's downlink: CACH + base-station bursts, both slots); what
 * the app transmits is decoded by a separate dv_rx.h receiver.
 *
 *   sh test/fkhost.sh       (builds, runs every case, prints PASS / FAIL per check)
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#define FK_HOST 1
#define memcpy fk_memcpy
#define memset fk_memset
#include "../franken2.c"
#undef memcpy
#undef memset
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- the fake radio */
static long T24, consumed, end24;            /* true time, receive samples consumed, end of the run (24 kHz)      */
static int16_t *AIR; static long AIRn;       /* what the radio receives                                           */
static int16_t TXS[24000 * 8]; static long TXn, tx_at = -1; static int tx_on, tx_begins;
static uint32_t FREQ = 444925000u; static int ptt;
static char DIR[256], LOG[65536]; static int logn;
static FILE *FD[4];
static void out_line(const char *s) { printf("    | %s\n", s); int k = (int)strlen(s); if (logn + k + 2 < (int)sizeof LOG) { memcpy(LOG + logn, s, k); logn += k; LOG[logn++] = '\n'; LOG[logn] = 0; } }
static void f_print(const char *s) { out_line(s); }
static void f_setline(int l, const char *s) { (void)l; (void)s; }
static void f_clear(void) {}
static int f_open(const char *name, int mode)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", DIR, name);
    int m = mode & 15; const char *fm = m == ICAP_O_READ ? "rb" : (mode & BICAT_O_APPEND) ? "ab" : "wb";
    for (int i = 0; i < 4; i++) if (!FD[i]) { FD[i] = fopen(p, fm); return FD[i] ? i : -2; }
    return -3;
}
static int f_read(int fd, void *b, uint32_t n) { return fd >= 0 && fd < 4 && FD[fd] ? (int)fread(b, 1, n, FD[fd]) : -1; }
static int f_write(int fd, const void *b, uint32_t n) { return fd >= 0 && fd < 4 && FD[fd] ? (int)fwrite(b, 1, n, FD[fd]) : -1; }
static int f_close(int fd) { if (fd >= 0 && fd < 4 && FD[fd]) { fclose(FD[fd]); FD[fd] = 0; } return 0; }
static int f_seek(int fd, uint32_t off) { return fd >= 0 && fd < 4 && FD[fd] ? fseek(FD[fd], (long)off, SEEK_SET) : -1; }
static void f_sleep(uint32_t ms) { T24 += 24L * (long)ms + rand() % 24; }   /* wakes anywhere within the ms */
static void f_yield(void) {}
static uint32_t f_tick(void) { return (uint32_t)(T24 / 24); }
static int f_meminfo(struct icap_meminfo *m) { (void)m; return -1; }
static int f_radio(struct icap_radio *r) { memset(r, 0, sizeof *r); r->freq_hz = FREQ; r->is_tx = (uint8_t)tx_on; r->reserved[0] = (uint8_t)(BICAT_RS_PTT_VALID | (ptt ? BICAT_RS_MIC_PTT : 0)); return 0; }
static int f_stop(void) { return T24 >= end24; }
static uint32_t f_task(void) { return 0; }
static int f_clock(struct icap_time *t) { t->year = 2026; t->mon = 12; t->day = 9; t->hour = 12; t->min = (uint8_t)(T24 / 24000 / 60); t->sec = (uint8_t)(T24 / 24000 % 60); t->wday = 3; return 0; }
static int f_aread(int16_t *b, int n)
{
    long avail = T24 / 18 * 18 - consumed;                         /* 0.75 ms blocks                              */
    if (avail <= 0) return 0;
    if (avail > n) avail = n;
    for (long i = 0; i < avail; i++, consumed++) b[i] = consumed < AIRn ? AIR[consumed] : 0;
    return (int)avail;
}
static int f_arate(void) { return 24000; }
static void f_decode(const char *s) { out_line(s); }
static int f_txbegin(void) { tx_on = 1; tx_at = -1; tx_begins++; return 0; }
static int f_txwrite(const int16_t *b, int n)
{
    if (!tx_on) return -1;
    if (tx_at < 0) tx_at = T24;                                    /* empty ring: on the air when written           */
    for (int i = 0; i < n && TXn < (long)(sizeof TXS / 2); i++) TXS[TXn++] = b[i];
    return n;
}
static void f_txend(void) { tx_on = 0; }
static int f_neg(void) { return -1; }
static int f_popup(const char *s) { out_line(s); return 0; }
static int f_remove(const char *n, int f) { (void)n; (void)f; return 0; }
static int f_mode(char *b, int m) { (void)b; (void)m; return 0; }
static int b_probe(uint32_t f, struct bicat_cap *c) { memset(c, 0, sizeof *c); if (f == BICAT_F_AUDIO_RATES) { c->value = BICAT_RATE_24K; return 0; } return ICAP_E_NOSYS; }
static int b_rate(uint32_t hz) { return hz == 24000 ? 24000 : -1; }
static int b_zero(uint32_t x) { (void)x; return 0; }
static struct bicat_svc S;
static void fake_init(void)
{
    struct icap_svc *s = &S.icap;
    s->abi_version = 3; s->radio_id = 1; s->size = sizeof S;
    s->print = f_print; s->set_line = f_setline; s->clear = f_clear; s->f_open = f_open; s->f_read = f_read;
    s->f_write = f_write; s->f_close = f_close; s->sleep_ms = f_sleep; s->yield = f_yield; s->tick_ms = f_tick;
    s->mem_info = f_meminfo; s->radio_state = f_radio; s->should_stop = f_stop; s->task_id = f_task;
    s->clock_now = f_clock; s->audio_read = f_aread; s->audio_rate = f_arate; s->decode_out = f_decode;
    s->tx_begin = f_txbegin; s->tx_audio_write = f_txwrite; s->tx_end = f_txend; s->net_status = f_neg;
    s->popup = f_popup; s->remove = f_remove; s->mode = f_mode;
    S.magic = BICAT_MAGIC; S.api_version = BICAT_API_VERSION;
    S.probe = b_probe; S.audio_set_rate = b_rate; S.tx_set_rate = b_rate; S.tx_set_keying = b_zero; S.audio_set_stream = b_zero;
    S.f_seek = f_seek; S.icomrec_pause = b_zero; S.spk_set_mute = b_zero;
}

/* ---------------------------------------------------------------- air signals */
static int16_t GEN[24000 * 40]; static long GENn;
static void gen_out(void *c, int16_t v) { (void)c; if (GENn < (long)(sizeof GEN / 2)) GEN[GENn++] = v; }
static void gen_silence(long n) { for (long i = 0; i < n; i++) gen_out(0, 0); }
/* a call on a repeater's downlink: every 30 ms a CACH (TC bit only) and a burst; the call in the slot whose TC is
 * tc, idle bursts in the other; pre / post: idle-only frames before / after (the repeater's hang time) */
static void gen_repeater(int cc, uint32_t src, uint32_t dst, int nv, int tc, int pre, int post)
{
    static struct dv_tx t; static struct dv_txframe f; struct dv_mod m;
    static uint8_t unit[288], idle[264]; uint8_t info[96];
    dv_zero(info, sizeof info);
    dmr_build_data(idle, info, cc, DMR_DT_IDLE, DMR_SYNC_BS_DATA);
    dv_mod_init(&m, DV_MODE_DMR, gen_out, 0);
    dv_tx_dmr_begin(&t, cc, src, dst);
    for (int k = -1 - pre; k <= nv + post; k++) {
        const uint8_t *ours = idle;
        if (k >= -1 && k <= nv) {
            if (k < 0) dv_tx_dmr_lc(&t, 0, &f);
            else if (k == nv) dv_tx_dmr_lc(&t, 1, &f);
            else { uint8_t v[216]; for (int j = 0; j < 3; j++) dv_voice_test_frame(DV_VC_AMBE2_72, v + 72 * j, 72); dv_tx_dmr_voice(&t, v, &f); }
            uint64_t sy = dv_bits_get64(f.bits + DMR_SYNC_POS, 48);
            if (sy == DMR_SYNC_MS_DATA) dmr_put_sync(f.bits, DMR_SYNC_BS_DATA);
            if (sy == DMR_SYNC_MS_VOICE) dmr_put_sync(f.bits, DMR_SYNC_BS_VOICE);
            ours = f.bits;
        }
        dv_zero(unit, 24); unit[4] = (uint8_t)tc; dv_copy(unit + 24, ours, 264); dv_mod_frame(&m, unit, 288);
        dv_zero(unit, 24); unit[4] = (uint8_t)!tc; dv_copy(unit + 24, idle, 264); dv_mod_frame(&m, unit, 288);
    }
    dv_mod_flush(&m);
}
static void gen_emit(void *c, const struct dv_txframe *f) { dv_mod_txframe((struct dv_mod *)c, f); }
/* encrypted calls, each mode's own way: DMR LC privacy bit + EMB PI, P25 ALGID 0x84 in LDU2, NXDN VCALL cipher
 * type 1, M17 TYPE encryption 2 (AES) */
static void gen_encrypted(int mode)
{
    struct dv_mod m; static struct dv_tx t; static struct dv_txframe f; uint8_t v[1296];
    dv_mod_init(&m, mode, gen_out, 0);
    switch (mode) {
    case DV_MODE_DMR: {
        dv_tx_dmr_begin(&t, 1, 3112345, 91);
        struct dmr_lc l = { 0, 0, 0, 0x40, 91, 3112345 };
        f.mode = DV_MODE_DMR; f.nbits = 264; dmr_build_lc(f.bits, &l, 1, DMR_DT_VOICE_LC, DMR_SYNC_MS_DATA); gen_emit(&m, &f);
        dv_voice_test_frame(DV_VC_AMBE2_72, v, 216);
        static const uint8_t lcss[6] = { 0, 1, 3, 3, 2, 0 };
        for (int i = 0; i < 24; i++) { int s = i % 6; dmr_build_voice(f.bits, v, s, 1, 1, lcss[s], (s >= 1 && s <= 4) ? t.emb[s - 1] : 0, DMR_SYNC_MS_VOICE); gen_emit(&m, &f); }
        dmr_build_lc(f.bits, &l, 1, DMR_DT_TERM_LC, DMR_SYNC_MS_DATA); gen_emit(&m, &f);
        break; }
    case DV_MODE_P25: {
        dv_voice_test_frame(DV_VC_IMBE_144, v, 1296);
        const uint8_t *vc[9]; for (int j = 0; j < 9; j++) vc[j] = v + 144 * j;
        for (int i = 0; i < 8; i++) {
            uint8_t lcs[12]; dv_zero(lcs, 12);
            if (!(i & 1)) p25_lc_voice(lcs, 0, 0, 0, 101, 3112345); else { lcs[9] = 0x84; lcs[11] = 0x01; }   /* AES-256, KID 1 */
            f.mode = DV_MODE_P25; f.nbits = P25_LDU_BITS; p25_build_ldu(f.bits, 0x293, i & 1, vc, lcs, 0, 0); gen_emit(&m, &f);
        }
        break; }
    case DV_MODE_NXDN:
        dv_tx_nxdn_begin(&t, 1, 200, 2001); t.vcall[7] = 0x41;      /* cipher type 1, key 1                       */
        dv_voice_test_frame(DV_VC_AMBE2_72, v, 288);
        for (int i = 0; i < 16; i++) { dv_tx_nxdn_voice(&t, v, &f); gen_emit(&m, &f); }
        break;
    case DV_MODE_M17: {
        dv_tx_m17_begin(&t, "N0CALL", "ALL", 0);
        t.lsf[13] |= 0x10;                                          /* TYPE bits 3-4 = 2: AES                      */
        uint16_t c = m17_crc(t.lsf, 28); t.lsf[28] = (uint8_t)(c >> 8); t.lsf[29] = (uint8_t)c;
        dv_tx_m17_lsf(&t, &f); gen_emit(&m, &f);
        uint8_t by[16]; dv_voice_test_frame(DV_VC_C2_3200, v, 128); dv_bits_to_bytes(by, v, 128);
        for (int i = 0; i < 20; i++) { dv_tx_m17_stream(&t, by, 0, &f); gen_emit(&m, &f); }
        dv_tx_m17_stream(&t, 0, 1, &f); gen_emit(&m, &f);
        break; }
    }
    dv_mod_flush(&m);
}

/* ---------------------------------------------------------------- an independent receiver (what the air carries) */
struct seen { long pos; int mode, slot, cc, nac, dgid, can, flco, enc, last, m17s; uint32_t src, dst; int has_lc; };
static struct seen SEEN[4096]; static int nseen;
static void seen_frame(void *c, const struct dv_frame *f)
{
    (void)c; if (nseen >= 4096) return;
    struct seen *s = &SEEN[nseen++]; memset(s, 0, sizeof *s);
    s->pos = f->pos; s->mode = f->mode; s->slot = (f->has & DV_F_SLOT) ? f->slot : -1; s->cc = (f->has & DV_F_CC) ? f->cc : -1;
    s->nac = f->nac; s->dgid = (f->has & DV_F_FICH) ? f->dgid : -1; s->can = (f->has & DV_F_M17LSF) ? f->can : -1;
    s->enc = (f->has & DV_F_ENC) ? f->enc : -1; s->has_lc = (f->has & DV_F_LC) != 0; s->flco = f->flco; s->src = f->src; s->dst = f->dst; s->last = f->last; s->m17s = f->ftype == DV_FT_M17_STREAM;
}
static void decode(const int16_t *x, long n)
{
    static struct dv_rx R; dv_rx_init(&R, 24000); R.sink.frame = seen_frame; nseen = 0;
    for (long i = 0; i < n; i++) dv_rx_process(&R, &x[i], 1);
    int16_t z = 0; for (int i = 0; i < 24000; i++) dv_rx_process(&R, &z, 1);
}


/* ---------------------------------------------------------------- the air interface of a key-up, without our receiver
 * The TH-D74 lesson (2026-12-12/13): a loopback through our own receiver forgives polarity (it auto-detects it) and
 * every field it shares a convention with, so it passed a transmitter that was inverted and whose YSF FICH said
 * "block 2 of 0". Here the transmission is sliced with a FIXED polarity (the golden convention: +3 = negative sample;
 * txinv=1 flips it) and no gain or timing adaptation, and the frames are checked against values from the standards
 * and from transmitters a hotspot decodes (YSF FICH bytes measured from an FT2D and MMDVMHost). */
static float LEV[60000]; static uint8_t BIT[120000]; static int nsym;
static void slice(int mode, int lead)
{
    int sps = mode == DV_MODE_NXDN ? 10 : 5, nt = mode == DV_MODE_NXDN ? 81 : 41;
    const float *h = mode == DV_MODE_NXDN ? dv_rrc2400 : dv_rrc4800;
    nsym = 0; float a3 = 0;
    for (long c = lead + (nt - 1); c < TXn && nsym < 60000; c += sps) {   /* TX RRC peak + RX RRC peak            */
        float y = 0; for (int k = 0; k < nt; k++) { long i = c - k; if (i >= 0 && i < TXn) y += h[k] * TXS[i]; }
        LEV[nsym++] = -y;                                            /* the golden convention: +3 is negative       */
        if (y > a3) a3 = y; if (-y > a3) a3 = -y;
    }
    for (int i = 0; i < nsym; i++) {                                 /* 01 +3, 00 +1, 10 -1, 11 -3                  */
        float v = LEV[i]; int outer = (v > 0 ? v : -v) > a3 * 2.f / 3.f;
        BIT[2 * i] = v < 0; BIT[2 * i + 1] = (uint8_t)outer;
    }
}
static uint64_t symword(int at, int nbits) { uint64_t w = 0; for (int i = 0; i < nbits; i++) w = w << 1 | (at * 2 + i < 2 * nsym ? BIT[at * 2 + i] : 0); return w; }
static int find_sync(uint64_t sync, int nbits, int from, int to)     /* exact match, fixed polarity                */
{ for (int i = from; i < to && i < nsym; i++) if (symword(i, nbits) == sync) return i; return -1; }
static int find_sync_inv(uint64_t sync, int nbits, int from, int to) /* the same word, every symbol negated         */
{
    uint64_t inv = 0; for (int i = 0; i < nbits / 2; i++) { int d = (int)(sync >> (nbits - 2 - 2 * i)) & 3; inv = inv << 2 | (uint64_t)(d ^ 2); }
    return find_sync(inv, nbits, from, to);
}
static void outer_inner(int from, int to, float *o, float *in)       /* mean |level| of outer / inner symbols       */
{
    float a3 = 0; for (int i = from; i < to; i++) { float v = LEV[i] < 0 ? -LEV[i] : LEV[i]; if (v > a3) a3 = v; }
    double so = 0, si = 0; int no = 0, ni = 0;
    for (int i = from; i < to; i++) { float v = LEV[i] < 0 ? -LEV[i] : LEV[i]; if (v < a3 * 0.15f) continue; if (v > a3 * 2.f / 3.f) { so += v; no++; } else { si += v; ni++; } }
    *o = no ? (float)(so / no) : 0; *in = ni ? (float)(si / ni) : 0;
}
static float soft_of(int bit) { return BIT[bit] ? 1.f : -1.f; }

/* ---------------------------------------------------------------- one run of the app */
static int fails, checks;
#define CHECK(c, ...) do { checks++; printf("  %s ", (c) ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!(c)) fails++; } while (0)
static void put_file(const char *name, const char *text)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", DIR, name); FILE *f = fopen(p, "wb");
    if (text) { fputs(text, f); fclose(f); } else { fclose(f); remove(p); }
}
static void app_reset(void)
{
    /* the app's statics as at load (the radio loads the image afresh each start) */
    memset(&RX, 0, sizeof RX); memset(H, 0, sizeof H); memset(PL, 0, sizeof PL); npl = 0; pl_hz = 1; rf_hz = 0;
    rx_in24 = 0; clk_off = 0x7fffffff; bs_clk = bs_tick = 0; bs_slot = 0; last_mode = 0; nframes = 0;
    L_src[0] = L_dst[0] = L_name[0] = L_info[0] = 0; dmrid_ok = -1;
    strcpy(c_call, "N0CALL"); strcpy(c_dmrid, "1234567"); strcpy(c_tg, "9"); c_dmrcc[0] = 0; c_ysfcall[0] = 0;
    c_p25id[0] = c_p25tg[0] = c_p25nac[0] = c_nxdntg[0] = 0; strcpy(c_nxdnid, "1"); strcpy(c_ran, "1");
    strcpy(c_voice, "1"); strcpy(c_voicetx, "0"); strcpy(c_txmode, "0"); strcpy(c_mute, "1"); strcpy(c_log, "1");
    strcpy(c_txtest, "0"); strcpy(c_slot, "2"); c_dgid[0] = c_can[0] = 0; strcpy(c_bench, "0"); dmradj = 0; txlevel = 100; txinv = 0;
    T24 = consumed = 0; TXn = 0; tx_at = -1; tx_on = 0; tx_begins = 0; logn = 0; LOG[0] = 0; ptt = 0;
}
static void run_app(const char *title, const int16_t *air, long n, long seconds)
{
    printf("== %s\n", title);
    AIR = (int16_t *)air; AIRn = n; end24 = seconds * 24000L;
    app_main(&S.icap);
}
static void run_txmode(int txmode, const char *extra)
{
    char t[160]; app_reset(); GENn = 0; gen_silence(24000);
    put_file("FRNKCH.CSV", 0);
    snprintf(t, sizeof t, "call=N0TEST\ndmrid=3199999\nnxdnid=4242\ntg=3101\ntxtest=1\ntxmode=%d\n%s", txmode, extra); put_file("FRNK.CFG", t);
    snprintf(t, sizeof t, "key-up, txmode=%d %s", txmode, extra); for (char *q = t; *q; q++) if (*q == '\n') *q = ' ';
    run_app(t, GEN, GENn, 24);
}
static long first_burst(int *slot_out)                 /* the app's transmission: its first DMR burst, air time  */
{
    decode(TXS, TXn);
    for (int i = 0; i < nseen; i++) if (SEEN[i].mode == DV_MODE_DMR) { if (slot_out) *slot_out = SEEN[i].slot; return tx_at + SEEN[i].pos; }
    return -1;
}

/* DMR through a repeater: downlink in slot dl_slot, plan slot tx_slot; the app's test transmission must start in
 * the inbound slot: 30 ms after a downlink burst of its slot (720 samples at 24 kHz), modulo 60 ms */
static void case_align(int dl_slot, int tx_slot, int adj_ms_offset)
{
    char t[128];
    app_reset(); GENn = 0;
    gen_silence(24000 * 12 + 1234);                                 /* an odd start: no lucky alignment; the test  */
                                                                    /* TX comes at 20 s, within 10 s of the call   */
    gen_repeater(1, 3112345, 3101, 60, dl_slot - 1, 0, 40);         /* ~4.8 s call + 2.4 s hang                    */
    long dl_end = GENn;
    decode(GEN, dl_end);
    long dl[1024]; int ndl = 0;
    for (int i = 0; i < nseen && ndl < 1024; i++) if (SEEN[i].mode == DV_MODE_DMR && SEEN[i].slot == tx_slot) dl[ndl++] = SEEN[i].pos;
    /* the independent receiver follows one slot; the other slot's burst times are 720 samples on */
    int follow = 0; for (int i = 0; i < nseen; i++) if (SEEN[i].mode == DV_MODE_DMR && SEEN[i].slot > 0) { follow = SEEN[i].slot; break; }
    if (!ndl) for (int i = 0; i < nseen && ndl < 1024; i++) if (SEEN[i].mode == DV_MODE_DMR && SEEN[i].slot == follow) dl[ndl++] = SEEN[i].pos + 720;
    snprintf(t, sizeof t, "FRANKEN-PLAN\n444.925,DMR%dC1,TG3101,TEST RPT\n", tx_slot); put_file("FRNKCH.CSV", t);
    snprintf(t, sizeof t, "call=N0CALL\ndmrid=1234567\nbench=1\ntxtest=1\ndmradj=%d\n", adj_ms_offset); put_file("FRNK.CFG", t);
    snprintf(t, sizeof t, "repeater downlink TS%d, plan TS%d", dl_slot, tx_slot);
    run_app(t, GEN, GENn, 21);
    int s; long fb = first_burst(&s);
    CHECK(tx_begins == 1 && fb >= 0, "the test transmission went out (%d) and carries DMR", tx_begins);
    CHECK(strstr(LOG, "repeater timing, lead") != 0, "the app saw the repeater's timing");
    long best = 99999;
    for (int i = 0; i < ndl; i++) { long d = (fb - dl[i]) % 1440; if (d < 0) d += 1440; long e = d - 720; if (labs(e) < labs(best)) best = e; }
    /* no radio delay here: dmradj (the radio's receive + transmit delay) makes the burst that much early */
    CHECK(labs(best + adj_ms_offset) <= 18, "first burst %ld samples off the inbound slot start (+-18 = 0.75 ms; the guard is 1.25 ms; dmradj %d)", best, adj_ms_offset);
}

int main(int argc, char **argv)
{
    snprintf(DIR, sizeof DIR, "%s", argc > 1 ? argv[1] : "/tmp/fkhost");
    fake_init();
    char t[256];

    /* 1. repeater slot timing: every slot combination */
    for (int seed = 1; seed <= 3; seed++) { srand((unsigned)seed); case_align(2, 2, 0); case_align(2, 1, 0); case_align(1, 1, 0); case_align(1, 2, 0); }
    case_align(2, 2, 48);                                           /* dmradj moves the burst by what it says      */

    /* 2. the slot heard + plan CC mismatch + LOG.CSV columns */
    app_reset(); GENn = 0; gen_silence(24000 * 2); gen_repeater(1, 3112345, 3101, 40, 1, 0, 0); gen_silence(24000 * 4);
    put_file("FRNKCH.CSV", "444.925,DMR2C3,TG3101,TEST RPT\n"); put_file("FRNK.CFG", "call=N0CALL\ndmrid=1234567\n"); put_file("LOG.CSV", 0);
    run_app("downlink CC 1, plan CC 3: warning; heard list", GEN, GENn, 9);
    CHECK(strstr(LOG, "plan: TEST RPT DMR2C3 TG3101") != 0, "the plan row was read for 444.925 MHz");
    CHECK(strstr(LOG, "plan TEST RPT: heard CC 1, plan CC 3") != 0, "plan / air mismatch reported");
    { char p[512]; snprintf(p, sizeof p, "%s/LOG.CSV", DIR); FILE *f = fopen(p, "rb"); char l[256] = ""; if (f) { if (!fgets(l, sizeof l, f)) l[0] = 0; fclose(f); }
      l[strcspn(l, "\r\n")] = 0; printf("    LOG.CSV: %s\n", l);
      CHECK(strstr(l, ",444.92500,DMR2C1,") != 0, "LOG.CSV row ends with the frequency and the route heard (slot from the CACH)"); }

    /* 3. placeholder identity: refused (no bench) */
    app_reset(); GENn = 0; gen_silence(24000);
    put_file("FRNKCH.CSV", "444.925,DMR2C1,TG3101,TEST RPT\n"); put_file("FRNK.CFG", "call=N0CALL\ndmrid=1234567\ntxtest=1\n");
    run_app("starter identity (N0CALL / 1234567), test TX", GEN, GENn, 21);
    CHECK(tx_begins == 0 && strstr(LOG, "TX refused: set your call sign") != 0, "transmission refused, call sign asked for");
    app_reset(); put_file("FRNK.CFG", "call=N0TEST\ndmrid=1234567\ntxtest=1\n");
    run_app("own call, starter DMR ID", GEN, GENn, 21);
    CHECK(tx_begins == 0 && strstr(LOG, "TX refused: set your DMR radio ID") != 0, "transmission refused, DMR ID asked for");
    app_reset(); put_file("FRNK.CFG", "call=N0TEST\ndmrid=3199999\ntxtest=1\n");
    run_app("own call and ID", GEN, GENn, 21);
    CHECK(tx_begins == 1, "transmits with a real identity (%d)", tx_begins);
    { int s; first_burst(&s); int ok = 0; for (int i = 0; i < nseen; i++) if (SEEN[i].has_lc && SEEN[i].dst == 3101 && SEEN[i].src == 3199999 && SEEN[i].cc == 1) ok = 1;
      CHECK(ok, "the plan's talkgroup 3101, CC 1 and the own ID are on the air"); }

    /* 4. PTT with nothing heard and no plan: no route, said once per press */
    app_reset(); GENn = 0; gen_silence(24000);
    put_file("FRNKCH.CSV", 0); put_file("FRNK.CFG", "call=N0TEST\ndmrid=3199999\nvoicetx=1\n"); ptt = 1;
    run_app("PTT, nothing heard, no plan", GEN, GENn, 3);
    { int k = 0; for (const char *p = LOG; (p = strstr(p, "no route")) != 0; p++) k++;
      CHECK(tx_begins == 0 && k == 1, "refused with \"no route\" once for the whole press (%d)", k); }

    /* 5. YSF DG-ID and M17 CAN from the plan; DMR private call */
    struct { uint32_t hz; const char *row, *what; int mode, want; } pc[3] = {
        { 145410000u, "145.410,YSF85,ALL,N0YSF CHM\n", "YSF DG-ID", DV_MODE_YSF, 85 },
        { 441000000u, "441.000,M17C5,ALL,M17 TEST\n", "M17 CAN", DV_MODE_M17, 5 },
        { 442275000u, "442.275,DMR1C1,P3112345,PRIVATE\n", "DMR private call (FLCO 3) to", DV_MODE_DMR, 3112345 } };
    for (int k = 0; k < 3; k++) {
        app_reset(); FREQ = pc[k].hz; GENn = 0; gen_silence(24000);
        put_file("FRNKCH.CSV", pc[k].row); put_file("FRNK.CFG", "call=N0TEST\ndmrid=3199999\ntxtest=1\n");
        snprintf(t, sizeof t, "plan %s", pc[k].row); t[strlen(t) - 1] = 0;
        run_app(t, GEN, GENn, 21);
        decode(TXS, TXn); int got = -1, all = 1, n = 0;
        for (int i = 0; i < nseen; i++) if (SEEN[i].mode == pc[k].mode) {
            int v = pc[k].mode == DV_MODE_YSF ? SEEN[i].dgid : pc[k].mode == DV_MODE_M17 ? SEEN[i].can : (SEEN[i].has_lc && SEEN[i].flco == 3 ? (int)SEEN[i].dst : -2);
            if (v == -1 || v == -2) continue;
            n++; if (got < 0) got = v; if (v != pc[k].want) all = 0;
        }
        CHECK(tx_begins == 1 && n > 0 && all && got == pc[k].want, "%s %d on every frame that carries it (%d frames, first %d)", pc[k].what, pc[k].want, n, got);
    }
    FREQ = 444925000u;

    /* 6. encryption: detected per mode, voice muted, ENC in the heard list */
    static const int em[4] = { DV_MODE_DMR, DV_MODE_P25, DV_MODE_NXDN, DV_MODE_M17 };
    for (int k = 0; k < 4; k++) {
        app_reset(); GENn = 0; gen_silence(12000); gen_encrypted(em[k]); gen_silence(24000 * 3);
        decode(GEN, GENn); int e = 0; for (int i = 0; i < nseen; i++) if (SEEN[i].enc == 1) e++;
        CHECK(e > 0, "%s: the receiver marks the call encrypted (%d frames)", MN[em[k]], e);
        put_file("FRNKCH.CSV", 0); put_file("FRNK.CFG", "call=N0TEST\n"); put_file("LOG.CSV", 0);
        snprintf(t, sizeof t, "encrypted %s call", MN[em[k]]);
        run_app(t, GEN, GENn, 6);
        char p[512]; snprintf(p, sizeof p, "%s/LOG.CSV", DIR); FILE *f = fopen(p, "rb"); char l[256] = ""; if (f) { if (!fgets(l, sizeof l, f)) l[0] = 0; fclose(f); }
        l[strcspn(l, "\r\n")] = 0;
        CHECK(strstr(LOG, "encrypted call: voice muted") && !strstr(LOG, "no vocoder module (VOX") && strstr(l, ",ENC"),
              "%s: voice muted before the vocoder, heard list: %s", MN[em[k]], l);
    }
    /* and a clear call is not marked */
    app_reset(); GENn = 0; gen_silence(24000 * 2); gen_repeater(1, 3112345, 3101, 40, 1, 0, 0); gen_silence(24000 * 4);
    decode(GEN, GENn); { int e = 0; for (int i = 0; i < nseen; i++) if (SEEN[i].enc == 1) e++; CHECK(e == 0, "a clear DMR call is never marked encrypted"); }


    /* 7. what a key-up puts on the air, per mode (TH-D74 header audit, ported 2026-12-13) */
    float lvl[7] = { 0 };
    {   /* DMR: 3 voice LC headers, 12 voice bursts, 2 terminators; MS sync, slot type CC / data type */
        run_txmode(4, ""); slice(DV_MODE_DMR, 240);
        int s0 = find_sync(DMR_SYNC_MS_DATA, 48, 0, 2000) - 54, dt[20], cc[20], vs = 0, ok = s0 >= 0;
        for (int k = 0; ok && k < 17; k++) {
            int b = s0 + 288 * k; uint64_t w = symword(b + 54, 48);
            uint8_t bu[264]; for (int i = 0; i < 264; i++) bu[i] = BIT[2 * b + i];
            if (w == DMR_SYNC_MS_DATA) dmr_slot_type_get(bu, &cc[k], &dt[k]); else { dt[k] = -1; cc[k] = -1; if (w == DMR_SYNC_MS_VOICE) vs++; }
        }
        int seq = ok && dt[0] == 1 && dt[1] == 1 && dt[2] == 1 && dt[15] == 2 && dt[16] == 2 && cc[0] == 1 && cc[16] == 1;
        for (int k = 3; k < 15; k++) if (dt[k] != -1) seq = 0;
        CHECK(seq && vs == 2, "DMR: 3 x voice LC header (DT 1), 12 voice bursts (MS voice sync in A: %d), 2 x terminator (DT 2), CC 1", vs);
        /* DMR's MS voice and data syncs are each other's negation, so an inverted transmitter swaps them: the check
         * above (data sync + valid slot type on the headers, voice sync on burst A) is the polarity check. */
        float o, in; outer_inner(s0, s0 + 288 * 17, &o, &in); lvl[DV_MODE_DMR] = o;
        CHECK(in > 0 && o / in > 2.9f && o / in < 3.1f, "DMR: outer / inner symbol level %.3f (3.00)", in > 0 ? o / in : 0);
    }
    {   /* P25: HDU HDU LDU1 LDU2 LDU1 LDU2 TDU TDU (frame sync, NID NAC 293 / DUID) */
        run_txmode(3, ""); slice(DV_MODE_P25, 240);
        static const int want[8] = { 0, 0, 5, 10, 5, 10, 3, 3 }; int at = find_sync(P25_FS, 48, 0, 2000), ok = at >= 0, nac = 0; char got[64] = "", *q = got;
        for (int k = 0; ok && k < 8; k++) {
            if (symword(at, 48) != P25_FS) { ok = 0; break; }
            int duid = (int)(symword(at + 24, 16) & 15); nac = (int)(symword(at + 24, 16) >> 4);
            q += sprintf(q, "%d ", duid); if (duid != want[k] || nac != 0x293) ok = 0;
            at += duid == 0 ? 396 : duid == 3 ? 72 : 864;
        }
        CHECK(ok, "P25: HDU HDU LDU1 LDU2 LDU1 LDU2 TDU TDU, NAC 293 (DUIDs %s)", got);
        CHECK(find_sync_inv(P25_FS, 48, 0, nsym) < 0, "P25: no inverted sync anywhere");
        float o, in; outer_inner(0, at, &o, &in); lvl[DV_MODE_P25] = o;
        CHECK(in > 0 && o / in > 2.9f && o / in < 3.1f, "P25: outer / inner %.3f (3.00)", in > 0 ? o / in : 0);
    }
    {   /* NXDN: VCALL x 2 (FACCH1 both halves), 12 voice, TX_REL x 2 */
        run_txmode(1, ""); slice(DV_MODE_NXDN, 240);
        int s0 = find_sync(NXDN_FSW, 20, 0, 2000), ok = s0 >= 0; char got[96] = "", *q = got;
        for (int k = 0; ok && k < 16; k++) {
            int b = s0 + 192 * k; if (symword(b, 20) != NXDN_FSW) { ok = 0; break; }
            uint8_t fr[384]; for (int i = 0; i < 384; i++) fr[i] = BIT[2 * b + i];
            nxdn_scramble(fr); struct nxdn_lich l; int lp = nxdn_lich_get(fr, &l);
            int want_msg = k < 2 || k >= 14;
            /* TS 1-A table 5.2-2, inbound conventional voice call: RDCH; start / end frames non-superframe SACCH +
             * two FACCH1s, voice frames superframe SACCH, VCH only */
            if (lp != 0 || l.rfct != NXDN_RFCT_RDCH || l.dir != NXDN_DIR_INBOUND || l.fct != (want_msg ? NXDN_USC_SACCH_NS : NXDN_USC_SACCH_SS)) { ok = 0; q += sprintf(q, "[LICH %d/%d/%d] ", l.rfct, l.fct, l.option); }
            {   float ss[60]; uint8_t si[30]; float sm; for (int i = 0; i < 60; i++) ss[i] = fr[36 + i] ? 1.f : -1.f;
                int sok = nxdn_cc_dec(&nxdn_sacch_cc, ss, si, &sm) == 0;
                int sr = (int)dv_bits_get(si, 2), ran = (int)dv_bits_get(si + 2, 6), smt = (int)dv_bits_get(si + 8, 8);
                if (!sok || ran != 1 || (want_msg && (sr != NXDN_SR_SINGLE || smt != NXDN_MT_IDLE)) || (!want_msg && sr != 3 - ((k - 2) & 3)))
                    { ok = 0; q += sprintf(q, "[SACCH sr %d ran %d mt %d] ", sr, ran, smt); }
            }
            if (l.option == 0) {
                float sf[144]; uint8_t info[100], by[10]; float met; struct nxdn_l3 m; memset(&m, 0, sizeof m);
                for (int i = 0; i < 144; i++) sf[i] = fr[96 + i] ? 1.f : -1.f;
                int dec = nxdn_cc_dec(&nxdn_facch1_cc, sf, info, &met) == 0; dv_bits_to_bytes(by, info, 80); nxdn_l3_get(by, &m);
                q += sprintf(q, "%s ", !dec ? "?" : m.mt == NXDN_MT_VCALL ? "VCALL" : m.mt == NXDN_MT_TX_REL ? "REL" : "msg");
                if (!want_msg || !dec || m.mt != (k < 2 ? NXDN_MT_VCALL : NXDN_MT_TX_REL) || m.src != 4242 || m.dst != 3101) ok = 0;
            } else { q += sprintf(q, "v"); if (want_msg || l.option != 3) ok = 0; }
        }
        CHECK(ok, "NXDN: VCALL VCALL, 12 voice, TX_REL TX_REL, 4242 > 3101; LICH RDCH inbound, SACCH-NS (single SACCH: IDLE) on the ends, superframe on voice, RAN 1 (%s)", got);
        CHECK(find_sync_inv(NXDN_FSW, 20, 0, nsym) < 0, "NXDN: no inverted sync anywhere");
        float o, in; outer_inner(s0, s0 + 192 * 16, &o, &in); lvl[DV_MODE_NXDN] = o;
        CHECK(in > 0 && o / in > 2.9f && o / in < 3.1f, "NXDN: outer / inner %.3f (3.00)", in > 0 ? o / in : 0);
    }
    {   /* NXDN identity: 16 bits; a bigger ID is refused, never cut to somebody else's */
        app_reset(); GENn = 0; gen_silence(24000); put_file("FRNKCH.CSV", 0);
        put_file("FRNK.CFG", "call=N0TEST\ndmrid=3199999\nnxdnid=3150793\ntg=3101\ntxtest=1\ntxmode=1\n");
        run_app("NXDN unit ID 3150793 (does not fit 16 bits)", GEN, GENn, 21);
        CHECK(tx_begins == 0 && strstr(LOG, "TX refused: NXDN unit ID") != 0, "NXDN: a unit ID over 65519 is refused, not truncated");
        app_reset(); put_file("FRNK.CFG", "call=N0TEST\ndmrid=3199999\nnxdnid=70000\ntg=3101\ntxtest=1\ntxmode=1\n");
        run_app("NXDN unit ID 70000 (five digits, over 16 bits)", GEN, GENn, 21);
        CHECK(tx_begins == 0 && strstr(LOG, "TX refused: NXDN unit ID") != 0, "NXDN: unit ID 70000 refused (would have gone out as 4464)");
    }
    {   /* YSF: every FICH byte against the measured transmitters (header 20 07 02 00, voice 60 FN<<3|7 02 00,
         * terminator A0 07 02 00; BN 0, BT 0) */
        run_txmode(2, "dgid=85\n"); slice(DV_MODE_YSF, 240);
        int s0 = find_sync(YSF_SYNC, 40, 0, 2000), ok = s0 >= 0, bad = 0;
        for (int k = 0; ok && k < 16; k++) {
            int b = s0 + 480 * k; if (symword(b, 40) != YSF_SYNC) { ok = 0; break; }
            float sf[200]; for (int i = 0; i < 200; i++) sf[i] = soft_of(2 * b + 40 + i);
            uint8_t f4[4]; if (ysf_fich_decode(sf, f4, 0) != 0) { ok = 0; break; }
            int fn = (k - 2) & 7;
            uint8_t w0 = k < 2 ? 0x20 : k >= 14 ? 0xA0 : 0x60, w1 = k < 2 || k >= 14 ? 0x07 : (uint8_t)(fn << 3 | 7);
            if (f4[0] != w0 || f4[1] != w1 || f4[2] != 0x02 || f4[3] != 85) { bad++; printf("    frame %d FICH %02X %02X %02X %02X, want %02X %02X 02 55\n", k, f4[0], f4[1], f4[2], f4[3], w0, w1); }
        }
        CHECK(ok && !bad, "YSF: header x 2, 12 voice (FN 0-7, FT 7), terminator x 2: every FICH byte as the FT2D / MMDVMHost (BN 0, BT 0), DG-ID 85");
        CHECK(find_sync_inv(YSF_SYNC, 40, 0, nsym) < 0, "YSF: no inverted sync anywhere");
        float o, in; outer_inner(s0, s0 + 480 * 16, &o, &in); lvl[DV_MODE_YSF] = o;
        CHECK(in > 0 && o / in > 2.9f && o / in < 3.1f, "YSF: outer / inner %.3f (3.00)", in > 0 ? o / in : 0);
        run_txmode(2, "txinv=1\n"); slice(DV_MODE_YSF, 240);
        CHECK(find_sync(YSF_SYNC, 40, 0, nsym) < 0 && find_sync_inv(YSF_SYNC, 40, 0, nsym) >= 0, "txinv=1: the same transmission with every symbol negated");
        run_txmode(2, "txlevel=50\n"); slice(DV_MODE_YSF, 240);
        { float o2, in2; int b = find_sync(YSF_SYNC, 40, 0, 2000); outer_inner(b, b + 480 * 16, &o2, &in2);
          CHECK(o2 > 0.49f * o && o2 < 0.51f * o, "txlevel=50: deviation halved (%.3f of 100 %%)", o2 / o); }
    }
    {   /* M17: preamble, LSF, LSF, 12 stream frames + the end-of-stream frame, EOT */
        run_txmode(5, ""); slice(DV_MODE_M17, 240);
        int s0 = find_sync(0x7777u, 16, 0, 2000), ok = s0 >= 0; char got[96] = "", *q = got;
        static const uint16_t want[17] = { 0x7777, 0x55F7, 0x55F7, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0xFF5D, 0x555D };
        for (int k = 0; ok && k < 17; k++) {
            uint16_t w = (uint16_t)symword(s0 + 192 * k, 16);
            q += sprintf(q, "%s ", w == 0x7777 ? "PRE" : w == 0x55F7 ? "LSF" : w == 0xFF5D ? "S" : w == 0x555D ? "EOT" : "?");
            if (w != want[k]) ok = 0;
        }
        CHECK(ok, "M17: preamble, 2 LSF, 13 stream frames, EOT (%s)", got);
        decode(TXS, TXn); int ns = 0, nl = 0, lastat = -1;
        for (int i = 0; i < nseen; i++) if (SEEN[i].m17s) { ns++; if (SEEN[i].last) { nl++; lastat = ns; } }
        CHECK(ns == 13 && nl == 1 && lastat == 13, "M17: end-of-stream bit on the 13th (last) stream frame only (%d stream, %d with EOS)", ns, nl);
        float o, in; outer_inner(s0 + 192, s0 + 192 * 16, &o, &in); lvl[DV_MODE_M17] = o;
        CHECK(in > 0 && o / in > 2.9f && o / in < 3.1f, "M17: outer / inner %.3f (3.00)", in > 0 ? o / in : 0);
    }
    {   /* deviation: every mode's outer level / its nominal kHz is one constant (one radio scale) */
        float k0 = lvl[DV_MODE_YSF] / dv_dev_khz[DV_MODE_YSF]; int ok = k0 > 0; char got[160] = "", *q = got;
        for (int m = DV_MODE_DMR; m <= DV_MODE_M17; m++) { float r = lvl[m] / dv_dev_khz[m] / k0; q += sprintf(q, "%s %.3f  ", MN[m], r); if (r < 0.98f || r > 1.02f) ok = 0; }
        CHECK(ok, "outer deviation in the ratio DMR 1.944 : P25 1.8 : NXDN 1.05 : YSF 3.0 : M17 2.4 kHz (per-kHz level vs YSF: %s)", got);
    }

    /* 8. the details line (frank_ui info[20]: 19 characters on the screen): state first, then the mode's own field
     * (CC / NAC / RAN / DG-ID), then the rest while whole words fit; the contact name is not on it (it is drawn
     * beside the call sign). Manual screenshots 2026-12-22 showed "codec not on cardDM" and "VOX DMR Tester NAC". */
    printf("== the details line\n");
    {   struct { int mode, cc, nac, ran, dgid, dt, enc, mism, vs, nf; const char *name, *want; } dc[] = {
            { DV_MODE_DMR, 1, 0, 0, 0, 0, 0, 0, 2, 136, "DMR Tester", "no voice CC 1 #136" },
            { DV_MODE_P25, 0, 0x293, 0, 0, 0, 0, 0, 1, 59, "DMR Tester", "VOX NAC 293 #59" },
            { DV_MODE_P25, 0, 0x293, 0, 0, 0, 0, 0, 2, 1234, "DMR Tester", "no voice NAC 293" },
            { DV_MODE_YSF, 0, 0, 0, 0, 2, 0, 0, 1, 36, "", "VOX DG-ID 0 V/D2" },
            { DV_MODE_YSF, 0, 0, 0, 85, 2, 0, 0, 2, 7, "", "no voice DG-ID 85" },
            { DV_MODE_NXDN, 0, 0, 1, 0, 0, 0, 0, 2, 12, "", "no voice RAN 1 #12" },
            { DV_MODE_P25, 0, 0x293, 0, 0, 0, 1, 0, 0, 5, "DMR Tester", "ENCRYPTED NAC 293" },
            { DV_MODE_DMR, 3, 0, 0, 0, 0, 0, 1, 0, 9, "", "CHECK PLAN CC 3 #9" },
            { DV_MODE_DMR, 1, 0, 0, 0, 0, 0, 0, 0, 4, "", "CC 1 #4" } };
        for (unsigned k = 0; k < sizeof dc / sizeof dc[0]; k++) {
            app_reset(); fake_init(); strcpy(c_voice, "1");
            struct dv_frame f; memset(&f, 0, sizeof f);
            f.mode = dc[k].mode; f.cc = dc[k].cc; f.nac = dc[k].nac; f.ran = dc[k].ran; f.dgid = dc[k].dgid; f.ysf_dt = dc[k].dt;
            f.has = DV_F_CC | DV_F_SACCH | DV_F_FICH;
            for (int i = 0; i < 5; i++) RX.m[i].sps = 5;
            RX.m[f.mode - 1].call_active = 1; last_mode = f.mode; nframes = dc[k].nf;
            H[f.mode].enc = (uint8_t)dc[k].enc; H[f.mode].mism = (uint8_t)dc[k].mism; voice_state = dc[k].vs;
            strcpy(L_src, "N0CALL"); strcpy(L_name, dc[k].name);
            info_line(&f); ui_fill();
            char got[21]; memcpy(got, UI.info, 20); got[20] = 0;
            CHECK(!strcmp(got, dc[k].want) && strlen(got) <= 19, "%s: \"%s\" (want \"%s\")", MN[dc[k].mode], got, dc[k].want);
        }
    }
    printf("\n%d checks, %d failed: %s\n", checks, fails, fails ? "FAIL" : "PASS");
    return fails != 0;
}
