/* BEAST.CFG with every key at its longest value must fit cfg_load's 1023-byte read (spec 2.1). Keys 0-37 of
 * beast.c SKEY (37 ssid since the site wizard) plus the 5 keys cfg_load reads outside the table. Update both lists with SKEY.
 * Lines are written "key=value\r\n" (cfg_save), so each costs strlen(key) + 1 + vmax + 2. vmax is the longest value
 * cfg_set accepts / cfg_get prints: string buffers minus the NUL, numbers by their accepted range. */
#include <stdio.h>
#include <string.h>
static const struct { const char *k; int vmax; } K[] = {
    { "symbol", 2 }, { "comment", 43 }, { "path", 39 }, { "beacon", 1 }, { "interval", 10 /* no upper bound; pu() of uint32 */ }, { "compressed", 1 },
    { "txdelay", 4 }, { "email", 9 }, { "winlink", 9 }, { "ant", 3 }, { "voice", 1 }, { "status", 43 }, { "statint", 4 },
    { "home", 22 /* -90.000000,-180.000000 */ }, { "alert", 1 }, { "prox", 4 }, { "query", 1 }, { "digi", 1 }, { "objsym", 2 }, { "ppath", 1 },
    { "decay", 1 }, { "range", 4 }, { "freq", 43 }, { "busy", 5 },
    { "is", 1 }, { "isserver", 39 }, { "passcode", 5 }, { "isrange", 3 }, { "igate", 1 }, { "sbfast", 3 }, { "sbslow", 3 },
    { "sbfrate", 4 }, { "sbsrate", 4 }, { "sbturn", 3 }, { "sbslope", 3 }, { "sbttime", 3 }, { "igtx", 1 }, { "ssid", 2 },
    { "maplayer", 1 }, { "roads", 1 }, { "mapms", 1 }, { "symbols", 1 }, { "trail", 3 },
};
int main(void)
{
    int n = 0; for (unsigned i = 0; i < sizeof K / sizeof K[0]; i++) n += (int)strlen(K[i].k) + 1 + K[i].vmax + 2;
    printf("BEAST.CFG worst case: %d bytes of 1023\n", n);
    if (n > 1023 - 200) { printf("t_cfgsize: FAILED (keep 200 bytes for the owner's own comment lines)\n"); return 1; }
    printf("t_cfgsize: OK\n"); return 0;
}
