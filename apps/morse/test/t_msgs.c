/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * MORSE's screen texts fit (emulator check 2026-12-25): each line(y, "label", ...) label in the label column (x 6 to
 * 62: 7 characters; "playing:" ran into "listen and type ..."), each say("...") of ../morse.c on the 480 px status line
 * (59 characters from x 4; "v1.0" in front of the start line). */
#include <stdio.h>
#include <string.h>

static int lit(const char *p, const char **s)                 /* the literal starting at p (a '"'): its length    */
{
    const char *q = strchr(p + 1, '"'); *s = p + 1; return q ? (int)(q - p - 1) : -1;
}
int main(void)
{
    FILE *f = fopen("../morse.c", "r"); if (!f) { printf("FAIL ../morse.c\n"); return 1; }
    char l[1024]; int fails = 0, nl = 0, ns = 0;
    while (fgets(l, sizeof l, f)) {
        for (char *p = l; (p = strstr(p, "line(")) != 0; p += 5) {            /* line(NN, "label" or line(NN, x ? "a" : "b" */
            if (p > l && (p[-1] == '_' || (p[-1] >= 'a' && p[-1] <= 'z'))) continue;
            char *c = strchr(p, ','); if (!c) continue;
            char *e = strchr(c + 1, ','); if (!e) continue;               /* the label argument: up to the next comma */
            for (char *q = c; q < e; ) {
                q = strchr(q, '"'); if (!q || q >= e) break;
                const char *s; int k = lit(q, &s); if (k < 0) break;
                nl++; if (k > 7) { printf("FAIL label %d > 7: \"%.*s\"\n", k, k, s); fails++; }
                q += k + 2;
            }
        }
        char *sp = strstr(l, "say(");
        if (sp && !strstr(l, "static void say")) {
            int extra = strstr(sp, "\"v\" VERSION") ? 4 : 0;
            for (char *q = sp; (q = strchr(q, '"')) != 0; ) {
                const char *s; int k = lit(q, &s); if (k < 0) break;
                if (k > 2) { ns++; if (k + extra > 59) { printf("FAIL status line %d > 59: \"%.*s\"\n", k + extra, k, s); fails++; } }
                q += k + 2;
            }
        }
    }
    fclose(f);
    if (nl < 4 || ns < 5) { printf("FAIL found %d labels, %d messages\n", nl, ns); fails++; }
    printf("t_msgs: %d labels, %d MORSE messages checked, %s\n", nl, ns, fails ? "FAILED" : "PASS");
    return fails != 0;
}
