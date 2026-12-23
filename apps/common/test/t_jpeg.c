/* host test of ../jpeg_dec.h + ../imgscale.h + ../jpeg_enc.h (our own T.81 code).
 *   t_jpeg dec IN.jpg OUT.ppm [TW TH [fill]]   decode (and scale / crop to TW x TH); prints size, mode, time
 *   t_jpeg enc IN.ppm OUT.jpg [QUALITY]        encode (rows streamed one at a time, as the SSTV receiver does)
 * Heap budget as in the app: the decoder's work area is limited to WORK bytes (default 60000). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../jpeg_dec.h"
#include "../jpeg_enc.h"
static int rd(void *c, uint8_t *b, int n) { return (int)fread(b, 1, (size_t)n, (FILE *)c); }
static int wr(void *c, const uint8_t *b, int n) { return (int)fwrite(b, 1, (size_t)n, (FILE *)c); }
int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    if (!strcmp(argv[1], "dec")) {
        FILE *f = fopen(argv[2], "rb"); if (!f) return 2;
        static struct jpgd D; struct isc S; int r = jpgd_head(&D, rd, f);
        if (r) { printf("refused: %d\n", r); return 3; }
        int tw = argc > 5 ? atoi(argv[4]) : D.w, th = argc > 5 ? atoi(argv[5]) : D.h, fill = argc > 6 ? atoi(argv[6]) : 0;
        uint32_t work = getenv("WORK") ? (uint32_t)atoi(getenv("WORK")) : 60000u; if (tw == D.w && th == D.h && argc <= 5) work = isc_need(tw, 32);
        uint8_t *w = malloc(work), *row = malloc((size_t)tw * 3), *img = malloc((size_t)tw * th * 3);
        clock_t t0 = clock();
        r = jpgd_start(&D, &S, tw, th, fill, w, work);
        if (r) { printf("start: %d (work %u, need %u)\n", r, work, isc_need(tw, D.mh)); return 3; }
        int n = 0; while ((r = isc_row(&S, row)) == 1) memcpy(img + (size_t)n++ * tw * 3, row, (size_t)tw * 3);
        double ms = (clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
        printf("%dx%d comps %d sampling %dx%d ri %d -> %dx%d rows %d %s, %.1f ms, struct %zu B + work %u B, ret %d\n", D.w, D.h, D.nc, D.hmax, D.vmax, D.ri, tw, th, n,
               D.dc_only ? "DC-only" : "full IDCT", ms, sizeof D, isc_need(tw, D.mh), r);
        FILE *o = fopen(argv[3], "wb"); fprintf(o, "P6 %d %d 255\n", tw, th); fwrite(img, 1, (size_t)tw * th * 3, o); fclose(o);
        return r < 0 ? 4 : 0;
    }
    FILE *f = fopen(argv[2], "rb"); int w, h, mx; if (!f || fscanf(f, "P6 %d %d %d", &w, &h, &mx) != 3) return 2; fgetc(f);
    uint8_t *img = malloc((size_t)w * h * 3); if (fread(img, 1, (size_t)w * h * 3, f) != (size_t)w * h * 3) return 2; fclose(f);
    FILE *o = fopen(argv[3], "wb");
    static struct jpge E; uint8_t *work = malloc(jpge_need(w));
    if (jpge_begin(&E, w, h, argc > 4 ? atoi(argv[4]) : 85, "B-ICAT SSTV test", wr, o, work, jpge_need(w))) return 3;
    int rows = getenv("ROWS") ? atoi(getenv("ROWS")) : h;                  /* fewer rows: a cut picture             */
    for (int y = 0; y < rows && y < h; y++) jpge_row(&E, img + (size_t)y * w * 3);
    int r = jpge_end(&E); fclose(o);
    printf("encoded %dx%d, struct %zu B + work %u B, ret %d\n", w, h, sizeof E, jpge_need(w), r);
    return r ? 4 : 0;
}
