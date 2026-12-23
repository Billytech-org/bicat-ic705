/* airdump.c - what is on the air, frame by frame, at a FIXED polarity: for radio day (docs/RADIO_DAY_FRANKEN705.md).
 *
 *   airdump PCM [MODE]      PCM: raw s16le mono 24 kHz, the FM discriminator in the golden convention (+3 = negative
 *                           sample, i.e. the sample is minus the frequency offset); tools/franken_air.py writes it from
 *                           an RTL-SDR capture, one key-up per file. MODE: dmr p25 nxdn ysf m17 (default: all five).
 *
 * The TH-D74 lesson behind fkhost section 7, applied to a real transmitter: a receiver that detects polarity by
 * itself passes an inverted transmitter, so this one never does. The input is cut into bursts (gaps over 100 ms);
 * each burst is sliced per mode at every timing phase in quarter samples, both polarities, no gain adaptation
 * (threshold midway between the inner and outer level clusters); the phase with the most sync words wins. Then
 * every frame found is decoded and printed:
 *   DMR   sync kind (MS / BS / DMO voice or data) and, on data syncs, the slot type (CC, data type)
 *   P25   NAC, DUID, and the status symbol after every 70 bits (TIA-102.BAAA). FRANKEN sends 00 in all of them;
 *         radio day compares that with a real subscriber unit
 *   NXDN  LICH (RFCT, USC, option, direction), SACCH (SR, RAN, message type), FACCH1 (message type, source > dest)
 *   YSF   the 4 FICH bytes (FI, CS, CM, BN, BT, FN, FT, DT, DG-ID), CRC-checked: the FT2D is the reference
 *   M17   the sync of every frame (preamble, LSF with its CRC, stream, EOT)
 * and per burst a verdict: NORMAL (the standard's polarity: +3 = frequency above the carrier) or INVERTED. Polarity
 * is decided by the frames that DECODE, not by sync counts: DMR's voice and data syncs, M17's LSF and stream syncs
 * are each other's negation, and M17's preamble negated is itself one symbol later.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "dv_rx.h"

#define MAXS (24000L * 120)
static int16_t PCM[MAXS]; static long N;
static float Y[MAXS], LEV[MAXS / 5]; static uint8_t BIT[2 * MAXS / 5]; static float SOFT[2 * MAXS / 5]; static int nsym;
static float a_out, a_in; static double LO, LI; static long NO;  /* levels of the frames that decode */
static long SEG0, SEG1;                       /* the burst being sliced (24 kHz samples)                          */
#define UP 4                                  /* timing search in quarter samples                                 */

static void filt(int mode)                    /* the receive RRC (matched to the transmitter's) over the whole file */
{
    int nt = mode == DV_MODE_NXDN ? 81 : 41; const float *h = mode == DV_MODE_NXDN ? dv_rrc2400 : dv_rrc4800;
    for (long c = 0; c < N; c++) { float y = 0; for (int k = 0; k < nt; k++) { long i = c - k; if (i >= 0) y += h[k] * PCM[i]; } Y[c] = y; }
}
static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return x < y ? -1 : x > y; }
static void slice(int mode, int phase, int inv)   /* phase in 1/UP samples; the filter delay is in the search      */
{
    int sps = mode == DV_MODE_NXDN ? 10 : 5; nsym = 0;
    for (long q = SEG0 * UP + phase; q / UP + 1 < SEG1 && nsym < (int)(sizeof LEV / sizeof LEV[0]); q += sps * UP) {
        long c = q / UP; float f = (float)(q % UP) / UP, y = Y[c] + f * (Y[c + 1] - Y[c]);
        LEV[nsym++] = inv ? y : -y;
    }
    /* outer / inner threshold: the running mean of |level| over +-32 symbols (2 units for 4FSK levels 1 and 3),
     * local so that a level changing along the burst does not move it. Only symbols that carry signal count: at
     * the burst edges the window would otherwise take in the silence and drop the threshold (every inner symbol
     * of the first and last frames read as outer) */
    double m = 0; int nm = 0; float mx = 0;
    for (int i = 0; i < nsym; i++) { float v = LEV[i] < 0 ? -LEV[i] : LEV[i]; if (v > mx) mx = v; }
    for (int i = 0; i < nsym; i++) { float v = LEV[i] < 0 ? -LEV[i] : LEV[i]; if (v > 0.1f * mx) { m += v; nm++; } }
    float floor_ = nm ? (float)(0.3 * m / nm) : 0;
    static double P[sizeof LEV / sizeof LEV[0] + 1]; static int C[sizeof LEV / sizeof LEV[0] + 1]; P[0] = 0; C[0] = 0;
    for (int i = 0; i < nsym; i++) { float v = LEV[i] < 0 ? -LEV[i] : LEV[i]; int on = v > floor_; P[i + 1] = P[i] + (on ? v : 0); C[i + 1] = C[i] + on; }
    for (int i = 0; i < nsym; i++) {
        int lo = i > 32 ? i - 32 : 0, hi = i + 33 < nsym ? i + 33 : nsym, c = C[hi] - C[lo];
        float thr = c ? (float)((P[hi] - P[lo]) / c) : floor_, v = LEV[i];
        BIT[2 * i] = v < 0; BIT[2 * i + 1] = (uint8_t)((v < 0 ? -v : v) > thr);
        if (thr > 0) { SOFT[2 * i] = -v / thr; SOFT[2 * i + 1] = ((v < 0 ? -v : v) - thr) / thr; }   /* > 0 means 1 */
        else SOFT[2 * i] = SOFT[2 * i + 1] = 0;
    }
}
static void levels(int from, int to)          /* mean |level| of the outer and inner symbols in [from, to)        */
{
    double so = 0, si = 0; int no = 0, ni = 0;
    for (int i = from; i < to && i < nsym; i++) { float v = LEV[i] < 0 ? -LEV[i] : LEV[i]; if (BIT[2 * i + 1]) { so += v; no++; } else { si += v; ni++; } }
    a_out = no ? (float)(so / no) : 0; a_in = ni ? (float)(si / ni) : 0;
}
static uint64_t symword(int at, int nbits) { uint64_t w = 0; for (int i = 0; i < nbits; i++) w = w << 1 | (at >= 0 && at * 2 + i < 2 * nsym ? BIT[at * 2 + i] : 0); return w; }
static int hd(uint64_t a, uint64_t b) { return __builtin_popcountll(a ^ b); }
static float soft(int bit) { return SOFT[bit]; }   /* soft decisions: the FEC gets its full margin */

/* ---------------------------------------------------------------- per mode: count syncs, then decode the frames */
struct syn { uint64_t w; int nbits, maxe; const char *name; };
static const struct syn SY[6][8] = {
    [DV_MODE_DMR]  = { { DMR_SYNC_MS_VOICE, 48, 4, "MS-voice" }, { DMR_SYNC_MS_DATA, 48, 4, "MS-data" }, { DMR_SYNC_BS_VOICE, 48, 4, "BS-voice" },
                       { DMR_SYNC_BS_DATA, 48, 4, "BS-data" }, { DMR_SYNC_TS1_VOICE, 48, 4, "DMO1-voice" }, { DMR_SYNC_TS1_DATA, 48, 4, "DMO1-data" },
                       { DMR_SYNC_TS2_VOICE, 48, 4, "DMO2-voice" }, { DMR_SYNC_TS2_DATA, 48, 4, "DMO2-data" } },
    [DV_MODE_P25]  = { { P25_FS, 48, 4, "FS" } },
    [DV_MODE_NXDN] = { { NXDN_FSW, 20, 1, "FSW" } },
    [DV_MODE_YSF]  = { { YSF_SYNC, 40, 3, "SYNC" } },
    [DV_MODE_M17]  = { { 0x7777u, 16, 0, "PRE" }, { M17_SYNC_LSF, 16, 1, "LSF" }, { M17_SYNC_STREAM, 16, 1, "S" }, { M17_SYNC_EOT, 16, 0, "EOT" } },
};
static const int SYMS[6] = { 0, 144, 72, 192, 480, 192 };   /* by DV_MODE_*: symbols to the next possible sync   */
static int sync_at(int mode, int i, int *which)
{
    int off = mode == DV_MODE_DMR ? 54 : 0;                    /* DMR: the sync sits mid-burst (bits 108-155)      */
    for (int k = 0; k < 8 && SY[mode][k].nbits; k++)
        if (hd(symword(i + off, SY[mode][k].nbits), SY[mode][k].w) <= SY[mode][k].maxe) { *which = k; return 1; }
    return 0;
}
static int count(int mode)
{
    int c = 0, w;
    for (int i = 0; i < nsym; ) { if (sync_at(mode, i, &w)) { c++; i += SYMS[mode] - 2; } else i++; }
    return c;
}

static int frames(int mode, int print)        /* returns the frames that decode (CRC / FEC / parity checked)      */
{
    int good = 0, w;
    for (int i = 0; i < nsym; ) {
        if (!sync_at(mode, i, &w)) { i++; continue; }
        char line[512], *q = line; int step = SYMS[mode], ok = 0;
        q += sprintf(q, "  %8.3f s  %-10s", (SEG0 + (double)i * (mode == DV_MODE_NXDN ? 10 : 5)) / 24000.0, SY[mode][w].name);
        if (mode == DV_MODE_DMR) {
            uint8_t bu[264]; for (int k = 0; k < 264; k++) bu[k] = BIT[2 * i + k];
            if (strstr(SY[mode][w].name, "data")) { int cc, dt, e = dmr_slot_type_get(bu, &cc, &dt);
                ok = e >= 0 && e <= 1 && dt <= 9; q += sprintf(q, " slot type CC %d DT %d (%d bit errors)%s", cc, dt, e, ok ? "" : "  BAD"); }
            else q += sprintf(q, " voice burst A");
        } else if (mode == DV_MODE_P25) {
            int nid = (int)symword(i + 24, 16), nac = nid >> 4, duid = nid & 15;
            int len = duid == 0 ? 396 : duid == 3 ? 72 : duid == 5 || duid == 10 ? 864 : duid == 15 || duid == 7 ? 180 : 72;
            ok = duid == 0 || duid == 3 || duid == 5 || duid == 10 || duid == 15 || duid == 7 || duid == 12;
            q += sprintf(q, " NAC %03X DUID %2d %-5s status", nac, duid, duid == 0 ? "HDU" : duid == 3 ? "TDU" : duid == 5 ? "LDU1" : duid == 10 ? "LDU2" : duid == 15 ? "TDULC" : duid == 7 ? "TSDU" : "?");
            for (int s = 35; s < len && i + s < nsym; s += 36) q += sprintf(q, " %d%d", BIT[2 * (i + s)], BIT[2 * (i + s) + 1]);
            step = len;
        } else if (mode == DV_MODE_NXDN) {
            uint8_t fr[384]; for (int k = 0; k < 384; k++) fr[k] = BIT[2 * i + k];
            nxdn_scramble(fr); struct nxdn_lich l; int lp = nxdn_lich_get(fr, &l);
            q += sprintf(q, " LICH rfct %d usc %d opt %d dir %d%s", l.rfct, l.fct, l.option, l.dir, lp ? " PARITY" : "");
            float sv[384]; for (int k = 0; k < 384; k++) { float a = soft(2 * i + k); a = a < 0 ? -a : a; sv[k] = fr[k] ? a : -a; }
            float ss[60]; uint8_t si[30]; float sm; for (int k = 0; k < 60; k++) ss[k] = sv[36 + k];
            int sok = nxdn_cc_dec(&nxdn_sacch_cc, ss, si, &sm) == 0;
            q += sprintf(q, "  SACCH %s sr %d ran %d mt %02X", sok ? "ok" : "BAD", (int)dv_bits_get(si, 2), (int)dv_bits_get(si + 2, 6), (int)dv_bits_get(si + 8, 8));
            ok = lp == 0 && sok;
            if (lp == 0 && l.option != 3) {
                float sf[144]; uint8_t info[100], by[10]; float met; struct nxdn_l3 m; memset(&m, 0, sizeof m);
                for (int h = 0; h < 2; h++) {          /* the halves the steal flag says carry FACCH1 (table 5.2-1)  */
                    if ((l.option == NXDN_STEAL_FACCH1_1ST && h == 1) || (l.option == NXDN_STEAL_FACCH1_2ND && h == 0)) continue;
                    for (int k = 0; k < 144; k++) sf[k] = sv[96 + 144 * h + k];
                    int dec = nxdn_cc_dec(&nxdn_facch1_cc, sf, info, &met) == 0; dv_bits_to_bytes(by, info, 80); nxdn_l3_get(by, &m);
                    q += sprintf(q, "  FACCH1 %s mt %02X %u > %u", dec ? "ok" : "BAD", m.mt, (unsigned)m.src, (unsigned)m.dst);
                }
            }
        } else if (mode == DV_MODE_YSF) {
            float sf[200]; for (int k = 0; k < 200; k++) sf[k] = soft(2 * i + 40 + k);
            uint8_t f[4] = { 0 }; ok = ysf_fich_decode(sf, f, 0) == 0;
            q += sprintf(q, " FICH %02X %02X %02X %02X %-7s FI %d CS %d CM %d BN %d BT %d FN %d FT %d DT %d DG-ID %d", f[0], f[1], f[2], f[3], ok ? "crc ok" : "CRC BAD",
                         f[0] >> 6, f[0] >> 4 & 3, f[0] >> 2 & 3, f[0] & 3, f[1] >> 6, f[1] >> 3 & 7, f[1] & 7, f[2] & 3, f[3] & 0x7F);
        } else {                               /* M17: an LSF counts when its CRC holds, an EOT always             */
            if (w == 1) { float sp[368]; for (int k = 0; k < 368; k++) sp[k] = soft(2 * i + 16 + k);
                uint8_t lsf[30]; float met; ok = m17_lsf_decode(sp, lsf, &met) == 0; int ty = lsf[12] << 8 | lsf[13];
                q += ok ? sprintf(q, " crc ok, TYPE %04X CAN %d", ty, ty >> 7 & 15) : sprintf(q, " CRC BAD"); }
            else ok = w == 3;
        }
        if (print) puts(line);
        if (ok) { levels(i, i + step); LO += a_out * step; LI += a_in * step; NO += step; }
        good += ok; i += step - 2;
    }
    return good;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: airdump PCM(s16le mono 24 kHz) [dmr|p25|nxdn|ysf|m17]\n"); return 2; }
    FILE *fp = fopen(argv[1], "rb"); if (!fp) { perror(argv[1]); return 2; }
    N = (long)fread(PCM, 2, MAXS, fp); fclose(fp);
    static const char *MN[6] = { "", "DMR", "P25", "NXDN", "YSF", "M17" }, *LC[6] = { "", "dmr", "p25", "nxdn", "ysf", "m17" };
    /* bursts: |x| above 10 % of the peak, gaps under 100 ms bridged (DMR's other slot); 20 ms margin each side */
    static long B0[256], B1[256]; int nb = 0; int pk = 0;
    for (long i = 0; i < N; i++) { int v = PCM[i] < 0 ? -PCM[i] : PCM[i]; if (v > pk) pk = v; }
    long last = -100000;
    for (long i = 0; i < N; i++) {
        if ((PCM[i] < 0 ? -PCM[i] : PCM[i]) <= pk / 10) continue;
        if (i - last > 2400) { if (nb == 256) break; B0[nb++] = i; }
        B1[nb - 1] = i + 1; last = i;
    }
    for (int b = 0; b < nb; b++) { B0[b] = B0[b] > 480 ? B0[b] - 480 : 0; B1[b] = B1[b] + 480 < N ? B1[b] + 480 : N; }
    int rc = 1;
    for (int mode = DV_MODE_DMR; mode <= DV_MODE_M17; mode++) {
        if (argc > 2 && strcmp(LC[mode], argv[2])) continue;
        filt(mode);
        int tot[2] = { 0, 0 };
        for (int b = 0; b < nb; b++) {
            SEG0 = B0[b]; SEG1 = B1[b];
            int sps = mode == DV_MODE_NXDN ? 10 : 5, best[2] = { 0, 0 }, bph[2] = { 0, 0 }, good[2] = { 0, 0 };
            for (int inv = 0; inv < 2; inv++) for (int p = 0, bg = -1; p < sps * UP; p++) {   /* most frames that decode,
                                                                                          then most syncs             */
                slice(mode, p, inv); int c = count(mode); if (!c) continue;
                int g = frames(mode, 0);
                if (g > bg || (g == bg && c > best[inv])) { bg = g; best[inv] = c; bph[inv] = p; }
            }
            if (best[0] < 2 && best[1] < 2) continue;              /* one chance sync is not a burst of this mode   */
            for (int inv = 0; inv < 2; inv++) { slice(mode, bph[inv], inv); good[inv] = frames(mode, 0); }
            if (!good[0] && !good[1]) continue;
            int pick = good[1] > good[0];
            slice(mode, bph[pick], pick); LO = LI = 0; NO = 0; frames(mode, 0); a_out = NO ? (float)(LO / NO) : 0; a_in = NO ? (float)(LI / NO) : 0;
            printf("%s burst %.3f-%.3f s: %s polarity (frames that decode: normal %d / inverted %d; syncs %d / %d), timing %.2f, outer / inner %.3f\n",
                   MN[mode], SEG0 / 24000.0, SEG1 / 24000.0, pick ? "INVERTED" : "NORMAL", good[0], good[1], best[0], best[1], bph[pick] / (float)UP, a_in > 0 ? a_out / a_in : 0);
            frames(mode, 1); tot[pick]++; rc = 0;
        }
        if (tot[0] || tot[1]) printf("%s: %d burst(s) NORMAL, %d INVERTED\n", MN[mode], tot[0], tot[1]);
    }
    return rc;
}
