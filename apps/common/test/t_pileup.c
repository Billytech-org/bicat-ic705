/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/pileup.h (where the DX listens).   cc -O1 -Wall -fsanitize=address,undefined -o t_pileup t_pileup.c */
#include <stdio.h>
#include "../pileup.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define NEAR(a, b) (pu__abs((a) - (b)) < 1.0f)

int main(void)
{
    struct pu P; struct pu_res r; uint32_t t = 1000;
    CHECK(pu_is_report("5NN") && pu_is_report("599") && pu_is_report("TU5NN") && !pu_is_report("N0ABC") && !pu_is_report("73"), "words");
    /* going up: the manual's example in tone Hz (dial 7026.00, pitch 600: 7027.40 = 2000 Hz is too high for the IC-705's
     * filter, so tones 400 / 1500 Hz: +1100 Hz) */
    pu_init(&P); pu_dx(&P, 600, t);
    CHECK(!pu_report(&P, 605, t), "the DX's own report");
    pu_report(&P, 400, t += 15000); pu_report(&P, 1500, t += 15000);
    pu_predict(&P, &r);
    CHECK(r.pattern == PU_UP && NEAR(r.prev, 400) && NEAR(r.last, 1500) && NEAR(r.next, 2600), "up: %d %.0f %.0f %.0f", r.pattern, r.prev, r.last, r.next);
    /* the DX's tone learnt late (his "UP" after his first report): his report already taken goes */
    pu_init(&P); pu_report(&P, 452, t); pu_report(&P, 1000, t += 9000); pu_dx(&P, 450, t);
    CHECK(P.n == 1 && NEAR(P.hz[0], 1000), "late DX %d", P.n);
    pu_init(&P); pu_dx(&P, 600, t); pu_report(&P, 400, t += 15000); pu_report(&P, 1500, t += 15000);
    /* the same caller again (a repeat, 10 Hz off) is not a new frequency */
    CHECK(!pu_report(&P, 1510, t += 5000), "same caller");
    /* going down */
    pu_init(&P); pu_report(&P, 2000, t); pu_report(&P, 1700, t += 12000); pu_report(&P, 1420, t += 12000);
    pu_predict(&P, &r);
    CHECK(r.pattern == PU_DOWN && NEAR(r.next, 1130), "down: %d %.0f", r.pattern, r.next);
    /* fixed */
    pu_init(&P); pu_report(&P, 900, t); pu_report(&P, 930, t += 30000); pu_report(&P, 905, t += 30000);
    pu_predict(&P, &r);
    CHECK(r.pattern == PU_FIX && NEAR(r.next, 905), "fixed: %d %.0f", r.pattern, r.next);
    /* back and forth between 800 and 1600: going up, the next step would leave the range -> turns */
    pu_init(&P);
    float f[] = { 800, 1200, 1600, 1200, 800, 1200, 1600 };
    for (int i = 0; i < 7; i++) pu_report(&P, f[i], t += 10000);
    pu_predict(&P, &r);
    CHECK(r.pattern == PU_BACK && NEAR(r.next, 1200), "back and forth: %d %.0f", r.pattern, r.next);
    /* one report: no pattern yet, next = last */
    pu_init(&P); pu_report(&P, 1000, t); pu_predict(&P, &r);
    CHECK(r.n == 1 && r.pattern == PU_NONE && NEAR(r.next, 1000), "one");
    /* old reports are forgotten */
    pu_init(&P); pu_report(&P, 1000, t); pu_report(&P, 1400, t + PU_AGE + 5000); pu_predict(&P, &r);
    CHECK(r.n == 1, "age %d", r.n);
    printf("t_pileup: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
