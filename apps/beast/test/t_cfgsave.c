/* beastcfg.h: the BEAST.CFG save never repeats symbols= (the reader takes the first, so the SYM choice was lost),
 * never writes more than cfg_load reads (1,023 B; comment lines go first), beacon= is clamped, ssid= makes the call. */
#include <stdio.h>
#include <string.h>
#include "../beastcfg.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static const char *const KEYS[3] = { "symbol", "comment", "beacon" };
static char VAL[3][48] = { "/>", "BillyBEAST", "0" };
static char *val(int i, char *o) { strcpy(o, VAL[i]); return o; }
static int count(const char *h, int n, const char *k) { int c = 0, kl = (int)strlen(k); for (int i = 0; i + kl <= n; i++) if ((i == 0 || h[i - 1] == '\n') && !memcmp(h + i, k, (size_t)kl)) c++; return c; }
int main(void)
{
    static char out[2048], in[2048]; char v[48];
    /* 1. starter card: symbols=1 in the file, the user picked SYM: APRS.FI (2) */
    const char *st = "# starter\r\nsymbol=/>\r\nsymbols=1\r\nmapms=1\r\n";
    const char *ex = "maplayer=0\r\nroads=0\r\ntrail=3\r\nsymbols=2\r\n";
    int o = bc_save_text(st, (int)strlen(st), out, KEYS, 3, val, ex, (int)strlen(ex));
    CHECK(o > 0 && count(out, o, "symbols=") == 1, "one symbols= line (%d)", count(out, o, "symbols="));
    CHECK(bc_kv(out, o, "symbols", v, 8) && !strcmp(v, "2"), "the reader sees the new SYM choice (%s)", v);
    CHECK(count(out, o, "mapms=") == 1 && count(out, o, "# starter") == 1, "unknown and comment lines kept");
    /* 2. save twice: same text (no growth) */
    memcpy(in, out, (size_t)o); int o2 = bc_save_text(in, o, out, KEYS, 3, val, ex, (int)strlen(ex));
    CHECK(o2 == o && !memcmp(in, out, (size_t)o), "a second save writes the same file (%d -> %d)", o, o2);
    /* 3. the owner's long comments: comment lines dropped, never over 1,023 B */
    int n = 0; for (int k = 0; k < 16; k++) n += sprintf(in + n, "# comment line %02d of the owner, long enough to matter in the end\r\n", k);
    n += sprintf(in + n, "symbol=/-\r\nzz=kept\r\n");
    o = bc_save_text(in, n, out, KEYS, 3, val, ex, (int)strlen(ex));
    CHECK(o > 0 && o <= BC_MAX, "saved within 1,023 B (%d of input %d)", o, n);
    CHECK(count(out, o, "#") == 0 && count(out, o, "zz=kept") == 1, "comments dropped first, other lines kept");
    /* 4. still too long without comments: refused */
    n = 0; for (int k = 0; k < 20; k++) n += sprintf(in + n, "unknown%02d=an unknown key the save keeps, long enough to fill the file\r\n", k);
    CHECK(bc_save_text(in, n, out, KEYS, 3, val, ex, (int)strlen(ex)) == -1, "over 1,023 B without comments: -1 (BEAST.CFG full)");
    /* 5. repeated key: the first value is the one replaced, the second line dropped */
    const char *dup = "beacon=2\r\nbeacon=1\r\n"; strcpy(VAL[2], "1");
    o = bc_save_text(dup, (int)strlen(dup), out, KEYS, 3, val, "", 0);
    CHECK(count(out, o, "beacon=") == 1 && bc_kv(out, o, "beacon", v, 8) && !strcmp(v, "1"), "one beacon= line");
    /* 6. beacon clamp */
    CHECK(bc_beacon(-1) == 0 && bc_beacon(0) == 0 && bc_beacon(2) == 2 && bc_beacon(3) == 2 && bc_beacon(7) == 2, "beacon 0..2");
    /* 7. ssid= */
    char c[10];
    bc_call(c, sizeof c, "N0TEST", 10); CHECK(!strcmp(c, "N0TEST-10"), "N0TEST + 10 (%s)", c);
    bc_call(c, sizeof c, "N0TEST", 7); CHECK(!strcmp(c, "N0TEST-7"), "N0TEST + 7 (%s)", c);
    bc_call(c, sizeof c, "N0TEST-9", 10); CHECK(!strcmp(c, "N0TEST-10"), "ssid= replaces the call's own SSID (%s)", c);
    bc_call(c, sizeof c, "N0TEST-9", -1); CHECK(!strcmp(c, "N0TEST-9"), "blank: the call as it is (%s)", c);
    bc_call(c, sizeof c, "N0TEST-9", 0); CHECK(!strcmp(c, "N0TEST-9"), "0: the call as it is (%s)", c);
    bc_call(c, sizeof c, "", 10); CHECK(!c[0], "no call stays no call");
    bc_call(c, sizeof c, "N0TESTXYZW", -1); CHECK(!strcmp(c, "N0TESTXYZ"), "blank: 9 characters as before (%s)", c);
    bc_call(c, sizeof c, "N0TEST", -1); CHECK(!strcmp(c, "N0TEST"), "blank: no SSID added (%s)", c);
    bc_call(c, sizeof c, "N0TEST", 0); CHECK(!strcmp(c, "N0TEST"), "0: no SSID added (%s)", c);
    bc_call(c, sizeof c, "N0TEST-3", 5); CHECK(!strcmp(c, "N0TEST-5"), "one-digit ssid= replaces the call's own SSID (%s)", c);
    bc_call(c, sizeof c, "N0TESTX", 5); CHECK(!strcmp(c, "N0TEST-5"), "base cut to 6 for a one-digit SSID too (%s)", c);
    bc_call(c, sizeof c, "N0TESTX", 12); CHECK(!strcmp(c, "N0TEST-12"), "base cut to 6 for a two-digit SSID (%s)", c);
    /* a call with '/' (portable, foreign prefix) gets no SSID: the call as it is */
    bc_call(c, sizeof c, "N0TEST/P", 5); CHECK(!strcmp(c, "N0TEST/P"), "N0TEST/P + 5: unchanged (%s)", c);
    bc_call(c, sizeof c, "N0TEST/P", 12); CHECK(!strcmp(c, "N0TEST/P"), "N0TEST/P + 12: unchanged (%s)", c);
    bc_call(c, sizeof c, "VE3/N0TE", 5); CHECK(!strcmp(c, "VE3/N0TE"), "VE3/N0TE + 5: unchanged (%s)", c);
    bc_call(c, sizeof c, "VE3/N0TEST", 5); CHECK(!strcmp(c, "VE3/N0TES"), "VE3/N0TEST + 5: unchanged, cut to the buffer (%s)", c);
    /* 8. bc_build takes at most 48 keys (done[48]): more is refused, not written past the array */
    { static const char *K49[49]; for (int i = 0; i < 49; i++) K49[i] = "symbol";
      CHECK(bc_build("", 0, out, BC_MAX, K49, 49, val, "", 0, 1) == -1, "49 keys: -1"); }
    printf("t_cfgsave: %s\n", fails ? "FAILED" : "OK");
    return fails != 0;
}
