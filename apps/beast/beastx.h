/* beastx.h - BillyBEAST APRS extras (docs/APRS_FEATURE_COMPARISON.md, items 1-7, 9, 10; 2026-12-03):
 *   1 alerts: two beeps + a banner for a message to me, and (prox= km) for a station first heard nearby
 *   2 queries: ?APRS? / ?APRSP (position), ?APRSS (status), ?APRSD (stations heard direct), ?APRST / ?PING? (path),
 *     ?VER; general queries answered with a beacon at most once a minute (query=0 turns answering off)
 *   3 status beacon: status= text every statint= minutes (0 = only on request)
 *   4 home= lat,lon: the position used when the GPS has no fix (beacons, distances)
 *   5 voice frequency of a station (APRS 1.2 "146.940MHz T100 -060", or an object named 146.940...) on its card
 *   6 fill-in digipeater (digi=1): WIDE1-1 as the first unused hop becomes MYCALL*, dupes within 30 s dropped
 *   7 objects: OBJECT on the BEACON tab places one at the map centre (objsym= symbol), sent now and every 10 min;
 *     the same name with the text DELETE kills it
 *   9 telemetry: T# values with the station's PARM / UNIT / EQNS on its card
 *  10 range= km hides farther stations; ppath=1 proportional pathing (direct, WIDE1-1, path); decay=1 a fixed
 *     beacon that doubles its interval while you stand still (up to 30 min)
 * Included by beast.c after the drawing helpers; on_frame_() calls x_rx(), the 500 ms service calls x_service(). */

/* ---------------------------------------------------------------- 4: own position (GPS, else home=) */
static int x_pos(int32_t *la, int32_t *lo)
{
    if (my_fix) { *la = my_lat; *lo = my_lon; return 1; }
    if (C.home) { *la = C.hlat; *lo = C.hlon; return 1; }
    return 0;
}
static int x_home(int32_t *la, int32_t *lo) { if (!C.home) return 0; *la = C.hlat; *lo = C.hlon; return 1; }
static int parse_deg(const char *s, int32_t *v)                    /* "-86.5861" -> micro-degrees */
{
    int ng = 0; int32_t i = 0, f = 0, d = 0;
    if (*s == '-') { ng = 1; s++; }
    if (*s < '0' || *s > '9') return 0;
    while (*s >= '0' && *s <= '9') i = i * 10 + (*s++ - '0');
    if (*s == '.') { s++; while (*s >= '0' && *s <= '9') { if (d < 6) { f = f * 10 + (*s - '0'); d++; } s++; } }
    while (d < 6) { f *= 10; d++; }
    *v = (i * 1000000 + f) * (ng ? -1 : 1); return 1;
}
static char *put_deg(char *p, int32_t v)
{
    if (v < 0) { *p++ = '-'; v = -v; }
    p = pu(p, (uint32_t)(v / 1000000)); *p++ = '.'; uint32_t f = (uint32_t)(v % 1000000);
    for (uint32_t d = 100000; d; d /= 10) *p++ = (char)('0' + f / d % 10);
    *p = 0; return p;
}

/* ---------------------------------------------------------------- 1: alerts */
static uint32_t al_t;                     /* al_text: D->al_text_ */ static int al_beeps;
static void x_alert(const char *a, const char *b)
{
    char *p = ps(al_text, a); pn(p, b, 60); al_t = icap_ticks(); if (C.alert) al_beeps = 2; dirty = 1;
}
static void beep_service(void)                                     /* 800 Hz, 120 ms, twice (speaker path, 8 kHz) */
{
    static int ph, n;
    if (!al_beeps || bicat_spk_room() < 256) return;
    int16_t b[256]; for (int i = 0; i < 256; i++) { b[i] = (int16_t)(n < 960 ? ((ph++ / 5) & 1 ? 5000 : -5000) : 0); n++; }
    bicat_spk_write(b, 256);
    if (n >= 1600) { n = 0; al_beeps--; }
}
static void x_draw(void)                                           /* the banner, over every screen, 10 s */
{
    if (!al_text[0] || icap_ticks() - al_t > 10000) return;
    gfx_fill(&S, 0, LIST_Y, W, 20, GFX_ARGB(0xff, 0x60, 0x28, 0x00)); gfx_frame(&S, 0, LIST_Y, W, 20, C_ACC);
    gfx_text(&S, 6, LIST_Y + 2, al_text, GFX_FONT_S, C_TXT);
}

/* ---------------------------------------------------------------- 6: digipeater (raw frames) */
static int dg_n, dg_i;                                             /* dg_f, dg_seen, dg_tm: D->dg_f_ ... */
static uint32_t fhash(const uint8_t *a, int n, uint32_t h) { for (int i = 0; i < n; i++) h = (h ^ a[i]) * 16777619u; return h; }
static int ax_is(const uint8_t *a, const char *call, int ssid)     /* AX.25 address field == call-ssid */
{
    for (int i = 0, e = 0; i < 6; i++) { char c = e || !call[i] ? ' ' : call[i]; if (!call[i]) e = 1; if ((a[i] >> 1) != (uint8_t)c) return 0; }
    return ((a[6] >> 1) & 15) == ssid;
}
static void x_digi(const struct aprs_pkt *k, const uint8_t *f, int n)
{
    if (rx_is) return;                                              /* never digipeat an APRS-IS packet */
    if (!C.digi || !mycall[0] || dg_n || n > (int)sizeof dg_f || streq(k->src.c, mycall)) return;
    int a = 14; while (a + 7 <= n && !(f[a - 1] & 1) && (f[a + 6] & 0x80)) a += 7;      /* first via not yet repeated */
    if (a + 7 > n || (f[a - 1] & 1) || !ax_is(f + a, "WIDE1", 1)) return;            /* fill-in: WIDE1-1 only */
    int e = 7; while (e + 7 <= n && !(f[e - 1] & 1)) e += 7;                            /* end of the address field */
    uint32_t h = fhash(f, 14, 2166136261u); if (e + 2 < n) h = fhash(f + e + 2, n - e - 2, h);   /* src, dst, info: no path */
    uint32_t now = icap_ticks();
    for (int i = 0; i < 8; i++) if (dg_seen[i] == h && now - dg_tm[i] < 30000) return;
    dg_seen[dg_i] = h; dg_tm[dg_i] = now; dg_i = (dg_i + 1) & 7;
    for (int i = 0; i < n; i++) dg_f[i] = f[i];
    char c[7] = "      "; int ss = 0, q = 0; for (; mycall[q] && mycall[q] != '-' && q < 6; q++) c[q] = mycall[q];
    if (mycall[q] == '-') ss = atoi_(mycall + q + 1);
    for (int i = 0; i < 6; i++) dg_f[a + i] = (uint8_t)(c[i] << 1);
    dg_f[a + 6] = (uint8_t)((f[a + 6] & 1) | 0xe0 | (ss & 15) << 1);   /* H bit set: repeated by me */
    dg_n = n;
}

/* ---------------------------------------------------------------- 9: telemetry (6 stations) */
/* TL[NTL] (NTL 3, struct tl): D->TL_ (beast.c struct db) */
static float atof_(const char *s, const char *e)
{
    float v = 0, d = 0; int ng = 0;
    if (s < e && *s == '-') { ng = 1; s++; }
    for (; s < e; s++) { if (*s == '.') d = 1; else if (*s >= '0' && *s <= '9') { if (d) { d *= 10; v += (*s - '0') / d; } else v = v * 10 + (*s - '0'); } else break; }
    return ng ? -v : v;
}
static struct tl *tl_get(const char *call, int add)
{
    for (int i = 0; i < NTL; i++) if (streq(TL[i].call, call)) return &TL[i];
    if (!add) return 0;
    static int nx; struct tl *t = &TL[nx++ % NTL]; uint8_t *z = (uint8_t *)t; for (unsigned i = 0; i < sizeof *t; i++) z[i] = 0;
    scpy(t->call, call, sizeof t->call); for (int i = 0; i < 5; i++) t->eq[3 * i + 1] = 1; return t;
}
static void tl_fields(const uint8_t *s, int n, void (*cb)(struct tl *, int, const char *, const char *), struct tl *t)
{
    int f = 0, a = 0;
    for (int i = 0; i <= n; i++) if (i == n || s[i] == ',') { cb(t, f++, (const char *)s + a, (const char *)s + i); a = i + 1; }
}
static void cb_val(struct tl *t, int f, const char *a, const char *e)
{
    if (f == 0) t->seq = (uint16_t)atof_(a, e);
    else if (f <= 5) t->a[f - 1] = (int16_t)atof_(a, e);
    else if (f == 6) { t->bits = 0; for (int i = 0; i < 8 && a + i < e; i++) t->bits = (uint8_t)(t->bits << 1 | (a[i] == '1')); }
}
static void cb_parm(struct tl *t, int f, const char *a, const char *e) { if (f < 5) { int i = 0; for (; i < 7 && a + i < e; i++) t->nm[f][i] = a[i]; t->nm[f][i] = 0; } }
static void cb_unit(struct tl *t, int f, const char *a, const char *e) { if (f < 5) { int i = 0; for (; i < 5 && a + i < e; i++) t->un[f][i] = a[i]; t->un[f][i] = 0; } }
static void cb_eqns(struct tl *t, int f, const char *a, const char *e) { if (f < 15) t->eq[f] = atof_(a, e); }
static void x_telem(const struct aprs_pkt *k)
{
    if (k->type == AT_TELEM && k->infolen > 2) { struct tl *t = tl_get(k->src.c, 1); t->have = 1; tl_fields(k->info + 2, k->infolen - 2, cb_val, t); return; }
    if (k->type != AT_MSG || !streq(k->name, k->src.c) || k->textlen < 6) return;   /* PARM. UNIT. EQNS. to itself */
    const uint8_t *s = k->text; void (*cb)(struct tl *, int, const char *, const char *) = 0;
    if (s[0] == 'P' && s[1] == 'A' && s[2] == 'R' && s[3] == 'M' && s[4] == '.') cb = cb_parm;
    else if (s[0] == 'U' && s[1] == 'N' && s[2] == 'I' && s[3] == 'T' && s[4] == '.') cb = cb_unit;
    else if (s[0] == 'E' && s[1] == 'Q' && s[2] == 'N' && s[3] == 'S' && s[4] == '.') cb = cb_eqns;
    if (cb) tl_fields(s + 5, k->textlen - 5, cb, tl_get(k->src.c, 1));
}

/* ---------------------------------------------------------------- 2, 3: queries, status */
static uint32_t q_last, st_last; static char q_to[10]; static int q_what;   /* q_what: 1 beacon, 2 status */
static void x_status(void)
{
    if (!C.status[0]) return;
    char info[60]; char *p = ps(info, ">"); pn(p, C.status, 55); queue_tx(info); st_last = icap_ticks();
}
static void x_query(const struct aprs_pkt *k, int tome)
{
    if (rx_is) return;                                              /* never answer a query that came over APRS-IS */
    if (!C.query || !mycall[0]) return;
    uint32_t now = icap_ticks();
    if (k->type == AT_QUERY) {                                          /* general: ?APRS? ?APRSP? */
        const uint8_t *s = k->info + 1; int n = k->infolen - 1;
        if (n >= 5 && s[0] == 'A' && s[1] == 'P' && s[2] == 'R' && s[3] == 'S' && (s[4] == '?' || s[4] == 'P') && now - q_last > 60000) { q_last = now; q_what = 1; }
        return;
    }
    if (k->type != AT_MSG || !tome || k->textlen < 3 || k->text[0] != '?') return;
    const char *t = (const char *)k->text + 1; char r[68], *p = r;
    #define QIS(w) (t[0] == w[0] && t[1] == w[1] && t[2] == w[2] && t[3] == w[3] && t[4] == w[4])
    if (k->textlen >= 6 && QIS("APRSP")) { q_what = 1; return; }
    if (k->textlen >= 6 && QIS("APRSS")) { q_what = 2; return; }
    if (k->textlen >= 6 && QIS("APRSD")) {
        p = ps(p, "Directs="); for (int i = 0; i < D->nst && p < r + 58; i++) if (streq(D->st[i].via, "direct") && now - D->st[i].last < 1800000) { *p++ = ' '; p = pn(p, D->st[i].call, 9); }
    } else if ((k->textlen >= 6 && QIS("APRST")) || (k->textlen >= 6 && QIS("PING?"))) {
        p = ps(p, k->src.c); p = ps(p, ">"); p = ps(p, k->dst.c);
        for (int i = 0; i < k->nvia && p < r + 50; i++) { *p++ = ','; p = ps(p, k->via[i].c); if (k->via[i].h) *p++ = '*'; }
    } else if (k->textlen >= 4 && t[0] == 'V' && t[1] == 'E' && t[2] == 'R') p = ps(p, "BillyBEAST for the IC-705 (B-ICAT)");
    else return;
    *p = 0; scpy(q_to, k->src.c, sizeof q_to); msg_send(q_to, r);
    #undef QIS
}

/* ---------------------------------------------------------------- 7: own objects */
/* OB[NOBJ] (NOBJ 4, struct obj): D->OB_ (beast.c struct db) */
static void obj_tx(int i)
{
    char info[110], pos[100]; char *p = ps(info, ";"); int j = 0;
    for (; OB[i].name[j] && j < 9; j++) *p++ = OB[i].name[j]; for (; j < 9; j++) *p++ = ' ';
    *p++ = OB[i].live ? '*' : '_'; p = ps(p, "111111z");                     /* time unknown to the spec reader */
    tx_pos_plain(pos, OB[i].lat, OB[i].lon, C.objsym[0], C.objsym[1], -1, 0, -9999, OB[i].text[0] ? OB[i].text : 0, 0);
    ps(p, pos + 1); queue_tx(info); OB[i].next = icap_ticks() + 600000u;
    if (!OB[i].live) OB[i].name[0] = 0;                                   /* killed: sent once, forgotten */
}
static void x_object(const char *name, const char *text)
{
    int i = 0; for (; i < NOBJ; i++) if (OB[i].name[0] && streq(OB[i].name, name)) break;
    int del = text[0] == 'D' && text[1] == 'E' && text[2] == 'L' && text[3] == 'E' && text[4] == 'T' && text[5] == 'E' && !text[6];
    if (i == NOBJ) { if (del) return; for (i = 0; i < NOBJ && OB[i].name[0]; i++) ; if (i == NOBJ) { scpy(txstat, "4 objects already: DELETE one", sizeof txstat); return; } }
    scpy(OB[i].name, name, sizeof OB[i].name); OB[i].live = (uint8_t)!del;
    if (!del) { scpy(OB[i].text, text, sizeof OB[i].text); map_latlon(W / 2, MAP_Y + MAP_H / 2, &OB[i].lat, &OB[i].lon); }
    obj_tx(i);
}

/* ---------------------------------------------------------------- 5: a station's voice frequency on its card */
static int x_freq(const struct station *s, char *o)                /* "voice   146.940 MHz  T100  -0.600" */
{
    const char *t = s->text; char *p = o;
    for (int pass = 0; pass < 2; pass++) {
        if (pass) t = s->call;                                       /* objects named after their frequency */
        for (int i = 0; t[i]; i++) {
            if (!(t[i] >= '0' && t[i] <= '9')) continue;
            int a = i; while (t[i] >= '0' && t[i] <= '9') i++;
            if (i - a < 2 || i - a > 4 || t[i] != '.' || t[i + 1] < '0' || t[i + 1] > '9' || t[i + 2] < '0' || t[i + 2] > '9') { if (!t[i]) break; continue; }
            if (i - a == 2 && t[a] < '5') continue;                       /* 28.xxx .. 1300: plausible voice bands */
            int b = i + 1; while (t[b] >= '0' && t[b] <= '9' && b < i + 4) b++;
            if (!pass && !(t[b] == 'M' || t[b] == 'm' || b == i + 4)) continue;
            p = ps(p, "voice   "); for (int q = a; q < b; q++) *p++ = t[q]; p = ps(p, " MHz");
            for (int q = b; t[q]; q++) {
                if ((t[q] == 'T' || t[q] == 't' || t[q] == 'C' || t[q] == 'D') && t[q + 1] >= '0' && t[q + 1] <= '9' && t[q + 3] >= '0' && t[q + 3] <= '9' && (q == 0 || t[q - 1] == ' ')) {
                    p = ps(p, "  "); *p++ = t[q] == 't' ? 'T' : t[q]; *p++ = t[q + 1]; *p++ = t[q + 2]; *p++ = t[q + 3]; }
                if ((t[q] == '+' || t[q] == '-') && t[q + 1] >= '0' && t[q + 1] <= '9' && t[q + 3] >= '0' && t[q + 3] <= '9' && (t[q - 1] == ' ' || t[q - 1] == 'z')) {
                    int v = (t[q + 1] - '0') * 100 + (t[q + 2] - '0') * 10 + (t[q + 3] - '0');   /* 10 kHz units */
                    p = ps(p, "  "); *p++ = t[q]; p = pu(p, (uint32_t)(v / 100)); *p++ = '.'; *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p++ = '0'; }
            }
            *p = 0; return 1;
        }
    }
    return 0;
}
static void x_card(const struct station *s, int *r)
{
    char t[100], *p;
    if (x_freq(s, t)) row((*r)++, t, C_GRN);
    struct tl *tl = tl_get(s->call, 0);
    if (tl && tl->have) {
        p = ps(t, "telem   #"); p = pu(p, tl->seq);
        for (int i = 0; i < 5 && p < t + 86; i++) {
            float x = tl->a[i], v = tl->eq[3 * i] * x * x + tl->eq[3 * i + 1] * x + tl->eq[3 * i + 2];
            *p++ = ' '; *p++ = ' '; p = ps(p, tl->nm[i][0] ? tl->nm[i] : "A"); if (!tl->nm[i][0]) *p++ = (char)('1' + i); *p++ = ' ';
            if (v < 0) { *p++ = '-'; v = -v; } p = pu(p, (uint32_t)v); int f = (int)((v - (int)v) * 10); if (f) { *p++ = '.'; *p++ = (char)('0' + f); }
            p = ps(p, tl->un[i]);
        }
        *p = 0; row((*r)++, t, C_TXT);
    }
}

/* ---------------------------------------------------------------- receive hook and the 500 ms service */
static void x_rx(const struct aprs_pkt *k, const uint8_t *f, int n, int tome, int newmsg)
{
    x_digi(k, f, n); x_telem(k); x_query(k, tome);
    if (newmsg && tome && !(k->textlen && k->text[0] == '?')) {
        char a[16], *p = ps(a, "MSG "); p = ps(p, k->src.c); ps(p, ": "); char b[48]; int j = 0;
        for (; j < k->textlen && j < 47; j++) b[j] = (k->text[j] >= 32 && k->text[j] < 127) ? (char)k->text[j] : '.'; b[j] = 0; x_alert(a, b);
    }
}
static void x_prox(struct station *s, int first)                    /* a station heard for the first time within prox= km */
{
    int32_t la, lo; float km; int b;
    if (!first || !C.prox || !s->has_pos || !x_pos(&la, &lo)) return;
    gc(la, lo, s->lat, s->lon, &km, &b);
    if (km <= C.prox) { char a[40], *p = ps(a, "NEAR "); p = ps(p, s->call); p = ps(p, " "); p = pu(p, (uint32_t)km); ps(p, " km  "); x_alert(a, s->text); }
}
static void x_service(void)
{
    uint32_t now = icap_ticks();
    beep_service();
    if (q_what == 1) { q_what = 0; beacon_now(); } else if (q_what == 2) { q_what = 0; x_status(); }
    if (C.status[0] && C.statint && mycall[0] && (!st_last || now - st_last >= (uint32_t)C.statint * 60000u)) x_status();
    for (int i = 0; i < NOBJ; i++) if (OB[i].name[0] && OB[i].live && (int32_t)(now - OB[i].next) >= 0) obj_tx(i);
}
