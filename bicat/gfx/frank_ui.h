/* FRANKEN-Verter™ on-radio UI, drawn with B-ICAT gfx into a 480 x 120 ARGB4444 overlay (GR3, over the DECODE area).
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef FRANK_UI_H_INCLUDED
#define FRANK_UI_H_INCLUDED
#include "gfx.h"

#define FRANK_UI_W 480
#define FRANK_UI_H 120

enum frank_ui_mode { FUI_NONE, FUI_NXDN, FUI_YSF, FUI_P25, FUI_DMR, FUI_DSTAR, FUI_M17 };

struct frank_ui {
    uint8_t  mode;            /* enum frank_ui_mode (auto-detected)                                  */
    uint8_t  locked;          /* sync lock                                                             */
    uint8_t  tx;              /* 1 = transmitting                                                      */
    uint8_t  level;           /* signal level 0..100                                                   */
    uint16_t ber_x10;         /* error rate in 0.1 % (0..1000): shown as FER (frames lost or rejected)  */
    uint32_t dur_ms;          /* current/last transmission duration                                    */
    char     src[12];         /* source call sign                                                      */
    char     dst[16];         /* talkgroup / destination                                               */
    char     info[20];        /* mode detail: "DG-ID 0", "NAC 293", "CC 1 TS 2", "RAN 1"               */
    const int16_t *eye;       /* recent demodulator samples for the eye view (may be 0)                */
    uint32_t eye_n;
    uint32_t sps_q8;          /* samples per symbol x 256 (e.g. 24 kHz / 4800 Bd = 5.0 -> 1280)       */
    int16_t  eye_scale;       /* sample value of the outer symbol level (+3)                           */
    const void *badge; uint32_t badge_len;   /* optional .BIC badge (48 x 20) from the SD card        */
    const void *logo;  uint32_t logo_len;    /* optional .BIC banner art                              */
};

void frank_ui_draw(struct gfx_surf *s, const struct frank_ui *u);
#endif
