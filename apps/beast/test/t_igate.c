/* igate.h: one case per rule of spec 2.4. Frames are built with aprs_tx.h's tx_frame (no FCS, h bits clear). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "../aprs_parse.h"
#include "../aprs_tx.h"
#include "../igate.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint8_t F[300]; static struct aprs_pkt K;
/* parse SRC>DST,PATH:info; hv = index of a via to mark as repeated (h bit), -1 none */
static void pk(const char *src, const char *dst, const char *path, const char *info, int hv)
{
    int n = tx_frame(F, sizeof F, src, dst, path, (const uint8_t *)info, (int)strlen(info));
    if (hv >= 0) F[14 + 7 * hv + 6] |= 0x80;
    if (!aprs_parse(F, n, &K)) { printf("parse failed: %s\n", info); fails++; }
}
int main(void)
{
    struct igate g; memset(&g, 0, sizeof g); uint32_t t = 1000;
    pk("N5ABC-9", "APRS", "WIDE1-1,WIDE2-1", "!3443.80N/08635.16W>test", -1);
    CHECK(ig_check(&g, &K, "N0TEST-10", 0, 1, t) == IG_OFF, "off");
    CHECK(ig_check(&g, &K, "N0CALL", 1, 1, t) == IG_NOCALL, "N0CALL refused");
    CHECK(ig_check(&g, &K, "N0CALL-10", 1, 1, t) == IG_NOCALL, "N0CALL-10 refused");
    CHECK(ig_check(&g, &K, "", 1, 1, t) == IG_NOCALL, "empty call refused");
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 0, t) == IG_UNVERIFIED, "unverified");
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_OK, "plain packet gated");
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_OK && g.gated == 0, "check does not record");
    ig_mark(&g, &K, t);
    CHECK(g.gated == 1, "mark counts");
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t + 29999) == IG_DUP && g.dups == 1, "duplicate inside 30 s");
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t + 30000) == IG_OK, "same packet after 30 s");
    const char *words[] = { "TCPIP", "TCPXX", "NOGATE", "RFONLY" };
    for (int i = 0; i < 4; i++) {
        char path[40]; snprintf(path, sizeof path, "WIDE1-1,%s", words[i]);
        pk("N5ABC-9", "APRS", path, ">status", -1);
        CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_PATH, "path word %s", words[i]);
    }
    pk("N5ABC-9", "APRS", "WIDE1-1", "}W1AW>APRS,TCPIP,N5ABC-9*:>hello", -1);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_THIRD, "third party");
    pk("N5ABC-9", "APRS", "WIDE1-1", "?APRS?", -1);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_QUERY, "query");
    pk("N0TEST-10", "APZBST", "WIDE1-1", ">own", -1);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_OWN, "own packet");
    pk("N5ABC-9", "APRS", "WIDE1-1", ">bad\rline", -1);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_BADINFO, "CR in info");
    pk("N5ABC-9", "APRS", "WIDE1-1", ">bad\nline", -1);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_BADINFO, "LF in info");
    pk("N5ABC-9", "APRS", "WIDE1-1", "}garbage", -1);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_THIRD, "}garbage");
    { uint8_t ni[] = { '>', 'a', 0, 'b' };
      int n2 = tx_frame(F, sizeof F, "N5ABC-9", "APRS", "WIDE1-1", ni, 4);
      if (!aprs_parse(F, n2, &K)) { printf("parse failed NUL\n"); fails++; }
      CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_BADINFO, "NUL in info"); }
    /* own call: case-insensitive, -0 == none */
    pk("N0TEST-10", "APRS", "WIDE1-1", ">own", -1);
    CHECK(ig_check(&g, &K, "n0test-10", 1, 1, t) == IG_OWN, "own call lower case");
    pk("N0TEST", "APRS", "WIDE1-1", ">own", -1);
    CHECK(ig_check(&g, &K, "N0TEST-0", 1, 1, t) == IG_OWN, "CALL-0 equals CALL");
    pk("N5ABC-9", "APRS", "WIDE1-1", ">x", -1);
    CHECK(ig_check(&g, &K, "n0call", 1, 1, t) == IG_NOCALL, "n0call refused");
    CHECK(ig_check(&g, &K, "N0CALL-0", 1, 1, t) == IG_NOCALL, "N0CALL-0 refused");
    CHECK(ig_check(&g, &K, "N0T:ST", 1, 1, t) == IG_NOCALL, "mycall with ':' refused");
    CHECK(ig_check(&g, &K, "TOOLONGCALL", 1, 1, t) == IG_NOCALL, "mycall too long refused");
    CHECK(ig_check(&g, &K, "n0test-16", 1, 1, t) == IG_NOCALL, "mycall ssid 16 refused");
    CHECK(ig_check(&g, &K, "n0test-10", 1, 1, t) == IG_OK, "lower case mycall accepted");
    /* address validation */
    pk("N5ABC-9", "APRS", "WIDE1-1", ">x", -1); F[14] = (uint8_t)(':' << 1); aprs_parse(F, 14 + 7 + 2 + 2, &K);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_BADCALL, "via ':' refused");
    pk("N5ABC-9", "APRS", "WIDE1-1", ">x", -1); F[7] = (uint8_t)('n' << 1); aprs_parse(F, 14 + 7 + 2 + 2, &K);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_BADCALL, "lower case source refused");
    pk("N5ABC-9", "APRS", "WIDE1-1", ">x", -1); F[0] = (uint8_t)(',' << 1); aprs_parse(F, 14 + 7 + 2 + 2, &K);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_BADCALL, "dst ',' refused");
    pk("N5ABC-9", "APRS", "WIDE1-1", ">x", -1); F[9] = (uint8_t)(' ' << 1); F[10] = (uint8_t)('B' << 1); F[11] = (uint8_t)('C' << 1); aprs_parse(F, 14 + 7 + 2 + 2, &K);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_BADCALL, "space inside source refused");
    pk("N5ABC-9", "APRS", "WIDE1-1", ">x", -1); F[9] = 0; aprs_parse(F, 14 + 7 + 2 + 2, &K);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_BADCALL, "NUL inside source refused");
    pk("N5ABC-9", "APRS", "WIDE1-1", "}W1AW>APRS,TCPIP,qAC,T2X:>hi", -1);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_THIRD, "third party with qAC");
    pk("N5ABC-9", "APRS", "WIDE1-1", "}W1AW>APRS,TCPIP,qAC,T2X:>hi", -1); F[14] = (uint8_t)(':' << 1); aprs_parse(F, 14 + 7 + 2 + 29, &K);
    CHECK(ig_check(&g, &K, "N0TEST-10", 1, 1, t) == IG_THIRD, "third party before badcall");
    pk("N5ABC-9", "APRS", "WIDE1-1", ">x", -1);
    CHECK(ig_check(&g, &K, "N5ABC-9", 1, 1, t) == IG_OWN, "own sanity");
    pk("N0TEST-10", "APRS", "WIDE1-1", ">x", -1);
    CHECK(ig_check(&g, &K, "N0TEST-1", 1, 1, t) != IG_OWN, "N0TEST-1 is not N0TEST-10");
    CHECK(ig_check(&g, &K, "N0TEST-01", 1, 1, t) == IG_NOCALL, "mycall -01");
    CHECK(ig_check(&g, &K, "N0TEST-", 1, 1, t) == IG_NOCALL, "mycall -");
    CHECK(ig_check(&g, &K, "N0TEST-1a", 1, 1, t) == IG_NOCALL, "mycall -1a");
    /* duplicates: key is SRC>DST + info */
    { struct igate d; memset(&d, 0, sizeof d);
      pk("N5ABC-9", "T4SP0R", "WIDE1-1", "`abc", -1);
      CHECK(ig_check(&d, &K, "N0TEST-10", 1, 1, 5000) == IG_OK, "mic-e 1"); ig_mark(&d, &K, 5000);
      pk("N5ABC-9", "T4SP1R", "WIDE1-1", "`abc", -1);
      CHECK(ig_check(&d, &K, "N0TEST-10", 1, 1, 10000) == IG_OK, "mic-e other dst is not a dup");
      pk("N6XYZ", "T4SP0R", "WIDE1-1", "`abc", -1);
      CHECK(ig_check(&d, &K, "N0TEST-10", 1, 1, 10000) == IG_OK, "other source is not a dup");
      /* eviction: 32 other marked packets push the first out */
      pk("N5ABC-9", "APRS", "WIDE1-1", ">first", -1); ig_mark(&d, &K, 20000);
      CHECK(ig_check(&d, &K, "N0TEST-10", 1, 1, 20001) == IG_DUP, "first is dup");
      for (int i = 0; i < 32; i++) { char b[16]; snprintf(b, sizeof b, ">o%d", i); pk("N5ABC-9", "APRS", "WIDE1-1", b, -1); ig_mark(&d, &K, 20002); }
      pk("N5ABC-9", "APRS", "WIDE1-1", ">first", -1);
      CHECK(ig_check(&d, &K, "N0TEST-10", 1, 1, 20003) == IG_OK, "evicted entry allowed again");
      { struct igate z; memset(&z, 0, sizeof z); pk("N5ABC-9", "APRS", "WIDE1-1", ">zero", -1);
        ig_mark(&z, &K, 0); CHECK(ig_check(&z, &K, "N0TEST-10", 1, 1, 0) == IG_DUP, "mark at now=0"); }
      /* uint32 wrap */
      struct igate w; memset(&w, 0, sizeof w);
      ig_mark(&w, &K, 0xFFFFF000u);
      CHECK(ig_check(&w, &K, "N0TEST-10", 1, 1, 0x100u) == IG_DUP, "dup across wrap");
      CHECK(ig_check(&w, &K, "N0TEST-10", 1, 1, 0x8000u) == IG_OK, "expired across wrap"); }
    /* the gated line: path as heard, '*' only after the last repeated via, then qAR and our call */
    pk("N5ABC-9", "APRS", "WIDE1,WIDE2-1", "!3443.80N/08635.16W>x", 0);
    char o[300]; int n = ig_line(o, sizeof o, &K, "N0TEST-10");
    CHECK(n > 0 && strcmp(o, "N5ABC-9>APRS,WIDE1*,WIDE2-1,qAR,N0TEST-10:!3443.80N/08635.16W>x\r\n") == 0, "line: %s", o);
    n = ig_line(o, sizeof o, &K, "n0test-10");
    CHECK(n > 0 && strstr(o, ",qAR,N0TEST-10:") != 0, "mycall upper-cased: %s", o);
    n = ig_line(o, sizeof o, &K, "n0test-0");
    CHECK(n > 0 && strstr(o, ",qAR,N0TEST:") != 0, "mycall -0 dropped: %s", o);
    n = ig_line(o, sizeof o, &K, "N0TEST-10");
    CHECK(ig_line(o, 20, &K, "N0TEST-10") == 0, "too long for the buffer -> 0");
    { int L = n; char big[300];
      CHECK(ig_line(big, L + 1, &K, "N0TEST-10") == L, "exact fit");
      CHECK(ig_line(big, L, &K, "N0TEST-10") == 0, "one short"); }
    CHECK(ig_line(o, sizeof o, &K, "N0CALL") == 0 && ig_line(o, sizeof o, &K, "TOOLONGCALL") == 0, "bad mycall -> 0");
    { char c[16]; char *e = ig_mycall(c, "n0test-0"); CHECK(e && e - c == 6 && !strcmp(c, "N0TEST"), "ig_mycall -0: %s", c);
      e = ig_mycall(c, "n0test-10"); CHECK(e && !strcmp(c, "N0TEST-10"), "ig_mycall upper: %s", c);
      CHECK(!ig_mycall(c, "N0CALL-5") && !ig_mycall(c, "") && !ig_mycall(c, "AB_C"), "ig_mycall refuses bad calls"); }
    pk("N5ABC-9", "APRS", "WIDE1-1", ">d", -1);
    n = ig_line(o, sizeof o, &K, "N0TEST-10");
    CHECK(n > 0 && strcmp(o, "N5ABC-9>APRS,WIDE1-1,qAR,N0TEST-10:>d\r\n") == 0, "direct line: %s", o);
    /* ---- hops of an RF packet (spec 4.2 as amended) */
    pk("N0LOC-7", "APRS", "", "!3443.80N/08635.16W>d", -1);       CHECK(ig_hops(&K) == 0, "direct: %d", ig_hops(&K));
    pk("N0HOP-5", "APRS", "N0DIG,WIDE2-1", ">hop", 0);            CHECK(ig_hops(&K) == 1, "one digi: %d", ig_hops(&K));
    pk("N0FAR-3", "APRS", "N0DG1,N0DG2", ">hop", 1);              CHECK(ig_hops(&K) == 2, "two digis: %d", ig_hops(&K));
    pk("N0HOP-5", "APRS", "WIDE1,WIDE2-1", ">hop", 0);            CHECK(ig_hops(&K) == 1, "alias only: %d", ig_hops(&K));
    pk("N0HOP-5", "APRS", "WIDE1-1,WIDE2-1", ">hop", -1);         CHECK(ig_hops(&K) == 0, "path unused: %d", ig_hops(&K));
    /* ---- station table full: an APRS-IS-only station goes first */
    { struct { uint32_t last; uint16_t rfm; } st[4] = { { 50, 3 }, { 10, 7 }, { 40, 0 }, { 30, 0 } }; int v;
      IG_VICTIM(st, 4, v); CHECK(v == 3, "oldest IS-only: %d", v);
      st[2].rfm = st[3].rfm = 1; IG_VICTIM(st, 4, v); CHECK(v == 1, "all RF: oldest overall: %d", v); }
    /* ---- addressee is local: heard on RF <= 30 min, <= 1 hop, not as an internet station in that time */
    CHECK(!ir_local(0, 0, 0, 100), "never on RF");
    CHECK(ir_local(101, 0, 0, 100) && ir_local(101, 1, 0, 100), "RF now, 0 / 1 hop");
    CHECK(!ir_local(101, 2, 0, 100), "2 hops");
    CHECK(ir_local(101 - 29, 0, 0, 100) && !ir_local(101 - 30, 0, 0, 100), "30 min edge");
    CHECK(!ir_local(101, 0, 101 - 29, 100) && ir_local(101, 0, 101 - 30, 100), "internet station inside / after 30 min");
    CHECK(ir_local(65530, 0, 0, 5), "minute wrap");
    CHECK(ir_pos_due(0, 100) && !ir_pos_due(101 - 29, 100) && ir_pos_due(101 - 30, 100), "position once per 30 min");
    /* ---- IS line split */
    { struct ir_line x; const char *l = "N0SRC-9>APRS,TCPIP*,qAC,T2TEST::N0LOC-7  :hello{01";
      CHECK(ir_split(l, (int)strlen(l), &x), "split");
      CHECK(!strcmp(x.src, "N0SRC-9") && !strcmp(x.dst, "APRS") && !strcmp(x.to, "N0LOC-7"), "fields %s %s %s", x.src, x.dst, x.to);
      CHECK(x.pn == 17 && !strncmp(x.path, "TCPIP*,qAC,T2TEST", 17) && x.in == 19 && x.info[0] == ':', "path / info");
      CHECK(ir_native(&x), "TCPIP: internet station");
      l = "N0LOC-7>APRS,WIDE1-1,qAR,N0IGT:!3443.80N/08635.16W>"; CHECK(ir_split(l, (int)strlen(l), &x) && !ir_native(&x) && !x.to[0], "qAR: not native, no addressee");
      l = "N0INT>APRS,qAU,T2X:>s"; CHECK(ir_split(l, (int)strlen(l), &x) && ir_native(&x), "qAU native");
      l = "N0INT>APRS::N0LOC-7:x"; CHECK(ir_split(l, (int)strlen(l), &x) && !x.to[0], "addressee not 9 wide");
      l = "N0INT>APRS:"; CHECK(!ir_split(l, (int)strlen(l), &x), "no info");
      l = "TOOLONGCALL>APRS:>x"; CHECK(!ir_split(l, (int)strlen(l), &x), "source over 9"); }
    /* ---- IS -> RF decision */
    { struct ig_rf r; memset(&r, 0, sizeof r); struct ir_line x; uint32_t t0 = 50000;
#define IRL(s) ir_split(s, (int)strlen(s), &x)
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2TEST::N0LOC-7  :hello{01");
      CHECK(ir_check(&r, &x, "N0TEST-10", 0, 1, 1, t0) == IR_OFF, "off");
      CHECK(ir_check(&r, &x, "N0CALL", 1, 1, 1, t0) == IR_NOCALL, "N0CALL");
      CHECK(ir_check(&r, &x, "N0TEST-10", 1, 0, 1, t0) == IR_UNVERIFIED, "unverified");
      CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 0, t0) == IR_NOTLOCAL, "addressee not local");
      CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0) == IR_OK, "gated");
      ir_mark(&r, &x, t0); CHECK(r.sent == 1, "mark counts");
      CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 15000) == IR_DUP, "same line inside 30 s");
      CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 30000) == IR_OK, "same line after 30 s");
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2TEST::N0HOP-5  :other{02");
      CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 9999) == IR_RATE && r.dropped == 1, "10 s limit: dropped");
      CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 10000) == IR_OK, "after 10 s");
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2TEST::N0HOP-5  :ack01");  CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OK, "ack gated");
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2TEST::N0HOP-5  :rej01");  CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OK, "rej gated");
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2TEST:!3443.80N/08635.16W>"); CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_NOTMSG, "position");
      const char *bl[] = { "BLN1     ", "BLNXGRP  ", "NWS-WARN ", "SKYCWA   ", "CWAHUN   ", "BOM_X    " };
      for (int i = 0; i < 6; i++) { char l[80]; snprintf(l, sizeof l, "N0INT>APRS,TCPIP*,qAC,T2::%s:text", bl[i]); IRL(l);
          CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_BULLETIN, "bulletin %s", bl[i]); }
      const char *pw[] = { "NOGATE", "RFONLY", "TCPXX*" };
      for (int i = 0; i < 3; i++) { char l[80]; snprintf(l, sizeof l, "N0INT>APRS,%s,qAC,T2::N0LOC-7  :x", pw[i]); IRL(l);
          CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_PATH, "path %s", pw[i]); }
      IRL("N0CALL-5>APRS,TCPIP*,qAC,T2::N0LOC-7  :x");  CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_FORMAT, "N0CALL sender");
      { const char l[] = "N0SRC-9>APRS,TCPIP*,qAC,T2::N0LOC-7  :a\x01b"; ir_split(l, (int)sizeof l - 1, &x);
        CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_FORMAT, "control byte in the info"); }
      { const char l[] = "N0SRC-9>APRS,TCPIP*,qAC,T2::N0LOC-7  :a\x7f" "b"; ir_split(l, (int)sizeof l - 1, &x);
        CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_FORMAT, "DEL in the info"); }
      { const char l[] = "N0SRC-9>APRS,TCPIP*,qAC,T2::N0LOC-7  :a\0b"; ir_split(l, (int)sizeof l - 1, &x);
        CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_FORMAT, "NUL in the info"); }
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2::N0LOC-7  :");    CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OK, "empty text gated");
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2::N0TEST-10:x");   CHECK(!strcmp(x.to, "N0TEST-10"), "9-character addressee: %s", x.to);
      IRL("n0src>APRS,TCPIP*,qAC,T2::N0LOC-7  :x");     CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_FORMAT, "lower-case sender");
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2::N0TEST-10:x");   CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OWN, "to us");
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2::n0test-10:x");   CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OWN, "to us, lower case");
      IRL("N0TEST-10>APRS,TCPIP*,qAC,T2::N0LOC-7  :x"); CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OWN, "from us");
      IRL("N0SRC-9>APRS,TCPIP*,qAC,T2::N0LOC-7  :x");   CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OK, "destination APRS");
      IRL("N0SRC-9>apzbst,TCPIP*,qAC,T2::N0LOC-7  :x"); CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OK, "destination lower case");
      IRL("N0SRC-9>APRS-12,TCPIP*,qAC,T2::N0LOC-7  :x"); CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OK, "destination with SSID");
      const char *bd[] = { "AP*RS", "AP RS", "AP}RS", "AP\x01RS", "AP>RS" };
      for (int i = 0; i < 5; i++) { char l[80]; snprintf(l, sizeof l, "N0SRC-9>%s,TCPIP*,qAC,T2::N0LOC-7  :x", bd[i]); IRL(l);
          CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_FORMAT, "destination %s refused", bd[i]); }
      { strcpy(x.dst, ""); CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_FORMAT, "empty destination"); }
      { IRL("N0SRC-9>APRS,TCPIP*,qAC,T2::N0LOC-7  :x"); memcpy(x.dst, "APRSAPRSA", 10); CHECK(ir_check(&r, &x, "N0TEST-10", 1, 1, 1, t0 + 20000) == IR_OK, "9-character destination");
        char big[16]; memcpy(big, "APRSAPRSAP", 11); CHECK(!ir_dst_ok(big), "10-character destination refused"); }
#undef IRL
    }
    /* ---- the bytes a rebuilt sender position may carry */
    CHECK(ir_printable("!3443.80N/08635.16W>", 20) && ir_printable("", 0) && ir_printable(" ~", 2), "printable");
    CHECK(!ir_printable("a\0b", 3) && !ir_printable("a\x1f", 2) && !ir_printable("\x7f", 1) && ir_printable("\xc3\xa9", 2), "NUL / control / DEL refused, 8-bit (UTF-8) kept");
    CHECK(ir_sym_ok('/', '>') && ir_sym_ok('\\', 'k') && ir_sym_ok('S', '#') && ir_sym_ok('9', '&') && ir_sym_ok('/', '~'), "symbols ok");
    CHECK(!ir_sym_ok(0, 0) && !ir_sym_ok('/', 0) && !ir_sym_ok(0, '>') && !ir_sym_ok('/', ' ') && !ir_sym_ok('/', 127) && !ir_sym_ok('a', '>') && !ir_sym_ok('!', '>'),
          "NMEA 0 / 0, space, DEL, lower-case or punctuation table refused");
    { char pos[40]; int pl = tx_pos_plain(pos, 34730000, -86586000, 0, 0, -1, 0, -9999, 0, 0);
      CHECK(pl == 20 && !ir_printable(pos, pl), "an NMEA station's position (symbol 0, 0) is not sent: %d", pl); }
    /* ---- third-party info */
    { char o[120]; int n = ir_third(o, sizeof o, "N0SRC-9", "APRS", ":N0LOC-7  :hello{01", 19, "n0test-10");
      CHECK(n > 0 && !strcmp(o, "}N0SRC-9>APRS,TCPIP,N0TEST-10*::N0LOC-7  :hello{01"), "third party: %s", o);
      CHECK(n == (int)strlen(o), "length");
      CHECK(ir_third(o, n + 1, "N0SRC-9", "APRS", ":N0LOC-7  :hello{01", 19, "N0TEST-10") == n, "exact fit");
      CHECK(ir_third(o, n, "N0SRC-9", "APRS", ":N0LOC-7  :hello{01", 19, "N0TEST-10") == 0, "one short");
      CHECK(ir_third(o, sizeof o, "N0SRC-9", "APRS", ":x", 2, "N0CALL") == 0, "bad mycall");
      char big[120]; memset(big, 'x', 100); big[0] = ':'; CHECK(ir_third(o, 110, "N0SRC-9", "APRS", big, 100, "N0TEST-10") == 0, "over the 110 B TX entry"); }
    printf(fails ? "t_igate: %d FAILED\n" : "t_igate: OK\n", fails);
    return fails != 0;
}
