/* BillyBEAST APRS parser test: frames as hex (one per line, no FCS; beast_atest -x) -> decoded fields.
 *   beast_decode [-n] [-d BEASTDEV.TXT] < frames.hex
 *   default: human-readable (the app's raw-packet page draft); -n: one normalised line per frame for compare.py
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../aprs_parse.h"

static void latlon(char *o, int32_t v, int lat)
{
    char h = lat ? (v < 0 ? 'S' : 'N') : (v < 0 ? 'W' : 'E'); if (v < 0) v = -v;
    int d = v / 1000000; double m = (v - d * 1000000) * 60.0 / 1e6;
    sprintf(o, lat ? "%c %02d %07.4f" : "%c %03d %07.4f", h, d, m);
}
int main(int argc, char **argv)
{
    int norm = 0; struct aprs_devtab dt = { 0, 0 };
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-n")) norm = 1;
        else if (!strcmp(argv[i], "-d")) { FILE *f = fopen(argv[++i], "rb"); static char b[64000]; dt.len = (int)fread(b, 1, sizeof b, f); dt.txt = b; fclose(f); }
    }
    char line[4096]; int idx = 0;
    while (fgets(line, sizeof line, stdin)) {
        uint8_t fr[400]; int n = 0; char *p = line;
        while (*p && n < 400) { while (*p == ' ') p++; if (!p[0] || p[0] == '\n') break; fr[n++] = (uint8_t)strtoul(p, &p, 16); }
        struct aprs_pkt k; idx++;
        if (!aprs_parse(fr, n, &k)) { printf(norm ? "%d|notui\n" : "%d: not an APRS UI frame\n", idx); continue; }
        int dl = 0; const char *dev = aprs_dev_lookup(&dt, &k, &dl);
        char la[24] = "", lo[24] = "";
        if (k.has_pos) { latlon(la, k.lat, 1); latlon(lo, k.lon, 0); }
        if (norm) {
            printf("%d|%s|%s|%s|", idx, aprs_type_name[k.type], la, lo);
            if (k.has_speed) printf("%.0f", k.speed_kmh); printf("|");
            if (k.has_course) printf("%d", k.course); printf("|");
            if (k.has_alt) printf("%d", k.alt_m); printf("|%c%c|%.*s|", k.symtab ? k.symtab : '-', k.sym ? k.sym : '-', dl, dev ? dev : "");
            if (k.mice_msg >= 0) printf("%s", k.mice_msg < 8 ? aprs_mice_msg[k.mice_msg] : "Custom");
            printf("|%s\n", k.name);
            continue;
        }
        printf("%d: %s>%s", idx, k.src.c, k.dst.c);
        for (int i = 0; i < k.nvia; i++) printf(",%s%s", k.via[i].c, k.via[i].h ? "*" : "");
        printf("  [%s%s] heard %s\n", aprs_type_name[k.type], k.third ? ", third-party" : "", k.heard < 0 ? "direct" : k.via[k.heard].c);
        if (dev) printf("    device: %.*s\n", dl, dev);
        if (k.has_pos) printf("    %s, %s  symbol %c%c%s%s\n", la, lo, k.symtab, k.sym, k.compressed ? "  (compressed)" : "", k.ambig ? "  (ambiguous)" : "");
        if (k.has_speed || k.has_course || k.has_alt) {
            printf("   ");
            if (k.has_speed) printf(" %.0f km/h", k.speed_kmh); if (k.has_course) printf(" course %d", k.course);
            if (k.has_alt) printf(" alt %d m", k.alt_m); printf("\n");
        }
        if (k.mice_msg >= 0) printf("    Mic-E: %s\n", k.mice_msg < 8 ? aprs_mice_msg[k.mice_msg] : "Custom");
        if (k.has_phg) printf("    PHG %d%d%d%d\n", k.phg_p, k.phg_h, k.phg_g, k.phg_d);
        if (k.name[0]) printf("    %s: %s%s\n", k.type == AT_MSG || k.type == AT_ACK || k.type == AT_REJ || k.type == AT_BULLETIN ? "to" : "name", k.name, k.killed ? " (killed)" : "");
        if (k.msgno[0]) printf("    msg no %s%s%s\n", k.msgno, k.ackno[0] ? ", reply-ack " : "", k.ackno);
        if (k.tstamp[0]) printf("    time %s\n", k.tstamp);
        if (k.grid[0]) printf("    grid %s\n", k.grid);
        if (k.has_wx) printf("    wx: wind %d deg %d mph gust %d, temp %d F, hum %d, rain 1h %d, baro %.1f\n", k.wx.wdir, k.wx.wspd_mph, k.wx.gust_mph, k.wx.temp_f, k.wx.hum, k.wx.rain1h, k.wx.baro / 10.0);
        if (k.textlen > 0) { printf("    text: "); for (int i = 0; i < k.textlen; i++) putchar(k.text[i] >= 32 && k.text[i] < 127 ? k.text[i] : '.'); printf("\n"); }
    }
    return 0;
}
