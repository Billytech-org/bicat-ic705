/* bicat_probe(): what this runtime supports right now, with limits. Answers come from live state and the binding
 * check (a feature whose Icom functions did not verify reports ICAP_E_NOSYS). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                       /* Icom addresses of this firmware variant */
#include "bicat.h"
#include "bind_table_idx.h"
int bicat_scopewin_state(void);            /* scopeal.c */

int bicat_probe_impl(uint32_t feature, struct bicat_cap *out)
{
    struct bicat_ctl *c = &bicat_ctl;
    struct bicat_cap r = { 0, 0, 0, BICAT_CAPF_MEASURED };
    switch (feature) {
    case BICAT_F_RUNTIME:
        r.value = 4; r.cur = c->bind_ok; r.max = BICAT_API_VERSION; r.flags = BICAT_FW_FLAGS; break;   /* v4 = M4; FW_JP */
    case BICAT_F_AUDIO_RATES:
        if (!(c->bind_ok & BIND_G_AUDIO)) return ICAP_E_NOSYS;
        r.value = BICAT_RATE_8K | BICAT_RATE_24K | BICAT_RATE_48K; r.cur = c->rate; r.max = 48000; break;
    case BICAT_F_AUDIO_BW:
        if (!(c->bind_ok & BIND_G_AUDIO)) return ICAP_E_NOSYS;
        /* filter passband per rate; the DSP's own limit (~6 kHz, 12 kHz baseband) caps 24 and 48 kHz            */
        r.value = c->rate == 8000 ? 3500 : 6000; r.cur = c->rate; r.max = 6000; r.flags = 0; break;
    case BICAT_F_AUDIO_STREAM:
        if (!(c->bind_ok & BIND_G_AUDIO)) return ICAP_E_NOSYS;
        r.value = BICAT_STREAM_RX_AF | (c->mic_blocks ? BICAT_STREAM_MIC | BICAT_STREAM_MIC_DIRECT : 0u) |
                  (c->bind_ok & BIND_G_TX ? BICAT_STREAM_NETMIC : 0u);                     /* DEMOD: later        */
        r.cur = c->stream_sel ? c->stream_sel : BICAT_STREAM_RX_AF; r.max = r.value; break;
    case BICAT_F_MEM:                              /* the ICAP-style app heap (whole region is the app's)         */
        r.value = 0x18000u; r.cur = 0x18000u; r.max = 0x18000u; r.flags = BICAT_CAPF_MEASURED; break;
    case BICAT_F_APP_SLOTS:                        /* M3: one app at a time; any number on the card (no list cap) */
        r.value = c->app_state == 2 ? 1 : 0; r.cur = 1; r.max = 0xffffffffu; r.flags = 0; break;
    case BICAT_F_TX_RATES:
        if (!(c->bind_ok & BIND_G_TX)) return ICAP_E_NOSYS;
        r.value = BICAT_RATE_8K | BICAT_RATE_24K | BICAT_RATE_48K; r.cur = c->tx_rate; r.max = 48000;
        r.flags = c->tx_armed ? 0 : BICAT_CAPF_PROBATION; break;     /* probation flag = not armed by the owner */
    case BICAT_F_TX_KEYING:
        if (!(c->bind_ok & BIND_G_TX)) return ICAP_E_NOSYS;
        r.value = BICAT_KEY_IMMEDIATE | BICAT_KEY_EXTERNAL | BICAT_KEY_HEARTBEAT | BICAT_KEY_ABORT; r.cur = c->tx_hb_ms;   /* API 35 */
        r.max = c->app_txmax && c->app_txmax < c->tx_max_s ? c->app_txmax : c->tx_max_s; r.flags = 0; break;
    case BICAT_F_TX_MODES:
        if (!(c->bind_ok & BIND_G_TX)) return ICAP_E_NOSYS;
        r.value = BICAT_TXM_USBD | BICAT_TXM_FMD; r.cur = (uint32_t)rt_tx_gate(); r.max = 0; r.flags = 0; break;
    case BICAT_F_GFX:
        r.value = BICAT_GFX_ARGB4444; r.cur = 480u << 16 | 120u; r.max = c->gfx_owner; r.flags = 0; break;
    case BICAT_F_UI:                               /* API 32: UI style, and how the launcher was opened           */
        r.value = c->ui_style; r.cur = c->launch_via; r.max = 2; r.flags = 0; break;
    case BICAT_F_SCOPE:                            /* API 34: scope_read always; the window needs Icom's setters  */
        r.value = BICAT_SCOPE_READ | (c->bind_ok & BIND_G_TUNE ? BICAT_SCOPE_WIN : 0u); r.cur = (uint32_t)bicat_scopewin_state();
        r.max = BICAT_SCOPE_MAXW; r.flags = 0; break;
    case BICAT_F_NET:                              /* API 34: what the NET / NETSRV bind check verified           */
        r.value = (c->net_bind & 1u ? BICAT_NET_TCP : 0u) | ((c->net_bind & 3u) == 3u ? BICAT_NET_UDP | BICAT_NET_SERVER : 0u);
        r.cur = c->net_bind; r.max = 3; r.flags = 0; break;
    case BICAT_F_MIC:                              /* API 35: mic listen (miclisten.c)                            */
        r.value = (c->rb_bind & 1u) && c->mic_cfg ? BICAT_MIC_LISTEN : 0u; r.cur = c->mic_state; r.max = 0;
        r.flags = BICAT_CAPF_PROBATION; break;     /* until the radio check MC1                                    */
    case BICAT_F_TX_POWER: {                       /* API 35: Icom's RF POWER of the band, the txpwr= ceiling       */
        int p = rt_tx_power_raw(); if (p < 0) return ICAP_E_NOSYS;
        r.value = ((uint32_t)p * 100u + 127u) / 255u; r.cur = (uint32_t)p; r.max = c->tx_pwr ? c->tx_pwr : 100u; r.flags = 0; break; }
    default:
        return ICAP_E_NOSYS;                       /* TX (M4), input (M7)                                         */
    }
    *out = r;
    return 0;
}
