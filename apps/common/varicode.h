/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the PSK31 Varicode alphabet, P. Martinez G3PLX, "PSK31: A New Radio-Teletype Mode", RadCom
 * Dec 1998 / Jan 1999 and QEX Jul/Aug 1999; the same table as ITU-R M.2034 (2013). Transcribed from the published
 * table (Wikipedia "Varicode", which cites the ARRL PSK31 specification by N5SK and ITU-R M.2034); checked against
 * B-BIT's golden TX bit streams for every character they contain. Note: the ARRL web page's table has transcription
 * errors at '.', '/', 'Z'..'`' and 'p'; this table does not.
 *
 * Each code is stored as its bit pattern read as a binary number: sent most significant bit first; every code
 * starts and ends with 1 and holds no "00", so its length is the position of its highest 1 + 1. Characters are
 * separated by at least two 0 bits. vc_bits(c) = pattern of ASCII c (0..127), vc_char(code) = ASCII or -1.
 * Header-only, no libc.
 */
#ifndef APP_VARICODE_H
#define APP_VARICODE_H
#include <stdint.h>

static const uint16_t VC_TAB[128] = {
    0x2ab, 0x2db, 0x2ed, 0x377, 0x2eb, 0x35f, 0x2ef, 0x2fd,  /*   0..  7 */
    0x2ff, 0x0ef, 0x01d, 0x36f, 0x2dd, 0x01f, 0x375, 0x3ab,  /*   8.. 15 */
    0x2f7, 0x2f5, 0x3ad, 0x3af, 0x35b, 0x36b, 0x36d, 0x357,  /*  16.. 23 */
    0x37b, 0x37d, 0x3b7, 0x355, 0x35d, 0x3bb, 0x2fb, 0x37f,  /*  24.. 31 */
    0x001, 0x1ff, 0x15f, 0x1f5, 0x1db, 0x2d5, 0x2bb, 0x17f,  /*  32.. 39 */
    0x0fb, 0x0f7, 0x16f, 0x1df, 0x075, 0x035, 0x057, 0x1af,  /*  40.. 47 */
    0x0b7, 0x0bd, 0x0ed, 0x0ff, 0x177, 0x15b, 0x16b, 0x1ad,  /*  48.. 55 */
    0x1ab, 0x1b7, 0x0f5, 0x1bd, 0x1ed, 0x055, 0x1d7, 0x2af,  /*  56.. 63 */
    0x2bd, 0x07d, 0x0eb, 0x0ad, 0x0b5, 0x077, 0x0db, 0x0fd,  /*  64.. 71 */
    0x155, 0x07f, 0x1fd, 0x17d, 0x0d7, 0x0bb, 0x0dd, 0x0ab,  /*  72.. 79 */
    0x0d5, 0x1dd, 0x0af, 0x06f, 0x06d, 0x157, 0x1b5, 0x15d,  /*  80.. 87 */
    0x175, 0x17b, 0x2ad, 0x1f7, 0x1ef, 0x1fb, 0x2bf, 0x16d,  /*  88.. 95 */
    0x2df, 0x00b, 0x05f, 0x02f, 0x02d, 0x003, 0x03d, 0x05b,  /*  96..103 */
    0x02b, 0x00d, 0x1eb, 0x0bf, 0x01b, 0x03b, 0x00f, 0x007,  /* 104..111 */
    0x03f, 0x1bf, 0x015, 0x017, 0x005, 0x037, 0x07b, 0x06b,  /* 112..119 */
    0x0df, 0x05d, 0x1d5, 0x2b7, 0x1bb, 0x2b5, 0x2d7, 0x3b5,  /* 120..127 */
};
static inline uint16_t vc_bits(int c) { return VC_TAB[c & 127]; }
static inline int vc_len(uint16_t code) { int n = 0; while (code) { n++; code >>= 1; } return n; }
static int vc_char(uint32_t code)
{
    if (!code || code > 0x3ff) return -1;
    for (int i = 0; i < 128; i++) if (VC_TAB[i] == code) return i;
    return -1;
}
#endif
