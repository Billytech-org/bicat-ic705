/* mailfec.h -- FX.25 and IL2P for MAIL.APP (gap G8, docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md): beside BEAST's
 * plain AX.25 receiver (apps/beast/afsk1200.h, unchanged for BEAST) every slicer's bits also go to an FX.25 tag
 * search (NRZI bits) and an IL2P sync search (line bits), each slicer with its own FX.25 and IL2P receiver (the
 * slicer whose gain fits the signal gets it, whichever finds the tag first). A frame from FX.25 that the plain receiver already gave (an FX.25 codeblock holds a plain frame) is not
 * given twice. Transmit: MAIL.CFG fec= picks AX.25 (0), FX.25 with 16 / 32 / 64 check bytes (1-3) or IL2P (4); a
 * frame too long for FX.25 goes as plain AX.25. il2pcrc=1 adds IL2P's trailing CRC and requires it on receive.
 *
 * Include this BEFORE afsk1200.h (it sets BM_RAW_HOOK), then call mfec_init after bm_init_cfg.
 * The callback gets fixed = 100 + bytes corrected for FX.25, 200 + bytes corrected for IL2P (plain: 0..4).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef MAIL_FEC_H
#define MAIL_FEC_H
#include <stdint.h>
#include "fx25.h"
#include "il2p.h"

struct bm_modem;
static void mfec_bit(struct bm_modem *m, int idx, int raw, int b);
#define BM_RAW_HOOK(m, idx, raw, b) mfec_bit(m, idx, raw, b)
#ifndef BM_NSLICE
#define BM_NSLICE 9
#endif

struct mfec {
    struct fx25_rx fx[BM_NSLICE]; struct il2p_rx il[BM_NSLICE];
    uint64_t fsr[BM_NSLICE];                             /* per slicer: the last 64 NRZI bits (the tag search)  */
    uint32_t fx_frames, il_frames;
};
static struct mfec MF;                                   /* bss: 9 x (FX.25 ~0.6 KB + IL2P ~0.8 KB)             */
static void mfec_init(int il2pcrc)
{
    for (int i = 0; i < BM_NSLICE; i++) { fx25_rx_init(&MF.fx[i]); il2p_rx_init(&MF.il[i], il2pcrc); MF.fsr[i] = 0; }
    MF.fx_frames = MF.il_frames = 0;
}
#endif

/* ---- after afsk1200.h: the hook's body (needs struct bm_modem) */
#if defined(BEAST_AFSK1200_H) && !defined(MAIL_FEC_BODY)
#define MAIL_FEC_BODY
static struct { uint16_t crc, len; uint32_t t; } mfec_body[8]; static int mfec_nbody;
static void mfec__give(struct bm_modem *m, const uint8_t *f, int n, int idx, int fixed)
{
    /* the same control field and text again within 2 s: a copy whose header was corrected into another (IL2P's
     * header has 2 check bytes) or another slicer's copy - given once */
    uint16_t bc = n > 14 ? fx25_fcs(f + 14, n - 14) : 0;
    for (int i = 0; i < 8; i++) if (mfec_body[i].len == n && mfec_body[i].crc == bc && m->t - mfec_body[i].t < 2u * (uint32_t)m->fs) { m->dups++; return; }
    int bw = mfec_nbody++ & 7; mfec_body[bw].crc = bc; mfec_body[bw].len = (uint16_t)n; mfec_body[bw].t = m->t;
    uint16_t crc = fx25_fcs(f, n);                      /* as bm_emit keeps it: the FCS of the frame          */
    for (int i = 0; i < 16; i++)
        if (m->seen[i].len == n + 2 && m->seen[i].crc == crc && m->t - m->seen[i].t < 2u * (uint32_t)m->fs) { m->dups++; return; }
    int w = m->nseen++ & 15; m->seen[w].crc = crc; m->seen[w].len = (uint16_t)(n + 2); m->seen[w].t = m->t;
    m->frames++;
    if (m->cb) m->cb(m->u, f, n, idx, fixed);
}
static void mfec_bit(struct bm_modem *m, int idx, int raw, int b)
{
    if (idx >= BM_NSLICE) return;
    struct fx25_rx *fx = &MF.fx[idx]; struct il2p_rx *il = &MF.il[idx];
    MF.fsr[idx] = MF.fsr[idx] >> 1 | (uint64_t)(b & 1) << 63;
    if (!fx->tag) { int t = fx25_tag(MF.fsr[idx]); if (t) fx25_rx_start(fx, t); }
    else if (fx25_rx_bit(fx, b)) { MF.fx_frames++; mfec__give(m, fx->frame, fx->flen, idx, 100 + fx->fixed); }
    if (il2p_rx_bit(il, raw)) { MF.il_frames++; mfec__give(m, il->frame, il->flen, idx, 200 + il->fixed); }
}
/* one frame f[0..n) (no FCS) as AFSK in the chosen format; txdelay as tx_packet's. Returns the format used. */
static int mfec_tx(struct tx_mod *m, const uint8_t *f, int n, int fec, int il2pcrc, int txdelay_ms, tx_out_fn out, void *u)
{
    static uint8_t buf[IL2P_MAXPKT > 8 + 255 ? IL2P_MAXPKT : 8 + 255];
    int nflag = txdelay_ms * tx_baud / 8000 + 1; if (nflag < 4) nflag = 4;
    if (fec >= 1 && fec <= 3) {
        int k = fx25_encode(f, n, 16 << (fec - 1), buf);
        if (k > 0) {
            for (int i = 0; i < nflag; i++) tx_byte_raw(m, 0x7E, out, u);
            for (int i = 0; i < k; i++) tx_byte_raw(m, buf[i], out, u);
            for (int i = 0; i < 3; i++) tx_byte_raw(m, 0x7E, out, u);
            return fec;
        }
    } else if (fec == 4) {
        int k = il2p_encode(f, n, buf, il2pcrc);
        if (k > 0) {
            int line = m->nrzi;                          /* line bits: a tone per bit, no NRZI                */
#define MFEC_LINE(L) do { int l_ = (L) & 1; tx_bit(m, l_ == line, out, u); line = l_; } while (0)
            for (int i = 0; i < nflag * 8; i++) MFEC_LINE(i & 1);                    /* preamble: 0101...   */
            for (int i = 23; i >= 0; i--) MFEC_LINE((int)(IL2P_SYNC >> i));
            for (int i = 0; i < k; i++) for (int j = 7; j >= 0; j--) MFEC_LINE(buf[i] >> j);
            for (int i = 0; i < 16; i++) MFEC_LINE(i & 1);                           /* a short tail        */
#undef MFEC_LINE
            return 4;
        }
    }
    tx_packet(m, f, n, txdelay_ms, out, u);
    return 0;
}
#endif
