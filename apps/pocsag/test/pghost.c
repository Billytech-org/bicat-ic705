/* host: ../../common/pocsag.h on a WAV (24 kHz mono)   pghost in.wav */
#include <stdio.h>
#include <stdlib.h>
#include "../../common/pocsag.h"
static void cb(void *c, int baud, uint32_t ric, int func, const char *t) { (void)c; printf("%4d Bd  RIC %7u  F%d  %s\n", baud, ric, func, t); }
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 44, SEEK_SET);
    int16_t *x = malloc(n); size_t ns = fread(x, 2, (n - 44) / 2, f); fclose(f);
    static struct pocsag P; pocsag_init(&P, 24000, cb, 0);
    for (size_t i = 0; i < ns; i += 256) pocsag_feed(&P, x + i, ns - i < 256 ? (int)(ns - i) : 256);
    pocsag_end(&P); printf("messages %u codewords %u corrected %u\n", P.msgs, P.cws, P.fixed);
    return 0;
}
