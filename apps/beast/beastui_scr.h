/* beastui_scr.h - BillyBEAST restyle (BEAST_UI): the restyled screens, on the kit of beastui.h. Included by beast.c
 * after beastovl.h (it needs the map, NAV and route state). SPDX-License-Identifier: MIT */
/* ---- chrome: status strip, tab bar, buttons */
#define BTN_Y 180
#define BTN_H 34
static void title(void)
{
    char t[40], *p; int x;
    ui_set_theme();
    gfx_fill(&S, 0, 0, W, LIST_Y, TH[T_SURF]); gfx_hline(&S, 0, LIST_Y - 1, W, TH[T_LINE]);
    x = ui_text(6, (LIST_Y - ui_cell(UF_BODY)) / 2, "Billy", UF_BODY, TH[T_ACC]);
    x = ui_text(x, (LIST_Y - ui_cell(UF_BOLD)) / 2, "BEAST", UF_BOLD, TH[T_ACC]) + 14;
    if (!UP) x = 96;
    struct { int ic; uint32_t v; } CH[3] = { { UI_RX, D->packets }, { UI_STATIONS, (uint32_t)D->nst }, { UI_TX, tx_count } };
    for (int k = 0; k < 3; k++) { ui_icon(CH[k].ic, x, 3, 14, TH[T_DIM], TH[T_ACC], 0); p = pu(t, CH[k].v); (void)p;
        x = ui_text(x + (UP ? 16 : 0), (LIST_Y - ui_cell(UF_SMALL)) / 2, t, UF_SMALL, TH[T_TXT]) + 12; }
    ui_icon(UI_GPS, x, 3, 14, my_fix ? TH[T_GRN] : TH[T_RED], my_fix ? TH[T_GRN] : TH[T_RED], 0);
    if (my_fix) { p = pdeg(t, my_lat, 1); *p++ = ' '; pdeg(p, my_lon, 0); } else ps(t, "NO FIX");
    x = ui_text(x + (UP ? 17 : 0), (LIST_Y - ui_cell(UF_SMALL)) / 2, t, UF_SMALL, my_fix ? TH[T_TXT] : TH[T_RED]) + 12;
    if (D->is.st != AIS_OFF) ui_icon(UI_IS, x, 3, 14, D->is.st == AIS_UP ? TH[T_GRN] : TH[T_DIM], 0, 0);
    /* theme switch: the right end (touch: dark > day > night) */
    static const char *const TN[4] = { "DARK", "DAY", "NIGHT", "AUTO" };
    int w = ui_w(TN[ui_theme], UF_SMALL); ui_chip(W - w - 16, 2, TN[ui_theme], UF_SMALL, TH[T_DIM], TH[T_KEY]);
}
static void tabs(void)
{
    static const uint8_t IC[NTAB] = { UI_MAP, UI_NAV, UI_HEARD, UI_STATIONS, UI_MSG, UI_BEACON, UI_EXIT };
    gfx_fill(&S, 0, TAB_Y, W, H - TAB_Y, TH[T_SURF]); gfx_hline(&S, 0, TAB_Y, W, TH[T_LINE]);
    int unread = 0; for (int i = 0; i < NMSG && i < D->nms; i++) unread |= D->ms[i].tome && !D->ms[i].out && icap_ticks() - D->ms[i].t < 600000u;
    for (int i = 0; i < NTAB; i++) {
        int x = i * TABW, w0 = i == NTAB - 1 ? W - x : TABW, on = TABID[i] == tab && card < 0 && !conv[0];
        gfx_px c = on ? TH[T_ACC] : TH[T_DIM];
        if (on) { gfx_fill(&S, x, TAB_Y + 1, w0, H - TAB_Y - 1, TH[T_KEY]); gfx_fill(&S, x + 8, TAB_Y + 1, w0 - 16, 3, TH[T_ACC]); }
        if (UP) { ui_icon(IC[i], x + (w0 - 18) / 2, TAB_Y + 5, 18, on ? TH[T_ACC] : TH[T_TXT], TH[T_ACC], 0);
                  int tw = ui_w(TABS[i], UF_SMALL); ui_text(x + (w0 - tw) / 2, TAB_Y + 23, TABS[i], UF_SMALL, c);
                  if (i == 4 && unread) ui_icon(UI_DOT, x + w0 / 2 + 6, TAB_Y + 3, 10, TH[T_RED], 0, 0); }
        else { int tw = gfx_text_w(TABS[i], GFX_FONT_S); gfx_text(&S, x + (w0 - tw) / 2, TAB_Y + 10, TABS[i], GFX_FONT_S, on ? TH[T_ACC] : TH[T_TXT]); }
    }
}
static int btn_at(int x, int y, int n) { return (y >= BTN_Y && y < BTN_Y + BTN_H) ? x / (W / n) : -1; }
static int ui_pressed(int i, int n) { return ui_tx >= 0 && icap_ticks() - ui_tt < 350u && btn_at(ui_tx, ui_ty, n) == i; }
/* c says what the button is: C_ACC primary (filled), C_GRN on, C_RED stop / delete, C_DIM not available, C_TXT plain */
static void button(int i, int n, const char *t, gfx_px c)
{
    int w = W / n, x = i * w + 3, bw = w - 6, pr = ui_pressed(i, n);
    gfx_px bg = c == TH[T_ACC] ? TH[T_ACC] : TH[T_KEY], fg = c == TH[T_ACC] ? TH[T_ONACC] : c;
    if (pr) bg = TH[T_SEL];
    ui_rrect(x, BTN_Y + (pr ? 2 : 0), bw, BTN_H - 2, 7, bg);
    if (c == TH[T_GRN]) gfx_fill(&S, x + 10, BTN_Y + BTN_H - 6, bw - 20, 2, TH[T_GRN]);   /* "on" */
    int f = ui_fit(t, bw - 8), tw = ui_w(t, f); ui_text(x + (bw - tw) / 2, BTN_Y + (BTN_H - 2 - ui_cell(f)) / 2 + (pr ? 2 : 0), t, f, fg);
}
static void ui_scrollbar(int n, int vis)                           /* a thin thumb on the right edge of a list */
{
    if (n <= vis) return; int y0 = LIST_Y + 2, h = ROWS * ROW_H - 4, th = h * vis / n; if (th < 12) th = 12;
    int sc = scroll > n - vis ? n - vis : scroll; ui_rrect(W - 5, y0 + (h - th) * sc / (n - vis), 3, th, 1, TH[T_LINE]);
}
static void ui_stripe(int r) { if (r & 1) gfx_fill(&S, 0, LIST_Y + 1 + r * ROW_H, W, ROW_H, TH[T_SURF]); }   /* zebra rows */
static void ui_label(int x, int y, const char *t, gfx_px c) { ui_text(x, y, t, UF_SMALL, c); }   /* small capitals label */

/* ---- map overlays */
static void ui_map_chrome(void)                                    /* scale bar, north arrow, zoom buttons */
{
    char t[16], *p; double cy = MP.cy; float lat;
    { double n = 256.0 * (double)(1u << MP.z), y = 3.14159265 * (1 - 2 * cy / n); float e = (float)y; /* gudermannian */
      float ex = 1, term = 1; for (int k = 1; k < 12; k++) { term *= e / k; ex += term; }      /* exp(y) */
      lat = 2 * fatan2(ex, 1) - 1.5707963f; }
    float mpp = 156543.03f * bm_cos(lat) / (float)(1u << MP.z), ft = mpp * 3.28084f * 90;   /* feet in 90 px */
    static const uint32_t NS[] = { 50, 100, 200, 500, 1000, 2640, 5280, 10560, 26400, 52800, 105600, 264000, 528000, 1056000 };
    uint32_t v = NS[0]; for (unsigned k = 0; k < sizeof NS / sizeof NS[0]; k++) if (NS[k] <= ft) v = NS[k];
    int px = (int)(v / (mpp * 3.28084f) + 0.5f), x = 10, y = MAP_Y + MAP_H - 12;
    if (v >= 2640) { p = v >= 5280 ? pu(t, v / 5280) : ps(t, "0.5"); ps(p, " MI"); } else { p = pu(t, v); ps(p, " FT"); }
    ui_seg(x, y, x + px, y, 2.5f, TH[T_HALO]); ui_seg(x, y - 5, x, y, 2.5f, TH[T_HALO]); ui_seg(x + px, y - 5, x + px, y, 2.5f, TH[T_HALO]);
    ui_seg(x, y, x + px, y, 1.2f, TH[T_TXT]); ui_seg(x, y - 5, x, y, 1.2f, TH[T_TXT]); ui_seg(x + px, y - 5, x + px, y, 1.2f, TH[T_TXT]);
    ui_halo(x + px + 6, y - ui_cell(UF_SMALL) + 3, t, UF_SMALL, TH[T_TXT]);
    /* north arrow (the map is north up): top right under the layer chip */
    ui_rrect(W - 34, MAP_Y + 26, 28, 28, 14, TH[T_HALO]); ui_icon(UI_NORTH, W - 30, MAP_Y + 28, 20, TH[T_RED], TH[T_TXT], 0);
    /* zoom: the same touch areas as before (x 4..34, MAP_Y + 22 .. + 86) */
    for (int k = 0; k < 2; k++) { int zx = 4, zy = MAP_Y + 22 + 34 * k; ui_rrect(zx, zy, 30, 30, 8, TH[T_SURF]); ui_icon(k ? UI_MINUS : UI_PLUS, zx + 6, zy + 6, 18, TH[T_TXT], 0, 0);
        if (!UP) gfx_text(&S, zx + 9, zy + 3, k ? "-" : "+", GFX_FONT_L, TH[T_TXT]); }
}
static void ui_me(int sx, int sy)                                  /* own position: a heading arrow when moving, else a dot */
{
    if (my_kmh > 3 && my_crs >= 0) {
        float a = my_crs * 0.01745329f, sn = bm_sin(a), cs = bm_cos(a), P[6];
        static const int8_t Q[2][6] = { { 0, -13, 9, 10, 0, 5 }, { 0, -13, 0, 5, -9, 10 } };    /* the arrow as two convex halves */
        for (int h = 0; h < 2; h++) { for (int i = 0; i < 3; i++) { float x = Q[h][2 * i], y = Q[h][2 * i + 1]; P[2 * i] = sx + x * cs - y * sn; P[2 * i + 1] = sy + x * sn + y * cs; }
            ui_poly(P, 3, TH[T_INFO]); }
    } else { ui_seg(sx, sy, sx, sy, 9, GFX_ARGB(0x60, 0x40, 0xb8, 0xff)); ui_seg(sx, sy, sx, sy, 6, GFX_ARGB(0xff, 0xff, 0xff, 0xff)); ui_seg(sx, sy, sx, sy, 4.5f, TH[T_INFO]); }
}

/* ---- the turn card (NAV with a road route) */
static int ui_turn_icon(int t, int *mir)
{
    *mir = 0;
    switch (t) { case NAV_SLIGHT_L: case NAV_RAMP_L: *mir = 1; return UI_M_SLIGHT; case NAV_SLIGHT_R: case NAV_RAMP_R: return UI_M_SLIGHT;
        case NAV_KEEP_L: *mir = 1; return UI_M_KEEP; case NAV_KEEP_R: return UI_M_KEEP; case NAV_LEFT: *mir = 1; return UI_M_TURN; case NAV_RIGHT: return UI_M_TURN;
        case NAV_SHARP_L: *mir = 1; return UI_M_SHARP; case NAV_SHARP_R: return UI_M_SHARP; case NAV_UTURN: return UI_M_UTURN; case NAV_ARRIVE: return UI_M_ARRIVE; }
    return UI_M_STRAIGHT;
}
static void rt_banner(int y, int h, int big)
{
    char t[96], nm[48], *p; int nx = RT.next < RT.ns ? RT.next : RT.ns - 1; if (nx < 0) return;
    struct nav_step *s = &RT.S[nx]; int32_t dist = (int32_t)s->at_m - RT.pos_m, mir;
    gfx_px bg = ui_night() ? TH[T_SURF] : GFX_ARGB(0xff, 0x0c, 0x5a, 0x34);
    gfx_fill(&S, 0, y, W, h, bg);                                    /* opaque: the overlay plane shows Icom's screen through alpha */
    int ic = ui_turn_icon(RT.arrived ? NAV_ARRIVE : s->turn, &mir), is = h - 10;
    if (UP) ui_icon(ic, 8, y + 5, is, GFX_ARGB(0xff, 0xff, 0xff, 0xff), GFX_ARGB(0xff, 0x90, 0xc8, 0xa8), mir); else turn_icon(34, y + h / 2 - 8, RT.arrived ? NAV_ARRIVE : s->turn, C_TXT);
    p_dist(t, RT.arrived ? 0 : dist);
    gfx_px wt = ui_night() ? TH[T_TXT] : GFX_ARGB(0xff, 0xff, 0xff, 0xff);
    int tx = 12 + is;
    if (RT.arrived) tx = ui_text(tx, y + 4, "ARRIVED", UF_BOLD, wt);
    else { char num[12]; int k = 0; while (t[k] && t[k] != ' ') { num[k] = t[k]; k++; } num[k] = 0;   /* "0.4" big, "mi" after it */
           int x2 = ui_text(tx, y + (big ? 2 : 0), num, UF_BIG, wt); ui_text(x2 + 4, y + (big ? 2 : 0) + ui_cell(UF_BIG) - ui_cell(UF_BOLD) - 2, t + k + 1, UF_BOLD, wt); }
    scpy(nm, rt_name(s->name), sizeof nm);
    p = ps(t, RT.arrived ? "at your destination" : nav_turn_name(s->turn)); if (nm[0] && !RT.arrived && s->turn != NAV_ARRIVE) { p = ps(p, s->turn == NAV_STRAIGHT ? " on " : " onto "); pn(p, nm, 40); }
    if (big) ui_text(12 + is, y + h - ui_cell(UF_BODY) - 5, t, UF_BODY, wt); else ui_text(12 + is + 110, y + (h - ui_cell(UF_BODY)) / 2, t, UF_BODY, wt);
    if (RT.off_cnt) { int w = ui_w("OFF ROUTE", UF_SMALL) + 12; ui_chip(W - w - 6, y + 6, "OFF ROUTE", UF_SMALL, GFX_ARGB(0xff, 0xff, 0xff, 0xff), TH[T_RED]); }
}
static void ui_tile(int x, int y, int w, const char *label, const char *v, gfx_px c)   /* a value tile: small label, bold value */
{
    ui_rrect(x, y, w, 36, 6, TH[T_SURF]); ui_label(x + 8, y + 2, label, TH[T_DIM]); ui_text(x + 8, y + 16, v, UF_BOLD, c);
}
static void draw_route_nav(void)
{
    char t[100], nm[48], *p, a[24], b[24];
    rt_banner(LIST_Y, 72, 1);
    int nx = RT.next < RT.ns ? RT.next : RT.ns - 1, y = LIST_Y + 76, mir;
    int32_t left = (int32_t)RT.len_m - RT.pos_m; if (left < 0) left = 0;
    uint32_t rem_s = RT.len_m ? (uint32_t)((float)RT.time_ds / 10.0f * (float)left / (float)RT.len_m) : 0;
    p_dist(a, left); p = b; if (rem_s >= 3600) { p = pu(p, rem_s / 3600); p = ps(p, " h "); } p = pu(p, rem_s / 60 % 60); ps(p, " min");
    ui_tile(4, y, 112, "TO GO", a, TH[T_TXT]); ui_tile(120, y, 112, "TIME", b, TH[T_TXT]); rt_eta(t, rem_s); ui_tile(236, y, 112, "ARRIVE", t, TH[T_ACC]);
    p = pu(t, (uint32_t)(my_kmh / 1.609344f + 0.5f)); ps(p, " MPH"); ui_tile(352, y, 124, "SPEED", t, TH[T_TXT]);
    y += 44;
    if (nx + 1 < RT.ns && !RT.arrived) { struct nav_step *s = &RT.S[nx + 1]; scpy(nm, rt_name(s->name), sizeof nm);
        int ic = ui_turn_icon(s->turn, &mir); ui_label(6, y + 4, "THEN", TH[T_DIM]); ui_icon(ic, 46, y, 20, TH[T_TXT], TH[T_DIM], mir);
        p = ps(t, nav_turn_name(s->turn)); if (nm[0]) { *p++ = ' '; p = pn(p, nm, 30); } p = ps(p, "  in "); p_dist(p, (int32_t)(s->at_m - RT.S[nx].at_m));
        ui_text(72, y + 2, t, UF_BODY, TH[T_TXT]); }
    y += 22;
    rt_road_now(nm, sizeof nm); p = ps(t, "on "); pn(p, nm[0] ? nm : "(unnamed road)", 40); ui_text(6, y + 2, t, UF_BODY, TH[T_DIM]);
    if (RT.msg[0] && y + 22 + ui_cell(UF_BODY) <= BTN_Y - ui_cell(UF_SMALL) - 2) ui_text(6, y + 22, RT.msg, UF_BODY, TH[T_DIM]);
    else if (RT.msg[0]) { int x0 = ui_w(t, UF_BODY) + 16; if (x0 < 250) ui_text(x0, y + 2, RT.msg, UF_BODY, TH[T_DIM]); }
    ui_label(W - ui_w("(C) OPENSTREETMAP, ODBL", UF_SMALL) - 6, BTN_Y - ui_cell(UF_SMALL) - 2, "(C) OPENSTREETMAP, ODBL", TH[T_DIM]);
    button(0, 5, "GO TO", C_TXT); button(1, 5, "MAP", C_ACC); button(2, 5, voice_on ? "VOICE ON" : "VOICE OFF", voice_on ? C_GRN : C_DIM);
    button(3, 5, RT.sim ? "SIM ON" : "SIM", RT.sim ? C_GRN : C_TXT); button(4, 5, "STOP", C_RED);
}

/* ---- station card */
static const char *ui_compass(int deg) { static const char *const N[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" }; return N[((deg + 22) / 45) & 7]; }
static void ui_kv(int *y, const char *k, const char *v, gfx_px c)   /* label column + value */
{
    if (*y + 18 > BTN_Y - 2) return;
    ui_label(8, *y + 3, k, TH[T_DIM]); ui_text(84, *y + 1, v, UF_BODY, c); *y += 18;
}
static int ui_kv_y;
static void draw_card(void)
{
    struct station *s = &D->st[card]; char t[100], *p; uint32_t now = icap_ticks(); float km; int b;
    int y = LIST_Y + 4, have = s->has_pos && dist_brg(s->lat, s->lon, &km, &b);
    ui_rrect(4, y, W - 8, 40, 8, TH[T_SURF]);
    sym_open(); int sy = sym_draw(s->symtab, s->sym[0], 28, y + 20, 24); if (sym_fd >= 0) { icap_close(sym_fd); sym_fd = -1; }
    if (!sy) ui_icon(UI_PIN, 16, y + 10, 24, TH[T_ACC], TH[T_TXT], 0);
    ui_text(48, y + 2, s->call, UF_BOLD, TH[T_ACC]);
    p = ps(t, aprs_type_name[s->type]); p = ps(p, "  "); p = pu(p, s->count); p = ps(p, " packets"); ui_text(48, y + 20, t, UF_BODY, TH[T_DIM]);
    age(t, now - s->last); p = t; while (*p) p++; ps(p, " ago");
    ui_chip(W - ui_w(t, UF_SMALL) - 24, y + 11, t, UF_SMALL, now - s->last < 600000 ? TH[T_ONACC] : TH[T_TXT], now - s->last < 600000 ? TH[T_GRN] : TH[T_KEY]);
    y += 44;
    if (have) {                                                     /* tiles: distance, bearing (with its arrow), speed, altitude */
        float mi = km / 1.609344f; p = pu(t, (uint32_t)mi); *p++ = '.'; p = pu(p, (uint32_t)(mi * 10) % 10); ps(p, " MI"); ui_tile(4, y, 116, "DISTANCE", t, TH[T_TXT]);
        p = pu(t, (uint32_t)b); ps(p, " DEG"); ui_tile(124, y, 116, "BEARING", t, TH[T_TXT]);
        { float a = b * 0.01745329f, sn = bm_sin(a), cs = bm_cos(a); int cx = 220, cy = y + 18;
          ui_seg(cx - sn * 9, cy + cs * 9, cx + sn * 6, cy - cs * 6, 1.8f, TH[T_ACC]);
          float P[6] = { cx + sn * 12, cy - cs * 12, cx + sn * 3 + cs * 6, cy - cs * 3 + sn * 6, cx + sn * 3 - cs * 6, cy - cs * 3 - sn * 6 }; ui_poly(P, 3, TH[T_ACC]); }
        if (s->has_spd) { p = pu(t, (uint32_t)(s->kmh / 1.609344f + 0.5f)); p = ps(p, " MPH"); if (s->course >= 0) { *p++ = ' '; ps(p, ui_compass(s->course)); } } else ps(t, "-");
        ui_tile(244, y, 116, "SPEED", t, s->has_spd && s->kmh > 3 ? TH[T_GRN] : TH[T_TXT]);
        if (s->has_alt) { p = pi(t, (int32_t)(s->alt * 3.28084f)); ps(p, " FT"); } else ps(t, "-"); ui_tile(364, y, 112, "ALTITUDE", t, TH[T_TXT]);
        y += 40;
    }
    ui_kv_y = y;
    p = ps(t, s->via); ui_kv(&ui_kv_y, "HEARD", t, TH[T_TXT]);
    if (s->has_pos) { p = pdeg(t, s->lat, 1); p = ps(p, "  "); pdeg(p, s->lon, 0); ui_kv(&ui_kv_y, "POSITION", t, TH[T_TXT]); }
    if (s->dev[0] && s->dev[0] != '-') ui_kv(&ui_kv_y, "DEVICE", s->dev, TH[T_TXT]);
    if (s->text[0]) ui_kv(&ui_kv_y, "COMMENT", s->text, TH[T_TXT]);
    if (s->mice) ui_kv(&ui_kv_y, "MIC-E", s->mice <= 8 ? aprs_mice_msg[s->mice - 1] : "Custom", s->mice == 1 ? TH[T_RED] : TH[T_TXT]);
    if (gpx_msg[0]) ui_kv(&ui_kv_y, "GPX", gpx_msg, TH[T_GRN]);
    button(0, 6, "BACK", C_TXT); button(1, 6, "MESSAGE", C_ACC); button(2, 6, "ON MAP", s->has_pos ? C_TXT : C_DIM); button(3, 6, "NAV TO", s->has_pos ? C_GRN : C_DIM);
    button(4, 6, "LOS", s->has_pos ? C_TXT : C_DIM); button(5, 6, "GPX", s->has_pos ? C_TXT : C_DIM);
}

/* ---- line of sight */
#define NLOS 120
static void draw_los(int i)
{
    struct station *s = &D->st[i]; char t[100], *p; float te[NLOS];
    ui_icon(UI_LOS, 6, LIST_Y + 3, 18, TH[T_TXT], TH[T_ACC], 0);
    p = ps(t, "LINE OF SIGHT TO "); ps(p, s->call); ui_text(30, LIST_Y + 3, t, UF_BOLD, TH[T_TXT]);
    button(0, 4, "BACK", C_TXT);
    if (!my_fix || !s->has_pos) { row(2, "needs your GPS position and the station's position", C_DIM); return; }
    float km; int b; gc(my_lat, my_lon, s->lat, s->lon, &km, &b);
    if (km > 400) { row(2, "too far for a terrain profile (over 400 km)", C_DIM); return; }
    int g0 = elev_at(my_lat, my_lon), g1 = elev_at(s->lat, s->lon);
    if (g0 == -32768 || g1 == -32768) { row(2, "no elevation data here: ELEV.MAP for this area (tools/mkelev.py)", C_DIM); return; }
    float D_ = km * 1000, h0 = (float)g0 + (float)C.ant, h1 = (float)g1 + 2;
    if (s->has_alt && s->alt > g1 + 2) h1 = (float)s->alt;
    float lo = 1e9f, hi = -1e9f, worst = 1e9f, wd = 0; int blocked = 0, fres = 0;
    for (int k = 0; k < NLOS; k++) {
        float f = (float)k / (NLOS - 1), d = f * D_; int32_t la = my_lat + (int32_t)((s->lat - my_lat) * f), lo_ = my_lon + (int32_t)((s->lon - my_lon) * f);
        int e = elev_at(la, lo_); if (e == -32768) e = 0;
        te[k] = (float)e + d * (D_ - d) / (2.0f * 1.3333f * 6371000.0f);
        float los = h0 + (h1 - h0) * f, r1 = bm_sqrt(2.0763f * d * (D_ - d) / (D_ > 1 ? D_ : 1)), c = los - te[k];
        if (k > 0 && k < NLOS - 1) { if (c < 0) blocked = 1; else if (c < 0.6f * r1) fres = 1; if (c < worst) { worst = c; wd = d; } }
        if (te[k] < lo) lo = te[k]; if (te[k] > hi) hi = te[k];
        if (k % 20 == 0) audio_pump();
    }
    if (h0 > hi) hi = h0; if (h1 > hi) hi = h1; if (h0 < lo) lo = h0; if (h1 < lo) lo = h1;
    lo -= 20; hi += 40;
    int X0 = 4, X1 = W - 4, Y0 = LIST_Y + 26, Y1 = LIST_Y + 26 + 104;
    #define PY(v) (Y1 - (int)(((v) - lo) * (Y1 - Y0) / (hi - lo)))
    gfx_px sky = ui_th == 1 ? GFX_ARGB(0xff, 0xd0, 0xe4, 0xf4) : ui_night() ? TH[T_BG] : GFX_ARGB(0xff, 0x14, 0x22, 0x34);
    ui_rrect(X0, Y0, X1 - X0, Y1 - Y0, 8, sky);
    for (int y = Y0 + 8; y < Y1; y += 26) gfx_hline(&S, X0 + 6, y, X1 - X0 - 12, TH[T_LINE]);      /* faint grid */
    gfx_px gr = ui_night() ? GFX_ARGB(0xff, 0x50, 0x10, 0x08) : GFX_ARGB(0xff, 0x6a, 0x58, 0x3a), rid = ui_night() ? TH[T_DIM] : GFX_ARGB(0xff, 0xc8, 0xa8, 0x70);
    for (int x = X0 + 1; x < X1 - 1; x++) { int k = (x - X0) * (NLOS - 1) / (X1 - X0 - 1); int y = PY(te[k]); if (y < Y1 - 1) gfx_vline(&S, x, y, Y1 - 1 - y, gr); }
    for (int x = X0 + 1; x < X1 - 2; x++) { int k = (x - X0) * (NLOS - 1) / (X1 - X0 - 1), k2 = (x + 1 - X0) * (NLOS - 1) / (X1 - X0 - 1);
        ui_seg(x, PY(te[k]), x + 1, PY(te[k2]), 0.8f, rid); }                                       /* the ridge line, smooth */
    for (int k = 2; k < NLOS - 2; k += 3) {                        /* the 60 % Fresnel boundary under the path */
        float f = (float)k / (NLOS - 1), d = f * D_, los = h0 + (h1 - h0) * f, r1 = bm_sqrt(2.0763f * d * (D_ - d) / D_);
        int x = X0 + k * (X1 - X0 - 1) / (NLOS - 1), y = PY(los - 0.6f * r1); if (y > Y0 && y < Y1) ui_seg(x, y, x, y, 1.2f, TH[T_ACC]);
    }
    gfx_px pc = blocked ? TH[T_RED] : TH[T_GRN];
    ui_seg(X0 + 6, PY(h0), X1 - 7, PY(h1), 1.6f, pc);
    ui_seg(X0 + 6, PY(h0), X0 + 6, PY(h0), 4.5f, TH[T_INFO]); ui_seg(X1 - 7, PY(h1), X1 - 7, PY(h1), 4.5f, TH[T_ACC]);
    ui_halo(X0 + 12, PY(h0) - 18 < Y0 + 2 ? Y0 + 2 : PY(h0) - 18, "ME", UF_SMALL, TH[T_TXT]);
    { int w = ui_w(s->call, UF_SMALL); ui_halo(X1 - 14 - w, PY(h1) - 18 < Y0 + 2 ? Y0 + 2 : PY(h1) - 18, s->call, UF_SMALL, TH[T_TXT]); }
    #undef PY
    int y = Y1 + 6;                                                /* verdict chip + facts */
    p = ps(t, blocked ? "BLOCKED BY TERRAIN" : fres ? "FRESNEL ZONE OBSTRUCTED" : "CLEAR LINE OF SIGHT");
    int w = ui_w(t, UF_BOLD) + 40; ui_rrect(X0, y, w, 26, 13, pc); ui_icon(blocked || fres ? UI_WARN : UI_CHECK, X0 + 8, y + 4, 18, TH[T_ONACC], 0, 0);
    if (fres && !blocked) ui_rrect(X0, y, w, 26, 13, TH[T_ACC]), ui_icon(UI_WARN, X0 + 8, y + 4, 18, TH[T_ONACC], 0, 0);
    ui_text(X0 + 32, y + (26 - ui_cell(UF_BOLD)) / 2, t, UF_BOLD, TH[T_ONACC]);
    float mi = km / 1.609344f;
    p = pu(t, (uint32_t)mi); *p++ = '.'; p = pu(p, (uint32_t)(mi * 10) % 10); p = ps(p, " mi  "); p = pu(p, (uint32_t)b); p = ps(p, " deg");
    if (blocked || fres) { p = ps(p, "   worst "); p = pi(p, (int32_t)worst); p = ps(p, " m at "); p = pu(p, (uint32_t)(wd / 1609.344f)); ps(p, " mi"); }
    ui_text(X0 + w + 10, y + 5, t, UF_BODY, TH[T_TXT]);
    p = ps(t, "me "); p = pi(p, g0); p = ps(p, " m + "); p = pi(p, C.ant); p = ps(p, " m antenna    them "); p = pi(p, g1); p = ps(p, " m, antenna "); p = pi(p, (int32_t)h1); ps(p, " m");
    if (y + 30 < BTN_Y - 16) ui_text(X0 + 2, y + 30, t, UF_BODY, TH[T_DIM]);
}

/* ---- list screens: HEARD, SETTINGS, BEACON (1 when drawn) */
#define SPP (ROWS - 1)                                              /* settings per page: 7 */
static int ui_body(void)
{
    char t[100], *p; uint32_t now = icap_ticks();
    if (tab == 0) {                                                 /* HEARD: time, call (bold), via chip, type, text */
        int n = D->nhd < NHEARD ? D->nhd : NHEARD, hr = D->is.st != AIS_OFF ? ROWS - 1 : ROWS;
        if (!n) { ui_icon(UI_HEARD, W / 2 - 24, LIST_Y + 40, 48, TH[T_DIM], TH[T_ACC], 0); row(4, "  listening... 144.390 / 144.800, squelch open", C_DIM); }
        for (int r = 0; r < hr && r + scroll < n; r++) {
            struct heard *h = &D->hd[(D->nhd - 1 - r - scroll) % NHEARD]; int y = LIST_Y + 2 + r * ROW_H; gfx_px c = r == 0 && !scroll ? TH[T_TXT] : TH[T_DIM];
            ui_stripe(r);
            t[0] = h->hms[0]; t[1] = h->hms[1]; t[2] = ':'; t[3] = h->hms[2]; t[4] = h->hms[3]; t[5] = 0; ui_text(6, y + 5, t, UF_SMALL, TH[T_DIM]);
            pn(t, h->line, 9); for (p = t; *p; p++) if (*p == ' ') { *p = 0; break; }
            ui_text(50, y + 3, t, UF_BOLD, r == 0 && !scroll ? TH[T_ACC] : TH[T_TXT]);
            pn(t, h->line + 10, 9); for (p = t; *p; p++) if (*p == ' ') { *p = 0; break; }
            ui_chip(142, y + 3, t, UF_SMALL, streq(t, "DIR") ? TH[T_ONACC] : TH[T_TXT], streq(t, "DIR") ? TH[T_GRN] : streq(t, "IS") ? TH[T_SEL] : TH[T_KEY]);
            pn(t, h->line + 20, 8); for (p = t; *p; p++) if (*p == ' ') { *p = 0; break; }
            ui_text(226, y + 5, t, UF_SMALL, TH[T_INFO]);
            pn(t, h->line + 29, 40); ui_text(290, y + 3, t, UF_BODY, c);
        }
        ui_scrollbar(n, hr);
        if (hr < ROWS) { char s[80]; ais_status(&D->is, now, D->ig.gated, s); int y = LIST_Y + 2 + (ROWS - 1) * ROW_H;
            gfx_fill(&S, 0, y, W, ROW_H, TH[T_SURF]); ui_icon(UI_IS, 6, y + 3, 16, D->is.st == AIS_UP ? TH[T_GRN] : TH[T_DIM], 0, 0);
            ui_text(28, y + 3, s, UF_BODY, D->is.st == AIS_UP ? TH[T_GRN] : TH[T_DIM]); }
        return 1;
    }
    if (tab == 1) {                                                 /* STATIONS: symbol, call, distance + bearing, speed, age */
        sort_stations(); int y0 = LIST_Y + 2;
        static const char *const FL[] = { "ALL", "MOVING", "WEATHER", "OBJECTS" };
        if (sfilt == 2) return 0;                                   /* the weather table: as it was (compat fonts) */
        ui_label(48, y0 + 6, "CALL", TH[T_DIM]); ui_label(200, y0 + 6, "DISTANCE", TH[T_DIM]); ui_label(320, y0 + 6, "SPEED", TH[T_DIM]); ui_label(410, y0 + 6, "HEARD", TH[T_DIM]);
        if (!norder) row(2, "  none yet", C_DIM);
        sym_open();
        for (int r = 1; r < ROWS - 1 && r - 1 + scroll < norder; r++) {
            struct station *s = &D->st[order[r - 1 + scroll]]; float km; int b, y = y0 + r * ROW_H; int fresh = now - s->last < 600000;
            ui_stripe(r);
            if (!sym_draw(s->symtab, s->sym[0], 22, y + 11, 16)) ui_seg(22, y + 11, 22, y + 11, 4, TH[T_ACC]);
            ui_text(48, y + 3, s->call, UF_BOLD, fresh ? TH[T_TXT] : TH[T_DIM]);
            if (s->has_pos && dist_brg(s->lat, s->lon, &km, &b)) { float mi = km / 1.609344f; p = pu(t, (uint32_t)mi); if (mi < 10) { *p++ = '.'; p = pu(p, (uint32_t)(mi * 10) % 10); } p = ps(p, " mi ");
                ps(p, ui_compass(b)); ui_text(200, y + 3, t, UF_BODY, TH[T_TXT]);
                float a = b * 0.01745329f, sn = bm_sin(a), cs = bm_cos(a); int cx = 186, cy = y + 11;
                float P[6] = { cx + sn * 7, cy - cs * 7, cx - sn * 5 + cs * 5, cy + cs * 5 + sn * 5, cx - sn * 5 - cs * 5, cy + cs * 5 - sn * 5 }; ui_poly(P, 3, TH[T_ACC]); }
            else ui_text(200, y + 3, "-", UF_BODY, TH[T_DIM]);
            if (s->has_spd && s->kmh > 3) { p = pu(t, (uint32_t)(s->kmh / 1.609344f + 0.5f)); ps(p, " mph"); ui_text(320, y + 3, t, UF_BODY, TH[T_GRN]); }
            age(t, now - s->last); ui_chip(410, y + 2, t, UF_SMALL, fresh ? TH[T_ONACC] : TH[T_TXT], fresh ? TH[T_GRN] : TH[T_KEY]);
        }
        if (sym_fd >= 0) { icap_close(sym_fd); sym_fd = -1; }
        ui_scrollbar(norder, ROWS - 2);
        for (int i = 0; i < 4; i++) button(i, 4, FL[i], i == sfilt ? C_ACC : C_TXT);
        return 1;
    }
    if (tab == 3 && !setv) {                                        /* BEACON: tiles, then the details */
        static const char *const MODE[] = { "OFF", "FIXED", "SMART" };
        int y = LIST_Y + 4; char f[12];
        ui_tile(4, y, 116, "MY CALL", mycall[0] ? mycall : "SET MYCALL", mycall[0] ? TH[T_ACC] : TH[T_RED]);
        ui_tile(124, y, 112, "BEACON", MODE[C.beacon], C.beacon ? TH[T_GRN] : TH[T_DIM]);
        fq_item(C.fidx, f); p = ps(t, f); ps(p, hfm ? " USB" : " FM"); ui_tile(240, y, 116, "FREQ (TOUCH)", t, TH[T_TXT]);
        ui_tile(360, y, 116, "CHANNEL", channel_busy() ? "BUSY" : "CLEAR", channel_busy() ? TH[T_RED] : TH[T_GRN]);
        ui_kv_y = y + 40;
        if (my_fix) { p = pdeg(t, my_lat, 1); p = ps(p, "  "); pdeg(p, my_lon, 0); } else ps(t, "no GPS fix (MENU > SET > GPS)");
        ui_kv(&ui_kv_y, "POSITION", t, my_fix ? TH[T_TXT] : TH[T_RED]);
        p = ps(t, C.compressed ? "compressed" : "plain"); p = ps(p, ", symbol "); *p++ = C.sym[0]; *p++ = C.sym[1]; p = ps(p, ", "); ps(p, C.path); ui_kv(&ui_kv_y, "FORMAT", t, TH[T_TXT]);
        ui_kv(&ui_kv_y, "COMMENT", C.comment, TH[T_TXT]);
        p = pu(t, beacons); p = ps(p, " sent  "); ps(p, txstat); ui_kv(&ui_kv_y, "LAST TX", t, txstat[0] == 's' ? TH[T_GRN] : TH[T_ACC]);
        p = pu(t, D->m.frames); p = ps(p, " frames, "); p = pu(p, D->m.fixed); p = ps(p, " repaired, "); p = pu(p, (uint32_t)D->m.nslice); ps(p, " slicers");
        ui_kv(&ui_kv_y, "DECODER", t, TH[T_DIM]);
        if (gpx_msg[0]) ui_kv(&ui_kv_y, "GPX", gpx_msg, TH[T_GRN]);
        p = ps(t, "BCN "); ps(p, MODE[C.beacon]);
        button(0, 6, "BEACON", C_ACC); button(1, 6, t, C.beacon ? C_GRN : C_TXT); button(2, 6, C.compressed ? "COMPRESS" : "PLAIN", C_TXT);
        button(3, 6, "OBJECT", C_TXT); button(4, 6, "SETTINGS", C_TXT); button(5, 6, "MY GPX", mycall[0] ? C_TXT : C_DIM);
        return 1;
    }
    if (tab == 3 && setv && setv != 2) {                            /* SETTINGS: 7 per page, key / value / help */
        int pg = setv == 1 ? 0 : setv - 2, pb = pg * SPP, np = (NSK + SPP - 1) / SPP;
        for (int i = pb; i < pb + SPP && i < NSK; i++) { char v[48]; int r = i - pb, y = LIST_Y + 2 + r * ROW_H; ui_stripe(r);
            ui_text(6, y + 3, SKEY[i], UF_BOLD, TH[T_TXT]); cfg_get(i, v); pn(t, v, 20);
            ui_text(118, y + 3, t[0] ? t : "-", UF_BODY, t[0] ? TH[T_ACC] : TH[T_DIM]); ui_text(268, y + 3, SHELP[i], UF_BODY, TH[T_DIM]);
            ui_icon(UI_BACK, W - 16, y + 5, 12, TH[T_DIM], 0, 1); }
        button(0, 4, "BACK", C_TXT); button(1, 4, "MAPS", C_TXT); button(2, 4, sym_set == 1 ? "SYM BILLY" : sym_set == 2 ? "SYM APRS.FI" : "SYM DOTS", C_TXT);
        p = ps(t, "PAGE "); p = pu(p, (uint32_t)pg + 1); *p++ = '/'; pu(p, (uint32_t)np); button(3, 4, t, C_ACC);
        return 1;
    }
    return 0;
}
static int ui_set_touch(int x, int y, int r)                       /* SETTINGS pages (1: handled) */
{
    int b, np = (NSK + SPP - 1) / SPP, pg = setv == 1 ? 0 : setv - 2;
    if ((b = btn_at(x, y, 4)) == 0) setv = 0; else if (b == 1) { setv = 2; scroll = 0; }
    else if (b == 2) { sym_set = (sym_set + 1) % 3; if (sym_fd >= 0) icap_close(sym_fd); sym_fd = -1; cfg_save(); }
    else if (b == 3) { pg = (pg + 1) % np; setv = pg ? pg + 2 : 1; }
    else if (r >= 0 && r < SPP && pg * SPP + r < NSK) { int kr = pg * SPP + r; char v[48]; compose(4, 0); CP.key = kr; scpy(CP.f[0], SHELP[kr], sizeof CP.f[0]);
        cfg_get(kr, v); scpy(CP.f[1], v, sizeof CP.f[1]); while (CP.f[1][CP.len[1]]) CP.len[1]++; }
    return 1;
}
