/*
 * bicat.h - B-ICAT (Billy's ICOM Control and Automation Toolkit) app SDK for the IC-705.
 *
 * B-ICAT is Hellbilly's app runtime for the IC-705 (our own firmware patch on Icom's 705E140). It is
 * binary-compatible with SQ6EMM's ICAP app format: the service table starts with the ICAP ABI 3 layout (with
 * -DBICAT_OWN_API declared by our own apps/common/app_api.h; without it, by ICAP's MIT icap.h, (c) 2026 Dawid SQ6EMM,
 * for apps not yet moved), so an ICAP app (ABI 3) runs on B-ICAT as is, and a B-ICAT app built with this header
 * still runs on ICAP (every extension is optional and probed).
 *
 * Extensions are appended after ICAP's last field. Rule for apps: never assume, always probe:
 *
 *     struct bicat_cap c;
 *     if (bicat_probe(BICAT_F_AUDIO_RATES, &c) == 0 && (c.value & BICAT_RATE_24K))
 *         bicat_audio_set_rate(24000);              // else keep ICAP's 8 kHz
 *
 * bicat_probe() returns 0 and fills the capability (what it supports, current value, limits), or
 * ICAP_E_NOSYS when the feature (or B-ICAT itself) is absent. Limits are reported, not hidden: e.g. the RAM a
 * runtime can give, the most apps it lists, the highest audio bandwidth the DSP path can carry.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Hellbilly project. "Icom" and "IC-705" are trademarks of Icom Inc.; not affiliated.
 */
#ifndef BICAT_H
#define BICAT_H

/* The base table (ABI 3): our own declaration (apps/common/app_api.h, docs/rewrite/glue.md) when built with
 * -DBICAT_OWN_API (the runtime and the apps moved to our own glue), else sq6emm's icap.h (apps not yet moved). */
#if defined(BICAT_OWN_API) || defined(APP_API_H)
#include "../../apps/common/app_api.h"
#else
#include "icap.h"
#endif

#define BICAT_MAGIC        0x54414342u   /* 'BCAT' little-endian */
#define BICAT_API_VERSION  35u  /* 35: runtime release RB (docs/RUNTIME_RB.md): tx_heartbeat (TX dropped by B-ICAT's task when the app stops beating: gate 15) and tx_abort (immediate unkey, no drain: gate 17), a per-app TX limit in the .APP header (mkapp_own.py --txmax, rsv1), txmax in the write path names its reason (gate 7), BICAT.CFG txboot= / txpwr= (gate 18, probe BICAT_F_TX_POWER) / txidle= (gate 19) / miclisten=, mic listen (audio_set_stream(BICAT_STREAM_MIC_DIRECT | BICAT_MICF_LISTEN), probe BICAT_F_MIC; never keys: tx_begin is BUSY meanwhile), tune with USB / LSB / CW / CW-R / FM / LSB-D / AM-D and BICAT_TUNE_SAVE (the user's frequency, mode and filter back at app end), frnk_dv for apps with BICAT_CAP_DV; 34: runtime release RA: scope_read (Icom's own sweep data, probe BICAT_F_SCOPE), scope_win (wide-scope window service: Icom's Fixed scope edges inside the current scope band, at most 995 kHz; the user's settings back on release, app end, app fault and transmit), UDP (net_open ICAP_NET_UDP) and server sockets (net_listen / net_accept), probe BICAT_F_NET (docs/RUNTIME_RA.md); 33: scope auto level (BICAT.CFG scopeal=1 default; ctl +0x404 scope_al .. +0x408 scope_sweeps) and, 705J140 only, band plans (region=jp|us|eu; ctl +0x402 region, +0x403 region_st) (docs/rewrite/regionscope/DESIGN.md); 32: 32: UI style (BICAT.CFG uistyle=): B-ICAT button on Icom's QUICK MENU, hold the mode box for the digital modes, probe BICAT_F_UI (docs/UI_STYLES.md); 31: tune capability: an app may call tune when its .APP header flags carry BICAT_CAP_TUNE (mkapp_own.py --cap tune; replaces the BEAST.APP name check), tune fmd 3 = AM (airband receive, ACARS); 30: card-full protection: B-ICAT keeps max(4 MiB, 1 %) of the card free for the radio, refused writes / new files return ICAP_E_FULL, half-written files are emptied, SD free space in the statistics block (stats version 3); 29: raw_read (BACKUP.APP: flash, settings EEPROM, power; read-only) + BACKUP\\<folder>\\<file> in icap_open; 28: full screen 480 x 252 from panel line 20 (Icom's whole status bar stays visible); 27: tune (BillyBEAST: its APRS frequency at start, owner's exception 2026-12-03); 26: gfx_tab (apps call B-ICAT's gfx + fonts instead of linking their own copy, gfx_shared.h); 25: dir_list + read-only MAPS\\<folder>\\<file> in icap_open (map packs); 24: rx_panel (B-ICAT's filter / PBT pop-up); 23: sysmon_log (SYSMON.CSV on/off at run time, CI-V 12 30); 22: system statistics block (stats), GPS locator (gpsloc=), SYSMON.CSV (sysmon=); 21: frnk_dv (D-STAR -> DV handoff in FRNK mode); 20: scope_x / scope_panel (app tags on Icom's scope); 19: crash isolation (app faults stop only the app), forced stop after 3 s, TX ring in the carve; 18: FRNK button on Icom's MODE panel; 17: built-in screens (B-ICAT, STATUS, ABOUT pop-up), HOMEBREW without card, quiet start-up; 16: CI-V 12 2e memory read, 12 2d gated write (developer link); 15: mouse cursor, CI-V 12 25 relative mouse, BICAT_IN_WHEEL; 14: CI-V 12 23 start app / 12 24 running app (test bench); 13: log service + cfg_reload (settings); 12: app list / start (launcher);  2: gfx; 3: mod_load; 4: spk/mic/mute; 5: ui_frank_draw, PTT keying; 6: rec_*; 7: icomrec_pause; 8: f_seek; 9: input, full screen, forms; 10: BICAT_O_APPEND; 11: ICAP decoder services, keyboard/mouse over CI-V */
#ifndef ICAP_E_FULL
#define ICAP_E_FULL        (-13)  /* API 30: SD card full (the reserve for the radio's own writers); nothing written */
#endif
#ifndef ICAP_E_INUSE
#define ICAP_E_INUSE       (-14)  /* API 34: net_listen: the port is already in use                                */
#endif
/* API 31: capability bits in the .APP header's flags word (bits 8..15; the loader keeps them for the running app).
 * An app declares what it needs at build time (tools/mkapp_own.py --cap tune, or tools/appcap.py for SDK builds). */
#define BICAT_CAP_TUNE     0x100u /* may call tune (main receiver frequency and mode): BillyBEAST, ACARS            */
#define BICAT_CAP_DV       0x200u /* API 35: may hand a D-STAR signal to the radio's DV mode (frnk_dv; FRANKEN.APP always may)  */
#define BICAT_CAP_MASK     0xff00u
#define BICAT_TUNE_FMD     1      /* tune fmd: FM-D, FIL1                                                          */
#define BICAT_TUNE_USBD    2      /*           USB-D, FIL1                                                         */
#define BICAT_TUNE_AM      3      /*           AM (data off), FIL1 (API 31)                                        */
#define BICAT_TUNE_USB     4      /* API 35:   USB (data off), FIL1                                               */
#define BICAT_TUNE_LSB     5      /*           LSB, FIL1                                                          */
#define BICAT_TUNE_CW      6      /*           CW, FIL1                                                           */
#define BICAT_TUNE_FM      7      /*           FM (data off), FIL1                                                */
#define BICAT_TUNE_LSBD    8      /*           LSB-D, FIL1                                                        */
#define BICAT_TUNE_AMD     9      /*           AM-D, FIL1                                                         */
#define BICAT_TUNE_CWR     10     /*           CW-R, FIL1                                                         */
#define BICAT_TUNE_MODES   10     /* highest mode code                                                             */
#define BICAT_TUNE_SAVE    0x100u /* API 35, OR it into fmd: before the app's first change, B-ICAT saves the frequency,
                                     mode and filter; they are put back when the app ends (EXIT, fault, forced stop)   */
#define BICAT_TUNE_RESTORE 0x200u /* API 35: tune(0, BICAT_TUNE_RESTORE) puts the saved settings back now (0, or
                                     ICAP_E_ARG when nothing is saved)                                                */
#define BICAT_O_APPEND     0x40   /* API 10: icap_open(name, ICAP_O_WRITE | BICAT_O_APPEND): keep the file, write at its end (created if missing) */

/* ---- features for bicat_probe() ---- */
enum bicat_feature {
    BICAT_F_RUNTIME      = 1,   /* value = runtime version, max = API version                          */
    BICAT_F_AUDIO_RATES  = 2,   /* value = bitmask of BICAT_RATE_*, cur = current rate in Hz             */
    BICAT_F_AUDIO_BW     = 3,   /* value = usable audio bandwidth in Hz at the current rate (DSP-limited) */
    BICAT_F_AUDIO_STREAM = 4,   /* value = bitmask of BICAT_STREAM_*, cur = current stream               */
    BICAT_F_TX_RATES     = 5,   /* like AUDIO_RATES, for TX audio                                       */
    BICAT_F_TX_KEYING    = 6,   /* value = bitmask BICAT_KEY_SLOT | BICAT_KEY_IMMEDIATE, max = key delay ms */
    BICAT_F_TX_MODES     = 7,   /* value = bitmask BICAT_TXM_USBD | BICAT_TXM_FMD | BICAT_TXM_FM          */
    BICAT_F_MEM          = 8,   /* value = bytes free in the B-ICAT heap, max = heap size, cur = largest block */
    BICAT_F_APP_SLOTS    = 9,   /* value = apps listed now, max = most apps the launcher lists           */
    BICAT_F_INPUT        = 10,  /* value = bitmask BICAT_IN_TOUCH | BICAT_IN_KEYS | BICAT_IN_KEYBOARD       */
    BICAT_F_GFX          = 11,  /* value = formats (BICAT_GFX_ARGB4444), cur = w << 16 | h, max = owner (1 = taken) */
    BICAT_F_UI           = 12,  /* API 32: value = UI style (BICAT_UI_*), cur = how LAUNCH.APP was last opened (BICAT_VIA_*) */
    BICAT_F_SCOPE        = 13,  /* API 34: value = BICAT_SCOPE_READ | BICAT_SCOPE_WIN, cur = window state (BICAT_SW_*),
                                   max = widest window in Hz (995000, Icom's limit) */
    BICAT_F_NET          = 14,  /* API 34: value = BICAT_NET_TCP | _UDP | _SERVER (what the bind check verified), cur = ctl.net_bind */
    BICAT_F_MIC          = 15,  /* API 35: value = BICAT_MIC_LISTEN when the service is offered (hook bound and BICAT.CFG
                                   miclisten=1), cur = state (BICAT_ML_*), flags PROBATION (not yet measured on a radio) */
    BICAT_F_TX_POWER     = 16,  /* API 35: value = Icom's RF POWER setting of the current band in % (0..100), cur = the raw
                                   setting (0..255), max = BICAT.CFG txpwr= (100 = no ceiling); NOSYS if not readable     */
};
#define BICAT_MIC_LISTEN   0x1u
#define BICAT_ML_OFF       0u    /* mic listen off                                                                   */
#define BICAT_ML_PENDING   1u    /* asked: B-ICAT's task has Icom route the mic in receive (within about 50 ms)       */
#define BICAT_ML_ON        2u    /* the mic is on ring B (BICAT_STREAM_MIC_DIRECT) while the radio receives          */
#define BICAT_ML_VOX       3u    /* held off: Icom's VOX is on (the operator's voice could key the radio)             */
#define BICAT_ML_LEAVING   4u    /* switching back to Icom's own routing                                              */
#define BICAT_SCOPE_READ   0x1u  /* scope_read: Icom's own sweeps (475 raw levels) */
#define BICAT_SCOPE_WIN    0x2u  /* scope_win: window service */
#define BICAT_SW_OFF       0u    /* no window: the user's own scope settings                                    */
#define BICAT_SW_PENDING   1u    /* asked; B-ICAT's task applies it within about 50 ms                          */
#define BICAT_SW_ACTIVE    2u    /* Icom's scope shows the window (Fixed mode, the asked edges read back)        */
#define BICAT_SW_REFUSED   3u    /* Icom did not take the edges (outside the band / too wide): nothing changed   */
#define BICAT_SW_TX        4u    /* released because the radio transmitted (the user's settings are back)       */
#define BICAT_SW_BAND      5u    /* released because the dial left the scope band                               */
#define BICAT_NET_TCP      0x1u
#define BICAT_NET_UDP      0x2u
#define BICAT_NET_SERVER   0x4u

#define BICAT_RATE_8K      0x1u
#define BICAT_RATE_24K     0x2u
#define BICAT_RATE_48K     0x4u
#define BICAT_STREAM_RX_AF 0x1u          /* DX_REC L: receive audio after the DSP's AF chain (ICAP's stream)    */
#define BICAT_STREAM_DEMOD 0x2u          /* DX_FMT L: per-mode demodulator output (flatter; for data modes)     */
#define BICAT_STREAM_MIC   0x4u          /* DX_REC first word (API 4). docs/MIC_PATH.md: the SAME word as RX_AF (ring A), taken on the
                                            DMA tick; in TX it is the transmit-monitor mix, never a clean mic                 */
#define BICAT_STREAM_MIC_DIRECT 0x8u     /* DX_REC second word (ring B): Icom's "direct" TX audio (TX REC Audio = Direct) and
                                            the mic while the DSP has it on in receive (voice TX record screen). Probe bit. */
#define BICAT_MICF_LISTEN   0x100u     /* API 35, with BICAT_STREAM_MIC_DIRECT only: mic listen. B-ICAT has Icom's routing take
                                            the mic in receive (as its Voice TX screen does), so ring B carries the operator's
                                            voice while the radio stays in receive. Never keys: refused (ICAP_E_BUSY) while
                                            transmitting or while Icom's VOX is on, and tx_begin is ICAP_E_BUSY while it is on.
                                            ICAP_E_PERM unless BICAT.CFG miclisten=1. Any other stream (or app end) ends it. */
#define BICAT_STREAM_NETMIC 0x10u        /* WLAN remote TX audio (RS-MS3A / RS-BA1 / wfview client): fed only while B-ICAT
                                            itself transmits, 48 kHz mono before our modem replaces it. Probe bit.          */
#define BICAT_KEY_SLOT      0x1u
#define BICAT_KEY_IMMEDIATE 0x2u
#define BICAT_KEY_HEARTBEAT 0x8u   /* API 35 (probe BICAT_F_TX_KEYING value): tx_heartbeat is offered      */
#define BICAT_KEY_ABORT     0x10u  /* API 35 (probe BICAT_F_TX_KEYING value): tx_abort is offered          */
#define BICAT_KEY_EXTERNAL  0x4u   /* (API 7+) B-ICAT also raises Icom's TX request: the radio stays keyed after PTT
                                      release until tx_end (TX tail for terminators), at most 2 s */
/* icap_radio.reserved[0] on B-ICAT: what keys the radio (Icom's TX arbiter, 0x203809ac). bit 7 = valid */
#define BICAT_RS_PTT_VALID 0x80u
#define BICAT_RS_MIC_PTT   0x01u   /* hand microphone PTT (RZ/A1H P5_5 "MICPTT")                          */
#define BICAT_RS_BT_PTT    0x02u   /* Bluetooth headset PTT (P5_6 "BTPTT", while BT is connected)          */
#define BICAT_RS_USB_SEND  0x04u   /* USB SEND: virtual COM port DTR/RTS (rig-control / digital software)  */
#define BICAT_RS_REQUEST   0x08u   /* TX request: CI-V 1C 00 (USB or Bluetooth), B-ICAT apps               */
#define BICAT_RS_VOX       0x10u   /* VOX (from the firmware code; not yet observed)                       */
#define BICAT_RS_OPERATOR  (BICAT_RS_MIC_PTT | BICAT_RS_BT_PTT)   /* API 5: the operator keys (PTT); tx_begin only replaces the modulation while
                                      Icom is keyed (else ICAP_E_PERM), tx_end never unkeys. For voice modes.  */
#define BICAT_TXM_USBD 0x1u
#define BICAT_TXM_FMD  0x2u
#define BICAT_TXM_FM   0x4u
#define BICAT_IN_TOUCH    0x1u
#define BICAT_IN_KEYS     0x2u
#define BICAT_IN_KEYBOARD 0x4u
#define BICAT_GFX_ARGB4444 0x8u          /* = VDC5 format code 3; pixel = a:4 r:4 g:4 b:4                       */

/* App graphics: B-ICAT lends the app its overlay surface (on the display's top plane, over Icom's screen). The
 * overlay is shown only while the screen area under it is empty (B-ICAT's guard), so draw whenever you like. */
#define BICAT_SCREEN_Y 20   /* full screen (screen_open): panel line of its top; touches: y - BICAT_SCREEN_Y (API 28) */
#define BICAT_SCREEN_H 252  /* full screen height (480 wide); Icom's status bar is lines 0..19                       */
struct bicat_gfx {
    uint16_t *px;      /* first pixel                                                         */
    uint16_t  w, h;    /* surface size (480 x 120 today)                                      */
    uint16_t  stride;  /* pixels per row                                                      */
    uint16_t  format;  /* BICAT_GFX_ARGB4444                                                  */
    uint16_t  x, y;    /* where it sits on the 480 x 272 panel                                */
};

/* ---- API 9: input events. Touches: x, y on the 480 x 272 panel. Keys: Icom's key codes (BICAT_KEYC_*). ---- */
struct bicat_input {
    uint8_t  type;     /* BICAT_IN_*                                                          */
    uint8_t  flags;    /* BICAT_INF_*                                                         */
    uint16_t code;     /* key code (BICAT_IN_KEY)                                             */
    int16_t  x, y;     /* touch position                                                      */
};
#define BICAT_IN_TOUCH_DOWN 1u
#define BICAT_IN_TOUCH_UP   2u
#define BICAT_IN_KEY        3u
#define BICAT_IN_WHEEL      5u   /* API 15: mouse wheel (code: signed steps, int16) */
#define BICAT_IN_CHAR       4u   /* API 11: typed character (code: ASCII, 0x08 backspace, 0x0d enter, 0x1b escape, 0x01-0x1a Ctrl-letters) from a PC/phone keyboard over CI-V */
#define BICAT_INF_REMOTE 0x8u   /* API 11: came over CI-V (keyboard / mouse on a PC or phone)          */
#define BICAT_INF_PANEL  0x1u   /* touch inside the app's overlay window while it is shown            */
#define BICAT_INF_GRAB   0x2u   /* taken from Icom (full screen open): Icom did not see it            */
#define BICAT_INF_HOLD   0x4u   /* key: hold / repeat event                                           */
#define BICAT_KEYC_EXIT      0x09u
#define BICAT_KEYC_MENU      0x05u
#define BICAT_KEYC_FUNCTION  0x06u
#define BICAT_KEYC_QUICK     0x08u
#define BICAT_KEYC_MULTI     0x10u   /* MULTI knob pushed                                             */
/* API 15: PC keyboard keys (CI-V 12 21 from bicat_remote / the bt705 Bluetooth bridge): apps only, Icom never sees them */
#define BICAT_KEYC_F1        0x41u   /* F1..F12 = 0x41..0x4c                                           */
#define BICAT_KEYC_UP        0x50u
#define BICAT_KEYC_DOWN      0x51u
#define BICAT_KEYC_LEFT      0x52u
#define BICAT_KEYC_RIGHT     0x53u
#define BICAT_KEYC_PGUP      0x54u
#define BICAT_KEYC_PGDN      0x55u
#define BICAT_KEYC_HOME      0x56u
#define BICAT_KEYC_END       0x57u
#define BICAT_KEYC_DEL       0x58u
#define BICAT_KEYC_INS       0x59u

/* API 9 forms: B-ICAT draws a scrolling list of fields on the full screen and edits them (on-screen keyboard),
 * so apps carry no UI code. Every value is text (val, max chars + NUL); BICAT_FK_OPT values are "0", "1", ... and
 * show as the matching entry of opts ("Off|On"). The app reads the values when form_poll returns BICAT_FORM_SAVE. */
struct bicat_field {
    const char *label;
    char       *val;
    uint8_t     max;      /* characters (val holds max + 1)                                   */
    uint8_t     kind;     /* BICAT_FK_*                                                       */
    uint16_t    rsv;
    const char *opts;     /* BICAT_FK_OPT: "A|B|C"                                            */
};
#define BICAT_FK_HEAD 0u   /* section heading (no value)                                           */
#define BICAT_FK_TEXT 1u   /* A-Z 0-9 and / - . space                                              */
#define BICAT_FK_NUM  2u   /* digits                                                               */
#define BICAT_FK_OPT  3u   /* touch cycles through opts                                            */
struct bicat_form {
    const char         *title;
    struct bicat_field *fld;
    uint8_t             n;
    uint8_t             sel, top, edit;     /* state, B-ICAT's (start with 0)                     */
    uint8_t             dirty, redraw, klen, confirm;
    char                kbuf[32];
    const char         *status;             /* one line at the bottom; the app may set it        */
};
#define BICAT_FORM_NONE    0
#define BICAT_FORM_CHANGED 1   /* a value was edited                                                */
#define BICAT_FORM_SAVE    2   /* SAVE touched: write the values, then form_saved() clears dirty   */
#define BICAT_FORM_EXIT    3   /* EXIT (touch or key): close the screen                             */

/* API 12: an app file on the card (\\IC-705\\Apps\\*.APP) */
struct bicat_appent { char name[13]; uint8_t rsv[3]; uint32_t size; uint32_t mtime; /* seconds, Icom's clock base */ };

struct bicat_cap {
    uint32_t value;   /* feature-specific (see enum)                       */
    uint32_t cur;     /* current setting / secondary value                 */
    uint32_t max;     /* limit                                             */
    uint32_t flags;   /* BICAT_CAPF_*                                      */
};
#define BICAT_CAPF_MEASURED  0x1u   /* the limit was measured on this radio, not assumed      */
#define BICAT_CAPF_PROBATION 0x2u   /* feature is available but still under probation (RAM tier 2 etc.) */
#define BICAT_CAPF_FW_JP   0x100u   /* BICAT_F_RUNTIME only (runtimes from 2026-12-08): B-ICAT runs on Icom's Japanese
                                      firmware 705J140; 0 = 705E140 (US/EU). Band plans differ: docs/J140.md */
#define BICAT_CAPF_FW_141  0x200u   /* BICAT_F_RUNTIME only (runtimes from 2026-12-19): Icom firmware 1.41 (705E141 /
                                      705J141, with FW_JP); 0 = 1.40. Same apps, same API: docs/F141.md */

struct bicat_sweep;
/* ---- the B-ICAT service table: ICAP's table first, then the extensions ---- */
struct bicat_svc {
    struct icap_svc icap;                                   /* unchanged ICAP ABI 3                    */
    uint32_t magic;                                         /* BICAT_MAGIC                             */
    uint32_t api_version;                                   /* BICAT_API_VERSION                       */
    int  (*probe)(uint32_t feature, struct bicat_cap *out); /* 0, or ICAP_E_NOSYS                      */
    int  (*audio_set_rate)(uint32_t hz);                    /* 8000/24000/48000 -> rate set, or <0      */
    int  (*audio_set_stream)(uint32_t stream);              /* BICAT_STREAM_* -> 0, or <0               */
    int  (*tx_set_rate)(uint32_t hz);                       /* TX audio rate for tx_audio_write()       */
    int  (*tx_set_keying)(uint32_t mode);                   /* BICAT_KEY_*                              */
    void *(*mem_alloc)(uint32_t size);                      /* from the B-ICAT heap; NULL when full     */
    void (*mem_free)(void *p);
    /* ---- API 2 ---- */
    int  (*gfx_open)(struct bicat_gfx *g);                  /* take the overlay surface; 0 or <0         */
    void (*gfx_present)(void);                              /* frame complete: show / refresh            */
    void (*gfx_close)(void);                                /* give it back (also done when the app ends) */
    /* ---- API 3 ---- */
    int  (*mod_load)(const char *name, void **exports, void **mem, uint32_t *mem_size);
        /* load NAME.MOD (tools/mkmod.py) from the app folder into the module region; exports = its entry (export
         * table), mem/mem_size = the rest of the region for the module's own use. Replaces any loaded module.
         * ICAP_E_PERM: no module region enabled by the owner; ICAP_E_IO / ICAP_E_ARG: file problems. */
    /* ---- API 4: speaker playback, 8 kHz mono (Icom's voice-player path; 0.5 s buffer) ---- */
    int  (*spk_write)(const int16_t *buf, int nsamp);       /* samples taken (may be fewer: buffer full)   */
    int  (*spk_room)(void);                                 /* free buffer space, samples                  */
    void (*spk_stop)(void);                                 /* drop what is queued (also at app end)       */
    int  (*spk_set_mute)(uint32_t mode);                    /* receiver audio: BICAT_MUTE_*; reset to WHILE_PLAYING at app start */
    /* ---- API 5: shared drawing (one copy in B-ICAT instead of one per app) ---- */
    int  (*ui_frank_draw)(const void *surf, const void *ui, uint32_t ui_size);
        /* draw the FRANKEN-Verter screen (bicat/gfx/frank_ui.h: surf = struct gfx_surf, ui = struct frank_ui);
         * ui_size = sizeof(struct frank_ui) as the app was built: a different size is refused (ICAP_E_ARG) */
    /* ---- API 6: recording to the SD card without waiting for it. rec_open creates NAME in the app folder (blocks
     * once); rec_write appends to an 8 KB RAM ring and returns at once (len, or 0 = ring full, nothing taken: records
     * are never split); B-ICAT's task writes the ring to the card; rec_close (or the app ending) flushes and closes. */
    int  (*rec_open)(const char *name);
    int  (*rec_write)(const void *buf, uint32_t len);
    void (*rec_close)(void);
    /* ---- API 7: pause Icom's QSO recorder (1) / release it (0). While paused, nothing can start it (menu, PTT auto
     * REC) and a recording already running is stopped with Icom's own stop. Released automatically when the app
     * ends. The app tells the user (owner's rule: a notice). */
    int  (*icomrec_pause)(uint32_t on);
    /* ---- API 8: absolute seek (bytes from the start) in a file opened with icap_open; 0 or <0 ---- */
    int  (*f_seek)(int fd, uint32_t offset);
    /* ---- API 9: input and the full screen ---- */
    int  (*input_get)(struct bicat_input *ev);
        /* 1 = one event copied, 0 = none. Calling it tells B-ICAT the app reads input: touches on the panel are
         * queued from then on (Icom sees them too); while the full screen is open, touches and keys go to the app
         * only. A full screen whose app stops calling input_get for 3 s is closed by B-ICAT (never locks the user out). */
    int  (*screen_open)(struct bicat_gfx *g);
        /* full-screen modal surface, 480 x 252 below Icom's whole status bar (panel lines 20..271; API 28, was
         * 480 x 256 from line 16, which hid the bar's bottom 4 lines). Use g->y / g->h or BICAT_SCREEN_Y / _H (ARGB4444). Uses the module region: a loaded
         * module is gone (load it again after screen_close). ICAP_E_PERM: no module region (BICAT.CFG t2exec=1);
         * ICAP_E_BUSY: transmitting. */
    void (*screen_present)(void);
    void (*screen_close)(void);                             /* also done when the app ends              */
    int  (*form_poll)(struct bicat_form *f);                /* handle queued input, redraw; BICAT_FORM_* */
    /* ---- API 12: the launcher ---- */
    int  (*app_list)(struct bicat_appent *a, int max);      /* *.APP files in the Apps folder: count, or <0     */
    int  (*app_start)(const char *name);                    /* stop the running app (the caller) and start NAME */
    int  (*app_prev)(char *buf, int max);                   /* the app that ran before the current one; 0 / <0  */
    /* ---- API 13: decode_out lines and transmissions are logged by B-ICAT (BICAT.CFG log= txlog=) ---- */
    int  (*cfg_reload)(void);                               /* BICAT.CFG changed (settings screen): read it again */
    /* ---- API 17: built-in screens (pop-up, in the firmware) ---- */
    int  (*builtin_open)(int id);                           /* BICAT_BI_BICAT / _STATUS / _ABOUT                  */
    /* ---- API 20: an app's own panel on Icom's scope (CWDX tags) ---- */
    int  (*scope_x)(int tone_hz, int pitch_hz);             /* x (0..470) on Icom's scope of a signal heard at   */
                                                            /* tone_hz; -1 off the scope, -2 scope not shown     */
    void (*scope_panel)(int on);                            /* 1: keep the app's panel shown under Icom's scope  */
    /* ---- API 21: FRNK mode hands a D-STAR signal to the radio's own DV mode (FRANKEN-Verter only) ---- */
    int  (*frnk_dv)(void);                                  /* 0 accepted; ICAP_E_PERM if the caller is not FRANKEN */
    /* ---- API 22: system statistics (B-ICAT always measures; read the block, docs/SYSMON.md) ---- */
    const struct bicat_stats *(*stats)(void);
    /* ---- API 23: SYSMON.CSV logging switched at run time (debug builds, SYSMON's LOG button, CI-V 12 30) ---- */
    int  (*sysmon_log)(int seconds);                        /* 0 off, N = a line every N s; < 0 asks; returns old */
    /* ---- API 24 ---- */
    void (*rx_panel)(void);   /* open B-ICAT's RX pop-up (filter FIL1-3, PBT): the operator changes them there, not the app */
    /* ---- API 25: map packs. icap_open("MAPS\\AL\\TOPO.MAP", ICAP_O_READ) opens below the Apps folder (read-only,
     *      MAPS\\<folder>\\<8.3> only); dir_list lists "" (Apps), "MAPS" or "MAPS\\<folder>": files and folders,
     *      rsv[0] = FAT attributes (0x10 folder). Count or < 0. ---- */
    int  (*dir_list)(const char *dir, struct bicat_appent *a, int max);
    /* ---- API 26: B-ICAT's gfx library (bicat/gfx, the same source apps link) for apps to call: saves each app its
     *      own ~8 KB copy of the code and fonts. Order: BICAT_GFX_* below; use bicat/gfx/gfx_shared.h. ---- */
    const void *const *gfx_tab;
    /* ---- API 27: tune the main receiver (owner's decision 2026-12-03: BillyBEAST sets its APRS frequency when it
     *      opens - the one exception to "apps do not tune"). hz 0 = keep; fmd 0 = keep the mode, BICAT_TUNE_FMD (1)
     *      FM-D, BICAT_TUNE_USBD (2) USB-D (HF packet), BICAT_TUNE_AM (3, API 31) AM for airband receive; filter 1.
     *      Refused (<0) while transmitting or on other firmware. API 31: only apps whose .APP header flags carry
     *      BICAT_CAP_TUNE may call it (ICAP_E_PERM otherwise); before API 31 only BEAST.APP (by file name). ---- */
    int (*tune)(uint32_t hz, int fmd);
    /* ---- API 29: read-only copies of the radio's own storage, for BACKUP.APP (docs/rewrite/backup/DESIGN.md).
     *      dev BICAT_RAW_FLASH: IC704 serial flash, off/len/buf 4-byte aligned, len <= 64 KiB;
     *      dev BICAT_RAW_EEPROM: settings EEPROM in Icom's logical address space (256 KiB), len <= 4 KiB, served by
     *      Icom's main task (slow, ~one request per main-loop pass); dev BICAT_RAW_POWER: struct bicat_power.
     *      Returns len, ICAP_E_BUSY (Icom is writing flash / its EEPROM path is busy: try later), ICAP_E_NOSYS
     *      (not this firmware), ICAP_E_ARG. There is no write counterpart. ---- */
    int (*raw_read)(uint32_t dev, uint32_t off, void *buf, uint32_t len);
    /* ---- API 34 (runtime release RA, docs/RUNTIME_RA.md) ---- */
    int (*scope_read)(struct bicat_sweep *s);
        /* register the app's sweep buffer (4-byte aligned, in app memory): from now on B-ICAT copies every sweep Icom
         * converts into it (seq odd while writing, even when complete; compare seq before and after reading). NULL
         * stops it (also done at app end). 0, -2 the scope is not shown (registered anyway: sweeps start when it is),
         * ICAP_E_ARG */
    int (*scope_win)(int32_t center_hz, int32_t half_hz);
        /* show this window on Icom's scope: Fixed mode, edges centre +- half rounded to 1 kHz, inside the scope band
         * of the dial (BICAT_SCOPE_BAND_*), 5 kHz to 995 kHz wide. B-ICAT saves the user's mode, edge set and edges
         * first and puts them back on scope_win(0, 0), at app end, on an app fault, when the radio transmits and when
         * the dial leaves the band. The receiver and the TX frequency are not touched. 0 = queued (probe
         * BICAT_F_SCOPE cur, or the sweep's centre / half, tell when it is shown), ICAP_E_ARG (outside the band,
         * width), ICAP_E_BUSY (transmitting), ICAP_E_NOSYS. While a window is active tx_begin returns ICAP_E_BUSY. */
    int (*net_listen)(uint32_t port, uint32_t flags);
        /* one listening TCP socket (flags 0): handle 2, or ICAP_E_INUSE / _NONET / _BUSY (already one) / _NOSYS */
    int (*net_accept)(int lh, uint32_t timeout_ms);
        /* a connection on handle lh (2): a connection handle (0 / 1, then net_send / net_recv / net_close as a client
         * socket), ICAP_E_TIMEOUT (nobody yet; timeout 0 = one poll), ICAP_E_BUSY (no free slot), ICAP_E_ARG */
    /* ---- API 35 (runtime release RB, docs/RUNTIME_RB.md) ---- */
    int (*tx_heartbeat)(uint32_t ms);
        /* the transmit heartbeat: from now on (this app run, every transmission) B-ICAT's task unkeys when the app has
         * not beaten for ms (100..2000; worst case ms + 50). A beat is every tx_audio_write that queues a sample, and every
         * tx_heartbeat call. 0 turns it off (the default: apps built before API 35). 0, or ICAP_E_ARG. Gate 15. */
    void (*tx_abort)(void);
        /* HALT: unkey at once, without sending what is still queued (tx_end drains the ring first). Gate 17. */
};
/* API 34: one sweep of Icom's scope as the radio converted it (scope_read). 475 levels of 9 bits, 0.5 dB per unit,
 * left to right across the window: point k sits at cen_hz + (k - 237) * 2 * half_hz / 474. */
#define BICAT_SWEEP_N 475
struct bicat_sweep {
    volatile uint32_t seq;   /* +1 before and +1 after each copy: odd = being written                          */
    uint32_t sweeps;         /* sweeps converted since boot (all apps)                                         */
    int32_t  cen_hz, half_hz;/* the window of this sweep (Fixed / Scroll: Icom's window; Center: dial +- span)  */
    uint16_t ref;            /* Icom's REF level 0..400 (-20..+20 dB)                                          */
    uint8_t  ev;             /* 0 normal, 1 transmitting, 2 scope restarted (band / span / mode), 3 window service */
    uint8_t  win;            /* 1 = the window service's window is active                                      */
    int16_t  floor;          /* B-ICAT's auto-level floor (raw units), -1 none                                  */
    uint16_t n;              /* BICAT_SWEEP_N                                                                  */
    uint32_t raw[238];       /* Icom's raw words: bicat_sweep_level()                                          */
};
static inline unsigned bicat_sweep_level(const struct bicat_sweep *s, int i) { return s->raw[i >> 1] >> ((i & 1) ? 17 : 8) & 0x1ffu; }
/* Icom's scope bands (the allowed Fixed-edge ranges, docs/research/WIDE_SCOPE_10MHZ.md 3.1), 10 kHz units: band b is
 * BICAT_SCOPE_BANDS[b] .. [b + 1]. A window must lie inside the band that holds the dial. */
#define BICAT_SCOPE_BANDS { 3, 160, 200, 600, 800, 1100, 1500, 2000, 2200, 2600, 3000, 4500, 6000, 7480, 10800, 13700, 20000 }
#define BICAT_SCOPE_NBAND 16
#define BICAT_SCOPE_MAXW  995000
#define BICAT_RAW_FLASH        0u
#define BICAT_RAW_EEPROM       1u
#define BICAT_RAW_POWER        2u
#define BICAT_RAW_FLASH_SIZE   0x1000000u            /* IS25LP128F, 16 MiB                                      */
#define BICAT_RAW_EEPROM_SIZE  0x40000u              /* 2 x GT24C1024 as Icom addresses them (64-byte stripes)  */
struct bicat_power {                                 /* BICAT_RAW_POWER (Icom's own readings, not converted)    */
    uint8_t  source;                                 /* 0 unknown, 1 battery, 2 external DC                     */
    uint8_t  low;                                    /* Icom's low-voltage flag (set < 6.83 V, cleared > 7.78 V) */
    uint8_t  rsv[2];
    uint16_t batt_10mv;                              /* battery voltage, 10 mV units (0 when not on battery)    */
    uint16_t dc_raw;                                 /* sub-CPU DC-in sense, raw 10-bit                         */
};
enum { BICAT_GFX_FROM_ARGB8888, BICAT_GFX_FILL, BICAT_GFX_BLEND_PX, BICAT_GFX_FRAME, BICAT_GFX_HLINE, BICAT_GFX_VLINE,
       BICAT_GFX_LINE, BICAT_GFX_TEXT, BICAT_GFX_TEXT_W, BICAT_GFX_BIC_INFO, BICAT_GFX_BIC_DRAW, BICAT_GFX_UTOA, BICAT_GFX_N };

/* API 22: B-ICAT's statistics block, refreshed once a second (also readable from a PC: tools/bicat_stats.py) */
#define BICAT_STATS_ADDR    0x20830800u          /* Tier-0 carve, after the cursor table, 576 B to 0x20830a40 */
#define BICAT_STATS_MAGIC   0x41545342u          /* 'BSTA' */
#define BICAT_STATS_VERSION 3u   /* 3: SD free / total / reserve / full (API 30); 2: bw, passband, PBT, filter, data, GPS UTC (2026-11-29) */
#define BICAT_STATS_NTASK   32
struct bicat_stats {
    uint32_t magic, version, size, seq, uptime_s;
    /* CPU: samples per RTX task id in the last second (cpu_n in total, ~1333); cpu_ctx = CPU mode where sampled */
    uint32_t cpu_n, cpu_ctx, idle_id, app_id, bicat_id;
    uint16_t cpu[BICAT_STATS_NTASK];
    /* app and memory */
    uint32_t app_state; char app_file[12];
    uint32_t app_stack_size, app_stack_used, module_bytes, heap_t2, bicat_stack_used;
    /* audio */
    uint32_t rx_overruns, rx_overruns_s, tx_under_s, spk_under_s;
    /* SD card: writes through B-ICAT (per last second, and totals) */
    uint32_t sd_writes_s, sd_bytes_s, sd_ms_s, sd_max_ms_s, sd_writes, sd_bytes, sd_max_ms, sd_errors;
    /* radio */
    uint32_t freq_hz, mode, smeter, tx;           /* mode: Icom's mode byte (AUDIO_PATHS.md); tx 1 B-ICAT, 2 other   */
    /* GPS (BICAT.CFG gpsloc=1: the locator follows the GPS fix) */
    int32_t  lat_e5, lon_e5; uint32_t gps_fix; char locator[8];
    /* logging (BICAT.CFG sysmon=N seconds -> LOGS\SYSMON.CSV) */
    uint32_t log_lines, log_dropped;
    /* receiver (2026-11-29, owner's A7; docs/BICAT.md): filter 1-3, bandwidth and passband edges in Hz, PBT shifts */
    uint16_t bw_hz, pb_lo_hz, pb_hi_hz; int16_t pbt_in_hz, pbt_out_hz; uint8_t filter, data;
    /* GPS UTC as Icom parsed it (utc_ok: the radio says it is valid): "DDMMYY", "HHMMSS" */
    uint32_t utc_ok; char utc_date[6], utc_time[6];
    /* the radio's CW pitch setting, Hz (0x203eb127; BI1BIF) */
    uint16_t cw_pitch_hz, heap_used_kb;   /* heap_used_kb: the app heap's high-water (B-ICAT zeroes it at load) */
    /* version 3 (API 30): SD card space (card-full protection, docs/CARD_FULL.md); MiB, 0 = no figure */
    uint32_t sd_free_mb, sd_total_mb, sd_reserve_mb;  /* free now (estimate), card size, kept for the radio         */
    uint32_t sd_full, sd_refused;                     /* 1 = B-ICAT's writing paused (card full); refusals in total */
};

/* An app sees B-ICAT when the table is long enough and carries the magic. */
#define BICAT_PRESENT() \
    (icap__svc->size >= (uint32_t)(offsetof(struct bicat_svc, api_version) + sizeof(uint32_t)) && \
     ((const struct bicat_svc *)icap__svc)->magic == BICAT_MAGIC)
#define BICAT_HAS(field) \
    (BICAT_PRESENT() && icap__svc->size >= (uint32_t)(offsetof(struct bicat_svc, field) + sizeof(void *)) && \
     ((const struct bicat_svc *)icap__svc)->field != 0)
#define BICAT__S ((const struct bicat_svc *)icap__svc)

static inline int bicat_present(void) { return BICAT_PRESENT(); }
static inline int bicat_probe(uint32_t f, struct bicat_cap *c) { return BICAT_HAS(probe) ? BICAT__S->probe(f, c) : ICAP_E_NOSYS; }
static inline int bicat_audio_set_rate(uint32_t hz) { return BICAT_HAS(audio_set_rate) ? BICAT__S->audio_set_rate(hz) : (hz == 8000 ? 8000 : ICAP_E_NOSYS); }
static inline int bicat_audio_set_stream(uint32_t s) { return BICAT_HAS(audio_set_stream) ? BICAT__S->audio_set_stream(s) : (s == BICAT_STREAM_RX_AF ? 0 : ICAP_E_NOSYS); }
static inline int bicat_tx_set_rate(uint32_t hz) { return BICAT_HAS(tx_set_rate) ? BICAT__S->tx_set_rate(hz) : (hz == 8000 ? 8000 : ICAP_E_NOSYS); }
static inline int bicat_tx_set_keying(uint32_t m) { return BICAT_HAS(tx_set_keying) ? BICAT__S->tx_set_keying(m) : (m == BICAT_KEY_SLOT ? 0 : ICAP_E_NOSYS); }
static inline void *bicat_alloc(uint32_t n) { return BICAT_HAS(mem_alloc) ? BICAT__S->mem_alloc(n) : 0; }
static inline void bicat_free(void *p) { if (BICAT_HAS(mem_free)) BICAT__S->mem_free(p); }
static inline int bicat_gfx_open(struct bicat_gfx *g) { return BICAT_HAS(gfx_open) ? BICAT__S->gfx_open(g) : ICAP_E_NOSYS; }
static inline void bicat_gfx_present(void) { if (BICAT_HAS(gfx_present)) BICAT__S->gfx_present(); }
static inline void bicat_gfx_close(void) { if (BICAT_HAS(gfx_close)) BICAT__S->gfx_close(); }
static inline int bicat_spk_write(const int16_t *b, int n) { return BICAT_HAS(spk_write) ? BICAT__S->spk_write(b, n) : ICAP_E_NOSYS; }
static inline int bicat_spk_room(void) { return BICAT_HAS(spk_room) ? BICAT__S->spk_room() : 0; }
#define BICAT_MUTE_NEVER   0u   /* receiver audio always heard (app speech mixed/added by the DSP)            */
#define BICAT_MUTE_ALWAYS  1u   /* receiver audio muted while the app runs (e.g. FRANKEN in FRNK mode)        */
#define BICAT_MUTE_PLAYING 2u   /* muted while app speech is playing (default, like Icom's voice player)      */
static inline int bicat_spk_set_mute(uint32_t m) { return BICAT_HAS(spk_set_mute) ? BICAT__S->spk_set_mute(m) : ICAP_E_NOSYS; }
static inline void bicat_spk_stop(void) { if (BICAT_HAS(spk_stop)) BICAT__S->spk_stop(); }
static inline int bicat_ui_frank_draw(const void *s, const void *u, uint32_t n) { return BICAT_HAS(ui_frank_draw) ? BICAT__S->ui_frank_draw(s, u, n) : ICAP_E_NOSYS; }
static inline int bicat_rec_open(const char *n) { return BICAT_HAS(rec_open) ? BICAT__S->rec_open(n) : ICAP_E_NOSYS; }
static inline int bicat_rec_write(const void *b, uint32_t l) { return BICAT_HAS(rec_write) ? BICAT__S->rec_write(b, l) : ICAP_E_NOSYS; }
static inline void bicat_rec_close(void) { if (BICAT_HAS(rec_close)) BICAT__S->rec_close(); }
static inline int bicat_icomrec_pause(uint32_t on) { return BICAT_HAS(icomrec_pause) ? BICAT__S->icomrec_pause(on) : ICAP_E_NOSYS; }
static inline int bicat_f_seek(int fd, uint32_t off) { return BICAT_HAS(f_seek) ? BICAT__S->f_seek(fd, off) : ICAP_E_NOSYS; }
static inline int bicat_mod_load(const char *n, void **e, void **m, uint32_t *ms) { return BICAT_HAS(mod_load) ? BICAT__S->mod_load(n, e, m, ms) : ICAP_E_NOSYS; }

static inline int bicat_input_get(struct bicat_input *e) { return BICAT_HAS(input_get) ? BICAT__S->input_get(e) : 0; }
static inline int bicat_screen_open(struct bicat_gfx *g) { return BICAT_HAS(screen_open) ? BICAT__S->screen_open(g) : ICAP_E_NOSYS; }
static inline void bicat_screen_present(void) { if (BICAT_HAS(screen_present)) BICAT__S->screen_present(); }
static inline void bicat_screen_close(void) { if (BICAT_HAS(screen_close)) BICAT__S->screen_close(); }
static inline int bicat_form_poll(struct bicat_form *f) { return BICAT_HAS(form_poll) ? BICAT__S->form_poll(f) : BICAT_FORM_EXIT; }

static inline int bicat_app_list(struct bicat_appent *a, int m) { return BICAT_HAS(app_list) ? BICAT__S->app_list(a, m) : ICAP_E_NOSYS; }
static inline int bicat_dir_list(const char *d, struct bicat_appent *a, int m) { return BICAT_HAS(dir_list) ? BICAT__S->dir_list(d, a, m) : ICAP_E_NOSYS; }
static inline int bicat_tune(uint32_t hz, int fmd) { return BICAT_HAS(tune) ? BICAT__S->tune(hz, fmd) : ICAP_E_NOSYS; }
static inline int bicat_raw_read(uint32_t d, uint32_t o, void *b, uint32_t n) { return BICAT_HAS(raw_read) ? BICAT__S->raw_read(d, o, b, n) : ICAP_E_NOSYS; }
static inline int bicat_app_start(const char *n) { return BICAT_HAS(app_start) ? BICAT__S->app_start(n) : ICAP_E_NOSYS; }
static inline int bicat_cfg_reload(void) { return BICAT_HAS(cfg_reload) ? BICAT__S->cfg_reload() : ICAP_E_NOSYS; }
/* API 32: UI style (BICAT.CFG uistyle=) and the way the launcher was opened (probe BICAT_F_UI, docs/UI_STYLES.md) */
#define BICAT_UI_LAUNCHER   0u   /* MENU > HOMEBREW (B-ICAT's own launcher; the default for a card without the key) */
#define BICAT_UI_INTEGRATED 1u   /* Icom's QUICK MENU > B-ICAT, and the mode box held: Icom-style lists             */
#define BICAT_UI_BOTH       2u
#define BICAT_VIA_HOMEBREW  1u   /* the HOMEBREW button on Icom's MENU                                              */
#define BICAT_VIA_QUICK     4u   /* the B-ICAT button on Icom's QUICK MENU                                          */
#define BICAT_VIA_MODE      5u   /* the mode box held (digital-mode apps)                                           */
#define BICAT_BI_BICAT  2
#define BICAT_BI_STATUS 3
#define BICAT_BI_ABOUT  4
static inline int bicat_builtin_open(int id) { return BICAT_HAS(builtin_open) ? BICAT__S->builtin_open(id) : ICAP_E_NOSYS; }
/* API 20: the screen x of a signal heard at tone_hz, following Icom's scope (span, Center / Fixed / Scroll) and the
 * radio's mode (USB / AM / FM: dial + tone; LSB: dial - tone; CW: dial + (tone - pitch); CW-R: dial - (tone - pitch);
 * RTTY: as LSB, RTTY-R: as USB). -1: off the visible span; -2: the scope is not shown (or older runtime). */
static inline int bicat_scope_x(int tone_hz, int pitch_hz) { return BICAT_HAS(scope_x) ? BICAT__S->scope_x(tone_hz, pitch_hz) : -2; }
static inline void bicat_scope_panel(int on) { if (BICAT_HAS(scope_panel)) BICAT__S->scope_panel(on); }
/* API 21: D-STAR heard in FRNK mode -> B-ICAT ends FRANKEN, selects DV with Icom's own button, and returns to FM-D +
 * FRANKEN after 15 s without a signal. Only FRANKEN.APP may ask (apps never change the mode otherwise). */
static inline int bicat_sysmon_log(int seconds) { return BICAT_HAS(sysmon_log) ? BICAT__S->sysmon_log(seconds) : ICAP_E_NOSYS; }
static inline int bicat_rx_panel(void) { if (!BICAT_HAS(rx_panel)) return ICAP_E_NOSYS; BICAT__S->rx_panel(); return 0; }
static inline const struct bicat_stats *bicat_stats(void) { return BICAT_HAS(stats) ? BICAT__S->stats() : 0; }
static inline int bicat_frnk_dv(void) { return BICAT_HAS(frnk_dv) ? BICAT__S->frnk_dv() : ICAP_E_NOSYS; }
static inline int bicat_app_prev(char *b, int m) { return BICAT_HAS(app_prev) ? BICAT__S->app_prev(b, m) : ICAP_E_NOSYS; }
/* API 34 */
static inline int bicat_scope_read(struct bicat_sweep *s) { return BICAT_HAS(scope_read) ? BICAT__S->scope_read(s) : ICAP_E_NOSYS; }
static inline int bicat_scope_win(int32_t c, int32_t h) { return BICAT_HAS(scope_win) ? BICAT__S->scope_win(c, h) : ICAP_E_NOSYS; }
static inline int bicat_net_listen(uint32_t port, uint32_t flags) { return BICAT_HAS(net_listen) ? BICAT__S->net_listen(port, flags) : ICAP_E_NOSYS; }
static inline int bicat_net_accept(int lh, uint32_t to) { return BICAT_HAS(net_accept) ? BICAT__S->net_accept(lh, to) : ICAP_E_NOSYS; }
/* API 35 */
static inline int bicat_tx_heartbeat(uint32_t ms) { return BICAT_HAS(tx_heartbeat) ? BICAT__S->tx_heartbeat(ms) : ICAP_E_NOSYS; }
static inline int bicat_tx_abort(void) { if (!BICAT_HAS(tx_abort)) return ICAP_E_NOSYS; BICAT__S->tx_abort(); return 0; }

#endif /* BICAT_H */
