/* beastui_scr.h - BillyBEAST restyle: themes, the pack loader and the screens (NAV.OVL's OVL_TAB entries o_*), on the
 * kit of beastui.h. Included by beastovl.h after beastui.h. SPDX-License-Identifier: MIT */
static const gfx_px THEMES[2][T_N] UI_RO = {
#define G(r, g, b) GFX_ARGB(0xff, r, g, b)
    { G(0x0e, 0x12, 0x18), G(0x1a, 0x21, 0x2b), G(0x2a, 0x33, 0x40), G(0xf2, 0xf2, 0xf2), G(0x98, 0xa4, 0xb2), G(0xff, 0x9a, 0x2e),
      G(0x4c, 0xe0, 0x70), G(0xff, 0x5a, 0x50), G(0x2c, 0x4c, 0x7c), G(0x30, 0x3a, 0x48), G(0x40, 0xb8, 0xff), G(0x10, 0x10, 0x10),
      GFX_ARGB(0xc0, 0, 0, 0), G(0x0c, 0x5a, 0x34) },                                                    /* dark (and night) */
    { G(0xf4, 0xf4, 0xf0), G(0xdc, 0xe2, 0xea), G(0xc8, 0xd0, 0xdc), G(0x00, 0x00, 0x00), G(0x40, 0x4c, 0x58), G(0xc0, 0x48, 0x00),
      G(0x00, 0x80, 0x30), G(0xc8, 0x10, 0x10), G(0xff, 0xd0, 0xa0), G(0xa0, 0xa8, 0xb4), G(0x00, 0x60, 0xc0), G(0xff, 0xff, 0xff),
      GFX_ARGB(0xe0, 0xff, 0xff, 0xff), G(0x0a, 0x6a, 0x3a) } };                                         /* day: sunlight */
#undef G
UI_FN int ui_sun_night(void)                                       /* 1 night, 0 day, -1 unknown (no GPS UTC or no position) */
{
    int32_t la, lo; const char *d = ST ? ST->utc_date : 0, *t = ST ? ST->utc_time : 0;
    if (!ST || !ST->utc_ok || !x_pos(&la, &lo)) return -1;
#define D2(s) (((s)[0] - '0') * 10 + (s)[1] - '0')
    float el = ui_sun_elev(2000 + D2(d + 4), D2(d + 2), D2(d), (float)(D2(t) * 3600 + D2(t + 2) * 60 + D2(t + 4)), la / 1e6f, lo / 1e6f);
#undef D2
    return el < -0.833f;                                            /* sunset / sunrise: the Sun's centre with refraction */
}
UI_FN void ui_set_theme(int force)
{
    int t = ui_theme;
    if (t == 3) {                                                  /* auto: by the sun, every minute; no UTC / position: the clock */
        if (!force && ui_th >= 0 && icap_ticks() - ui_sun_t < 60000u) return;
        ui_sun_t = icap_ticks(); int n = ui_sun_night();
        if (n < 0) { struct icap_time c; n = icap_clock_now(&c) == 0 && (c.hour >= 20 || c.hour < 6); }
        t = n ? 2 : 1;
    }
    if (t == ui_th && !force) return;
    if ((t == 2) != (ui_th == 2) && MP.fd >= 0) { icap_close(MP.fd); MP.fd = -1; pk_cur = -1; }   /* the map palette again (night tints it) */
    ui_th = t; for (int i = 0; i < T_N; i++) TH[i] = THEMES[t == 1][i];
}
UI_FN void ui_start(void)
{
    UP = 0; ui_set_theme(1);
    uint8_t *b = UI_BASE();
#ifndef BEAST_WEB
    if ((uint32_t)S.px != 0x20870000u || S.stride != W || (uint32_t)b + UI_RAM > UI_T2_END) return;   /* not the layout we know */
#endif
    int fd = icap_open(ui_fsize == 2 ? OS("BFONTL.PAK") : OS("BFONT.PAK"), ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, UI_RAM); icap_close(fd);
    if (n < 8 || b[0] != 'B' || b[1] != 'F' || b[2] != 'N' || b[3] != '1' || (int)ui_rd16(b + 6) != n || b[4] < 4 || b[5] < UI_NICON) return;
    UP = b;
}
/* ================================================================ OVL_TAB entries (the window's hooks) */
/* status strip: wordmark, chips (packets, stations, TX), GPS, APRS-IS, the theme chip (touch: dark > day > night > auto) */
UI_FN void o_title(void)
{
    char t[40], *p; int x, cy = (LIST_Y - ui_cell(UF_SMALL)) / 2;
    ui_set_theme(0);
    gfx_fill(&S, 0, 0, W, LIST_Y, TH[T_SURF]); gfx_hline(&S, 0, LIST_Y - 1, W, TH[T_LINE]);
    x = ui_text(6, (LIST_Y - ui_cell(UF_BODY)) / 2, OS("Billy"), UF_BODY, TH[T_ACC]);
    x = ui_text(x, (LIST_Y - ui_cell(UF_BOLD)) / 2, OS("BEAST"), UF_BOLD, TH[T_ACC]) + 14;
    if (!UP) x = 96;
    uint32_t v[3] = { D->packets, (uint32_t)D->nst, tx_count }; static const uint8_t IC[3] UI_RO = { UI_RX, UI_STATIONS, UI_TX };
    for (int k = 0; k < 3; k++) { ui_icon(IC[k], x, 3, 14, TH[T_DIM], TH[T_ACC], 0); pu(t, v[k]); x = ui_text(x + (UP ? 16 : 0), cy, t, UF_SMALL, TH[T_TXT]) + 12; }
    gfx_px g = my_fix ? TH[T_GRN] : TH[T_RED]; ui_icon(UI_GPS, x, 3, 14, g, g, 0);
    if (my_fix) { p = pdeg(t, my_lat, 1); *p++ = ' '; pdeg(p, my_lon, 0); } else ps(t, OS("NO FIX"));
    x = ui_text(x + (UP ? 17 : 0), cy, t, UF_SMALL, my_fix ? TH[T_TXT] : TH[T_RED]) + 12;
    if (D->is.st != AIS_OFF) ui_icon(UI_IS, x, 3, 14, D->is.st == AIS_UP ? TH[T_GRN] : TH[T_DIM], 0, 0);
    static const char TN[4][6] UI_RO = { "DARK", "DAY", "NIGHT", "AUTO" };
    const char *tn = ui_theme == 3 ? (ui_th == 2 ? OS("AUTO N") : OS("AUTO D")) : TN[ui_theme & 3];
    int w = ui_w(tn, UF_SMALL); ui_chip(W - w - 16, 2, tn, UF_SMALL, TH[T_DIM], TH[T_KEY]);
}
UI_FN void o_tabs(void)
{
    static const uint8_t IC[NTAB] UI_RO = { UI_MAP, UI_NAV, UI_HEARD, UI_STATIONS, UI_MSG, UI_BEACON, UI_EXIT };
    gfx_fill(&S, 0, TAB_Y, W, H - TAB_Y, TH[T_SURF]); gfx_hline(&S, 0, TAB_Y, W, TH[T_LINE]);
    int unread = 0; for (int i = 0; i < NMSG && i < D->nms; i++) unread |= D->ms[i].tome && !D->ms[i].out && icap_ticks() - D->ms[i].t < 600000u;
    for (int i = 0; i < NTAB; i++) {
        int x = i * TABW, w0 = i == NTAB - 1 ? W - x : TABW, on = TABID[i] == tab && card < 0 && !conv[0];
        gfx_px c = on ? TH[T_ACC] : TH[T_DIM];
        if (on) { gfx_fill(&S, x, TAB_Y + 1, w0, H - TAB_Y - 1, TH[T_KEY]); gfx_fill(&S, x + 8, TAB_Y + 1, w0 - 16, 3, TH[T_ACC]); }
        if (UP) { ui_icon(IC[i], x + (w0 - 18) / 2, TAB_Y + 5, 18, on ? TH[T_ACC] : TH[T_TXT], TH[T_ACC], 0);
                  int tw = ui_w(TABS[i], UF_SMALL); ui_text(x + (w0 - tw) / 2, TAB_Y + 23, TABS[i], UF_SMALL, c);
                  if (i == 4 && unread) ui_icon(UI_DOT, x + w0 / 2 + 6, TAB_Y + 3, 10, TH[T_RED], 0, 0); }
        else { int tw = ui_w(TABS[i], UF_BODY); ui_text(x + (w0 - tw) / 2, TAB_Y + 10, TABS[i], UF_BODY, on ? TH[T_ACC] : TH[T_TXT]); }
    }
}
/* c says what the button is: C_ACC primary (filled), C_GRN on, C_RED stop / delete, C_DIM not available, C_TXT plain;
 * a first character below 32 is an icon (UI_* + 1) drawn before the label */
UI_FN void o_button(int i, int n, const char *t, gfx_px c)
{
    int w = W / n, x = i * w + 3, bw = w - 6, pr = ui_tx >= 0 && icap_ticks() - ui_tt < 350u && btn_at(ui_tx, ui_ty, n) == i, ic = -1;
    if ((unsigned char)t[0] < 32) { ic = t[0] - 1; t++; }
    gfx_px bg = c == TH[T_ACC] ? TH[T_ACC] : TH[T_KEY], fg = c == TH[T_ACC] ? TH[T_ONACC] : c;
    if (pr) bg = TH[T_SEL];
    int y = BTN_Y + (pr ? 2 : 0); ui_rrect(x, y, bw, BTN_H - 2, 7, bg);
    if (c == TH[T_GRN]) gfx_fill(&S, x + 10, BTN_Y + BTN_H - 6, bw - 20, 2, TH[T_GRN]);   /* "on" */
    int iw = ic >= 0 && UP ? 22 : 0, f = ui_w(t, UF_BOLD) + iw <= bw - 8 ? UF_BOLD : UF_SMALL, tw = ui_w(t, f) + iw, tx = x + (bw - tw) / 2;
    if (iw) ui_icon(ic, tx, y + (BTN_H - 2 - 18) / 2, 18, fg, TH[T_ACC], 0);
    ui_text(tx + iw, y + (BTN_H - 2 - ui_cell(f)) / 2, t, f, fg);
}

/* ---- map: 0 begin a frame, 1 label (x, y = the marker, t the text), 2 own position, 3 chrome (t = the layer chip),
 * 4 no GPS. Labels avoid each other and the markers already placed: right, left, above, below, else not drawn. */
#define UI_NRECT 28
static int16_t ui_rc[UI_NRECT][4]; static int ui_nrc;
UI_FN int ui_free(int x, int y, int w, int h)
{
    if (x < 0 || x + w > W || y < MAP_Y || y + h > MAP_Y + MAP_H) return 0;
    for (int i = 0; i < ui_nrc; i++) if (x < ui_rc[i][0] + ui_rc[i][2] && ui_rc[i][0] < x + w && y < ui_rc[i][1] + ui_rc[i][3] && ui_rc[i][1] < y + h) return 0;
    return 1;
}
UI_FN void ui_take(int x, int y, int w, int h) { if (ui_nrc < UI_NRECT) { ui_rc[ui_nrc][0] = (int16_t)x; ui_rc[ui_nrc][1] = (int16_t)y; ui_rc[ui_nrc][2] = (int16_t)w; ui_rc[ui_nrc][3] = (int16_t)h; ui_nrc++; } }
UI_FN void ui_scale(void)                                           /* scale bar (ft / mi), bottom left */
{
    char t[16], *p; int32_t la, lo; map_latlon(W / 2, MAP_Y + MAP_H / 2, &la, &lo); float lat = la * 1.745329e-8f;
    float mpp = 156543.03f * bm_cos(lat) / (float)(1u << MP.z), ft = mpp * 3.28084f * 90;          /* feet in 90 px */
    static const uint32_t NS[14] UI_RO = { 50, 100, 200, 500, 1000, 2640, 5280, 10560, 26400, 52800, 105600, 264000, 528000, 1056000 };
    uint32_t v = NS[0]; for (int k = 0; k < 14; k++) if (NS[k] <= ft) v = NS[k];
    int px = (int)(v / (mpp * 3.28084f) + 0.5f), x = 10, y = MAP_Y + MAP_H - 12 - (RT.active ? 22 : 0);   /* above the route strip */
    if (v >= 2640) { p = v >= 5280 ? pu(t, v / 5280) : ps(t, OS("0.5")); ps(p, OS(" MI")); } else { p = pu(t, v); ps(p, OS(" FT")); }
    for (int k = 0; k < 2; k++) { float r = k ? 1.2f : 2.5f; gfx_px c = k ? TH[T_TXT] : TH[T_HALO];
        ui_seg(x, y, x + px, y, r, c); ui_seg(x, y - 5, x, y, r, c); ui_seg(x + px, y - 5, x + px, y, r, c); }
    ui_halo(x + px + 6, y - ui_cell(UF_SMALL) + 3, t, UF_SMALL, TH[T_TXT]);
}
UI_FN int o_map(int what, int x, int y, const char *t, gfx_px c)
{
    if (what == 0) { ui_nrc = 0; ui_take(0, MAP_Y, 40, 90); ui_take(W - 40, MAP_Y, 40, 60); ui_take(0, MAP_Y + MAP_H - 24, 140, 24); return 0; }   /* zoom, chip + north, scale */
    if (what == 1) {
        int w = ui_w(t, UF_SMALL) + 2, h = ui_cell(UF_SMALL) + 2;
        int cx[4] = { x + 10, x - 10 - w, x - w / 2, x - w / 2 }, cy[4] = { y - h / 2, y - h / 2, y - 10 - h, y + 10 };
        ui_take(x - 7, y - 7, 14, 14);                              /* its own marker */
        for (int k = 0; k < 4; k++) if (ui_free(cx[k], cy[k], w, h)) { ui_take(cx[k], cy[k], w, h); ui_halo(cx[k] + 1, cy[k] + 1, t, UF_SMALL, c); return 1; }
        return 0;
    }
    if (what == 2) {                                                /* own position: a heading arrow when moving, else a dot */
        if (my_kmh > 3 && my_crs >= 0) {
            float a = my_crs * 0.01745329f, sn = bm_sin(a), cs = bm_cos(a), P[6];
            static const int8_t Q[2][6] UI_RO = { { 0, -13, 9, 10, 0, 5 }, { 0, -13, 0, 5, -9, 10 } };    /* two convex halves */
            for (int h = 0; h < 2; h++) { for (int i = 0; i < 3; i++) { float qx = Q[h][2 * i], qy = Q[h][2 * i + 1]; P[2 * i] = x + qx * cs - qy * sn; P[2 * i + 1] = y + qx * sn + qy * cs; }
                ui_poly(P, 3, TH[T_INFO]); }
        } else { ui_seg(x, y, x, y, 9, (gfx_px)((TH[T_INFO] & 0x0fff) | 0x6000)); ui_seg(x, y, x, y, 6, TH[T_TXT] == 0xf000 ? 0xffff : 0xffff); ui_seg(x, y, x, y, 4.5f, TH[T_INFO]); }
        return 0;
    }
    if (what == 3) {                                                /* layer chip, north arrow, zoom buttons, scale bar */
        int w = ui_w(t, UF_SMALL) + 30; ui_rrect(W - w - 4, MAP_Y + 3, w, 20, 10, TH[T_HALO]); ui_icon(UI_LAYERS, W - w + 2, MAP_Y + 5, 15, TH[T_TXT], TH[T_ACC], 0);
        ui_text(W - w + 22, MAP_Y + 3 + (20 - ui_cell(UF_SMALL)) / 2, t, UF_SMALL, TH[T_TXT]);
        ui_rrect(W - 34, MAP_Y + 26, 28, 28, 14, TH[T_HALO]); ui_icon(UI_NORTH, W - 30, MAP_Y + 28, 20, TH[T_RED], TH[T_TXT], 0);
        if (!UP) (gfx_text)(&S, W - 24, MAP_Y + 32, OS("N"), GFX_FONT_S, TH[T_RED]);
        for (int k = 0; k < 2; k++) { int zx = 4, zy = MAP_Y + 22 + 34 * k; ui_rrect(zx, zy, 30, 30, 8, TH[T_SURF]); ui_icon(k ? UI_MINUS : UI_PLUS, zx + 6, zy + 6, 18, TH[T_TXT], 0, 0);
            if (!UP) (gfx_text)(&S, zx + 9, zy + 3, k ? OS("-") : OS("+"), GFX_FONT_L, TH[T_TXT]); }
        ui_scale();
        return 0;
    }
    if (what == 4) ui_chip(W / 2 - 50, MAP_Y + MAP_H - 24, OS("NO GPS LOCK"), UF_SMALL, TH[T_ONACC], TH[T_ACC]);
    return 0;
}

/* ---- the turn card (NAV with a road route) */
UI_FN int ui_turn_icon(int t, int *mir)
{
    *mir = t == NAV_SLIGHT_L || t == NAV_RAMP_L || t == NAV_KEEP_L || t == NAV_LEFT || t == NAV_SHARP_L;
    switch (t) { case NAV_SLIGHT_L: case NAV_RAMP_L: case NAV_SLIGHT_R: case NAV_RAMP_R: return UI_M_SLIGHT;
        case NAV_KEEP_L: case NAV_KEEP_R: return UI_M_KEEP; case NAV_LEFT: case NAV_RIGHT: return UI_M_TURN;
        case NAV_SHARP_L: case NAV_SHARP_R: return UI_M_SHARP; case NAV_UTURN: return UI_M_UTURN; case NAV_ARRIVE: return UI_M_ARRIVE; }
    return UI_M_STRAIGHT;
}
UI_FN void o_banner(int y, int h, int big)
{
    char t[96], nm[48], *p; int nx = RT.next < RT.ns ? RT.next : RT.ns - 1; if (nx < 0) return;
    struct nav_step *s = &RT.S[nx]; int32_t dist = (int32_t)s->at_m - RT.pos_m; int mir;
    gfx_px wt = ui_th == 1 ? 0xffff : TH[T_TXT];                     /* white on the green banner */
    gfx_fill(&S, 0, y, W, h, TH[T_GO]);                              /* opaque: the overlay plane shows Icom's screen through alpha */
    int ic = ui_turn_icon(RT.arrived ? NAV_ARRIVE : s->turn, &mir), is = big ? h - 10 : h - 4;
    if (UP) ui_icon(ic, 8, y + (h - is) / 2, is, wt, TH[T_DIM], mir); else turn_icon(34, y + h / 2 - 8, RT.arrived ? NAV_ARRIVE : s->turn, wt);
    p_dist(t, RT.arrived ? 0 : dist);
    int tx = UP ? 12 + is : 72;
    if (RT.arrived) ui_text(tx, y + 4, OS("ARRIVED"), UF_BOLD, wt);
    else if (!big) tx = ui_text(tx, y + (h - ui_cell(UF_BOLD)) / 2, t, UF_BOLD, wt) - 100;   /* the map's strip: one line */
    else { char num[12]; int k = 0; while (t[k] && t[k] != ' ' && k < 11) { num[k] = t[k]; k++; } num[k] = 0;   /* "0.4" big, "mi" after it */
           int x2 = ui_text(tx, y + 2, num, UF_BIG, wt); ui_text(x2 + 4, y + 2 + ui_cell(UF_BIG) - ui_cell(UF_BOLD) - 2, t + k + (t[k] ? 1 : 0), UF_BOLD, wt); }
    scpy(nm, rt_name(s->name), sizeof nm);
    p = ps(t, RT.arrived ? OS("at your destination") : nav_turn_name(s->turn)); if (nm[0] && !RT.arrived && s->turn != NAV_ARRIVE) { p = ps(p, s->turn == NAV_STRAIGHT ? OS(" on ") : OS(" onto ")); pn(p, nm, 40); }
    if (big) ui_text(tx, y + h - ui_cell(UF_BODY) - 5, t, UF_BODY, wt); else ui_text(tx + 110, y + (h - ui_cell(UF_BODY)) / 2, t, UF_BODY, wt);
    if (RT.off_cnt) { int w = ui_w(OS("OFF ROUTE"), UF_SMALL) + 12; ui_chip(W - w - 6, y + 6, OS("OFF ROUTE"), UF_SMALL, 0xffff, TH[T_RED]); }
}
UI_FN void o_route(void)
{
    char t[100], nm[48], *p, a[24], b[24]; int mir;
    o_banner(LIST_Y, 72, 1);
    int nx = RT.next < RT.ns ? RT.next : RT.ns - 1, y = LIST_Y + 76;
    int32_t left = (int32_t)RT.len_m - RT.pos_m; if (left < 0) left = 0;
    uint32_t rem_s = RT.len_m ? (uint32_t)((float)RT.time_ds / 10.0f * (float)left / (float)RT.len_m) : 0;
    p_dist(a, left); p = b; if (rem_s >= 3600) { p = pu(p, rem_s / 3600); p = ps(p, OS(" h ")); } p = pu(p, rem_s / 60 % 60); ps(p, OS(" min"));
    ui_tile(4, y, 112, OS("TO GO"), a, TH[T_TXT]); ui_tile(120, y, 112, OS("TIME"), b, TH[T_TXT]); rt_eta(t, rem_s); ui_tile(236, y, 112, OS("ARRIVE"), t, TH[T_ACC]);
    p = pu(t, (uint32_t)(my_kmh / 1.609344f + 0.5f)); ps(p, OS(" MPH")); ui_tile(352, y, 124, OS("SPEED"), t, TH[T_TXT]);
    y += 44;
    if (nx + 1 < RT.ns && !RT.arrived) { struct nav_step *s = &RT.S[nx + 1]; scpy(nm, rt_name(s->name), sizeof nm);
        int ic = ui_turn_icon(s->turn, &mir); ui_text(6, y + 4, OS("THEN"), UF_SMALL, TH[T_DIM]); ui_icon(ic, 46, y, 20, TH[T_TXT], TH[T_DIM], mir);
        p = ps(t, nav_turn_name(s->turn)); if (nm[0]) { *p++ = ' '; p = pn(p, nm, 30); } p = ps(p, OS("  in ")); p_dist(p, (int32_t)(s->at_m - RT.S[nx].at_m));
        ui_text(UP ? 72 : 46, y + 2, t, UF_BODY, TH[T_TXT]); }
    y += 22;
    rt_road_now(nm, sizeof nm); p = ps(t, OS("on ")); pn(p, nm[0] ? nm : OS("(unnamed road)"), 40); int xe = ui_text(6, y + 2, t, UF_BODY, TH[T_DIM]);
    const char *cr = OS("(C) OPENSTREETMAP, ODBL"); int cx = W - ui_w(cr, UF_SMALL) - 6; ui_text(cx, BTN_Y - ui_cell(UF_SMALL) - 2, cr, UF_SMALL, TH[T_DIM]);
    if (RT.msg[0] && xe + 16 + ui_w(RT.msg, UF_BODY) < cx) ui_text(xe + 16, y + 2, RT.msg, UF_BODY, TH[T_DIM]);
    button(0, 5, OS("GO TO"), C_TXT); button(1, 5, OS("MAP"), C_ACC); button(2, 5, voice_on ? OS("VOICE ON") : OS("VOICE OFF"), voice_on ? C_GRN : C_DIM);
    button(3, 5, RT.sim ? OS("SIM ON") : OS("SIM"), RT.sim ? C_GRN : C_TXT); button(4, 5, OS("STOP"), C_RED);
}

/* ---- station card */
UI_FN void o_card(void)
{
    struct station *s = &D->st[card]; char t[100], *p; uint32_t now = icap_ticks(); float km; int b;
    int y = LIST_Y + 4, have = s->has_pos && dist_brg(s->lat, s->lon, &km, &b), fresh = now - s->last < 600000;
    ui_rrect(4, y, W - 8, 40, 8, TH[T_SURF]);
    sym_open(); int sy = sym_draw(s->symtab, s->sym[0], 28, y + 20, 24); if (sym_fd >= 0) { icap_close(sym_fd); sym_fd = -1; }
    if (!sy) ui_icon(UI_PIN, 16, y + 10, 24, TH[T_ACC], TH[T_TXT], 0);
    ui_text(48, y + 2, s->call, UF_BOLD, TH[T_ACC]);
    p = ps(t, aprs_type_name[s->type]); p = ps(p, OS("  ")); p = pu(p, s->count); ps(p, OS(" packets")); ui_text(48, y + 20, t, UF_BODY, TH[T_DIM]);
    age(t, now - s->last); p = t; while (*p) p++; ps(p, OS(" ago"));
    ui_chip(W - ui_w(t, UF_SMALL) - 24, y + 11, t, UF_SMALL, fresh ? TH[T_ONACC] : TH[T_TXT], fresh ? TH[T_GRN] : TH[T_KEY]);
    y += 44;
    if (have) {                                                     /* tiles: distance, bearing (with its arrow), speed, altitude */
        float mi = km / 1.609344f; p = pu(t, (uint32_t)mi); *p++ = '.'; p = pu(p, (uint32_t)(mi * 10) % 10); ps(p, OS(" MI")); ui_tile(4, y, 116, OS("DISTANCE"), t, TH[T_TXT]);
        p = pu(t, (uint32_t)b); ps(p, OS(" DEG")); ui_tile(124, y, 116, OS("BEARING"), t, TH[T_TXT]); ui_arrow(220, y + 18, b, 11, TH[T_ACC]);
        if (s->has_spd) { p = pu(t, (uint32_t)(s->kmh / 1.609344f + 0.5f)); p = ps(p, OS(" MPH")); if (s->course >= 0) { *p++ = ' '; ps(p, ui_compass(s->course)); } } else ps(t, OS("-"));
        ui_tile(244, y, 116, OS("SPEED"), t, s->has_spd && s->kmh > 3 ? TH[T_GRN] : TH[T_TXT]);
        if (s->has_alt) { p = pi(t, (int32_t)(s->alt * 3.28084f)); ps(p, OS(" FT")); } else ps(t, OS("-")); ui_tile(364, y, 112, OS("ALTITUDE"), t, TH[T_TXT]);
        y += 40;
    }
    ui_kv_y = y;
    ui_kv(OS("HEARD"), s->via, TH[T_TXT]);
    if (s->has_pos) { p = pdeg(t, s->lat, 1); p = ps(p, OS("  ")); pdeg(p, s->lon, 0); ui_kv(OS("POSITION"), t, TH[T_TXT]); }
    if (s->dev[0] && s->dev[0] != '-') ui_kv(OS("DEVICE"), s->dev, TH[T_TXT]);
    if (s->text[0]) ui_kv(OS("COMMENT"), s->text, TH[T_TXT]);
    if (s->mice) ui_kv(OS("MIC-E"), s->mice <= 8 ? aprs_mice_msg[s->mice - 1] : OS("Custom"), s->mice == 1 ? TH[T_RED] : TH[T_TXT]);
    if (gpx_msg[0]) ui_kv(OS("GPX"), gpx_msg, TH[T_GRN]);
    button(0, 6, OS("BACK"), C_TXT); button(1, 6, OS("MESSAGE"), C_ACC); button(2, 6, OS("ON MAP"), s->has_pos ? C_TXT : C_DIM); button(3, 6, OS("NAV TO"), s->has_pos ? C_GRN : C_DIM);
    button(4, 6, OS("LOS"), s->has_pos ? C_TXT : C_DIM); button(5, 6, OS("GPX"), s->has_pos ? C_TXT : C_DIM);
}

/* ---- line of sight: terrain with earth bulge (k = 4/3), the path, the 60 % first-Fresnel boundary at 144.39 MHz */
UI_FN void o_los(int i)
{
    struct station *s = &D->st[i]; char t[100], *p; struct los L;
    ui_icon(UI_LOS, 6, LIST_Y + 3, 18, TH[T_TXT], TH[T_ACC], 0);
    p = ps(t, OS("LINE OF SIGHT TO ")); ps(p, s->call); ui_text(UP ? 30 : 6, LIST_Y + 3, t, UF_BOLD, TH[T_TXT]);
    button(0, 4, OS("BACK"), C_TXT);
    const char *e = los_prof(i, &L); if (e) { row(2, e, C_DIM); return; }
    float *te = L.te, km = L.km, D_ = L.D_, h0 = L.h0, h1 = L.h1, lo = L.lo, hi = L.hi, worst = L.worst, wd = L.wd; int b = L.b, g0 = L.g0, g1 = L.g1, blocked = L.blocked, fres = L.fres;
    int X0 = 4, X1 = W - 4, Y0 = LIST_Y + 26, Y1 = LIST_Y + 26 + 104;
    #define PY(v) (Y1 - (int)(((v) - lo) * (Y1 - Y0) / (hi - lo)))
    ui_rrect(X0, Y0, X1 - X0, Y1 - Y0, 8, ui_th == 1 ? GFX_ARGB(0xff, 0xd0, 0xe4, 0xf4) : GFX_ARGB(0xff, 0x14, 0x22, 0x34));
    for (int y = Y0 + 8; y < Y1; y += 26) gfx_hline(&S, X0 + 6, y, X1 - X0 - 12, TH[T_LINE]);      /* faint grid */
    for (int x = X0 + 1; x < X1 - 1; x++) { int k = (x - X0) * (NLOS - 1) / (X1 - X0 - 1); int y = PY(te[k]); if (y < Y1 - 1) gfx_vline(&S, x, y, Y1 - 1 - y, GFX_ARGB(0xff, 0x6a, 0x58, 0x3a)); }
    for (int x = X0 + 1; x < X1 - 2; x++) { int k = (x - X0) * (NLOS - 1) / (X1 - X0 - 1), k2 = (x + 1 - X0) * (NLOS - 1) / (X1 - X0 - 1);
        ui_seg(x, PY(te[k]), x + 1, PY(te[k2]), 0.8f, GFX_ARGB(0xff, 0xc8, 0xa8, 0x70)); }        /* the ridge line, smooth */
    for (int k = 2; k < NLOS - 2; k += 3) {
        float f = (float)k / (NLOS - 1), d = f * D_, los = h0 + (h1 - h0) * f, r1 = bm_sqrt(2.0763f * d * (D_ - d) / D_);
        int x = X0 + k * (X1 - X0 - 1) / (NLOS - 1), y = PY(los - 0.6f * r1); if (y > Y0 && y < Y1) ui_seg(x, y, x, y, 1.2f, TH[T_ACC]);
    }
    gfx_px pc = blocked ? TH[T_RED] : fres ? TH[T_ACC] : TH[T_GRN];
    ui_seg(X0 + 6, PY(h0), X1 - 7, PY(h1), 1.6f, pc);
    ui_seg(X0 + 6, PY(h0), X0 + 6, PY(h0), 4.5f, TH[T_INFO]); ui_seg(X1 - 7, PY(h1), X1 - 7, PY(h1), 4.5f, TH[T_ACC]);
    ui_halo(X0 + 12, PY(h0) - 18 < Y0 + 2 ? Y0 + 2 : PY(h0) - 18, OS("ME"), UF_SMALL, TH[T_TXT]);
    { int w = ui_w(s->call, UF_SMALL); ui_halo(X1 - 14 - w, PY(h1) - 18 < Y0 + 2 ? Y0 + 2 : PY(h1) - 18, s->call, UF_SMALL, TH[T_TXT]); }
    #undef PY
    int y = Y1 + 6;                                                /* verdict pill + facts */
    p = ps(t, blocked ? OS("BLOCKED BY TERRAIN") : fres ? OS("FRESNEL ZONE OBSTRUCTED") : OS("CLEAR LINE OF SIGHT"));
    int w = ui_w(t, UF_BOLD) + (UP ? 40 : 16); ui_rrect(X0, y, w, 26, 13, pc); ui_icon(blocked || fres ? UI_WARN : UI_CHECK, X0 + 8, y + 4, 18, TH[T_ONACC], 0, 0);
    ui_text(X0 + (UP ? 32 : 8), y + (26 - ui_cell(UF_BOLD)) / 2, t, UF_BOLD, TH[T_ONACC]);
    float mi = km / 1.609344f;
    p = pu(t, (uint32_t)mi); *p++ = '.'; p = pu(p, (uint32_t)(mi * 10) % 10); p = ps(p, OS(" mi  ")); p = pu(p, (uint32_t)b); p = ps(p, OS(" deg"));
    if (blocked || fres) { p = ps(p, OS("   worst ")); p = pi(p, (int32_t)worst); p = ps(p, OS(" m at ")); p = pu(p, (uint32_t)(wd / 1609.344f)); ps(p, OS(" mi")); }
    ui_text(X0 + w + 10, y + 5, t, UF_BODY, TH[T_TXT]);
    p = ps(t, OS("me ")); p = pi(p, g0); p = ps(p, OS(" m + ")); p = pi(p, C.ant); p = ps(p, OS(" m antenna    them ")); p = pi(p, g1); p = ps(p, OS(" m, antenna ")); p = pi(p, (int32_t)h1); ps(p, OS(" m"));
    if (y + 30 < BTN_Y - 16) ui_text(X0 + 2, y + 30, t, UF_BODY, TH[T_DIM]);
}

/* ---- list screens: HEARD, STATIONS, BEACON, SETTINGS (1 when drawn) */
UI_FN int o_body(void)
{
    char t[100], *p; uint32_t now = icap_ticks();
    if (tab == 0) {                                                 /* HEARD: time, call (bold), via chip, type, text */
        int n = D->nhd < NHEARD ? D->nhd : NHEARD, hr = D->is.st != AIS_OFF ? ROWS - 1 : ROWS;
        if (!n) { ui_icon(UI_HEARD, W / 2 - 24, LIST_Y + 30, 48, TH[T_DIM], TH[T_ACC], 0); ui_text(60, LIST_Y + 90, OS("listening... 144.390 / 144.800, squelch open"), UF_BODY, TH[T_DIM]); }
        for (int r = 0; r < hr && r + scroll < n; r++) {
            struct heard *h = &D->hd[(D->nhd - 1 - r - scroll) % NHEARD]; int y = LIST_Y + 2 + r * ROW_H; gfx_px c = r == 0 && !scroll ? TH[T_TXT] : TH[T_DIM];
            ui_stripe(r);
            t[0] = h->hms[0]; t[1] = h->hms[1]; t[2] = ':'; t[3] = h->hms[2]; t[4] = h->hms[3]; t[5] = 0; ui_text(6, y + ui_rty(UF_SMALL), t, UF_SMALL, TH[T_DIM]);
            pn(t, h->line, 9); for (p = t; *p; p++) if (*p == ' ') { *p = 0; break; }
            ui_text(50, y + ui_rty(UF_BOLD), t, UF_BOLD, r == 0 && !scroll ? TH[T_ACC] : TH[T_TXT]);
            pn(t, h->line + 10, 9); for (p = t; *p; p++) if (*p == ' ') { *p = 0; break; }
            int dir = streq(t, OS("DIR"));
            ui_chip(142, y + ui_rty(UF_SMALL) - 2, t, UF_SMALL, dir ? TH[T_ONACC] : TH[T_TXT], dir ? TH[T_GRN] : streq(t, OS("IS")) ? TH[T_SEL] : TH[T_KEY]);
            pn(t, h->line + 20, 8); for (p = t; *p; p++) if (*p == ' ') { *p = 0; break; }
            ui_text(226, y + ui_rty(UF_SMALL), t, UF_SMALL, TH[T_INFO]);
            pn(t, h->line + 29, 40); ui_text(290, y + ui_rty(UF_BODY), t, UF_BODY, c);
        }
        ui_scrollbar(n, hr);
        if (hr < ROWS) { char s[80]; ais_status(&D->is, now, D->ig.gated, s); int y = LIST_Y + 2 + (ROWS - 1) * ROW_H;
            gfx_fill(&S, 0, y, W, ROW_H, TH[T_SURF]); ui_icon(UI_IS, 6, y + (ROW_H - 16) / 2, 16, D->is.st == AIS_UP ? TH[T_GRN] : TH[T_DIM], 0, 0);
            ui_text(28, y + ui_rty(UF_BODY), s, UF_BODY, D->is.st == AIS_UP ? TH[T_GRN] : TH[T_DIM]); }
        return 1;
    }
    if (tab == 1 && sfilt != 2) {                                   /* STATIONS (the weather table stays the window's) */
        static const char FL[4][8] UI_RO = { "ALL", "MOVING", "WEATHER", "OBJECTS" };
        sort_stations(); int y0 = LIST_Y + 2, ty = ui_rty(UF_SMALL);
        ui_text(48, y0 + ty, OS("CALL"), UF_SMALL, TH[T_DIM]); ui_text(200, y0 + ty, OS("DISTANCE"), UF_SMALL, TH[T_DIM]);
        ui_text(320, y0 + ty, OS("SPEED"), UF_SMALL, TH[T_DIM]); ui_text(410, y0 + ty, OS("HEARD"), UF_SMALL, TH[T_DIM]);
        if (!norder) ui_text(48, y0 + 2 * ROW_H, OS("none yet"), UF_BODY, TH[T_DIM]);
        sym_open();
        for (int r = 1; r < ROWS - 1 && r - 1 + scroll < norder; r++) {
            struct station *s = &D->st[order[r - 1 + scroll]]; float km; int b, y = y0 + r * ROW_H, cy = y + ROW_H / 2, fresh = now - s->last < 600000;
            ui_stripe(r);
            if (!sym_draw(s->symtab, s->sym[0], 22, cy, 16)) ui_seg(22, cy, 22, cy, 4, TH[T_ACC]);
            ui_text(48, y + ui_rty(UF_BOLD), s->call, UF_BOLD, fresh ? TH[T_TXT] : TH[T_DIM]);
            if (s->has_pos && dist_brg(s->lat, s->lon, &km, &b)) { float mi = km / 1.609344f; p = pu(t, (uint32_t)mi); if (mi < 10) { *p++ = '.'; p = pu(p, (uint32_t)(mi * 10) % 10); } p = ps(p, OS(" mi "));
                ps(p, ui_compass(b)); ui_text(200, y + ui_rty(UF_BODY), t, UF_BODY, TH[T_TXT]); ui_arrow(186, cy, b, 7, TH[T_ACC]); }
            else ui_text(200, y + ui_rty(UF_BODY), OS("-"), UF_BODY, TH[T_DIM]);
            if (s->has_spd && s->kmh > 3) { p = pu(t, (uint32_t)(s->kmh / 1.609344f + 0.5f)); ps(p, OS(" mph")); ui_text(320, y + ui_rty(UF_BODY), t, UF_BODY, TH[T_GRN]); }
            age(t, now - s->last); ui_chip(410, y + ui_rty(UF_SMALL) - 2, t, UF_SMALL, fresh ? TH[T_ONACC] : TH[T_TXT], fresh ? TH[T_GRN] : TH[T_KEY]);
        }
        if (sym_fd >= 0) { icap_close(sym_fd); sym_fd = -1; }
        ui_scrollbar(norder, ROWS - 2);
        for (int i = 0; i < 4; i++) button(i, 4, FL[i], i == sfilt ? C_ACC : C_TXT);
        return 1;
    }
    if (tab == 3 && !setv) {                                        /* BEACON: tiles, then the details */
        static const char MODE[3][6] UI_RO = { "OFF", "FIXED", "SMART" };
        int y = LIST_Y + 4, busy = channel_busy(); char f[12];
        ui_tile(4, y, 116, OS("MY CALL"), mycall[0] ? mycall : OS("SET MYCALL"), mycall[0] ? TH[T_ACC] : TH[T_RED]);
        ui_tile(124, y, 112, OS("BEACON"), MODE[C.beacon], C.beacon ? TH[T_GRN] : TH[T_DIM]);
        fq_item(C.fidx, f); p = ps(t, f); ps(p, hfm ? OS(" USB") : OS(" FM")); ui_tile(240, y, 116, OS("FREQ (TOUCH)"), t, TH[T_TXT]);
        ui_tile(360, y, 116, OS("CHANNEL"), busy ? OS("BUSY") : OS("CLEAR"), busy ? TH[T_RED] : TH[T_GRN]);
        ui_kv_y = y + 40;
        if (my_fix) { p = pdeg(t, my_lat, 1); p = ps(p, OS("  ")); pdeg(p, my_lon, 0); } else ps(t, OS("no GPS fix (MENU > SET > GPS)"));
        ui_kv(OS("POSITION"), t, my_fix ? TH[T_TXT] : TH[T_RED]);
        p = ps(t, C.compressed ? OS("compressed") : OS("plain")); p = ps(p, OS(", symbol ")); *p++ = C.sym[0]; *p++ = C.sym[1]; p = ps(p, OS(", ")); ps(p, C.path); ui_kv(OS("FORMAT"), t, TH[T_TXT]);
        ui_kv(OS("COMMENT"), C.comment, TH[T_TXT]);
        p = pu(t, beacons); p = ps(p, OS(" sent  ")); ps(p, txstat); ui_kv(OS("LAST TX"), t, txstat[0] == 's' ? TH[T_GRN] : TH[T_ACC]);
        p = pu(t, D->m.frames); p = ps(p, OS(" frames, ")); p = pu(p, D->m.fixed); p = ps(p, OS(" repaired, ")); p = pu(p, (uint32_t)D->m.nslice); ps(p, OS(" slicers"));
        ui_kv(OS("DECODER"), t, TH[T_DIM]);
        if (gpx_msg[0]) ui_kv(OS("GPX"), gpx_msg, TH[T_GRN]);
        p = ps(t, OS("BCN ")); ps(p, MODE[C.beacon]);
        button(0, 6, OS("BEACON"), C_ACC); button(1, 6, t, C.beacon ? C_GRN : C_TXT); button(2, 6, C.compressed ? OS("COMPRESS") : OS("PLAIN"), C_TXT);
        button(3, 6, OS("OBJECT"), C_TXT); button(4, 6, OS("SETTINGS"), C_TXT); button(5, 6, OS("MY GPX"), mycall[0] ? C_TXT : C_DIM);
        return 1;
    }
    if (tab == 3 && setv && setv != 2) {                            /* SETTINGS: SPP per page, key / value / help */
        int pg = setv == 1 ? 0 : setv - 2, pb = pg * SPP, np = (NSK + SPP - 1) / SPP;
        for (int i = pb; i < pb + SPP && i < NSK; i++) { char v[48]; int r = i - pb, y = LIST_Y + 2 + r * ROW_H; ui_stripe(r);
            ui_text(6, y + ui_rty(UF_BOLD), SKEY[i], UF_BOLD, TH[T_TXT]); cfg_get(i, v); pn(t, v, 20);
            ui_text(118, y + ui_rty(UF_BODY), t[0] ? t : OS("-"), UF_BODY, t[0] ? TH[T_ACC] : TH[T_DIM]); ui_text(268, y + ui_rty(UF_BODY), SHELP[i], UF_BODY, TH[T_DIM]);
            ui_icon(UI_BACK, W - 16, y + (ROW_H - 12) / 2, 12, TH[T_DIM], 0, 1); }
        button(0, 4, OS("BACK"), C_TXT); button(1, 4, OS("MAPS"), C_TXT); button(2, 4, sym_set == 1 ? OS("SYM BILLY") : sym_set == 2 ? OS("SYM APRS.FI") : OS("SYM DOTS"), C_TXT);
        p = ps(t, OS("PAGE ")); p = pu(p, (uint32_t)pg + 1); *p++ = '/'; pu(p, (uint32_t)np); button(3, 4, t, C_ACC);
        return 1;
    }
    return 0;
}

/* ---- night: the finished frame (or a partial map redraw's box) to dim red, before present. Luminance to red at
 * 9/16 for full white (map tiles and symbols 5/16, tinted as read), a trace of green; the map tiles, symbols, routes and every colour of the window go with it */
UI_FN uint32_t ui_red(uint32_t v, uint32_t k)                      /* one pixel to dim red (white: k / 16); a red one stays */
{
    uint32_t r = v >> 8 & 15, g = v >> 4 & 15, b = v & 15, l = (r * 5 + g * 9 + b * 2) >> 4;
    if (!b && g < 2 && g * 6 <= r) return v;                               /* dimmed already (a partial redraw does the map again) or pure red */
    return (v & 0xf000) | ((l * k + 8) >> 4) << 8 | (l + (k == 9 ? 6 : 8)) >> 4 << 4;
}
UI_FN void o_post(int x0, int y0, int x1, int y1)
{
    if (ui_th != 2) return;
    for (int y = y0; y <= y1; y++) { gfx_px *p = S.px + y * S.stride + x0; for (int x = x0; x <= x1; x++, p++) *p = (gfx_px)ui_red(*p, 9); }
}
UI_FN void o_tint(uint16_t *c, int n) { if (ui_th == 2) for (int i = 0; i < n; i++) c[i] = (uint16_t)ui_red(c[i], 5); }   /* the map: dimmer than the text */
UI_FN void o_theme(void) { ui_set_theme(1); }
