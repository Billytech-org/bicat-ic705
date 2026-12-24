/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/md5.h against the test suite in RFC 1321 appendix A.5, plus split updates (the digest must
 * not depend on how the input is cut) and a long input (the length field past one block and past 2^16 bits).
 *   gcc -O1 -Wall -o t_md5 t_md5.c && ./t_md5          (exit 1 on a failure) */
#include <stdio.h>
#include <string.h>
#include "../md5.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void hex(const uint8_t d[16], char *o) { for (int i = 0; i < 16; i++) sprintf(o + 2 * i, "%02x", d[i]); }

int main(void)
{
    static const char *const V[7][2] = {                     /* RFC 1321 A.5 */
        { "", "d41d8cd98f00b204e9800998ecf8427e" },
        { "a", "0cc175b9c0f1b6a831c399e269772661" },
        { "abc", "900150983cd24fb0d6963f7d28e17f72" },
        { "message digest", "f96b697d7cb7938d525a2f31aaf161d0" },
        { "abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b" },
        { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f" },
        { "12345678901234567890123456789012345678901234567890123456789012345678901234567890", "57edf4a22be3c955ac49da2e2107b67a" },
    };
    for (int i = 0; i < 7; i++) {
        uint8_t d[16]; char h[33];
        md5((const uint8_t *)V[i][0], (uint32_t)strlen(V[i][0]), d); hex(d, h);
        CHECK(!strcmp(h, V[i][1]), "MD5(\"%s\") = %s, RFC 1321 says %s", V[i][0], h, V[i][1]);
        for (size_t cut = 0; cut <= strlen(V[i][0]); cut++) {   /* every split point gives the same digest */
            struct md5_ctx c; md5_init(&c);
            md5_update(&c, (const uint8_t *)V[i][0], (uint32_t)cut);
            md5_update(&c, (const uint8_t *)V[i][0] + cut, (uint32_t)(strlen(V[i][0]) - cut));
            uint8_t e[16]; md5_final(&c, e);
            CHECK(!memcmp(d, e, 16), "split at %zu of \"%s\"", cut, V[i][0]);
        }
    }
    /* 1,000,000 x 'a' (a widely published vector; also the length past 2^16 bits) */
    struct md5_ctx c; md5_init(&c); uint8_t blk[1000]; memset(blk, 'a', sizeof blk);
    for (int i = 0; i < 1000; i++) md5_update(&c, blk, sizeof blk);
    uint8_t d[16]; char h[33]; md5_final(&c, d); hex(d, h);
    CHECK(!strcmp(h, "7707d6ae4e027c70eea2a935c2296f21"), "MD5(10^6 x a) = %s", h);
    printf("t_md5: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
