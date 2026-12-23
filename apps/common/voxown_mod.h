/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * voxown_mod.h - export table of B-ICAT's own vocoder module (VOXOWN.MOD: IMBE + AMBE+2, PRIVATE build;
 * VOXIMBE.MOD: IMBE only, publishable). The module implements the dv_vocoder.h interface; sources of the codecs:
 * apps/common/vox_*.h (docs/rewrite/vocoder/JOURNAL.md). Header-only, no libc.
 *
 * What an app (FRANKEN2) does, exactly:
 *
 *   #include "dv_vocoder.h"
 *   #include "voxown_mod.h"
 *   static struct dv_vocoder voc;
 *   void *ex = 0, *mem = 0; uint32_t memsz = 0;
 *   int r = bicat_mod_load("VOXOWN.MOD", &ex, &mem, &memsz);      // or "VOXIMBE.MOD" in a public build
 *   const struct voxown_exports *x = ex;
 *   if (r == 0 && x->magic == VOXOWN_MAGIC && x->abi == VOXOWN_ABI && x->init(mem, memsz) == 0) {
 *       voc.state  = mem;                 // the module's state lives in the module region, not in the app
 *       voc.codecs = x->codecs;           // 1 << DV_VC_IMBE_144 | 1 << DV_VC_AMBE2_72 | 1 << DV_VC_AMBE2_49
 *       voc.decode = x->decode;           // per received voice frame (dv_voice_sink.frame):
 *       voc.reset  = x->reset;            //   n = voc.decode(voc.state, dv_voice_codec(mode, nbits), bits, nbits, pcm, 480);
 *       voc.encode = x->encode;           //   then bicat_spk_write(pcm, n)
 *   }
 *   at call start:  voc.reset(voc.state, codec)
 *   TX (PTT):       nb = voc.encode(voc.state, codec, pcm160, 160, bits, 144)  -> 144 / 72 / 49 bits, one per byte
 *
 * decode(): bits one per byte, MSB first, as dv_vocoder.h defines (the vocoder FEC is still on for IMBE_144 and
 * AMBE2_72); nbits may be a multiple of the frame (DMR hands over 216 = 3 frames); returns samples written (160 per
 * frame) or <0. The decoders do their own FEC, frame repeat and muting (JOURNAL B2).
 * Memory: init() needs state_size bytes (about 36 KB with both codecs, encoders included), returns 0 or -1.
 * Stack: < 6 KB per call. Calls are not re-entrant (one receive and one transmit chain share one state). */
#ifndef VOXOWN_MOD_H
#define VOXOWN_MOD_H
#include <stdint.h>

#define VOXOWN_MAGIC 0x31584F56u      /* "VOX1" */
#define VOXOWN_ABI   1u

struct voxown_exports {
    uint32_t magic, abi, state_size, flags;          /* flags bit 0: AMBE+2 included (PRIVATE build)          */
    int  (*init)(void *mem, uint32_t size);
    int  (*codecs)(void);
    int  (*decode)(void *state, int codec, const uint8_t *bits, int nbits, int16_t *pcm, int maxpcm);
    void (*reset)(void *state, int codec);
    int  (*encode)(void *state, int codec, const int16_t *pcm, int npcm, uint8_t *bits, int maxbits);
    const char *version;
};
#endif
