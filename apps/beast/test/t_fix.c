#include <stdio.h>
#include <string.h>
#include "../afsk1200.h"
int main(void)
{
    uint8_t f[64]; const char *d = "APRS  ", *s = "N0CALL"; int n = 0;
    for (int i = 0; i < 6; i++) f[n++] = (uint8_t)(d[i] << 1); f[n++] = 0x60;
    for (int i = 0; i < 6; i++) f[n++] = (uint8_t)(s[i] << 1); f[n++] = 0x61;
    f[n++] = 0x03; f[n++] = 0xf0; const char *info = "!3443.00N/08635.00W>test"; memcpy(f + n, info, strlen(info)); n += (int)strlen(info);
    uint16_t c = bm_crc_reg(f, n) ^ 0xffff; f[n++] = (uint8_t)c; f[n++] = (uint8_t)(c >> 8);
    printf("good residue %04x (want f0b8 -> 0): %04x, sane %d\n", bm_crc_reg(f, n), bm_crc_reg(f, n) ^ 0xf0b8, bm_ax25_sane(f, n - 2));
    int ok = 0, tot = 0;
    for (int k = 0; k < n * 8; k++) { uint8_t g[64]; memcpy(g, f, n); g[k >> 3] ^= (uint8_t)(1 << (k & 7)); tot++;
        if (bm_fix1(g, n) && !memcmp(g, f, n)) ok++; }
    int ok2 = 0, tot2 = 0;
    for (int k = 0; k + 1 < n * 8; k++) { uint8_t g[64]; memcpy(g, f, n); g[k >> 3] ^= (uint8_t)(1 << (k & 7)); g[(k+1) >> 3] ^= (uint8_t)(1 << ((k+1) & 7)); tot2++;
        if (bm_fix1(g, n) && !memcmp(g, f, n)) ok2++; }
    printf("single-bit repair: %d / %d, adjacent pairs: %d / %d\n", ok, tot, ok2, tot2); return ok != tot || ok2 != tot2;
}
