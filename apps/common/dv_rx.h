/* dv_rx.h - FRANKEN multi-mode digital-voice receiver: DMR, P25 phase 1, NXDN, YSF and M17 receivers running at the
 * same time on one audio stream (dv_fsk.h front end), each with its own sync hunt, frame flywheel, validation, counters
 * and call state; D-STAR (GMSK) detection; "who -> whom" ID events, a heard list with per-call frame error rates, and
 * the voice payload of every voice frame handed to a vocoder sink (dv_vocoder.h). No vocoder in here.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: frame layers dv_dmr.h (ETSI TS 102 361-1/-2), dv_p25.h (TIA-102.BAAA-A), dv_nxdn.h (NXDN TS 1-A),
 * dv_ysf.h, dv_m17.h (M17 spec); D-STAR: JARL "D-STAR" specification (radio frame: 96 voice + 24 data bits, data
 * sync 1010101010 1101000110 1000 every 21st frame, GMSK 4800 bit/s). Frame-sync flywheel and decision-directed level
 * tracking: textbook practice (Proakis ch. 6). Header-only, no libc, no malloc.
 */
#ifndef DV_RX_H
#define DV_RX_H
#include "dv_fsk.h"
#include "dv_tx.h"
#include "dv_vocoder.h"

/* ---------------------------------------------------------------- events */
enum { DV_FT_NONE = 0,
       DV_FT_DMR_DATA, DV_FT_DMR_VOICE,
       DV_FT_P25_HDU, DV_FT_P25_LDU1, DV_FT_P25_LDU2, DV_FT_P25_TDU, DV_FT_P25_TDULC,
       DV_FT_NXDN,
       DV_FT_YSF,
       DV_FT_M17_LSF, DV_FT_M17_STREAM };
#define DV_F_SYNC   0x0001u      /* fields present (bits of dv_frame.has)                                        */
#define DV_F_DT     0x0002u
#define DV_F_SEQ    0x0004u
#define DV_F_CC     0x0008u
#define DV_F_LC     0x0010u      /* flco / src / dst (DMR), lcf / src / dst (P25)                                 */
#define DV_F_NAC    0x0020u
#define DV_F_SACCH  0x0040u      /* sr / ran                                                                       */
#define DV_F_VCALL  0x0080u
#define DV_F_FICH   0x0100u
#define DV_F_CALLS  0x0200u      /* src_call / dst_call strings (YSF, M17)                                         */
#define DV_F_M17LSF 0x0400u      /* type / can                                                                     */
#define DV_F_M17STR 0x0800u      /* fn / last / lich_cnt                                                           */
#define DV_F_SLOT   0x1000u      /* DMR: slot (1 / 2 from a repeater's CACH, 0 = mobile / direct, no slot known)   */
#define DV_F_ENC    0x2000u      /* enc: 1 = the call is encrypted, 0 = in the clear (only where the frame says)   */
struct dv_frame {
    int mode, ftype; long pos;   /* pos: input sample index (file rate) of the frame's first symbol             */
    const uint8_t *air; int nbits;
    uint32_t has;
    int sync;                    /* DMR: 1 voice, 2 data                                                           */
    int dt, seq, cc, flco, lcf, nac, duid, ran, sr, group;
    uint32_t src, dst;
    int fi, fn, ft, ysf_dt, dgid, cm;
    int m17type, can, last, lich_cnt;
    char src_call[12], dst_call[12];
    int bad;                     /* 1: frame expected by the flywheel but not valid (not reported as a decode)     */
    int slot, enc;
};
struct dv_idline { int mode; long pos; uint32_t src, dst; int group; char src_call[12], dst_call[12]; int numeric; int extra; };
struct dv_callrec { int mode; uint32_t src, dst; char src_call[12], dst_call[12]; int numeric, group, frames, bad; long t0, t1; };
struct dv_counters { uint32_t accepted, rejected, lost; };

struct dv_sink {                 /* callbacks (any may be 0); ctx passed back                                    */
    void *ctx;
    void (*frame)(void *ctx, const struct dv_frame *f);
    void (*idline)(void *ctx, const struct dv_idline *l);
    void (*call_end)(void *ctx, const struct dv_callrec *c);
    void (*dstar)(void *ctx, long pos);
};

/* ---------------------------------------------------------------- per-mode receiver */
#define DV_MAXSYM 864
struct dv_mrx {
    int mode, sps, nsync; struct dv_sync sy[3]; int sync_pos;   /* sync patterns (variants), symbol index in frame */
    int capturing, ncap, nwant, variant;
    double t0;                   /* absolute 24 kHz time of frame symbol 0                                        */
    float a, b;                  /* gain / dc                                                                      */
    int locked, misses, maxmiss; double t_expect;  /* flywheel: expected t0 of the next frame                     */
    int frame_syms;              /* symbols to the next frame (period)                                             */
    float qh[3]; double th[3]; int vh[3]; long hunt_t, hunt_peak; int flywheel; double t_pred; float drift;   /* last three correlation values (peak detection)                  */
    float thr_hunt, thr_lock; int maxerr_hunt, maxerr_lock;
    float best_q; double best_t; struct dv_corr best_c; int best_var, best_e;  /* flywheel window search       */
    int pol;                     /* +1 normal (+3 = negative sample), -1 inverted, 0 unknown                       */
    int pol_fixed;               /* polarity as CONFIGURATION (dv_rx_set_pol): 0 infer (DMR from a data burst, M17
                                  * from the LSF), +1 / -1 pinned. A discriminator's polarity is hardware; DMR's and
                                  * M17's sync words are each other's negation, so a call joined after its header (no
                                  * data burst, no LSF) cannot be told from its inverse (TH-D74 FrankenVerter R1,
                                  * 7ac5351, 2026-12-14: pinned, a mid-call join decodes; inferred, nothing).       */
    float *cap;                  /* this mode's capture buffer (sized to its longest frame, in struct dv_rx)      */
    struct dv_counters cnt;
    /* call */
    int call_active, bad_pend; struct dv_callrec call; long last_good; int id_known;
    /* mode extras */
    int dmr_seq, dmr_cc, dmr_vsf, dmr_blocks, dmr_try;
    int dmr_cc_ok;               /* dmr_cc is this call's: from a data burst, or from the first clean EMB after a lock */
                                 /* taken on voice burst A (a call joined mid-way carries no data burst at all)       */
    int dmr_bs, dmr_tc, dmr_tcn, dmr_slot;      /* base-station sync seen; CACH TC votes; the slot they gave     */
    int dmr_hold; struct dv_frame dmr_holdf; uint8_t dmr_holdbits[264];   /* LC header whose RS failed      */ uint8_t dmr_frag[4][32]; int dmr_nfrag;
    int p25_nac;
    uint8_t nxdn_vc[9]; int nxdn_mask; uint8_t nxdn_prev[9]; int nxdn_prev_ok;
    int pend, pend_ran; float nxdn_met; struct nxdn_lich nxdn_lich; struct dv_frame pendf; uint8_t pendbits[384];   /* NXDN: first frame after a hunt, held back  */
    uint8_t m17_lsf[30], m17_le[6]; int m17_mask, m17_cnt, m17_fn, m17_fnv;
};

struct dv_rx {
    struct dv_front fe;
    struct dv_mrx m[5];          /* DMR, P25, NXDN, YSF, M17                                                       */
    float cap_dmr[132], cap_p25[864], cap_nxdn[192], cap_ysf[480], cap_m17[192];   /* 7.4 KB, not 5 x 864        */
    int enabled;                 /* bit (mode - 1)                                                                 */
    struct dv_sink sink;
    struct dv_voice_sink *voice;
    /* D-STAR detector */
    uint32_t ds_reg[5]; long ds_last; int ds_hits; long ds_detect_pos; int dstar;
    float ds_dc;
    uint8_t bits[1728];          /* scratch: hard bits of the current frame                                        */
    float soft[1728];
    int call_timeout_ms;
};

static inline long dv__inpos(const struct dv_rx *r, double t24)          /* 24 kHz ring time -> input sample index */
{
    double t = t24 - dv_front_delay(&r->fe);
    if (r->fe.rate == 8000) t /= 3.0;
    return (long)(t + 0.5);
}
static inline int dv__ms(const struct dv_rx *r, long n24) { (void)r; return (int)(n24 / 24); }

/* ---------------------------------------------------------------- calls, IDs */
static inline int dv__streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static inline void dv__strcpy(char *d, const char *s, int n) { int i = 0; for (; i < n - 1 && s[i]; i++) d[i] = s[i]; d[i] = 0; }
static inline void dv__dmr_hold_flush(struct dv_rx *r, struct dv_mrx *m, const struct dmr_lc *l);
static inline void dv__call_end(struct dv_rx *r, struct dv_mrx *m)
{
    if (m->mode == DV_MODE_DMR) dv__dmr_hold_flush(r, m, 0);
    if (!m->call_active) return;
    m->call_active = 0;
    if (m->call.frames >= 5 && r->sink.call_end) r->sink.call_end(r->sink.ctx, &m->call);
}
static inline void dv__call_frame(struct dv_rx *r, struct dv_mrx *m, long n24, int good)
{
    if (!m->call_active) {
        if (!good) return;
        m->call_active = 1; m->id_known = 0; m->bad_pend = 0;
        dv_zero(&m->call, sizeof m->call); m->call.mode = m->mode; m->call.t0 = n24;
    }
    /* a lost frame counts once a later good frame shows the call went on (frames after the end are not errors) */
    if (good) { m->call.frames++; m->last_good = n24; m->call.bad += m->bad_pend; m->bad_pend = 0; } else m->bad_pend++;
    m->call.t1 = n24;
}
/* numeric IDs (DMR, P25, NXDN) or call signs (YSF, M17) learned for the current call */
static inline void dv__call_id(struct dv_rx *r, struct dv_mrx *m, long n24, uint32_t src, uint32_t dst, int group,
                               const char *scall, const char *dcall, int extra)
{
    if (!m->call_active) dv__call_frame(r, m, n24, 1), m->call.frames--;
    struct dv_callrec *c = &m->call; int numeric = scall == 0;
    if (m->id_known) {
        int same = numeric ? (c->src == src && c->dst == dst) : (dv__streq(c->src_call, scall) && dv__streq(c->dst_call, dcall));
        if (!same) {                                        /* a different call without a gap: close the old one   */
            dv__call_end(r, m); dv__call_frame(r, m, n24, 1); m->call.frames--; m->id_known = 0;
        }
    }
    c->numeric = numeric; c->src = src; c->dst = dst; c->group = group;
    if (!numeric) { dv__strcpy(c->src_call, scall, 12); dv__strcpy(c->dst_call, dcall, 12); }
    m->id_known = 1;
    if (r->sink.idline) {
        struct dv_idline l; dv_zero(&l, sizeof l);
        l.mode = m->mode; l.pos = dv__inpos(r, (double)n24); l.src = src; l.dst = dst; l.group = group; l.numeric = numeric; l.extra = extra;
        if (!numeric) { dv__strcpy(l.src_call, scall, 12); dv__strcpy(l.dst_call, dcall, 12); }
        r->sink.idline(r->sink.ctx, &l);
    }
}

/* ---------------------------------------------------------------- symbol helpers */
static inline void dv__levels_refine(struct dv_mrx *m, int n)
{
    /* decision-directed LS refit of gain / dc over all symbols: x = a d + b */
    float sd = 0, sdd = 0, sx = 0, sxd = 0;
    for (int i = 0; i < n; i++) {
        float x = m->cap[i], v = (x - m->b) / m->a;
        float d = v >= 2 ? 3.f : v >= 0 ? 1.f : v >= -2 ? -1.f : -3.f;
        sd += d; sdd += d * d; sx += x; sxd += x * d;
    }
    float N = (float)n, den = N * sdd - sd * sd;
    if (den < 1e-3f) return;
    float a = (N * sxd - sx * sd) / den, b = (sx - a * sd) / N;
    if ((a > 0) == (m->a > 0) && (a > 0 ? a : -a) > 0.3f * (m->a > 0 ? m->a : -m->a)) { m->a = a; m->b = b; }
}
static inline void dv__bits(struct dv_rx *r, struct dv_mrx *m, int nsym)
{
    for (int i = 0; i < nsym; i++) {
        float v = (m->cap[i] - m->b) / m->a, s0, s1;
        dv_sym_soft(v, &s0, &s1);
        r->soft[2 * i] = s0; r->soft[2 * i + 1] = s1;
        r->bits[2 * i] = s0 > 0; r->bits[2 * i + 1] = s1 > 0;
    }
}
static inline int dv__inner_pct(const struct dv_mrx *m, int from, int n)   /* % of symbols at +-1           */
{
    int k = 0;
    for (int i = from; i < from + n; i++) { float v = (m->cap[i] - m->b) / m->a; if (v > -2.f && v < 2.f) k++; }
    return 100 * k / n;
}
static inline void dv__emit(struct dv_rx *r, struct dv_mrx *m, struct dv_frame *f, int nbits)
{
    f->mode = m->mode; f->pos = dv__inpos(r, m->t0); f->air = r->bits; f->nbits = nbits;
    if (!f->bad) m->cnt.accepted++; else m->cnt.rejected++;
    if (r->sink.frame) r->sink.frame(r->sink.ctx, f);
}

/* ---------------------------------------------------------------- mode definitions */
static inline void dv__mrx_setup(struct dv_mrx *m, int mode)
{
    m->mode = mode; m->pol = m->pol_fixed; m->maxmiss = 3;
    switch (mode) {
    case DV_MODE_DMR:
        m->sps = 5; m->nsync = 2; m->sync_pos = 54;
        dv_sync_init(&m->sy[0], DMR_SYNC_MS_VOICE, 48, 5); dv_sync_init(&m->sy[1], DMR_SYNC_BS_VOICE, 48, 5);
        m->thr_hunt = 0.80f; m->thr_lock = 0.60f; m->maxerr_hunt = 3; m->maxerr_lock = 6; m->maxmiss = 6; break;
    case DV_MODE_P25:
        m->sps = 5; m->nsync = 1; m->sync_pos = 0;
        dv_sync_init(&m->sy[0], P25_FS, 48, 5);
        m->thr_hunt = 0.75f; m->thr_lock = 0.50f; m->maxerr_hunt = 4; m->maxerr_lock = 8; m->maxmiss = 2; break;
    case DV_MODE_NXDN:
        m->sps = 10; m->nsync = 1; m->sync_pos = 0;
        dv_sync_init(&m->sy[0], NXDN_FSW, 20, 10);
        m->thr_hunt = 0.80f; m->thr_lock = 0.50f; m->maxerr_hunt = 1; m->maxerr_lock = 3; m->maxmiss = 3; break;
    case DV_MODE_YSF:
        m->sps = 5; m->nsync = 1; m->sync_pos = 0;
        dv_sync_init(&m->sy[0], YSF_SYNC, 40, 5);
        m->thr_hunt = 0.75f; m->thr_lock = 0.50f; m->maxerr_hunt = 3; m->maxerr_lock = 7; m->maxmiss = 3; break;
    case DV_MODE_M17:
        m->sps = 5; m->nsync = 2; m->sync_pos = 0;
        dv_sync_init(&m->sy[0], M17_SYNC_LSF, 16, 5); dv_sync_init(&m->sy[1], M17_SYNC_STREAM, 16, 5);
        m->thr_hunt = 0.85f; m->thr_lock = 0.60f; m->maxerr_hunt = 0; m->maxerr_lock = 2; m->maxmiss = 3; break;
    }
}
static inline int dv__nsym(int mode)
{ return mode == DV_MODE_DMR ? 132 : mode == DV_MODE_P25 ? 864 : mode == DV_MODE_NXDN ? 192 : mode == DV_MODE_YSF ? 480 : 192; }
static inline int dv__period(int mode)
{ return mode == DV_MODE_DMR ? 288 : mode == DV_MODE_NXDN ? 192 : mode == DV_MODE_YSF ? 480 : 192; }

/* ---------------------------------------------------------------- per-mode frame decoders
 * return 1 = valid frame (reported), 0 = not valid (counted bad while locked), -1 = not valid and not a frame
 * (hunting false sync), 2 = valid and the transmission ended (terminator) */
/* DMR: a voice LC header / terminator whose own RS check failed is held back until the call's LC is known from
 * another burst of the same call (embedded LC in B-E, the other LC bursts). TS 102 361-1 5.1.1 / 7.1: all of them
 * carry the same full LC. The held burst is re-encoded with that LC; if the received payload is within the burst's
 * error budget of it (BPTC 196 bits, at most 40 differences: random data is ~98 away) the LC fields are reported. */
static inline void dv__dmr_hold_flush(struct dv_rx *r, struct dv_mrx *m, const struct dmr_lc *l)
{
    if (!m->dmr_hold) return;
    m->dmr_hold = 0;
    struct dv_frame *f = &m->dmr_holdf;
    if (l && (l->flco == 0 || l->flco == 3)) {
        uint8_t re[264]; dmr_build_lc(re, l, f->cc, f->dt, DMR_SYNC_MS_DATA);
        int d = 0; for (int i = 0; i < 264; i++) if (i < 98 || i >= 166) d += re[i] != m->dmr_holdbits[i];
        if (d <= 40) { f->has |= DV_F_LC; f->flco = l->flco; f->src = l->src; f->dst = l->dst; f->group = l->flco == 0; }
    }
    f->air = m->dmr_holdbits; f->nbits = 264; m->cnt.accepted++;
    if (r->sink.frame) r->sink.frame(r->sink.ctx, f);
}
/* A repeater's downlink (base-station sync) puts a CACH (12 symbols) before every burst. Its TACT bits sit at
 * positions 0, 4, 8, 12, 14, 18, 22 of the 24 CACH bits (TS 102 361-1 9.3.2, CACH interleave): AT, TC, LCSS and
 * Hamming parity. TC is the TDMA channel of the burst that follows: 0 = slot 1, 1 = slot 2. The receiver follows
 * one slot (a burst every 60 ms), so TC is the same on each of its bursts: three equal readings in a row give the
 * slot. Returns the TC bit, -1 if the CACH is no longer in the ring. (Ported from the TH-D74 module's copy.) */
static inline const float *dv__ring(struct dv_rx *r, struct dv_mrx *m);
static inline int dv__dmr_tc(struct dv_rx *r, struct dv_mrx *m)
{
    const float *ring = dv__ring(r, m);
    double t = m->t0 - 10.0 * m->sps;                    /* CACH symbol 2 (bits 4, 5): TC is its first bit          */
    if (t < (double)(r->fe.n - DV_RING + 8)) return -1;
    float s0, s1; dv_sym_soft((dv_ring_at(ring, t) - m->b) / m->a, &s0, &s1);
    return s0 > 0;
}
static inline void dv__dmr_slot(struct dv_rx *r, struct dv_mrx *m, struct dv_frame *f)
{
    if (m->dmr_bs) {
        int tc = dv__dmr_tc(r, m);
        if (tc >= 0) {
            if (tc == m->dmr_tc) { if (m->dmr_tcn < 3) m->dmr_tcn++; } else { m->dmr_tc = tc; m->dmr_tcn = 1; }
            if (m->dmr_tcn >= 3) m->dmr_slot = tc + 1;
        }
    } else { m->dmr_slot = 0; m->dmr_tcn = 0; }
    f->has |= DV_F_SLOT; f->slot = m->dmr_slot;
}
static inline int dv__dmr_frame(struct dv_rx *r, struct dv_mrx *m, long n24)
{
    dv__bits(r, m, 132);
    const uint8_t *b = r->bits;
    uint64_t c = dv_bits_get64(b + 108, 48);
    int dv = dv_popc64(c ^ DMR_SYNC_MS_VOICE), dd = dv_popc64(c ^ DMR_SYNC_MS_DATA);
    int bv = dv_popc64(c ^ DMR_SYNC_BS_VOICE), bd = dv_popc64(c ^ DMR_SYNC_BS_DATA);
    int bsv = bv < dv, bsd = bd < dd;                              /* base-station (repeater) sync                  */
    if (bv < dv) dv = bv;
    if (bd < dd) dd = bd;
    struct dv_frame f; dv_zero(&f, sizeof f); f.ftype = DV_FT_DMR_DATA;
    if (dd <= 8 && dd < dv) {                                      /* data / control burst                         */
        int cc, dt, e = dmr_slot_type_get(b, &cc, &dt);
        if (e > 3 || dt > DMR_DT_USBD) return m->locked ? 0 : -1;
        uint8_t info[96], by[12]; int be = dmr_bptc_dec(b, info);
        dv_bits_to_bytes(by, info, 96);
        int ok = be >= 0;
        if (dt == DMR_DT_VOICE_LC || dt == DMR_DT_TERM_LC) {
            uint8_t lc[12]; dv_copy(lc, by, 12);
            uint32_t msk = dt == DMR_DT_VOICE_LC ? DMR_MASK_VOICE_LC : DMR_MASK_TERM_LC;
            int rs = dmr_lc_rs_dec(lc, msk);
            if (rs < 0) {                                          /* soft iterative BPTC                          */
                uint8_t inf2[96];
                if (dmr_bptc_dec_soft(r->soft, inf2) == 0) { dv_bits_to_bytes(lc, inf2, 96); rs = dmr_lc_rs_dec(lc, msk); }
            }
            if (rs < 0) {                                          /* Chase retry: flip the 5 least reliable bits  */
                int wk[5] = { -1, -1, -1, -1, -1 }; float wv[5] = { 9, 9, 9, 9, 9 };
                for (int i = 0; i < 264; i++) {
                    if (i >= 98 && i < 166) continue;
                    float a = r->soft[i] < 0 ? -r->soft[i] : r->soft[i];
                    for (int q = 0; q < 5; q++) if (a < wv[q]) { for (int z = 4; z > q; z--) { wv[z] = wv[z - 1]; wk[z] = wk[z - 1]; } wv[q] = a; wk[q] = i; break; }
                }
                uint8_t bb[264], inf2[96];
                for (int pat = 1; pat < 32 && rs < 0; pat++) {
                    dv_copy(bb, b, 264);
                    for (int q = 0; q < 5; q++) if (((pat >> q) & 1) && wk[q] >= 0) bb[wk[q]] ^= 1;
                    if (dmr_bptc_dec(bb, inf2) < 0) continue;
                    dv_bits_to_bytes(lc, inf2, 96); rs = dmr_lc_rs_dec(lc, msk);
                    if (rs > 0) rs = -1;                               /* only clean code words after a flip           */
                }
            }
            if (rs >= 0) {
                struct dmr_lc l; dmr_lc_unpack(&l, lc);
                if (l.flco == 0 || l.flco == 3) {
                    f.has |= DV_F_LC; f.flco = l.flco; f.src = l.src; f.dst = l.dst; f.group = l.flco == 0;
                    f.has |= DV_F_ENC; f.enc = (l.svc >> 6) & 1;   /* service options: privacy (TS 102 361-2 7.2.1) */
                    ok = 1;
                }
            } else if (!ok) return m->locked ? 0 : -1;
        } else if (dt == DMR_DT_CSBK || dt == DMR_DT_DATA_HDR || dt == DMR_DT_PI || dt == DMR_DT_MBC_HDR || dt == DMR_DT_USBD) {
            static const uint16_t mask[12] = { DMR_MASK_PI, 0, 0, DMR_MASK_CSBK, 0xAAAA, 0, DMR_MASK_DATA_HDR, 0, 0, 0, 0, 0x3333 };
            if (!ok || dmr_crc16(by, 10, mask[dt]) != (uint16_t)(by[10] << 8 | by[11])) ok = 0;
            if (ok && dt == DMR_DT_DATA_HDR) m->dmr_blocks = by[8] & 0x7F;
        } else {                                                   /* no CRC of its own (data blocks, idle):    */
            if (!m->locked || be < 0 || be > 3 || dd > 4) ok = 0;  /* only inside a locked transmission         */
            if (dt == DMR_DT_RATE12 || dt == DMR_DT_RATE34 || dt == DMR_DT_RATE1) { if (m->dmr_blocks <= 0) ok = 0; else m->dmr_blocks--; }
        }
        if (!ok) return m->locked ? 0 : -1;
        if (!m->locked) { m->dmr_cc = cc; m->dmr_cc_ok = 1; }
        if (m->pol == 0) m->pol = 1;                              /* a data burst validated: polarity known       */
        f.has |= DV_F_SYNC | DV_F_DT | DV_F_CC; f.sync = 2; f.dt = dt; f.cc = cc;
        m->dmr_cc = cc; m->dmr_seq = -1; m->dmr_vsf = 0;
        m->dmr_bs = bsd; dv__dmr_slot(r, m, &f);
        if (f.has & DV_F_LC) { struct dmr_lc l2 = { 0, f.flco, 0, 0, f.dst, f.src }; dv__dmr_hold_flush(r, m, &l2); }
        else dv__dmr_hold_flush(r, m, 0);
        if ((dt == DMR_DT_VOICE_LC || dt == DMR_DT_TERM_LC) && !(f.has & DV_F_LC)) {    /* hold: LC may come later   */
            m->dmr_hold = 1; m->dmr_holdf = f; m->dmr_holdf.mode = m->mode; m->dmr_holdf.pos = dv__inpos(r, m->t0);
            dv_copy(m->dmr_holdbits, r->bits, 264);
            dv__call_frame(r, m, n24, 1);
            return dt == DMR_DT_TERM_LC ? 2 : 1;
        }
        dv__emit(r, m, &f, 264);
        if (f.has & DV_F_LC) dv__call_id(r, m, n24, f.src, f.dst, f.group, 0, 0, f.flco);
        dv__call_frame(r, m, n24, 1);
        return dt == DMR_DT_TERM_LC ? 2 : 1;
    }
    f.ftype = DV_FT_DMR_VOICE;
    uint8_t ambe[216]; dv_copy(ambe, b, 108); dv_copy(ambe + 108, b + 156, 108);
    if (dv__inner_pct(m, 0, 54) < 20 || dv__inner_pct(m, 78, 54) < 20) return m->locked ? 0 : -1;  /* binary FSK */
    if (dv <= 8 && dv < dd) {                                      /* voice burst A                                 */
        if ((m->pol == 0 || m->dmr_try) && !m->locked) return -1;   /* polarity unknown: wait for a data burst    */
        if (!m->locked) m->dmr_cc_ok = 0;   /* joined mid-call: no data burst, so this call's colour code is unknown */
        f.has |= DV_F_SYNC; f.sync = 1; m->dmr_seq = 0; m->dmr_vsf = 1; m->dmr_nfrag = 0;
        m->dmr_bs = bsv; dv__dmr_slot(r, m, &f);
        dv__emit(r, m, &f, 264);
        if (r->voice) dv_voice_frame(r->voice, DV_MODE_DMR, ambe, 216);
        dv__call_frame(r, m, n24, 1);
        return 1;
    }
    if (!m->locked || !m->dmr_vsf || m->dmr_seq < 0) return m->locked ? 0 : -1;
    if (m->dmr_seq >= 5) { m->dmr_seq = 0; m->dmr_nfrag = 0; return 0; }      /* burst A position, sync not seen */
    int seq = ++m->dmr_seq;
    int cc, pi, lcss, e;
    e = dmr_emb_get(b, &cc, &pi, &lcss);
    /* A call joined mid-way had no data burst, so dmr_cc was the LAST call's (or none) and every burst B-F failed the
     * check below: received clean, thrown away, one burst in six kept. Learn it from the first EMB that needs no
     * correction; it rides the flywheel of a voice sync (TH-D74 FrankenVerter a766259, 2026-12-18). */
    if (!m->dmr_cc_ok) { if (e != 0) return 0; m->dmr_cc = cc; m->dmr_cc_ok = 1; }
    if (e == 3 && cc == m->dmr_cc) e = 2;                           /* 3 corrected, but the colour code agrees       */
#ifdef DV_DEBUG
    fprintf(stderr, "dmr emb t0=%.1f seq=%d e=%d cc=%d want %d a=%.1f b=%.1f\n", m->t0, seq, e, cc, m->dmr_cc, m->a, m->b);
#endif
    if (e > 2 || cc != m->dmr_cc) return 0;
    f.has |= DV_F_SEQ | DV_F_CC; f.seq = seq; f.cc = cc;
    f.has |= DV_F_ENC; f.enc = pi & 1;                              /* EMB privacy indicator (TS 102 361-1 9.1.2)    */
    dv__dmr_slot(r, m, &f);
    dv__emit(r, m, &f, 264);
    if (r->voice) dv_voice_frame(r->voice, DV_MODE_DMR, ambe, 216);
    dv__call_frame(r, m, n24, 1);
    if (lcss == 1) m->dmr_nfrag = 0;
    if (lcss != 0 && m->dmr_nfrag < 4 && (lcss == 1 || m->dmr_nfrag > 0)) dv_copy(m->dmr_frag[m->dmr_nfrag++], b + 116, 32);
    if (lcss == 2 && m->dmr_nfrag == 4) {
        uint8_t lc[9];
        if (dmr_emblc_dec(m->dmr_frag, lc) == 0) {
            struct dmr_lc l; dmr_lc_unpack(&l, lc);
            dv__dmr_hold_flush(r, m, &l);
            if ((l.flco == 0 || l.flco == 3) && !m->id_known) dv__call_id(r, m, n24, l.src, l.dst, l.flco == 0, 0, 0, l.flco);
        }
        m->dmr_nfrag = 0;
    }
    return 1;
}

/* P25 encryption: ALGID 0x80 = unencrypted (TIA-102.AAAD); the HDU and the LDU2 encryption sync carry ALGID and KID.
 * An all-zero field (ALGID 0, KID 0) is not taken as encrypted: digital silence after a call can decode as one. */
static inline int dv__p25_enc(int algid, uint32_t kid) { return algid != 0x80 && (algid != 0 || kid != 0); }
static inline int dv__p25_frame(struct dv_rx *r, struct dv_mrx *m, long n24, int duid)
{
    int nsym = m->nwant;
    dv__bits(r, m, nsym);
    int nb = 2 * nsym; uint8_t d[1680];
    p25_strip_status(r->bits, nb * 70 / 72, d);
    struct dv_frame f; dv_zero(&f, sizeof f);
    f.has = DV_F_NAC; f.nac = m->p25_nac; f.duid = duid;
    int end = 0;
    if (duid == P25_DUID_HDU) {
        f.ftype = DV_FT_P25_HDU;
        uint8_t hdr[15], re[760];
        if (p25_hdu_dec(d, hdr) < 0) return m->locked ? 0 : -1;
        dv_copy(re, d, 112); p25_hdu_enc(re, hdr);
        int he = 0; for (int i = 112; i < 760; i++) he += re[i] != d[i];
        if (he > 24) { dv__call_frame(r, m, n24, 1); return 1; }      /* valid, but too noisy to report as a copy   */
        f.has |= DV_F_ENC; f.enc = dv__p25_enc(hdr[10], (uint32_t)(hdr[11] << 8 | hdr[12]));
    } else if (duid == P25_DUID_LDU1 || duid == P25_DUID_LDU2) {
        f.ftype = duid == P25_DUID_LDU1 ? DV_FT_P25_LDU1 : DV_FT_P25_LDU2;
        uint8_t lcs[12]; int he;
        int rs = p25_ldu_lcs_dec(d, duid == P25_DUID_LDU2, lcs, &he);
        if (duid == P25_DUID_LDU1 && rs >= 0 && (lcs[0] == 0 || lcs[0] == 3)) {
            f.has |= DV_F_LC; f.lcf = lcs[0];
            f.dst = lcs[0] == 0 ? (uint32_t)(lcs[4] << 8 | lcs[5]) : (uint32_t)(lcs[3] << 16 | lcs[4] << 8 | lcs[5]);
            f.src = (uint32_t)(lcs[6] << 16 | lcs[7] << 8 | lcs[8]); f.group = lcs[0] == 0;
        }
        if (duid == P25_DUID_LDU2 && rs >= 0) { f.has |= DV_F_ENC; f.enc = dv__p25_enc(lcs[9], (uint32_t)(lcs[10] << 8 | lcs[11])); }
    } else if (duid == P25_DUID_TDU || duid == P25_DUID_TDULC) {
        f.ftype = duid == P25_DUID_TDU ? DV_FT_P25_TDU : DV_FT_P25_TDULC; end = 1;
    } else return m->locked ? 0 : -1;
    dv__emit(r, m, &f, nb);
    if (r->voice && (duid == P25_DUID_LDU1 || duid == P25_DUID_LDU2))
        for (int i = 0; i < 9; i++) dv_voice_frame(r->voice, DV_MODE_P25, d + p25_vc_pos[i], 144);
    if (f.has & DV_F_LC) dv__call_id(r, m, n24, f.src, f.dst, f.group, 0, 0, m->p25_nac);
    if (!end) dv__call_frame(r, m, n24, 1);
    return end ? 2 : 1;
}

static inline int dv__nxdn_frame(struct dv_rx *r, struct dv_mrx *m, long n24)
{
    dv__bits(r, m, 192);
    uint8_t f8[384]; dv_copy(f8, r->bits, 384); nxdn_scramble(f8);
    float s[384]; for (int i = 0; i < 384; i++) s[i] = (i >= 20 && !(i & 1) && f8[i] != r->bits[i]) ? -r->soft[i] : r->soft[i];
    struct nxdn_lich l; int lp = nxdn_lich_get(f8, &l);
    if (lp == 0) m->nxdn_lich = l;
    else if (m->locked) { l = m->nxdn_lich; lp = 0; }          /* LICH parity failed: the call's LICH goes on  */
    struct dv_frame f; dv_zero(&f, sizeof f); f.ftype = DV_FT_NXDN;
    uint8_t info[100], by[12]; float met;
    int sacch = nxdn_cc_dec(&nxdn_sacch_cc, s + 36, info, &met) == 0 && met < 12.f;
    float sacch_met = met;
#ifdef DV_DEBUG
    fprintf(stderr, "nxdn t0=%.1f lp=%d opt=%d sacch=%d met=%.1f\n", m->t0, lp, l.option, sacch, met);
#endif
    int sr = 0, ran = 0;
    if (sacch) { sr = (int)dv_bits_get(info, 2); ran = (int)dv_bits_get(info + 2, 6); f.has |= DV_F_SACCH; f.sr = sr; f.ran = ran; }
    int facch_ok = 0, end = 0; struct nxdn_l3 q; dv_zero(&q, sizeof q);
    if (lp == 0 && l.option != NXDN_STEAL_NONE) {                  /* FACCH1 in one or both halves                */
        for (int h = 0; h < 2 && !facch_ok; h++) {
            /* TS 1-A table 5.2-1: steal flag 0 1 = the FIRST half is FACCH1, 1 0 = the SECOND (was the other way
             * round until 2026-12-16: a real radio's half-stolen frame read FACCH1 from the voice half) */
            if (l.option == NXDN_STEAL_FACCH1_1ST && h == 1) continue;
            if (l.option == NXDN_STEAL_FACCH1_2ND && h == 0) continue;
            if (nxdn_cc_dec(&nxdn_facch1_cc, s + 96 + 144 * h, info, &met) == 0 && met < 25.f) {
                dv_bits_to_bytes(by, info, 80); nxdn_l3_get(by, &q); facch_ok = 1;
            }
        }
    }
    if (lp != 0 || !(sacch || facch_ok)) { m->pend = 0; return m->locked ? 0 : -1; }
    if (!m->locked && !sacch) return -1;
    int confirmed = 0;
    if (facch_ok && (q.mt == NXDN_MT_VCALL || q.mt == NXDN_MT_TX_REL)) {
        confirmed = 1; f.has |= DV_F_VCALL; f.src = q.src; f.dst = q.dst; f.group = nxdn_call_is_group(q.call_type);
        f.has |= DV_F_ENC; f.enc = q.cipher != 0;
        if (q.mt == NXDN_MT_TX_REL) end = 1;
    }
    if (sacch && l.option == NXDN_STEAL_NONE &&
        (l.fct == NXDN_USC_SACCH_SS || l.fct == NXDN_USC_SACCH_IDLE)) {  /* superframe part: collect the VCALL   */
        int part = NXDN_SR_1_4 - sr;
        if (part == 0) { m->nxdn_mask = 0; m->nxdn_met = 0; }
        if (sacch_met > m->nxdn_met) m->nxdn_met = sacch_met;
        uint8_t vb[72]; dv_bytes_to_bits(vb, m->nxdn_vc, 9); dv_copy(vb + 18 * part, info + 8, 18); dv_bits_to_bytes(m->nxdn_vc, vb, 72);
        m->nxdn_mask |= 1 << part;
        if (part == 3 && m->nxdn_mask == 15) {
            struct nxdn_l3 v; nxdn_l3_get(m->nxdn_vc, &v);
            int same = m->nxdn_prev_ok; for (int i = 0; i < 7; i++) same = same && m->nxdn_prev[i] == m->nxdn_vc[i];
            dv_copy(m->nxdn_prev, m->nxdn_vc, 9); m->nxdn_prev_ok = 1;
            if (v.mt == NXDN_MT_VCALL && v.cc_opt == 0 && (same || m->nxdn_met < 4.0f) && !(f.has & DV_F_VCALL)) {
                f.has |= DV_F_VCALL; f.src = v.src; f.dst = v.dst; f.group = nxdn_call_is_group(v.call_type);
                f.has |= DV_F_ENC; f.enc = v.cipher != 0;
                confirmed = same;
            }
            m->nxdn_mask = 0;
        }
    }
    if (!m->locked) {                                              /* hunted: hold back until the next frame      */
        m->pend = 1 + ((f.has & DV_F_VCALL) && confirmed); m->pendf = f; dv_copy(m->pendbits, r->bits, 384);
        m->pendf.pos = dv__inpos(r, m->t0); m->pend_ran = ran;
        dv__call_frame(r, m, n24, 1);
        return 1;
    }
    if (m->pend) {                                                 /* confirmed: report the held frame first      */
        int pid = m->pend == 2;
        m->pend = 0; m->pendf.mode = m->mode; m->pendf.air = m->pendbits; m->pendf.nbits = 384; m->cnt.accepted++;
        if (r->sink.frame) r->sink.frame(r->sink.ctx, &m->pendf);
        if (pid) dv__call_id(r, m, n24, m->pendf.src, m->pendf.dst, m->pendf.group, 0, 0, m->pend_ran);
    }
    dv__emit(r, m, &f, 384);
    if (r->voice && lp == 0 && l.option != 0)
        for (int h = 0; h < 2; h++) if (l.option == NXDN_STEAL_NONE || (l.option == NXDN_STEAL_FACCH1_1ST && h == 1) ||
                                        (l.option == NXDN_STEAL_FACCH1_2ND && h == 0))
            for (int k = 0; k < 2; k++) dv_voice_frame(r->voice, DV_MODE_NXDN, f8 + 96 + 144 * h + 72 * k, 72);
    if ((f.has & DV_F_VCALL) && confirmed) {
        if (!(m->id_known && m->call.src == f.src && m->call.dst == f.dst)) dv__call_id(r, m, n24, f.src, f.dst, f.group, 0, 0, ran);
    }
    if (!end) dv__call_frame(r, m, n24, 1);
    else m->nxdn_prev_ok = 0;
    return end ? 2 : 1;
}

static inline void dv__trim(char *s) { int n = 0; while (s[n]) n++; while (n && s[n - 1] == ' ') s[--n] = 0; }
/* a NAMED call sign? A-Z, 0-9, '-', '/' and spaces, with '*' as the all-call wildcard, and at least one character
 * that is neither. A hotspot writes bytes of its own into the YSF destination of frames it puts on the air while the
 * source in the same FEC block decodes perfectly (TH-D74 FrankenVerter ecf3f7b, 2026-12-17: "*****FAbmm" under a good
 * call sign). 0 = no named destination, which is also the all-star CQ field: the caller shows its broadcast name. The
 * source is never checked: it is the field the operator needs, and it has been right in every frame measured. */
static int dv__call_ok(const char *s)
{
    int named = 0;
    for (int i = 0; i < 10 && s[i]; i++) {
        char c = s[i];
        if (c == '*' || c == ' ') continue;
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '/')) return 0;
        named = 1;
    }
    return named;
}
static inline int dv__ysf_frame(struct dv_rx *r, struct dv_mrx *m, long n24)
{
    dv__bits(r, m, 480);
    uint8_t f4[4]; float met;
    if (ysf_fich_decode(r->soft + 40, f4, &met) != 0) return m->locked ? 0 : -1;
    struct ysf_fich fi; ysf_fich_unpack(&fi, f4);
    struct dv_frame f; dv_zero(&f, sizeof f); f.ftype = DV_FT_YSF;
    f.has = DV_F_FICH; f.fi = fi.fi; f.fn = fi.fn; f.ft = fi.ft; f.ysf_dt = fi.dt; f.dgid = fi.dgid; f.cm = fi.cm;
    uint8_t d[24]; int haveid = 0; char sc[12], dc[12];
    if (fi.fi == YSF_FI_HEADER || fi.fi == YSF_FI_TERM) {
        int ok = ysf_dch_decode(r->soft, 0, 72, d, &met) == 0;
        if (!ok) {                                                 /* retry on hard decisions (FM clicks)         */
            for (int i = 0; i < 960; i++) r->soft[i] = r->bits[i] ? 1.f : -1.f;   /* scratch reused: hard values */
            ok = ysf_dch_decode(r->soft, 0, 72, d, &met) == 0;
        }
        if (ok) {
            for (int i = 0; i < 10; i++) { dc[i] = (char)d[i]; sc[i] = (char)d[10 + i]; }
            dc[10] = sc[10] = 0; dv__trim(dc); dv__trim(sc);
            if (!dv__call_ok(dc)) dc[0] = 0;               /* not a call sign: the caller's broadcast name     */
            f.has |= DV_F_CALLS; dv__strcpy(f.src_call, sc, 12); dv__strcpy(f.dst_call, dc, 12); haveid = 1;
        }
    }
    dv__emit(r, m, &f, 960);
    if (r->voice && fi.fi == YSF_FI_COMM) {
        if (fi.dt == YSF_DT_VD2) for (int k = 0; k < 5; k++) { uint8_t a[49]; ysf_vd2_voice_decode(r->soft, k, a); dv_voice_frame(r->voice, DV_MODE_YSF, a, 49); }
        else if (fi.dt == YSF_DT_VD1) for (int k = 0; k < 5; k++) dv_voice_frame(r->voice, DV_MODE_YSF + 16, r->bits + 240 + 144 * k + 72, 72);
    }
    if (haveid) dv__call_id(r, m, n24, 0, 0, 0, sc, dc, fi.dgid);
    if (fi.fi == YSF_FI_TERM) { dv__call_frame(r, m, n24, 1); return 2; }
    dv__call_frame(r, m, n24, 1);
    return 1;
}

static inline int dv__m17_frame(struct dv_rx *r, struct dv_mrx *m, long n24)
{
    dv__bits(r, m, 192);
    uint16_t sync = (uint16_t)dv_bits_get(r->bits, 16);
    int dl = dv_popc32(sync ^ M17_SYNC_LSF), ds = dv_popc32(sync ^ M17_SYNC_STREAM);
    struct dv_frame f; dv_zero(&f, sizeof f);
    float met;
    if (dl < ds && dl <= 4) {
        uint8_t l[30];
        if (m17_lsf_decode(r->soft + 16, l, &met) != 0) return m->locked ? 0 : -1;
        f.ftype = DV_FT_M17_LSF; f.has = DV_F_CALLS | DV_F_M17LSF;
        m17_call_decode(l, f.dst_call); m17_call_decode(l + 6, f.src_call);
        f.m17type = l[12] << 8 | l[13]; f.can = (f.m17type >> 7) & 15;
        f.has |= DV_F_ENC; f.enc = ((f.m17type >> 3) & 3) != 0;   /* TYPE bits 3-4: encryption type (0 = none)   */
        dv_copy(m->m17_lsf, l, 30); m->m17_mask = 0x3F; dv_zero(m->m17_le, 6); m->m17_cnt = 5;
        dv__emit(r, m, &f, 384);
        dv__call_id(r, m, n24, 0, 0, 0, f.src_call, f.dst_call, f.m17type);
        dv__call_frame(r, m, n24, 1);
        return 1;
    }
    if (ds > 4) return m->locked ? 0 : -1;
    uint8_t l6[6], pay[16]; uint16_t fn; int le;
    int g = m17_stream_decode(r->soft + 16, l6, &fn, pay, &met, &le);
    float tot = 0; for (int i = 16 + 96; i < 384; i++) tot += r->soft[i] < 0 ? -r->soft[i] : r->soft[i];
    float ratio = tot > 0 ? met / tot : 1.f;
#ifdef DV_DEBUG
    fprintf(stderr, "m17 t0=%.1f g=%d le=%d ratio=%.3f locked=%d\n", m->t0, g, le, ratio, m->locked);
#endif
    if (m->locked ? (ratio > 0.10f || (g < 2 && ratio > 0.07f) || (g < 4 && ratio > 0.06f)) : (g < 4 || ratio > 0.06f))
        return m->locked ? 0 : -1;
    int cnt = l6[5] >> 5;
    if (g < 4 || cnt > 5) {                                        /* LICH not trusted: the counter runs on        */
        if (!m->locked) return -1;
        cnt = (m->m17_cnt + 1) % 6; g = 0;
    }
    m->m17_cnt = cnt;
    if (m->locked && m->m17_fnv && (int)(fn & 0x7FFF) != ((m->m17_fn + 1) & 0x7FFF) && ratio > 0.02f)
        fn = (uint16_t)((fn & 0x8000) | ((m->m17_fn + 1) & 0x7FFF));   /* noisy FN: the slot count is surer      */
    m->m17_fn = fn & 0x7FFF; m->m17_fnv = 1;
    f.ftype = DV_FT_M17_STREAM; f.has = DV_F_M17STR; f.fn = fn & 0x7FFF; f.last = fn >> 15; f.lich_cnt = cnt;
    if (m->call_active && m->m17_mask == 0x3F && m17_crc(m->m17_lsf, 30) == 0) {   /* the call's LSF is known      */
        f.has |= DV_F_ENC; f.enc = ((m->m17_lsf[13] >> 3) & 3) != 0;
    }
    dv__emit(r, m, &f, 384);
    if (r->voice) { dv_voice_frame(r->voice, DV_MODE_M17, pay, 64); dv_voice_frame(r->voice, DV_MODE_M17, pay + 8, 64); }
    /* late entry: rebuild the LSF from the six LICH chunks, keeping the cleanest copy of each chunk */
    if (!m->call_active) { m->m17_mask = 0; }
    if (g == 4 && (!(m->m17_mask & (1 << cnt)) || le <= m->m17_le[cnt])) {
        for (int i = 0; i < 5; i++) m->m17_lsf[5 * cnt + i] = l6[i];
        m->m17_mask |= 1 << cnt; m->m17_le[cnt] = (uint8_t)le;
    }
    if (!m->id_known && m->m17_mask == 0x3F && m17_crc(m->m17_lsf, 30) == 0) {
        char sc[12], dc[12]; m17_call_decode(m->m17_lsf, dc); m17_call_decode(m->m17_lsf + 6, sc);
        dv__call_id(r, m, n24, 0, 0, 0, sc, dc, m->m17_lsf[12] << 8 | m->m17_lsf[13]);
    }
    dv__call_frame(r, m, n24, 1);
    return f.last ? 2 : 1;
}

/* ---------------------------------------------------------------- receiver driver */
static inline const float *dv__ring(struct dv_rx *r, struct dv_mrx *m) { return m->sps == 10 ? r->fe.r24 : r->fe.r48; }

static inline void dv_rx_init(struct dv_rx *r, int rate)
{
    dv_zero(r, sizeof *r);
    dv_front_init(&r->fe, rate);
    for (int i = 0; i < 5; i++) dv__mrx_setup(&r->m[i], i + 1);
    r->m[0].cap = r->cap_dmr; r->m[1].cap = r->cap_p25; r->m[2].cap = r->cap_nxdn; r->m[3].cap = r->cap_ysf; r->m[4].cap = r->cap_m17;
    r->enabled = 31; r->call_timeout_ms = 1500;
    dv_golay24_init(); p25_init();
}

/* pin the receive polarity of the two modes whose sync words are each other's negation (DMR, M17): +1 normal (+3 =
 * negative sample, the golden convention), -1 inverted, 0 infer (the default). The other three modes read it from
 * the sign of their sync fit, which is unambiguous for them. */
static inline void dv_rx_set_pol(struct dv_rx *r, int pol)
{
    r->m[DV_MODE_DMR - 1].pol_fixed = r->m[DV_MODE_DMR - 1].pol = pol;
    r->m[DV_MODE_M17 - 1].pol_fixed = r->m[DV_MODE_M17 - 1].pol = pol;
}

/* start capturing a frame whose symbol 0 is at t0 */
static inline void dv__start(struct dv_mrx *m, double t0, float a, float b, int variant)
{
    if (m->mode == DV_MODE_DMR || m->mode == DV_MODE_M17) {      /* patterns that are each other's negation:     */
        float g = a < 0 ? -a : a; a = m->pol < 0 ? g : -g;        /* the polarity decides (normal: +3 = negative) */
    }
    m->capturing = 1; m->ncap = 0; m->t0 = t0; m->a = a; m->b = b; m->variant = variant;
    m->nwant = m->mode == DV_MODE_P25 ? 57 : dv__nsym(m->mode);
}

static inline void dv__frame_done(struct dv_rx *r, struct dv_mrx *m, int res, long n24)
{
    if (res > 0) {
        m->misses = 0; m->locked = res == 2 ? 0 : 1;
        if (res == 2) { m->locked = 0; dv__call_end(r, m); }
    } else if (res == 0) {
        m->cnt.rejected++;
        if (m->mode == DV_MODE_M17) { m->m17_cnt = (m->m17_cnt + 1) % 6; m->m17_fn++; }
        dv__call_frame(r, m, n24, 0);
        if (++m->misses >= m->maxmiss) { m->locked = 0; m->cnt.lost++; m->dmr_vsf = 0; }
    }
    if (res > 0 && m->locked && m->t_pred > 0) {            /* clock drift: learn the frame-to-frame timing error */
        float c = (float)(m->t0 - m->t_pred);
        if (c > -4.f && c < 4.f) { m->drift += 0.3f * c; if (m->drift > 3.f) m->drift = 3.f; if (m->drift < -3.f) m->drift = -3.f; }
    }
    if (!m->locked) m->drift = 0;
    if (m->locked) m->t_expect = m->t0 + (double)(m->frame_syms * m->sps) + (double)m->drift;
    if (res < 0 && !m->locked) { m->hunt_t = m->hunt_peak + 1; m->qh[0] = m->qh[1] = m->qh[2] = 0; }
    else m->hunt_t = (long)(m->t0 + (double)(m->nwant * m->sps));   /* frame used: hunt on after its end        */
}

static inline void dv__hunt_at(struct dv_rx *r, struct dv_mrx *m, const float *ring, double t)
{
    int sps = m->sps;
    struct dv_corr cbest = { 0, 0, 0, 0 }; int vb = 0;
    for (int v = 0; v < m->nsync; v++) {
        struct dv_corr c; dv_sync_corr(&m->sy[v], ring, t, &c);
        if (v == 0 || c.rho2 > cbest.rho2) { cbest = c; vb = v; }
    }
    m->qh[0] = m->qh[1]; m->qh[1] = m->qh[2]; m->qh[2] = cbest.rho2;
    m->th[0] = m->th[1]; m->th[1] = m->th[2]; m->th[2] = t;
    m->vh[0] = m->vh[1]; m->vh[1] = m->vh[2]; m->vh[2] = vb;
    if (!(m->qh[1] > m->thr_hunt * m->thr_hunt && m->qh[1] >= m->qh[0] && m->qh[1] > m->qh[2])) return;
    float y0 = m->qh[0], y1 = m->qh[1], y2 = m->qh[2], den = y0 - 2 * y1 + y2;   /* fractional peak            */
    double d = den < -1e-9f ? 0.5 * (y0 - y2) / den : 0.0;
    if (d > 0.5) d = 0.5;
    if (d < -0.5) d = -0.5;
    double tp = m->th[1] + d;
    int var = m->vh[1];
    struct dv_corr c; dv_sync_corr(&m->sy[var], ring, tp, &c);
    int e = dv_sync_errs(&m->sy[var], ring, tp, c.a, c.b);
#ifdef DV_DEBUG
    fprintf(stderr, "hunt mode %d tp=%.2f rho2=%.3f e=%d a=%.1f b=%.1f var=%d\n", m->mode, tp, c.rho2, e, c.a, c.b, var);
#endif
    if (e > m->maxerr_hunt) return;
    double t0 = tp - (double)((m->sync_pos + m->sy[0].L - 1) * sps);
    if (t0 < (double)(r->fe.n - DV_RING + 64)) return;
    m->hunt_peak = (long)m->th[1]; m->m17_fnv = 0; m->t_pred = 0;
    dv__start(m, t0, c.a, c.b, var);
}

/* decision-directed re-timing of a captured frame (flywheel frames carry no sync to time them): the frame is sampled
 * again at -2 .. +2 samples (half-sample steps) around the predicted timing; the offset whose symbols sit closest to
 * the four levels (least-squares level fit, residual energy) wins, and the flywheel follows it. Keeps lock through
 * sample-clock drift and slips between transmitter and receiver (Gardner 1993 / Mueller-Mueller style, block form). */
static inline float dv__fit_resid(const float *x, int n, float a, float b)
{
    float sd = 0, sdd = 0, sx = 0, sxd = 0, sxx = 0;
    for (int i = 0; i < n; i++) {
        float v = (x[i] - b) / a, d = v >= 2 ? 3.f : v >= 0 ? 1.f : v >= -2 ? -1.f : -3.f;
        sd += d; sdd += d * d; sx += x[i]; sxd += x[i] * d; sxx += x[i] * x[i];
    }
    float N = (float)n, den = N * sdd - sd * sd; if (den < 1e-3f) return 1e30f;
    float aa = (N * sxd - sx * sd) / den, bb = (sx - aa * sd) / N;
    float r = sxx - aa * sxd - bb * sx;                   /* residual of x = aa d + bb                           */
    float g = aa < 0 ? -aa : aa; return g > 1e-3f ? r / (g * g) : 1e30f;
}
static inline void dv__retime(struct dv_rx *r, struct dv_mrx *m, int nsym)
{
    const float *ring = dv__ring(r, m);
    float *tmp = r->soft;                                  /* scratch: the frame is not sliced yet       */
    float best = 1e30f, e0 = 1e30f; double bd = 0;
    for (int k = -2; k <= 2; k++) {
        double dd = 0.5 * k;
        if (m->t0 + dd < (double)(r->fe.n - DV_RING + 8)) continue;
        for (int i = 0; i < nsym; i++) tmp[i] = dv_ring_at(ring, m->t0 + dd + (double)(i * m->sps));
        float e = dv__fit_resid(tmp, nsym, m->a, m->b) * (1.f + 0.02f * (float)(k < 0 ? -k : k));   /* prefer 0 */
        if (k == 0) e0 = e;
        if (e < best) { best = e; bd = dd; }
    }
    if (bd != 0 && best < 0.7f * e0) {                    /* move only for a clear improvement                   */ m->t0 += bd; for (int i = 0; i < nsym; i++) m->cap[i] = dv_ring_at(ring, m->t0 + (double)(i * m->sps)); }
}
/* one filtered sample is ready at absolute index n (r48) / n - (alignment) (r24) */
static inline void dv__mode_sample(struct dv_rx *r, struct dv_mrx *m)
{
    const float *ring = dv__ring(r, m);
    long nav = r->fe.n - 1 - (m->sps == 10 ? (DV_DELAY24 - DV_DELAY48) : 0);   /* newest available sample       */
    /* 1. capture */
    if (m->capturing) {
        while (m->ncap < m->nwant) {
            double t = m->t0 + (double)(m->ncap * m->sps);
            if (t + 1.0 > (double)nav) break;
            m->cap[m->ncap++] = dv_ring_at(ring, t);
            if (m->mode == DV_MODE_P25 && m->ncap == 57 && m->nwant == 57) {      /* NID: decide the frame length */
                dv__bits(r, m, 57);
                uint8_t nd[112]; p25_strip_status(r->bits, 112, nd);
                int nac, duid, e = p25_nid_dec(nd + 48, m->locked ? m->p25_nac : -1, &nac, &duid);
                int lim = m->locked ? 11 : 6, len = 0;
#ifdef DV_DEBUG
                fprintf(stderr, "p25 nid t0=%.1f e=%d nac=%x duid=%d a=%.1f b=%.1f\n", m->t0, e, nac, duid, m->a, m->b);
#endif
                if (duid == P25_DUID_HDU) len = 396; else if (duid == P25_DUID_LDU1 || duid == P25_DUID_LDU2) len = 864;
                else if (duid == P25_DUID_TDU) len = 72; else if (duid == P25_DUID_TDULC) len = 216;
                /* A terminator (TDU / TDULC) only ends a call this receiver is locked in: P25 never starts with one.
                 * Unlocked, M17's end-of-transmission frame (0x555D for a whole frame) passed the hunt and its NID
                 * decoded within 6 errors as NAC FFF DUID 15, so every M17 call ended in a false P25 frame that took
                 * the screen over (2026-12-24, apps/franken2/test/fkhost.c). */
                if (!m->locked && (duid == P25_DUID_TDU || duid == P25_DUID_TDULC)) len = 0;
                if (e > lim || !len || (m->locked && nac != m->p25_nac && e > 4)) {
                    m->capturing = 0; dv__frame_done(r, m, m->locked ? 0 : -1, r->fe.n);
                    if (m->locked) { m->frame_syms = 864; m->t_expect = m->t0 + 864.0 * m->sps; }
                    return;
                }
                m->p25_nac = nac; m->nwant = len; m->variant = duid;
                m->frame_syms = len;
            }
        }
        if (m->ncap >= m->nwant) {
            m->capturing = 0;
            if (m->mode == DV_MODE_DMR && m->locked && m->flywheel) dv__retime(r, m, m->nwant);   /* B-F: no sync */
            dv__levels_refine(m, m->nwant);
            int res;
            long n24 = r->fe.n;
            switch (m->mode) {
            case DV_MODE_DMR: m->frame_syms = 288; res = dv__dmr_frame(r, m, n24);
                if (res < 0 && m->pol == 0 && !m->pol_fixed) { m->a = -m->a; m->pol = -1; m->dmr_try = 1; res = dv__dmr_frame(r, m, n24); m->dmr_try = 0; if (res < 0) { m->pol = 0; m->a = -m->a; } }
                break;
            case DV_MODE_M17: m->frame_syms = 192; res = dv__m17_frame(r, m, n24);
                if (res < 0 && !m->locked && !m->pol_fixed) { m->a = -m->a; res = dv__m17_frame(r, m, n24); }
                break;
            case DV_MODE_P25: res = dv__p25_frame(r, m, n24, m->variant); break;
            case DV_MODE_NXDN: m->frame_syms = 192; res = dv__nxdn_frame(r, m, n24); break;
            case DV_MODE_YSF: m->frame_syms = 480; res = dv__ysf_frame(r, m, n24); break;
            default: res = -1; break;
            }
            if (res > 0 && m->mode != DV_MODE_DMR && !m->pol_fixed) m->pol = m->a < 0 ? 1 : -1;
            dv__frame_done(r, m, res, n24);
        }
        if (m->capturing) return;
    }
    /* 2. sync correlation for the sync ending at sample nav (integer) */
    double t = (double)nav;
    int sps = m->sps;
    if (m->locked) {
        double tpk = m->t_expect + (double)((m->sync_pos + m->sy[0].L - 1) * sps);    /* expected last-sync-symbol time */
        double w = 3.0;
        if (t < tpk - w - 1) return;
        if (t <= tpk + w + 1) {
            for (int v = 0; v < m->nsync; v++) {
                struct dv_corr c; dv_sync_corr(&m->sy[v], ring, t, &c);
                float q = c.q < 0 ? -c.q : c.q;
                if (q > m->best_q) { m->best_q = q; m->best_t = t; m->best_c = c; m->best_var = v; }
            }
            if (t < tpk + w + 1) return;
        }
        /* window over: take the best peak if good enough, else flywheel on the predicted timing */
        double t0 = m->t_expect; float a = m->a, b = m->b; int var = 0;
        int nosync = m->mode == DV_MODE_DMR && m->dmr_vsf && m->dmr_seq >= 0 && m->dmr_seq < 5;   /* B..F: no SYNC */
        if (!nosync && m->best_q > 0 && m->best_c.rho2 > m->thr_lock * m->thr_lock) {
            struct dv_corr c = m->best_c; int e = dv_sync_errs(&m->sy[m->best_var], ring, m->best_t, c.a, c.b);
            int sgn_ok = m->mode == DV_MODE_DMR || m->mode == DV_MODE_M17 || ((c.a < 0) == (m->a < 0));
            if (e <= m->maxerr_lock && sgn_ok) {
                struct dv_corr cl, cr;                             /* fractional peak: parabola through +-1     */
                dv_sync_corr(&m->sy[m->best_var], ring, m->best_t - 1, &cl); dv_sync_corr(&m->sy[m->best_var], ring, m->best_t + 1, &cr);
                float den = cl.rho2 - 2 * c.rho2 + cr.rho2; double dd = den < -1e-9f ? 0.5 * (cl.rho2 - cr.rho2) / den : 0.0;
                if (dd > 0.5) dd = 0.5;
                if (dd < -0.5) dd = -0.5;
                t0 = m->best_t + dd - (double)((m->sync_pos + m->sy[0].L - 1) * sps);
                /* NOT re-anchored for DMR / M17 (kept as before). The TH-D74 FrankenVerter does (R2, 7ac5351: a level
                 * step 306 -> 324 frames on its off-air fixture). Measured here 2026-12-24 on the golden set and
                 * apps/franken2/test/fkhost.c: the full re-anchor gives a -7 dB step 120 of 120 DMR bursts (114 now)
                 * but two false decodes at C/N 4-5 dB (24k dmr_cn04, m17_cn05) and DMR BER +0.01 at C/N 4, which the
                 * golden check refuses; gated on the fit (rho2, sync errors <= 1) the false decodes stay, and a
                 * 4-deep average (k 0.25) removes them but recovers nothing of the step. A DMR call keeps the
                 * decision-directed dv__levels_refine only. docs/FRANKEN_TH-D74_PORT_20261224.md, item R2. */
                if (m->mode != DV_MODE_DMR && m->mode != DV_MODE_M17) { a = c.a; b = c.b; }
                var = m->best_var;
            }
        }
#ifdef DV_DEBUG
        fprintf(stderr, "win mode %d texp=%.1f tpk=%.1f best_t=%.1f rho2=%.3f -> t0=%.1f\n", m->mode, m->t_expect, tpk, m->best_t, m->best_c.rho2, t0);
#endif
        m->best_q = 0;
        double tp0 = m->t_expect;
        dv__start(m, t0, a, b, var);
        m->flywheel = t0 == tp0; m->t_pred = tp0;
        return;
    }
    /* hunting: correlate every sample not yet looked at (after a false capture: re-scan the ring from just behind
     * the false peak, so a real sync that arrived meanwhile is not lost) */
    if (m->hunt_t < t - (DV_RING - 400)) m->hunt_t = t - 1;
    while (m->hunt_t < t && !m->capturing) dv__hunt_at(r, m, ring, (double)(++m->hunt_t));
}

/* D-STAR: binary 4800 bit/s; data sync every 21st 96 + 24-bit frame (2016 bits); two syncs at that spacing = D-STAR */
static inline void dv__dstar_sample(struct dv_rx *r)
{
    long n = r->fe.n - 1;
    float x = r->fe.r48[n & DV_RMASK];
    r->ds_dc += (x - r->ds_dc) * 0.002f;
    int ph = (int)(n % 5);
    r->ds_reg[ph] = (r->ds_reg[ph] << 1) | (x - r->ds_dc < 0 ? 1u : 0u);
    uint32_t v = r->ds_reg[ph] & 0xFFFFFFu;
    const uint32_t sync = 0xAAB468u;                               /* 1010 1010 1011 0100 0110 1000 (air order)     */
    int e1 = dv_popc32(v ^ sync), e2 = dv_popc32(v ^ (~sync & 0xFFFFFFu));
    if (e1 <= 1 || e2 <= 1) {
        long gap = n - r->ds_last;
        if (r->ds_last && gap > 2016 * 5 - 4 && gap < 2016 * 5 + 4) {
            if (++r->ds_hits >= 1 && !r->dstar) {
                r->dstar = 1; r->ds_detect_pos = n;
                if (r->sink.dstar) r->sink.dstar(r->sink.ctx, dv__inpos(r, (double)n));
            }
        }
        if (gap > 20) r->ds_last = n;
    }
}

/* feed input samples (at the rate given to dv_rx_init) */
static inline void dv_rx_process(struct dv_rx *r, const int16_t *s, int n)
{
    for (int i = 0; i < n; i++) {
        float v[3]; int k = dv_front_input(&r->fe, s[i], v);
        for (int j = 0; j < k; j++) {
            dv_front_step(&r->fe, v[j]);
            for (int q = 0; q < 5; q++) if (r->enabled & (1 << q)) dv__mode_sample(r, &r->m[q]);
            dv__dstar_sample(r);
        }
        /* call timeouts */
        if ((r->fe.n & 255) == 0)
            for (int q = 0; q < 5; q++) {
                struct dv_mrx *m = &r->m[q];
                if (m->call_active && r->fe.n - m->last_good > (long)r->call_timeout_ms * 24) dv__call_end(r, m);
            }
    }
}
static inline void dv_rx_flush(struct dv_rx *r) { for (int q = 0; q < 5; q++) dv__call_end(r, &r->m[q]); }
#endif
