/* compat.sh helper: the raw TX samples of one mode for the 320 x 256 test picture, built against whichever
 * sstv_tx.h is first on the include path (the current one, or SSTV 0.4's from git).  compat_dump MODE OUT.raw */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "sstv_tx.h"
static uint8_t pic[256][320 * 3]; static int16_t *out; static long n; static double ph, carry;
static void tone(double hz, double ms) { double ns = ms * 8.0 + carry; long k = (long)ns; carry = ns - k; for (long i = 0; i < k; i++) { out[n++] = (int16_t)(sin(ph) * 16000); ph += 2 * M_PI * hz / 8000; } }
static const uint8_t *line(int y) { return pic[y < 0 ? 0 : y > 255 ? 255 : y]; }
int main(int argc, char **argv)
{
    (void)argc;
    for (int y = 0; y < 256; y++) for (int x = 0; x < 320; x++) for (int c = 0; c < 3; c++) pic[y][x * 3 + c] = (uint8_t)((x * 7 + y * 3 + c * 85) ^ (x * y));
    out = malloc(8000L * 300 * 2);
    struct sstv_tx_cb cb = { tone, line, 0 }; sstv_tx_send(atoi(argv[1]), &cb);
    FILE *f = fopen(argv[2], "wb"); fwrite(out, 2, (size_t)n, f); fclose(f);
    return 0;
}
