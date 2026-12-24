/* dv_tx.h - digital-voice transmit framing for FRANKEN: logical call data + voice payload frames -> air frames (bits)
 * for DMR, P25, NXDN, YSF (V/D 2) and M17, plus the 4FSK baseband modulator (dibits -> 24 kHz audio).
 * The voice frames reproduce FRANKEN-Verter v0.22's transmitter bit for bit (tests/golden/franken/tx). Its call
 * setup and the YSF FICH did not hold up on the air: the TH-D74 port of this file (FrankenVerter part B) was
 * measured against a hotspot and a Yaesu FT2D on 2026-12-12/13 and MMDVMHost dropped every YSF transmission in
 * silence until the FICH said BN 0 / FN 0 (v0.22: "block 2 of 0, frame 4 of 2"). The same audit found P25 with no
 * HDU / TDU, NXDN with no VCALL announcement / TX_REL, M17 with no preamble / EOT, and every mode sending its setup
 * once, as the first thing on the air while the transmitter settles. Ported here 2026-12-13: dv_tx_p25_hdu / _tdu,
 * dv_tx_nxdn_msg, dv_tx_m17_pre / _eot, the measured FICH bytes, and dv_tx_setup / dv_tx_release (repeated setup,
 * release twice). docs/FRANKEN_TX_DECISIONS.md has what that settles and what is still open (NXDN SACCH-NS).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the frame layers dv_dmr.h (ETSI TS 102 361-1/-2), dv_p25.h (TIA-102.BAAA-A), dv_nxdn.h (NXDN TS 1-A),
 * dv_ysf.h (measured), dv_m17.h (M17 spec); modulator: raised-cosine pulse shaping (TIA-102.BAAA-A 9.3 / M17 1.3 RRC).
 * Header-only, no libc.
 */
#ifndef DV_TX_H
#define DV_TX_H
#include "dv_dmr.h"
#include "dv_p25.h"
#include "dv_nxdn.h"
#include "dv_ysf.h"
#include "dv_m17.h"
#include "dv_vocoder.h"

enum { DV_MODE_NONE = 0, DV_MODE_DMR, DV_MODE_P25, DV_MODE_NXDN, DV_MODE_YSF, DV_MODE_M17, DV_MODE_DSTAR };
enum { DV_TXF_HEADER = 0, DV_TXF_VOICE, DV_TXF_TERM, DV_TXF_LSF };
struct dv_txframe { uint8_t mode, type, seq; uint16_t nbits; uint8_t bits[1728]; };

struct dv_tx {
    int mode, n;                     /* frames sent so far (voice)                                             */
    /* DMR */ int cc, flco; uint32_t src, dst; uint8_t emb[4][32];
    /* P25 */ int nac;
    /* NXDN */ int ran; uint8_t vcall[9];
    /* YSF */ char call[11], to[11]; int dgid;
    /* M17 */ uint8_t lsf[30]; uint16_t fn;
};

static inline void dv__pad10(char *d, const char *s) { int i = 0; for (; i < 10 && s[i]; i++) d[i] = s[i]; for (; i < 10; i++) d[i] = ' '; d[10] = 0; }

/* ---- DMR: header, voice A-F (repeating), terminator with LC ---- */
static inline void dv_tx_dmr_begin(struct dv_tx *t, int cc, uint32_t src, uint32_t dst)
{
    t->mode = DV_MODE_DMR; t->n = 0; t->cc = cc; t->flco = 0; t->src = src; t->dst = dst;
    struct dmr_lc l = { 0, 0, 0, 0, dst, src }; uint8_t lc[9]; dmr_lc_pack(&l, lc);
    dmr_emblc_enc(lc, t->emb);
}
/* after dv_tx_dmr_begin: a private (unit to unit) call instead of a group call (FLCO 3) */
static inline void dv_tx_dmr_private(struct dv_tx *t)
{
    t->flco = 3;
    struct dmr_lc l = { 0, 3, 0, 0, t->dst, t->src }; uint8_t lc[9]; dmr_lc_pack(&l, lc);
    dmr_emblc_enc(lc, t->emb);
}
static inline void dv_tx_dmr_lc(struct dv_tx *t, int term, struct dv_txframe *f)
{
    struct dmr_lc l = { 0, t->flco, 0, 0, t->dst, t->src };
    f->mode = DV_MODE_DMR; f->type = term ? DV_TXF_TERM : DV_TXF_HEADER; f->nbits = 264; f->seq = 0;
    dmr_build_lc(f->bits, &l, t->cc, term ? DMR_DT_TERM_LC : DMR_DT_VOICE_LC, DMR_SYNC_MS_DATA);
}
static inline void dv_tx_dmr_voice(struct dv_tx *t, const uint8_t *ambe216, struct dv_txframe *f)
{
    static const uint8_t lcss[6] = { 0, 1, 3, 3, 2, 0 };
    int seq = t->n % 6;
    f->mode = DV_MODE_DMR; f->type = DV_TXF_VOICE; f->nbits = 264; f->seq = (uint8_t)seq;
    dmr_build_voice(f->bits, ambe216, seq, t->cc, 0, lcss[seq], (seq >= 1 && seq <= 4) ? t->emb[seq - 1] : 0, DMR_SYNC_MS_VOICE);
    t->n++;
}

/* ---- P25: LDU1 / LDU2 alternating, status symbols 00, LC group voice, ES clear ---- */
static inline void dv_tx_p25_begin(struct dv_tx *t, int nac, uint32_t src, uint32_t dst)
{ t->mode = DV_MODE_P25; t->n = 0; t->nac = nac; t->src = src; t->dst = dst; }
static inline void dv_tx_p25_ldu(struct dv_tx *t, const uint8_t *const *vc9, struct dv_txframe *f)
{
    int ldu2 = t->n & 1;
    uint8_t lcs[12]; dv_zero(lcs, 12);
    if (!ldu2) p25_lc_voice(lcs, 0, 0, 0, t->dst, t->src);
    else lcs[9] = 0x80;                                    /* MI 0 (72 bits), ALGID 0x80 (clear), KID 0       */
    f->mode = DV_MODE_P25; f->type = DV_TXF_VOICE; f->nbits = P25_LDU_BITS; f->seq = (uint8_t)ldu2;
    p25_build_ldu(f->bits, t->nac, ldu2, vc9, lcs, 0, 0);
    t->n++;
}

/* Header Data Unit (DUID 0) and Terminator (DUID 3): v0.22 sent neither (a P25 call began with an LDU1 and ended by
 * stopping). HDU data bits 770 (-> P25_HDU_BITS 792 with status symbols), TDU 140 (-> 144). The HDU's 15 info bytes
 * are MI 0-8, MFID 9, ALGID 10, KID 11-12, TGID 13-14; ALGID 0x80 = clear, as the LDU2 encryption sync. */
static inline void dv_tx_p25_hdu(struct dv_tx *t, struct dv_txframe *f)
{
    uint8_t data[770], in15[15];
    dv_zero(data, 770); dv_zero(in15, 15);
    in15[10] = 0x80;                                       /* ALGID: clear (MI, MFID, KID all zero)            */
    in15[13] = (uint8_t)(t->dst >> 8); in15[14] = (uint8_t)t->dst;        /* TGID                              */
    p25_put_fs_nid(data, t->nac, P25_DUID_HDU);
    p25_hdu_enc(data, in15);
    f->mode = DV_MODE_P25; f->type = DV_TXF_HEADER; f->nbits = P25_HDU_BITS; f->seq = 0;
    p25_insert_status(data, 770, f->bits, 0);
}
static inline void dv_tx_p25_tdu(struct dv_tx *t, struct dv_txframe *f)
{
    uint8_t data[140];
    dv_zero(data, 140);
    p25_put_fs_nid(data, t->nac, P25_DUID_TDU);            /* FS + NID, then the null field                    */
    f->mode = DV_MODE_P25; f->type = DV_TXF_TERM; f->nbits = P25_TDU_BITS; f->seq = 0;
    p25_insert_status(data, 140, f->bits, 0);
}

/* ---- NXDN: voice frames (LICH RTCH, SACCH superframe, voice in both halves, inbound), SACCH VCALL ---- */
static inline void dv_tx_nxdn_begin(struct dv_tx *t, int ran, uint32_t src, uint32_t dst)
{
    t->mode = DV_MODE_NXDN; t->n = 0; t->ran = ran; t->src = src; t->dst = dst;
    struct nxdn_l3 m = { NXDN_MT_VCALL, 0, 1, 0, src, dst };
    nxdn_l3_put(t->vcall, 9, &m);
}
static inline void dv_tx_nxdn_voice(struct dv_tx *t, const uint8_t *v288, struct dv_txframe *f)
{
    uint8_t *b = f->bits; int part = t->n & 3;
    f->mode = DV_MODE_NXDN; f->type = DV_TXF_VOICE; f->nbits = 384; f->seq = (uint8_t)part;
    dv_bits_put(b, 20, NXDN_FSW);
    /* RDCH: a conventional channel (TS 1-A 4.2.1 / 4.3.1.3); was RTCH, a trunked system's traffic channel.
     * Superframe SACCH, no steal = table 5.2-2's inbound "Voice Call Transmission, VCH only". */
    struct nxdn_lich l = { NXDN_RFCT_RDCH, NXDN_USC_SACCH_SS, NXDN_STEAL_NONE, NXDN_DIR_INBOUND }; nxdn_lich_put(b, &l);
    uint8_t vb[72], info[26]; dv_bytes_to_bits(vb, t->vcall, 9);
    nxdn_sacch_sf(info, t->ran, vb, part);
    nxdn_cc_enc(&nxdn_sacch_cc, info, b + 36);
    dv_copy(b + 96, v288, 288);
    nxdn_scramble(b);
    t->n++;
}

/* NXDN preamble (TS 1-A 4.4.3): "Preamble shall be appended at the start of transmission on an RDCH to facilitate an
 * initial synchronization capture in receivers. The length of Preamble is defined as 24 bits, but a longer Preamble
 * is also acceptable. A symbol pattern in this case shall repeatedly employ the pattern of '+3 +3 -3 -3'." Nothing
 * sent one until the TH-D74 FrankenVerter added it (9ad6a4a, 2026-12-17; TS 1-B figure 4.1-7 asks for it at key-up).
 * One frame time (80 ms, 192 symbols) before the first FSW: no sync word, no FEC and NOT scrambled (the scrambler
 * starts after a frame's FSW, and there is none here). dv_dibit_level: +3 = bits 0 1, -3 = 1 1. */
static inline void dv_tx_nxdn_pre(struct dv_txframe *f)
{
    f->mode = DV_MODE_NXDN; f->type = DV_TXF_HEADER; f->nbits = NXDN_FRAME_BITS; f->seq = 0;
    for (int i = 0; i < NXDN_FRAME_BITS; i++) f->bits[i] = (uint8_t)((i & 1) | ((i & 7) >= 4));
}

/* The single non-superframe frame that announces the call (VCALL) and releases it (TX_REL). TS 1-A 4.3.2.2 /
 * figure 4.3-8: a voice call uses 4-frame superframes during the transmission and "non-superframe structure in a
 * single frame unit ... at the beginning and end". Table 5.2-2: "non-superframe SACCH, two FACCH1s" - the layer-3
 * message rides both FACCH1 halves, the SACCH carries a single 18-bit message of its own (IDLE). Until 2026-12-16
 * this said SACCH superframe and carried a quarter of the VCALL (defect NXDN-1, found on the TH-D74 2026-12-15). */
static inline void dv_tx_nxdn_msg(struct dv_tx *t, int mt, struct dv_txframe *f)
{
    uint8_t *b = f->bits, info[26], msg[9], mb[80];
    struct nxdn_l3 m = { mt, 0, 1, 0, t->src, t->dst, 0 };
    struct nxdn_lich l = { NXDN_RFCT_RDCH, NXDN_USC_SACCH_NS, NXDN_STEAL_FACCH1_BOTH, NXDN_DIR_INBOUND };
    int part = t->n & 3;
    f->mode = DV_MODE_NXDN; f->type = mt == NXDN_MT_TX_REL ? DV_TXF_TERM : DV_TXF_HEADER; f->nbits = 384;
    f->seq = (uint8_t)part;
    dv_bits_put(b, 20, NXDN_FSW);
    nxdn_lich_put(b, &l);
    nxdn_sacch_ns(info, t->ran, NXDN_MT_IDLE);
    nxdn_cc_enc(&nxdn_sacch_cc, info, b + 36);
    nxdn_l3_put(msg, 9, &m);
    dv_bytes_to_bits(mb, msg, 9);                          /* 72 of the 80 FACCH1 bits; the rest stay zero     */
    for (int i = 72; i < 80; i++) mb[i] = 0;
    for (int h = 0; h < 2; h++) nxdn_cc_enc(&nxdn_facch1_cc, mb, b + 96 + 144 * h);
    nxdn_scramble(b);
}

/* ---- YSF V/D mode 2: header, voice frames (FN 0..7), terminator ---- */
static inline void dv_tx_ysf_begin(struct dv_tx *t, const char *call, const char *to)
{ t->mode = DV_MODE_YSF; t->n = 0; t->dgid = 0; dv__pad10(t->call, call); dv__pad10(t->to, to); }
static inline void dv__ysf_common(uint8_t *b, const uint8_t *fich4)
{ dv_bits_put64(b, 40, YSF_SYNC); ysf_fich_encode(fich4, b); }
static inline void dv_tx_ysf_hdr(struct dv_tx *t, int term, struct dv_txframe *f)
{
    /* FICH measured off the air from two transmitters the hotspot decodes (TH-D74 work, 2026-12-12): an FT2D
     * terminator A0 06 02 00, an MMDVMHost header 20 07 16 00: BN = BT = 0, FN 0, FT as the voice frames. v0.22 sent
     * 22 / A2 62 02 00 = BN 2, BT 1, FN 4, FT 2 ("block 2 of 0, frame 4 of 2"), and MMDVMHost dropped it silently.
     * FT 7 matches dv_tx_ysf_voice's FN/FT byte below; keep the two together. */
    uint8_t fich[4] = { (uint8_t)(term ? 0xA0 : 0x20), 0x07, 0x02, (uint8_t)(t->dgid & 0x7F) }, csd1[20], csd2[20];
    for (int i = 0; i < 10; i++) { csd1[i] = (uint8_t)t->to[i]; csd1[10 + i] = (uint8_t)t->call[i]; }
    for (int i = 0; i < 20; i++) csd2[i] = ' ';
    f->mode = DV_MODE_YSF; f->type = term ? DV_TXF_TERM : DV_TXF_HEADER; f->nbits = 960; f->seq = 0;
    dv__ysf_common(f->bits, fich);
    ysf_dch_encode(f->bits, 0, 72, csd1); ysf_dch_encode(f->bits, 72, 72, csd2);
}
static inline void dv_tx_ysf_voice(struct dv_tx *t, const uint8_t *const *a49x5, struct dv_txframe *f)
{
    int fn = t->n & 7;
    /* byte 0 was 0x62 (BN 2); the FT2D and MMDVMHost send 0 (60 xx 02 00 / 60 xx 16 00). Measured. */
    uint8_t fich[4] = { 0x60, (uint8_t)(fn << 3 | 7), 0x02, (uint8_t)(t->dgid & 0x7F) }, dch[10];
    for (int i = 0; i < 10; i++) dch[i] = fn == 0 ? (uint8_t)t->to[i] : fn == 1 ? (uint8_t)t->call[i] : (uint8_t)' ';
    f->mode = DV_MODE_YSF; f->type = DV_TXF_VOICE; f->nbits = 960; f->seq = (uint8_t)fn;
    dv__ysf_common(f->bits, fich);
    ysf_dch_encode(f->bits, 0, 40, dch);
    for (int k = 0; k < 5; k++) ysf_vd2_voice_encode(f->bits, k, a49x5[k]);
    t->n++;
}

/* ---- M17 stream: LSF (TYPE 0x0005: stream, voice 3200, CAN 0), stream frames, terminator (Codec 2 silence, end) ---- */
static const uint8_t dv_m17_c2_silence[8] = { 0x01, 0x00, 0x09, 0x43, 0x9C, 0xE4, 0x21, 0x08 };
static inline void dv_tx_m17_begin(struct dv_tx *t, const char *call, const char *to, int can)
{
    t->mode = DV_MODE_M17; t->n = 0; t->fn = 0;
    dv_zero(t->lsf, 30);
    m17_call_encode(to, t->lsf); m17_call_encode(call, t->lsf + 6);
    uint16_t type = (uint16_t)(0x0005 | (can & 15) << 7);
    t->lsf[12] = (uint8_t)(type >> 8); t->lsf[13] = (uint8_t)type;
    uint16_t c = m17_crc(t->lsf, 28); t->lsf[28] = (uint8_t)(c >> 8); t->lsf[29] = (uint8_t)c;
}
static inline void dv_tx_m17_lsf(struct dv_tx *t, struct dv_txframe *f)
{
    f->mode = DV_MODE_M17; f->type = DV_TXF_LSF; f->nbits = 384; f->seq = 0;
    dv_bits_put(f->bits, 16, M17_SYNC_LSF); m17_lsf_encode(t->lsf, f->bits + 16);
}
static inline void dv_tx_m17_stream(struct dv_tx *t, const uint8_t *data16, int last, struct dv_txframe *f)
{
    int cnt = t->n % 6; uint8_t lich[6];
    for (int i = 0; i < 5; i++) lich[i] = t->lsf[5 * cnt + i];
    lich[5] = (uint8_t)(cnt << 5);
    uint8_t sil[16];
    if (!data16) { for (int i = 0; i < 16; i++) sil[i] = dv_m17_c2_silence[i & 7]; data16 = sil; }
    f->mode = DV_MODE_M17; f->type = last ? DV_TXF_TERM : DV_TXF_VOICE; f->nbits = 384; f->seq = (uint8_t)cnt;
    dv_bits_put(f->bits, 16, M17_SYNC_STREAM);
    m17_stream_encode(lich, (uint16_t)((t->fn & 0x7FFF) | (last ? 0x8000 : 0)), data16, f->bits + 16);
    t->fn++; t->n++;
}

/* Preamble (M17 spec 1.3): alternating +3 / -3 for one frame so the transmitter's ramp-up lands on it, not on the
 * LSF (dv_dibit_level: 01 = +3, 11 = -3 -> bits 0111 repeated). End of transmission: the EOT sync for a frame. */
static inline void dv_tx_m17_pre(struct dv_txframe *f)
{
    f->mode = DV_MODE_M17; f->type = DV_TXF_HEADER; f->nbits = M17_FRAME_BITS; f->seq = 0;
    for (int i = 0; i < M17_FRAME_BITS; i += 16) dv_bits_put(f->bits + i, 16, 0x7777u);
}
static inline void dv_tx_m17_eot(struct dv_txframe *f)
{
    f->mode = DV_MODE_M17; f->type = DV_TXF_TERM; f->nbits = M17_FRAME_BITS; f->seq = 0;
    for (int i = 0; i < M17_FRAME_BITS; i += 16) dv_bits_put(f->bits + i, 16, M17_SYNC_EOT);
}

/* ---- Call setup and release, every mode (TH-D74 on-air audit 2026-12-12): the setup is repeated to cover the
 * transmitter's start-up (a receiver that loses the first copy gets the next; MMDVMHost drops a transmission whose
 * call sign never arrived without a log line), the release goes out twice. Frame times: DMR burst in a 60 ms frame,
 * P25 HDU 82.5 ms, NXDN 80, YSF 100, M17 40. i counts from 0; 0 = sequence finished (f not written). Call after
 * the mode's dv_tx_*_begin. ---- */
#define DV_HDR_DMR  3                    /* 3 voice LC headers (repeated headers are ordinary in DMR)          */
#define DV_HDR_P25  2                    /* 2 HDU = 165 ms                                                     */
#define DV_HDR_NXDN 3                    /* preamble + 2 VCALL announcements = 240 ms                          */
#define DV_HDR_YSF  2                    /* 2 headers = 200 ms                                                 */
#define DV_HDR_M17  3                    /* preamble + 2 LSF = 120 ms                                          */
#define DV_TRM_REP  2                    /* release frame twice                                                */
static __attribute__((noinline, unused)) int dv_tx_setup(struct dv_tx *t, int i, struct dv_txframe *f)
{
    switch (t->mode) {
    case DV_MODE_DMR:  if (i >= DV_HDR_DMR) return 0; dv_tx_dmr_lc(t, 0, f); break;
    case DV_MODE_P25:  if (i >= DV_HDR_P25) return 0; dv_tx_p25_hdu(t, f); break;
    case DV_MODE_NXDN: if (i >= DV_HDR_NXDN) return 0; if (i == 0) dv_tx_nxdn_pre(f); else dv_tx_nxdn_msg(t, NXDN_MT_VCALL, f); break;
    case DV_MODE_YSF:  if (i >= DV_HDR_YSF) return 0; dv_tx_ysf_hdr(t, 0, f); break;
    case DV_MODE_M17:  if (i >= DV_HDR_M17) return 0; if (i == 0) dv_tx_m17_pre(f); else dv_tx_m17_lsf(t, f); break;
    default: return 0;
    }
    return 1;
}
static __attribute__((noinline, unused)) int dv_tx_release(struct dv_tx *t, int i, struct dv_txframe *f)
{
    if (i >= DV_TRM_REP) return 0;
    switch (t->mode) {
    case DV_MODE_DMR:  dv_tx_dmr_lc(t, 1, f); break;
    case DV_MODE_P25:  dv_tx_p25_tdu(t, f); break;
    case DV_MODE_NXDN: dv_tx_nxdn_msg(t, NXDN_MT_TX_REL, f); break;
    case DV_MODE_YSF:  dv_tx_ysf_hdr(t, 1, f); break;
    case DV_MODE_M17:  if (i == 0) dv_tx_m17_stream(t, 0, 1, f); else dv_tx_m17_eot(f); break;   /* EOS, then EOT */
    default: return 0;
    }
    return 1;
}

/* ---- 4FSK modulator: dibit -> symbol level (01 +3, 00 +1, 10 -1, 11 -3), root-raised-cosine pulses (the receive
 * filter's taps, dv_taps.h: transmit RRC x receive RRC = raised cosine, no inter-symbol interference) at 24 kHz.
 * Output sign as the golden files: +3 = negative sample. dv_mod_init's outer level per mode = FRANKEN v0.22's TX audio
 * level (measured on tests/golden/franken/tx/ WAVs, 99th percentile). Those levels are NOT proportional to the modes'
 * deviations (TH-D74 lesson, 2026-12-12: P25 sat 20 % above DMR where the standards put it 7 % below), so a radio
 * transmits them through dv_mod_set_dev: outer-symbol deviation in kHz (dv_dev_khz) x the radio's own scale. ---- */
#include "dv_taps.h"
static inline int dv_dibit_level(int d) { static const int8_t lv[4] = { 1, 3, -1, -3 }; return lv[d & 3]; }
struct dv_mod {
    int sps, nt; const float *h; float amp;      /* amp: sample value of a +-1 level step                            */
    float z[96]; int zp, ph;                     /* symbol impulses (history at the symbol rate)                     */
    void (*out)(void *ctx, int16_t s); void *ctx;
};
static inline void dv_mod_init(struct dv_mod *m, int mode, void (*out)(void *, int16_t), void *ctx)
{
    static const int16_t a3[7] = { 0, 1800, 2160, 900, 2600, 1840, 0 };   /* +3 level, per DV_MODE_*            */
    for (int i = 0; i < 96; i++) m->z[i] = 0;
    m->sps = mode == DV_MODE_NXDN ? 10 : 5; m->h = mode == DV_MODE_NXDN ? dv_rrc2400 : dv_rrc4800;
    m->nt = mode == DV_MODE_NXDN ? 81 : 41; m->zp = 0; m->ph = 0;
    m->amp = -(float)a3[mode > 0 && mode < 7 ? mode : 1] / 3.f;
    m->out = out; m->ctx = ctx;
}
/* Outer (+-3) symbol deviation, kHz, indexed by DV_MODE_* (NONE, DMR, P25, NXDN, YSF, M17, DSTAR: YSF is 4, M17 5;
 * a hand-written copy of this order with the two swapped cost the TH-D74 a day). YSF 3.0 is MEASURED (a Yaesu FT2D
 * that a hotspot decodes: +-2.99 kHz outer); the others are the air-interface nominals (DMR TS 102 361-1 1.944,
 * P25 C4FM 1.8, NXDN 4800 1.05, M17 2.4), not yet measured. */
static const float dv_dev_khz[7] = {
    1.0f,      /* 0 NONE  */
    1.944f,    /* 1 DMR   */
    1.8f,      /* 2 P25   */
    1.05f,     /* 3 NXDN  */
    3.0f,      /* 4 YSF   measured (FT2D) */
    2.4f,      /* 5 M17   */
    1.2f,      /* 6 DSTAR */
};
/* per_khz: output sample value of the +3 symbol per kHz of deviation on this radio's TX audio path; invert: the
 * path's sign (+3 positive instead of the golden files' negative). Call after dv_mod_init. */
static inline void dv_mod_set_dev(struct dv_mod *m, int mode, float per_khz, int invert)
{
    float a3 = dv_dev_khz[mode > 0 && mode < 7 ? mode : 1] * per_khz;
    m->amp = (invert ? a3 : -a3) / 3.f;
}
static inline void dv__mod_sym(struct dv_mod *m, float lev)
{
    m->z[m->zp] = lev; m->zp = (m->zp + 1) % 96;
    int ns = (m->nt + m->sps - 1) / m->sps + 1;                 /* symbols under the filter                          */
    for (int k = 0; k < m->sps; k++) {                          /* output sample k after the newest impulse          */
        float y = 0;
        for (int j = 0; j < ns; j++) {
            int t = k + j * m->sps; if (t >= m->nt) break;
            y += m->h[t] * m->z[(m->zp - 1 - j + 96) % 96];
        }
        float v = y * (float)m->sps * m->amp;
        if (v > 32000.f) v = 32000.f;
        if (v < -32000.f) v = -32000.f;
        m->out(m->ctx, (int16_t)v);
    }
}
static inline void dv_mod_frame(struct dv_mod *m, const uint8_t *bits, int nbits)
{ for (int i = 0; i + 1 < nbits; i += 2) dv__mod_sym(m, (float)dv_dibit_level(bits[i] << 1 | bits[i + 1])); }
static inline void dv_mod_flush(struct dv_mod *m) { for (int i = 0; i < 10; i++) dv__mod_sym(m, 0.f); }
/* one transmit frame: DMR direct mode sends one 27.5 ms burst per 60 ms (its time slot), the carrier unmodulated in
 * the other slot (156 symbols); the other modes are continuous */
static inline void dv_mod_txframe(struct dv_mod *m, const struct dv_txframe *f)
{
    dv_mod_frame(m, f->bits, f->nbits);
    if (f->mode == DV_MODE_DMR) for (int i = 0; i < 288 - 132; i++) dv__mod_sym(m, 0.f);
}
/* ---- a whole test transmission without a vocoder (fixed voice frames, dv_voice_test_frame): header / LSF, nvoice
 * voice frames, terminator where the mode's transmitter sends one. emit() gets every frame in transmit order. ---- */
/* dgid: YSF DG-ID (0-99, 0 = open); priv: DMR private call (FLCO 3) instead of a group call */
struct dv_txparam { int cc, nac, ran, can; uint32_t src, dst; const char *call, *to; int dgid, priv; };
static inline void dv_tx_test_call(int mode, const struct dv_txparam *p, int nvoice, struct dv_txframe *f,
                                   void (*emit)(void *, const struct dv_txframe *), void *ctx)
{
    struct dv_tx t; uint8_t v[1296], by[16]; const uint8_t *vc[9];
    switch (mode) {
    case DV_MODE_DMR: dv_tx_dmr_begin(&t, p->cc, p->src, p->dst); if (p->priv) dv_tx_dmr_private(&t);
                      dv_voice_test_frame(DV_VC_AMBE2_72, v, 216); break;
    case DV_MODE_P25: dv_tx_p25_begin(&t, p->nac, p->src, p->dst); dv_voice_test_frame(DV_VC_IMBE_144, v, 1296);
                      { for (int j = 0; j < 9; j++) vc[j] = v + 144 * j; } break;
    case DV_MODE_NXDN: dv_tx_nxdn_begin(&t, p->ran, p->src, p->dst); dv_voice_test_frame(DV_VC_AMBE2_72, v, 288); break;
    case DV_MODE_YSF: dv_tx_ysf_begin(&t, p->call, p->to); t.dgid = p->dgid; dv_voice_test_frame(DV_VC_AMBE2_49, v, 245);
                      { for (int j = 0; j < 5; j++) vc[j] = v + 49 * j; } break;
    case DV_MODE_M17: dv_tx_m17_begin(&t, p->call, p->to, p->can); dv_voice_test_frame(DV_VC_C2_3200, v, 128);
                      dv_bits_to_bytes(by, v, 128); break;
    default: return;
    }
    for (int i = 0; dv_tx_setup(&t, i, f); i++) emit(ctx, f);
    for (int i = 0; i < nvoice; i++) {
        switch (mode) {
        case DV_MODE_DMR: dv_tx_dmr_voice(&t, v, f); break;
        case DV_MODE_P25: dv_tx_p25_ldu(&t, vc, f); break;
        case DV_MODE_NXDN: dv_tx_nxdn_voice(&t, v, f); break;
        case DV_MODE_YSF: dv_tx_ysf_voice(&t, vc, f); break;
        default: dv_tx_m17_stream(&t, by, 0, f); break;
        }
        emit(ctx, f);
    }
    for (int i = 0; dv_tx_release(&t, i, f); i++) emit(ctx, f);
}
#endif
