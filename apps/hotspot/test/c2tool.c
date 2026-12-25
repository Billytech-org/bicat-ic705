/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host tool for the HOTSPOT tests: our own Codec 2 3200 (apps/common/own_c2enc.h, own_c2dec.h) on files.
 *   c2tool enc IN.wav OUT.c2     8 kHz 16-bit mono WAV -> 8 bytes per 20 ms frame (64 bits MSB first)
 *   c2tool dec IN.c2 OUT.wav     the other way (the reference decode the emulator's speaker capture is compared with)
 *   cc -O2 -o c2tool c2tool.c -lm */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/own_c2enc.h"

static void wav_hdr(FILE *f, uint32_t n)
{
    uint8_t h[44]; uint32_t b = n * 2;
    memcpy(h, "RIFF", 4); uint32_t v = 36 + b; memcpy(h + 4, &v, 4); memcpy(h + 8, "WAVEfmt ", 8);
    v = 16; memcpy(h + 16, &v, 4); uint16_t s = 1; memcpy(h + 20, &s, 2); memcpy(h + 22, &s, 2);
    v = 8000; memcpy(h + 24, &v, 4); v = 16000; memcpy(h + 28, &v, 4); s = 2; memcpy(h + 32, &s, 2); s = 16; memcpy(h + 34, &s, 2);
    memcpy(h + 36, "data", 4); memcpy(h + 40, &b, 4); fwrite(h, 1, 44, f);
}
int main(int argc, char **argv)
{
    if (argc != 4) { fprintf(stderr, "usage: c2tool enc IN.wav OUT.c2 | dec IN.c2 OUT.wav\n"); return 2; }
    FILE *in = fopen(argv[2], "rb"), *out = fopen(argv[3], "wb"); if (!in || !out) { perror("open"); return 1; }
    int16_t pcm[160]; uint8_t bits[8]; int n = 0;
    if (!strcmp(argv[1], "enc")) {
        static struct c2enc E; c2enc_init(&E, 3200);
        uint8_t h[44]; if (fread(h, 1, 44, in) != 44 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { fprintf(stderr, "not a WAV\n"); return 1; }
        size_t r;
        while ((r = fread(pcm, 2, 160, in)) > 0) { if (r < 160) memset(pcm + r, 0, (160 - r) * 2); c2enc_frame(&E, pcm, bits); fwrite(bits, 1, 8, out); n++; }
    } else {
        static struct c2dec D; c2dec_init(&D, 3200); wav_hdr(out, 0);
        while (fread(bits, 1, 8, in) == 8) { c2dec_frame(&D, bits, pcm); fwrite(pcm, 2, 160, out); n++; }
        fseek(out, 0, SEEK_SET); wav_hdr(out, (uint32_t)n * 160);
    }
    fclose(in); fclose(out);
    printf("%s: %d frames (%.2f s)\n", argv[3], n, n * 0.02);
    return 0;
}
