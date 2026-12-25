/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * FOX's screen texts fit (emulator check 2026-12-25): every say("...") of ../fox.c on the one 480 px status line
 * (59 characters of 8 px from x 4), the chart header left of "heading" (x 250, from x 6: 30 characters). The start
 * line and the SWEEP hint were 60 and 67 characters, the header ran into "heading 0". */
#include <stdio.h>
#include <string.h>

int main(void)
{
    FILE *f = fopen("../fox.c", "r"); if (!f) { printf("FAIL ../fox.c\n"); return 1; }
    char line[1024]; int n = 0, fails = 0, hdr = 0;
    while (fgets(line, sizeof line, f)) {
        int is_say = strstr(line, "say(") != 0, is_hdr = strstr(line, "gfx_text(&S, 6, 22, \"") != 0;
        for (char *p = line; (p = strchr(p, '"')) != 0; ) {
            char *q = strchr(p + 1, '"'); if (!q) break;
            int k = (int)(q - p - 1);
            if (is_say && k > 0 && memchr(p + 1, ' ', k)) {
                n++;
                int extra = strstr(line, "\"v\" VERSION") && p > strstr(line, "VERSION") ? 4 : 0;   /* "v1.0" in front */
                if (k + extra > 59) { printf("FAIL status line %d > 59: %.*s\n", k + extra, k, p + 1); fails++; }
            }
            if (is_hdr) { hdr = 1; if (k > 30) { printf("FAIL chart header %d > 30: %.*s\n", k, k, p + 1); fails++; } is_hdr = 0; }
            p = q + 1;
        }
    }
    fclose(f);
    if (n < 6 || !hdr) { printf("FAIL found %d messages, header %d\n", n, hdr); fails++; }
    printf("t_msgs: %d FOX messages and the chart header checked, %s\n", n, fails ? "FAILED" : "PASS");
    return fails != 0;
}
