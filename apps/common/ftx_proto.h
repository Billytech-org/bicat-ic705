/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: QEX July/August 2020 (Franke, Somerville, Taylor), section 4 (Gray mapping Table 3, Costas
 * arrays, symbol layouts of FT8 S MA S MB S and FT4 R S1 MA S2 MB S3 MC S4 R), Table 4 (T, h), Appendix A (FT4
 * scrambling of the 77 bits).
 * FT8 / FT4 mode constants and message -> channel tones. Header-only, no libc.
 *   int n = ftx_tones(FTX_FT8, a77, tones);      77-bit payload -> 79 (FT8) or 105 (FT4) tone numbers */
#ifndef FTX_PROTO_H
#define FTX_PROTO_H
#include <stdint.h>
#include "ftx_pack.h"
#include "ftx_ldpc.h"

enum { FTX_FT8 = 0, FTX_FT4 = 1 };
#define FTX_FT8_NN 79
#define FTX_FT4_NN 105
#define FTX_MAXNN 105

static const uint8_t FTX_COSTAS8[7] = { 3, 1, 4, 0, 6, 5, 2 };
static const uint8_t FTX_COSTAS4[4][4] = { { 0, 1, 3, 2 }, { 1, 0, 2, 3 }, { 2, 3, 1, 0 }, { 3, 2, 0, 1 } };
static const uint8_t FTX_GRAY8[8] = { 0, 1, 3, 2, 5, 6, 4, 7 };   /* 3 bits (MSB first) -> tone, Table 3          */
static const uint8_t FTX_GRAY4[4] = { 0, 1, 3, 2 };               /* 2 bits -> tone                              */

/* mode description shared by the modem */
struct ftx_mode {
    uint8_t  id, ntones, bits, nn, nsync_blk, sync_len;  /* sync_len: symbols per Costas block                         */
    uint8_t  sync_pos[4];                                /* first symbol of each Costas block                          */
    float    tsym, df, bt;                               /* symbol time (s), tone spacing (Hz), Gaussian BT            */
};
static const struct ftx_mode FTX_MODES[2] = {
    { FTX_FT8, 8, 3, 79, 3, 7, { 0, 36, 72, 0 }, 0.160f, 6.25f, 2.0f },
    { FTX_FT4, 4, 2, 105, 4, 4, { 1, 34, 67, 100 }, 0.048f, 20.8333333f, 1.0f },
};
/* data symbol index (0..57 FT8, 0..86 FT4) -> channel symbol index */
static inline int ftx_data_pos(int mode, int k)
{
    if (mode == FTX_FT8) return k < 29 ? 7 + k : 14 + k;
    return k < 29 ? 5 + k : k < 58 ? 9 + k : 13 + k;
}
static inline int ftx_sync_tone(int mode, int blk, int j) { return mode == FTX_FT8 ? FTX_COSTAS8[j] : FTX_COSTAS4[blk][j]; }

/* 77 bits -> tones; returns the number of tones */
static int ftx_tones(int mode, const uint8_t *a77, uint8_t *tones)
{
    uint8_t m[10], a91[12], cw[174];
    for (int i = 0; i < 10; i++) m[i] = (uint8_t)(a77[i] ^ (mode == FTX_FT4 ? FTX_FT4_RVEC[i] : 0u));
    m[9] &= 0xf8u;
    ftx_add_crc(m, a91);
    ftx_ldpc_encode(a91, cw);
    const struct ftx_mode *M = &FTX_MODES[mode];
    for (int i = 0; i < M->nn; i++) tones[i] = 0;                 /* FT4 ramp symbols: tone 0                     */
    for (int b = 0; b < M->nsync_blk; b++)
        for (int j = 0; j < M->sync_len; j++) tones[M->sync_pos[b] + j] = (uint8_t)ftx_sync_tone(mode, b, j);
    int nd = 174 / M->bits;
    for (int k = 0; k < nd; k++) {
        int v = 0; for (int j = 0; j < M->bits; j++) v = v << 1 | cw[k * M->bits + j];
        tones[ftx_data_pos(mode, k)] = mode == FTX_FT8 ? FTX_GRAY8[v] : FTX_GRAY4[v];
    }
    return M->nn;
}
#endif
