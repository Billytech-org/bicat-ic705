/* digi4_modes.h - the JT4 (A..G) and PI4 parameters of the shared 4-FSK receiver (apps/common/fsk4_rx.h).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: WSJT-X User Guide (2.7) 18.2.4 and the JT4 submode table (4.375 baud, spacing 4.375 Hz x 1, 2, 4,
 * 9, 18, 36, 72); the PI4 specification (OZ2M / DJ5HG: 6 baud, 234.375 Hz). Capture layouts = today's apps' (the
 * golden data README: JT4 55 s from second 59, PI4 29 s from second 58; the signal 2.0 s in). */
#ifndef DIGI4_MODES_H
#define DIGI4_MODES_H
#include "../common/jt4_msg.h"
#include "../common/pi4_msg.h"
#include "../common/fsk4_rx.h"

static int digi4__jt4_unpack(const uint8_t *d, char *o) { return jt4_unpack(d, o); }
static void digi4__jt4_tones(const uint8_t *d, uint8_t *t) { jt4_tones(d, t); }
static int digi4__pi4_unpack(const uint8_t *d, char *o) { return pi4_unpack(d, o); }
static void digi4__pi4_tones(const uint8_t *d, uint8_t *t) { pi4_tones(d, t); }

static const uint8_t jt4_sub_mul[7] = { 1, 2, 4, 9, 18, 36, 72 };
/* JT4 submode sub = 0..6 (A..G) */
static void digi4_mode_jt4(struct fsk4_mode *m, int sub)
{
    if (sub < 0 || sub > 6) sub = 6;
    m->sps_num = 12800; m->sps_den = 7; m->nsym = JT4_NSYM; m->nbits = JT4_NBITS; m->sync_w = jt4_sync_w;
    m->df = 4.375f * (float)jt4_sub_mul[sub]; m->baud = 4.375f;
    m->t_nom = 2.0f; m->dt_min = -2.0f; m->dt_max = 4.5f; m->drift = 10.0f; m->flip = 1; m->zthr = 2.2f; m->fano_cyc = 200000;
    m->unpack = digi4__jt4_unpack; m->tones = digi4__jt4_tones;
}
static void digi4_mode_pi4(struct fsk4_mode *m)
{
    m->sps_num = 4000; m->sps_den = 3; m->nsym = PI4_NSYM; m->nbits = PI4_NBITS; m->sync_w = pi4_sync_w;
    m->df = 234.375f; m->baud = 6.0f;
    m->t_nom = 2.0f; m->dt_min = -2.0f; m->dt_max = 2.5f; m->drift = 8.0f; m->flip = 0; m->zthr = 2.2f; m->fano_cyc = 100000;
    m->unpack = digi4__pi4_unpack; m->tones = digi4__pi4_tones;
}
#endif
