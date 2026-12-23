/* beastcfg.h - BEAST.CFG text rules, without app state (host test: test/t_cfgsave.c): the key reader, the beacon
 * clamp, the save rewrite (never more than cfg_load reads) and the APRS call with the ssid= key.
 * SPDX-License-Identifier: MIT */
#ifndef BEAST_CFG_H
#define BEAST_CFG_H
#define BC_MAX 1023                                       /* cfg_load reads this much; a save never writes more  */
/* value of key k ("k=value", the key at the start of a line; the first such line counts) into out (on bytes) */
static int bc_kv(const char *b, int n, const char *k, char *out, int on)
{
    for (int i = 0; i < n; ) {
        int e = i; while (e < n && b[e] != '\n') e++;
        int j = 0; while (k[j] && i + j < e && b[i + j] == k[j]) j++;
        if (!k[j] && i + j < e && b[i + j] == '=') { int o = 0; for (int q = i + j + 1; q < e && b[q] != '\r' && o < on - 1; q++) out[o++] = b[q]; out[o] = 0; return 1; }
        i = e + 1;
    }
    return 0;
}
static int bc_beacon(int v) { return v < 0 ? 0 : v > 2 ? 2 : v; }   /* beacon= 0 off, 1 fixed, 2 smart; was atoi % 3 */
static int bc_pre(const char *l, int e, const char *p) { int j = 0; while (p[j] && j < e && l[j] == p[j]) j++; return !p[j]; }
/* lines the save writes again after the keys (cfg_extra): maplayer= roads= trail= symbols= (mapl: any maplayer line) */
static int bc_regen(const char *l, int e) { return bc_pre(l, e, "mapl") || bc_pre(l, e, "roads=") || bc_pre(l, e, "trail=") || bc_pre(l, e, "symbols="); }
static int bc_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int bc_cat(char *out, int o, int max, const char *s, int n)   /* append n bytes; -1 stays -1, or past max */
{
    if (o < 0 || o + n > max) return -1;
    for (int j = 0; j < n; j++) out[o + j] = s[j];
    return o + n;
}
static int bc_line(char *out, int o, int max, const char *k, const char *w)   /* "k=w\r\n" */
{
    o = bc_cat(out, o, max, k, bc_len(k)); o = bc_cat(out, o, max, "=", 1); o = bc_cat(out, o, max, w, bc_len(w));
    return bc_cat(out, o, max, "\r\n", 2);
}
/* the saved file: the old lines in their order (a SETTINGS key gets its value, a repeated one is dropped, the
 * regenerated lines and empty lines are dropped, comments only with comments=1), the keys the file did not have, then
 * extra (ex bytes, CRLF lines). Returns the length, or -1 when it would pass max. */
static int bc_build(const char *in, int n, char *out, int max, const char *const *keys, int nk, char *(*val)(int, char *),
                    const char *extra, int ex, int comments)
{
    int o = 0; unsigned char done[48]; char v[48];
    if (nk < 0 || nk > (int)sizeof done) return -1;              /* done[] has room for 48 keys                    */
    for (int i = 0; i < nk; i++) done[i] = 0;
    for (int a = 0; a < n; ) {
        int e = a; while (e < n && in[e] != '\n') e++;
        int le = e; if (le > a && in[le - 1] == '\r') le--;
        int hit = -1;
        for (int i = 0; i < nk && hit < 0; i++) { int j = 0; const char *k = keys[i]; while (k[j] && a + j < le && in[a + j] == k[j]) j++; if (!k[j] && a + j < le && in[a + j] == '=') hit = i; }
        if (hit >= 0) { if (!done[hit]) { o = bc_line(out, o, max, keys[hit], val(hit, v)); done[hit] = 1; } }
        else if (le > a && !bc_regen(in + a, le - a) && (comments || in[a] != '#')) { o = bc_cat(out, o, max, in + a, le - a); o = bc_cat(out, o, max, "\r\n", 2); }
        a = e + 1;
    }
    for (int i = 0; i < nk; i++) if (!done[i]) o = bc_line(out, o, max, keys[i], val(i, v));
    return bc_cat(out, o, max, extra, ex);
}
/* the file to save: with the comment lines, else without them (as LAUNCH's SETTINGS does); -1 = "BEAST.CFG full" */
static int bc_save_text(const char *in, int n, char *out, const char *const *keys, int nk, char *(*val)(int, char *), const char *extra, int ex)
{
    int o = bc_build(in, n, out, BC_MAX, keys, nk, val, extra, ex, 1);
    return o >= 0 ? o : bc_build(in, n, out, BC_MAX, keys, nk, val, extra, ex, 0);
}
/* the call BEAST sends: @MYCALL as it is when ssid < 1 (blank or 0: none, so "N0TEST-9" keeps working) or when it has
 * a '/' (N0TEST/P, VE3/N0TEST: no SSID; the wizard refuses ssid= with such a call), else its base (up to a '-', at most
 * the 6 characters of an AX.25 address) with "-ssid" (1..15); cut to fit on bytes */
static void bc_call(char *out, int on, const char *call, int ssid)
{
    int i = 0, slash = 0;
    for (int j = 0; call[j]; j++) if (call[j] == '/') slash = 1;
    if (ssid < 1 || ssid > 15 || slash) { for (; call[i] && i < on - 1; i++) out[i] = call[i]; out[i] = 0; return; }
    int room = on - 1 - (ssid >= 10 ? 3 : 2); if (room > 6) room = 6;
    for (; call[i] && call[i] != '-' && i < room; i++) out[i] = call[i];
    if (!i) { out[0] = 0; return; }                       /* no call: still none                                   */
    out[i++] = '-'; if (ssid >= 10) out[i++] = '1'; out[i++] = (char)('0' + ssid % 10); out[i] = 0;
}
#endif
