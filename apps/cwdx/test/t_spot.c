/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none (host test of spot.h). Exit 0 = all cases as expected. */
#include <stdio.h>
#include <string.h>
#include "../spot.h"
static int bad;
static void t(const char *txt, const char *want)
{
    struct spot s; spot_init(&s); char got[64] = "";
    for (const char *p = txt; ; p++) { const char *c = spot_put(&s, *p ? *p : ' '); if (c && !got[0]) strcpy(got, c); if (!*p) break; }
    if (strcmp(got, want)) { printf("FAIL %-36s -> '%s' (want '%s')\n", txt, got, want); bad = 1; }
}
int main(void)
{
    t("CQ CQ DE W1AW W1AW K", "W1AW"); t("CQ TEST DL1ABC DL1ABC", "DL1ABC"); t("CQ DX JA1XYZ JA1XYZ K", "JA1XYZ");
    t("CQ POTA K1ABC K", "K1ABC"); t("TEST K5ZD K5ZD TEST", "K5ZD"); t("CQ CQ DE G4XYZ/P K", "G4XYZ/P");
    t("CQ SOTA DE OH2BH/P", "OH2BH/P"); t("QRZ DE VE3NEA PSE K", ""); t("5NN TU DE OH2BH", ""); t("R 599 001 TU", "");
    t("CQ CQ DE TEST", ""); t("UR RST 599 599 DE W1AW", ""); t("CQ CQ CQ", ""); t("CQ DE ABCDEFGHIJKLMNOP1", "");
    t("AGN PSE ? 5NN", ""); t("TEST 4VV", ""); t("CQ DE 2E0ABC K", "2E0ABC"); t("CQ 5NN", ""); t("CQ NA EU DE 9A1A", "9A1A");
    printf(bad ? "spot: FAIL\n" : "spot: 19 cases OK\n");
    return bad;
}
