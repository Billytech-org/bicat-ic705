/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * VOXOWN.MOD / VOXIMBE.MOD: B-ICAT's own vocoder as a code module (bicat/runtime/mod.c), behind dv_vocoder.h.
 * Sources: apps/common/vox_*.h (JOURNAL B1-B11), the module ABI of bicat/runtime/mod.c, docs/rewrite/mkmod.md;
 * linked with apps/common/mod.ld, packed with tools/mkmod_own.py.
 * Built with VOXOWN_AMBE2=1 it contains the AMBE+2 half-rate codec: *** PRIVATE (US 8,359,197) - bench only. ***
 * Both builds carry the own Codec 2 3200 (M17 voice; docs/rewrite/codec2/JOURNAL.md). Its frames are PACKED: 8 bytes
 * MSB first per 64-bit frame, as dv_rx.h hands the M17 payload over and dv_tx_m17_stream takes it. */
#include <stdint.h>
#include "dv_vocoder.h"
#include "voxown_mod.h"
#include "vox_imbe_enc.h"
#if VOXOWN_AMBE2
#include "vox_ambe2_enc.h"
#endif
#ifndef VOXOWN_C2
#define VOXOWN_C2 1                       /* Codec 2 3200 (M17): own coder, apps/common/own_c2enc.h + own_c2dec.h */
#endif
#if VOXOWN_C2
#include "own_c2enc.h"
#endif

/* freestanding: the compiler may emit these for struct copies */
#ifndef VOXOWN_HOST
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
#endif
static void vx_zero(void *d, uint32_t n) { uint8_t *a = d; while (n--) *a++ = 0; }

struct vox_state {
    uint32_t magic;
    struct vimbe_dec idec;
    struct vimbe_enc ienc; int ienc_ok;
#if VOXOWN_AMBE2
    struct vambe_dec adec;
    struct vambe_enc aenc; int aenc_ok;
#endif
#if VOXOWN_C2
    struct c2dec c2d;
    struct c2enc c2e; int c2e_ok;
#endif
};

static int16_t clip16(float x)
{
    if (x > 32767.0f) return 32767;
    if (x < -32768.0f) return -32768;
    return (int16_t)(x < 0 ? x - 0.5f : x + 0.5f);
}

static int vx_init(void *mem, uint32_t size)
{
    struct vox_state *s = mem;
    if (!mem || size < sizeof *s) return -1;
    vx_zero(s, sizeof *s);
    s->magic = VOXOWN_MAGIC;
    vimbe_dec_init(&s->idec);
#if VOXOWN_AMBE2
    vambe_dec_init(&s->adec);
#endif
#if VOXOWN_C2
    c2dec_init(&s->c2d, 3200);
#endif
    return 0;
}
static int vx_codecs(void)
{
    return 1 << DV_VC_IMBE_144
#if VOXOWN_AMBE2
        | 1 << DV_VC_AMBE2_72 | 1 << DV_VC_AMBE2_49
#endif
#if VOXOWN_C2
        | 1 << DV_VC_C2_3200
#endif
        ;
}
static void vx_reset(void *st, int codec)
{
    struct vox_state *s = st;
    if (codec == DV_VC_IMBE_144) { vimbe_dec_init(&s->idec); s->ienc_ok = 0; }
#if VOXOWN_AMBE2
    if (codec == DV_VC_AMBE2_72 || codec == DV_VC_AMBE2_49) { vambe_dec_init(&s->adec); s->aenc_ok = 0; }
#endif
#if VOXOWN_C2
    if (codec == DV_VC_C2_3200) { c2dec_init(&s->c2d, 3200); s->c2e_ok = 0; }
#endif
}
static int vx_decode(void *st, int codec, const uint8_t *bits, int nbits, int16_t *pcm, int maxpcm)
{
    struct vox_state *s = st;
#if VOXOWN_C2
    if (codec == DV_VC_C2_3200) {                       /* packed: 8 bytes per 64-bit frame                       */
        int n = 0;
        if (!s || s->magic != VOXOWN_MAGIC || nbits < 64 || nbits % 64) return -1;
        for (int o = 0; o + 64 <= nbits && n + 160 <= maxpcm; o += 64) n += c2dec_frame(&s->c2d, bits + o / 8, pcm + n);
        return n;
    }
#endif
    float out[VMBE_N];
    int n = 0, fb = codec == DV_VC_IMBE_144 ? 144 : codec == DV_VC_AMBE2_72 ? 72 : codec == DV_VC_AMBE2_49 ? 49 : 0;
    if (!s || s->magic != VOXOWN_MAGIC || !fb || nbits < fb || nbits % fb) return -1;
    for (int o = 0; o + fb <= nbits && n + VMBE_N <= maxpcm; o += fb) {
        uint16_t u[8]; int e[7] = { 0 };
        if (codec == DV_VC_IMBE_144) { vimbe_decode_air(bits + o, u, e); vimbe_decode(&s->idec, u, e, out); }
#if VOXOWN_AMBE2
        else {
            uint8_t ib[49];
            if (codec == DV_VC_AMBE2_72) { vambe_decode_air(bits + o, u, e); vambe_u_to_bits(u, ib); }
            else for (int i = 0; i < 49; i++) ib[i] = bits[o + i];
            vambe_decode(&s->adec, ib, e, out);
        }
#else
        else return -1;
#endif
        for (int i = 0; i < VMBE_N; i++) pcm[n + i] = clip16(out[i]);
        n += VMBE_N;
    }
    return n;
}
static int vx_encode(void *st, int codec, const int16_t *pcm, int npcm, uint8_t *bits, int maxbits)
{
    struct vox_state *s = st;
    float in[VMBE_N]; uint16_t u[8];
    if (!s || s->magic != VOXOWN_MAGIC || npcm < VMBE_N) return -1;
#if VOXOWN_C2
    if (codec == DV_VC_C2_3200) {                       /* 160 samples -> 8 packed bytes; returns 64              */
        if (maxbits < 64) return -1;
        if (!s->c2e_ok) { c2enc_init(&s->c2e, 3200); s->c2e_ok = 1; }
        c2enc_frame(&s->c2e, pcm, bits); return 64;
    }
#endif
    for (int i = 0; i < VMBE_N; i++) in[i] = (float)pcm[i];
    if (codec == DV_VC_IMBE_144) {
        if (maxbits < 144) return -1;
        if (!s->ienc_ok) { vimbe_enc_init(&s->ienc); s->ienc_ok = 1; }
        vimbe_encode(&s->ienc, in, u); vimbe_encode_air(u, bits); return 144;
    }
#if VOXOWN_AMBE2
    if (codec == DV_VC_AMBE2_72 || codec == DV_VC_AMBE2_49) {
        uint8_t ib[49];
        if (maxbits < (codec == DV_VC_AMBE2_72 ? 72 : 49)) return -1;
        if (!s->aenc_ok) { vambe_enc_init(&s->aenc); s->aenc_ok = 1; }
        vambe_encode(&s->aenc, in, ib);
        if (codec == DV_VC_AMBE2_49) { for (int i = 0; i < 49; i++) bits[i] = ib[i]; return 49; }
        vambe_bits_to_u(ib, u); vambe_encode_air(u, bits); return 72;
    }
#endif
    return -1;
}

const struct voxown_exports mod_exports __attribute__((section(".rodata.mod_exports"), used)) = {
    VOXOWN_MAGIC, VOXOWN_ABI, sizeof(struct vox_state), VOXOWN_AMBE2,
    vx_init, vx_codecs, vx_decode, vx_reset, vx_encode,
#if VOXOWN_AMBE2
    "VOXOWN 1.1 IMBE+AMBE2 (PRIVATE)+C2"
#else
    "VOXIMBE 1.1 IMBE+C2"
#endif
};
