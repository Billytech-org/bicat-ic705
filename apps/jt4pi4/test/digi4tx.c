/* digi4tx - host test of the JT4 / PI4 encoders against tests/golden/{jt4,pi4}/tx/tx_expected.json.
 *   digi4tx jt4|pi4 < lines   (lines: "M <message>", "B <call>|<locator>", "W <file.raw> <args>")  -> checker JSON
 *   W lines write raw s16 audio: jt4 "W f.raw TEXT|SUB|F0"; pi4 "W f.raw MSG|CALL|LOC|CARRIER"
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/jt4_msg.h"
#include "../../common/pi4_msg.h"
#include "../../common/fsk4_tx.h"

static void jstr(const char *s) { putchar('"'); for (; *s; s++) { if (*s == '"' || *s == '\\') putchar('\\'); putchar(*s); } putchar('"'); }
static void tones_or_err(int r, const uint8_t *t, int n)
{
    if (r) { printf("{\"error\": %d}", r); return; }
    putchar('"'); for (int i = 0; i < n; i++) putchar('0' + t[i]); putchar('"');
}
static char *split(char *s, char **rest) { char *b = strchr(s, '|'); if (b) { *b = 0; *rest = b + 1; } else *rest = s + strlen(s); return s; }

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    int jt4 = !strcmp(argv[1], "jt4");
    char line[256]; int nm = 0, nb = 0;
    static char bt[64][128];
    printf("{\"app\": \"%s\", \"messages\": [", argv[1]);
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == 'M') {
            const char *m = line + 2; uint8_t d[9], t[JT4_NSYM];
            printf("%s{\"msg\": ", nm++ ? ", " : ""); jstr(m);
            if (jt4) {
                int r = jt4_pack_free(m, d); if (!r) jt4_tones(d, t);
                printf(", \"free_text\": "); tones_or_err(r, t, JT4_NSYM);
                r = jt4_pack_std(m, d); if (!r) jt4_tones(d, t);
                printf(", \"standard\": "); tones_or_err(r, t, JT4_NSYM);
                char u[32]; if (!r && (jt4_unpack(d, u) || strcmp(u, m))) fprintf(stderr, "unpack mismatch: '%s' -> '%s'\n", m, u);
            } else {
                int r = pi4_pack(m, d, 1); if (!r) pi4_tones(d, t);
                printf(", \"beacon_encoder\": "); tones_or_err(r, t, PI4_NSYM);
                r = pi4_pack(m, d, 0); if (!r) pi4_tones(d, t);
                printf(", \"decoder_reference_encoder\": "); tones_or_err(r, t, PI4_NSYM);
            }
            putchar('}');
        } else if (line[0] == 'B' && nb < 64) {
            char *rest, *call = split(line + 2, &rest), out[16];
            int r = jt4_beacon_text(call, rest, out);
            if (r) sprintf(out, "ERR %d", r);
            snprintf(bt[nb++], sizeof bt[0], "{\"call\": \"%s\", \"loc\": \"%s\", \"text\": \"%s\"}", call, rest, out);
        } else if (line[0] == 'W') {
            char *sp = strchr(line + 2, ' '); if (!sp) continue; *sp = 0;
            FILE *f = fopen(line + 2, "wb"); if (!f) continue;
            struct fsk4_tx T; uint8_t d[9], t[JT4_NSYM]; char *rest, *a = split(sp + 1, &rest), *b, *c;
            if (jt4) { int std; jt4_pack_any(a, d, &std); jt4_tones(d, t); b = split(rest, &rest); fsk4_init_jt4(&T, t, (float)atof(rest), b[0] - 'A'); }
            else { pi4_pack(a, d, 1); pi4_tones(d, t); b = split(rest, &rest); c = split(rest, &rest); fsk4_init_pi4(&T, t, (float)atof(rest), b, c, 1); }
            int16_t buf[1000]; int n;
            while ((n = fsk4_audio(&T, buf, 1000)) > 0) fwrite(buf, 2, (size_t)n, f);
            fclose(f);
        }
    }
    printf("]");
    if (nb) { printf(", \"beacon_text\": ["); for (int i = 0; i < nb; i++) printf("%s%s", i ? ", " : "", bt[i]); printf("]"); }
    printf("}\n");
    return 0;
}
