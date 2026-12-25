/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * tf_wrap / tf_rest (apps/common/txtfmt.h) and SAT's status messages: each say("...") of ../sat.c and the start line
 * must fit the left panel's two lines of 28 characters (emulator check 2026-12-25: the 36- and 53-character messages
 * ran under the RX line of the right panel). */
#include <stdio.h>
#include <string.h>
#include "../../common/txtfmt.h"

static int fails;
static void eq(const char *s, int w, const char *l1, const char *rest)
{
    int n = tf_wrap(s, w); const char *r = tf_rest(s, n);
    if ((int)strlen(l1) != n || strncmp(s, l1, n) || strcmp(r, rest)) { printf("FAIL wrap(\"%s\", %d): \"%.*s\" | \"%s\"\n", s, w, n, s, r); fails++; }
}
static int lines(const char *s, int w) { int k = 0; while (*s) { s = tf_rest(s, tf_wrap(s, w)); k++; } return k; }

int main(void)
{
    eq("short", 28, "short", "");
    eq("exactly twenty-eight chars!!", 28, "exactly twenty-eight chars!!", "");
    eq("TRACK on: set the mode yourself (FM / USB / LSB / CW)", 28, "TRACK on: set the mode", "yourself (FM / USB / LSB / CW)");  /* the old text: 3 lines */
    eq("abcdefghij klm", 10, "abcdefghij", "klm");                 /* break exactly at the space */
    eq("abcdefghijklmnop", 10, "abcdefghij", "klmnop");            /* no space: cut */
    eq("", 10, "", "");
    /* every say("...") of sat.c */
    FILE *f = fopen("../sat.c", "r"); if (!f) { printf("FAIL ../sat.c\n"); return 1; }
    char line[1024]; int n = 0;
    while (fgets(line, sizeof line, f)) {
        for (char *p = line; (p = strstr(p, "\"")) != 0; ) {
            char *q = strchr(p + 1, '"'); if (!q) break;
            char m[256]; int k = (int)(q - p - 1); if (k > 255) k = 255; memcpy(m, p + 1, k); m[k] = 0;
            if (strstr(line, "say(") && k > 0 && strchr(m, ' ')) {
                n++;
                if (lines(m, 28) > 2) { printf("FAIL message longer than 2 x 28: \"%s\"\n", m); fails++; }
            }
            p = q + 1;
        }
    }
    fclose(f);
    if (lines("v1.0: 24 satellites, 999 TLE sets read", 28) > 2) { printf("FAIL start line\n"); fails++; }
    if (n < 6) { printf("FAIL only %d messages found in sat.c\n", n); fails++; }
    printf("t_wrap: %d SAT messages checked, %s\n", n, fails ? "FAILED" : "PASS");
    return fails != 0;
}
