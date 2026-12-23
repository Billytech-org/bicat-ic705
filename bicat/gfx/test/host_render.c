/* Host test: render FRANKEN-Verter™ UI states and a font specimen (all 96 glyphs, both sizes) into ARGB4444 raw
 * files (480 x 120) for test/preview.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../frank_ui.h"

static gfx_px fb[FRANK_UI_W * FRANK_UI_H];
static int16_t eye[2400];

static void synth_4fsk(double sps, double noise, int16_t scale)
{
    srand(7);
    int nsym = (int)(sizeof eye / sizeof eye[0] / sps) + 2;
    int lv[] = { -3, -1, 1, 3 };
    double *sym = malloc(sizeof(double) * nsym);
    for (int k = 0; k < nsym; k++) sym[k] = lv[rand() & 3];
    for (unsigned i = 0; i < sizeof eye / sizeof eye[0]; i++) {
        double t = i / sps; int k = (int)t; double f = t - k;
        double a = sym[k], b = sym[k + 1];
        double v = a + (b - a) * (1 - cos(M_PI * (f < 0.5 ? 0 : (f - 0.5) * 2))) / 2;   /* raised-cosine edge */
        v += noise * ((rand() / (double)RAND_MAX) * 2 - 1);
        eye[i] = (int16_t)(v / 3 * scale);
    }
    free(sym);
}

static void dump(const char *name, const struct frank_ui *u)
{
    struct gfx_surf s = { fb, FRANK_UI_W, FRANK_UI_H, FRANK_UI_W };
    memset(fb, 0, sizeof fb);
    frank_ui_draw(&s, u);
    FILE *f = fopen(name, "wb"); fwrite(fb, sizeof fb, 1, f); fclose(f);
}

/* Font specimen: every glyph of font_8x16 and font_12x24 (codes 32..127), plus sample lines. */
static void specimen(const char *name)
{
    struct gfx_surf s = { fb, FRANK_UI_W, FRANK_UI_H, FRANK_UI_W };
    gfx_px w = GFX_ARGB(255, 255, 255, 255), a = GFX_ARGB(255, 255, 200, 60);
    char row[64];
    memset(fb, 0, sizeof fb);
    gfx_fill(&s, 0, 0, FRANK_UI_W, FRANK_UI_H, GFX_ARGB(255, 16, 20, 28));
    for (int r = 0, c = 32; c < 128; r++) {                 /* 8x16: 60 per row */
        int n = 0;
        while (c < 128 && n < 60) row[n++] = (char)c++;
        row[n] = 0; gfx_text(&s, 0, r * 16, row, GFX_FONT_S, w);
    }
    gfx_text(&s, 296, 16, "14.074 MHz -12dB", GFX_FONT_S, a);
    for (int r = 0, c = 32; c < 128; r++) {                 /* 12x24: 40 per row */
        int n = 0;
        while (c < 128 && n < 40) row[n++] = (char)c++;
        row[n] = 0; gfx_text(&s, 0, 34 + r * 24, row, GFX_FONT_L, w);
    }
    gfx_text(&s, 216, 82, "N0CALL 7.040", GFX_FONT_L, a);
    FILE *f = fopen(name, "wb"); fwrite(fb, sizeof fb, 1, f); fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char path[512];
    struct frank_ui u = {0};

    snprintf(path, sizeof path, "%s/ui_idle.raw", dir); dump(path, &u);

    synth_4fsk(5.0, 0.15, 8000);
    u = (struct frank_ui){ .mode = FUI_YSF, .locked = 1, .level = 78, .ber_x10 = 12, .dur_ms = 4300,
                           .src = "N0CALL", .dst = "ALL", .info = "DG-ID 0  V/D mode 2",
                           .eye = eye, .eye_n = 2400, .sps_q8 = 5 * 256, .eye_scale = 8000 };
    snprintf(path, sizeof path, "%s/ui_ysf24k.raw", dir); dump(path, &u);

    synth_4fsk(5.0 / 3, 0.15, 8000);
    u.eye_n = 800; u.sps_q8 = (5 * 256) / 3; u.mode = FUI_DMR; u.ber_x10 = 87;
    strcpy(u.dst, "TG 3100"); strcpy(u.info, "CC 1  TS 2");
    snprintf(path, sizeof path, "%s/ui_dmr8k.raw", dir); dump(path, &u);

    synth_4fsk(10.0, 0.6, 8000);
    u = (struct frank_ui){ .mode = FUI_NXDN, .locked = 0, .tx = 1, .level = 15, .ber_x10 = 214, .dur_ms = 900,
                           .src = "N0CALL", .dst = "TG 65000", .info = "RAN 1",
                           .eye = eye, .eye_n = 2400, .sps_q8 = 10 * 256, .eye_scale = 8000 };
    snprintf(path, sizeof path, "%s/ui_nxdn_tx.raw", dir); dump(path, &u);

    snprintf(path, sizeof path, "%s/zz_font_specimen.raw", dir); specimen(path);
    return 0;
}
