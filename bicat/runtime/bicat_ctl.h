/* B-ICAT control block (at a fixed address via the entry block's pointer; read/written by tools and the probe). */
#ifndef BICAT_CTL_H
#define BICAT_CTL_H
#include <stdint.h>
struct bicat_ctl {
    uint32_t magic;          /* +0x00 'BCAT'                                                        */
    uint32_t rate_req;       /* +0x04 requested rate (8000/24000/48000); applied at the next block   */
    uint32_t rate;           /* +0x08 active rate                                                    */
    uint32_t blocks;         /* +0x0c 48 kHz blocks seen                                             */
    uint32_t in_samples;     /* +0x10 48 kHz input samples                                           */
    uint32_t wr;             /* +0x14 ring write index (free running, samples)                       */
    uint32_t rd;             /* +0x18 ring read index (consumer)                                     */
    uint32_t overruns;       /* +0x1c                                                                */
    int16_t  peak;           /* +0x20 last block peak (abs)                                          */
    int16_t  pad;
    uint32_t ring_base;      /* +0x24                                                                */
    uint32_t ring_len;       /* +0x28                                                                */
    uint32_t ov_req;         /* +0x2c overlay: 1 = show, 0 = hide                                    */
    uint32_t ov_on;          /* +0x30 overlay shown                                                  */
    uint32_t ov_y;           /* +0x34 overlay top line on the panel (0..152)                         */
    uint32_t ov_mode;        /* +0x38 badge (frank_ui_mode) for the demo                             */
    uint32_t ov_frames;      /* +0x3c redraws                                                        */
    /* M2: binding, task, probe */
    uint32_t hook_mode;      /* +0x40 CPU mode the audio hook runs in (0x1f SYS = task, 0x12 IRQ ...)  */
    uint32_t bind_ok;        /* +0x44 BIND_G_* groups whose every entry hashed correctly               */
    uint32_t bind_bad;       /* +0x48 bitmask of bind_table entries that did not match                 */
    uint32_t bind_done;      /* +0x4c 1 = verified                                                     */
    uint32_t task_tries;     /* +0x50 task create attempts                                             */
    uint32_t task_id;        /* +0x54 RTX task id (0 = none)                                           */
    uint32_t heartbeat;      /* +0x58 task loop count (100 ms)                                         */
    uint32_t task_mode;      /* +0x5c CPU mode seen inside the task                                    */
    int32_t  probe_res[12][5]; /* +0x60 self-test: per feature 1..11: {ret, value, cur, max, flags}    */
    /* overlay guard: GR3 may only cover pixels that are blank in Icom's own frame (GR2) */
    uint32_t ov_blocked;     /* +0x150 1 = Icom content under the window, overlay held hidden         */
    uint32_t ov_hides;       /* +0x154 times the overlay stepped aside                                 */
    uint32_t ov_clear;       /* +0x158 consecutive blank checks (shown again at OV_CLEAR_NEED)         */
    uint32_t ov_checks;      /* +0x15c guard checks run                                                */
    uint32_t ov_first_px;    /* +0x160 first non-background pixel seen: (y << 16) | x                  */
    /* M3: app loader */
    char     app_req[16];    /* +0x164 8.3 name to load from \IC-705\Apps (tools/BICAT.CFG); cleared when taken */
    uint32_t app_state;      /* +0x174 0 idle, 1 loading, 2 running, 3 exited, 4 failed, 5 stopping        */
    int32_t  app_err;        /* +0x178 loader error code (see loader.c)                               */
    uint32_t app_task;       /* +0x17c RTX task id of the app                                         */
    uint32_t app_stop;       /* +0x180 1 = ask the app to stop (should_stop)                           */
    uint32_t app_size;       /* +0x184 image + bss bytes                                               */
    uint32_t app_crc;        /* +0x188 CRC32 checked                                                   */
    char     app_name[16];   /* +0x18c running app (header name)                                       */
    uint32_t svc_calls;      /* +0x19c service calls made by the app                                  */
    uint32_t cfg_state;      /* +0x1a0 BICAT.CFG: 0 not yet, 1 loaded, 2 none                         */
    uint32_t gfx_owner;      /* +0x1a4 1 = the app owns the overlay surface                            */
    uint32_t gfx_frames;     /* +0x1a8 frames the app presented                                        */
    /* M4: transmit */
    uint32_t tx_armed;       /* +0x1ac owner armed TX (BICAT.CFG tx=1)                                  */
    uint32_t tx_rate;        /* +0x1b0 app TX audio rate (8000/24000/48000)                             */
    uint32_t tx_gain;        /* +0x1b4 Q15 output gain (BICAT.CFG txgain= percent)                      */
    uint32_t tx_max_s;       /* +0x1b8 hard TX time limit, seconds                                      */
    uint32_t tx_gate;        /* +0x1bc 0 ok; refused: 1 bind, 2 not armed, 3 mode, 4 DATA MOD, 5 Icom, 6 tx_set, 9 not keyed (EXTERNAL); unkeyed: 7 limit, 8 stalled, 10 PTT released, 11 tail too long, 12 unkeyed by another client; 13 refused: another source transmits; 14 left keyed for another requester; API 35: 15 unkeyed: app heartbeat missed, 16 (reserved: SWR trip), 17 unkeyed: HALT (tx_abort), 18 refused / unkeyed: RF POWER above txpwr=, 19 refused: no operator for txidle= minutes */
    uint32_t tx_keyed;       /* +0x1c0 1 while keyed                                                    */
    uint32_t tx_count;       /* +0x1c4 transmissions                                                    */
    uint32_t tx_blocks;      /* +0x1c8 48 kHz blocks sent this transmission                             */
    uint32_t tx_under;       /* +0x1cc input underruns (ring empty) this transmission                   */
    uint32_t tx_peak;        /* +0x1d0 last block peak                                                  */
    /* SD card robustness */
    uint32_t sd_nocard;      /* +0x1d4 card operations refused: no card                                 */
    uint32_t sd_errors;      /* +0x1d8 card operations that failed with the card present               */
    /* memory probes (read-only; the same checks answer the questions on the real radio) */
    uint32_t mmu_ttbr0;      /* +0x1dc CP15 TTBR0                                                       */
    uint32_t mmu_sctlr;      /* +0x1e0 CP15 SCTLR (bit0 MMU on, bit2 D-cache, bit12 I-cache)           */
    uint32_t mmu_va[8];      /* +0x1e4 probed addresses                                                 */
    uint32_t mmu_l1[8];      /* +0x204 first-level descriptor for each                                  */
    uint32_t mmu_l2[8];      /* +0x224 second-level descriptor (if the first is a page table), else 0   */
    uint32_t mmu_exec;       /* +0x244 bit i = address i executable (no XN)                             */
    uint32_t t2_checks;      /* +0x248 tier-2 region scans done                                         */
    uint32_t t2_nonzero;     /* +0x24c non-zero words seen in the last scan (0 = untouched)             */
    uint32_t t2_max;         /* +0x250 most non-zero words ever seen                                    */
    /* code modules (mod.c) */
    uint32_t mod_t2exec;     /* +0x254 BICAT.CFG t2exec=1: owner allows the tier-2 module region (dev)  */
    uint32_t mod_t2exec_done;/* +0x258 tier-2 pages remapped cached + executable                        */
    uint32_t mod_state;      /* +0x25c 0 none, 1 loading, 2 loaded, 3 failed                            */
    uint32_t mod_size;       /* +0x260 image + bss of the loaded module                                 */
    char     mod_name[16];   /* +0x264                                                                  */
    /* speaker playback (spk.c, API 4) */
    uint32_t spk_active;     /* +0x274 app audio is being fed to the speaker queue                      */
    uint32_t spk_samples;    /* +0x278 samples handed to the DSP                                        */
    uint32_t spk_under;      /* +0x27c blocks with the queue empty and no app audio                     */
    uint32_t spk_busy;       /* +0x280 blocks skipped because Icom's own player was playing             */
    uint32_t spk_errors;     /* +0x284 queue indices out of range (other firmware): playback refused    */
    uint32_t spk_mute_mode;  /* +0x288 receiver audio: 0 never muted, 1 muted, 2 muted while app speech plays */
    uint32_t spk_mute;       /* +0x28c effective mute (0/1), read by the gate hook (hook.S, slot 0x18)    */
    uint32_t spk_gate_calls; /* +0x290 times Icom's gate logic consulted B-ICAT                          */
    uint32_t stream_sel;     /* +0x294 audio ring source: 1 RX audio (default), 4/8 DX_REC L/R, 0x10 WLAN */
    uint32_t mic_blocks;     /* +0x298 microphone blocks seen (hook slot 0x1c)                          */
    /* app stack (loader.c): header stack_size > 16 KB is carved from the top of the 96 KB app heap */
    uint32_t app_stack_lo;   /* +0x29c lowest address                                                   */
    uint32_t app_stack_size; /* +0x2a0 bytes                                                            */
    uint32_t app_stack_used; /* +0x2a4 high-water mark (painted 0xA5), bytes; refreshed every ~1 s       */
    /* SD writing (sd.c) */
    uint32_t sd_written;     /* +0x2a8 bytes written since boot                                          */
    uint32_t sd_last_create; /* +0x2ac Icom FS result of the last create (0 ok, -8 folder missing, ...)  */
    /* recording service (rec.c, API 6) */
    uint32_t rec_files;      /* +0x2b0 recordings opened                                                  */
    uint32_t rec_bytes;      /* +0x2b4 bytes flushed to the card                                          */
    uint32_t rec_dropped;    /* +0x2b8 bytes refused because the ring was full                            */
    uint32_t rec_errors;     /* +0x2bc create / write failures (card missing, full, removed)              */
    /* Icom QSO recorder pause (API 7): starts are refused (hook slot 0x20); a running recording is stopped */
    uint32_t icomrec_pause;  /* +0x2c0 1 = paused by the running app                                     */
    uint32_t icomrec_stops;  /* +0x2c4 recordings B-ICAT stopped                                         */
    /* ---- API 9: input + full-screen setup screen (input.c, screen.c) ---- */
    uint32_t in_grab;        /* +0x2c8 1 = touches and keys go to the app only (full screen open)         */
    uint32_t in_events;      /* +0x2cc events queued                                                     */
    uint32_t in_dropped;     /* +0x2d0 events lost (queue full)                                          */
    uint32_t in_alive;       /* +0x2d4 heartbeat of the app's last input_get                             */
    uint32_t in_expired;     /* +0x2d8 grabs B-ICAT ended because the app stopped reading input (3 s)    */
    uint32_t scr_on;         /* +0x2dc full screen shown                                                 */
    uint32_t scr_frames;     /* +0x2e0 screen_present calls                                              */
    uint32_t in_touch_calls; /* +0x2e4 Icom's GUI read the touch (hook slot 0x24)                         */
    uint32_t in_key_calls;   /* +0x2e8 key events seen (slots 0x28/0x2c)                                 */
    uint32_t in_last;        /* +0x2ec last touch (x << 16 | y), or last key code | 0x80000000           */
    uint32_t in_listen;      /* +0x2f0 the running app reads input                                       */
    uint32_t heap_t2;        /* +0x2f4 1 = the app's heap is the tier-2 region (248 KB, ICAP decoders)    */
    uint32_t civ_cmds;       /* +0x2f8 CI-V input commands taken (API 11)                                 */
    char     app_file[16];   /* +0x2fc file of the running app (API 12)                                    */
    char     app_prev[16];   /* +0x30c the app that ran before it (the launcher's EXIT goes back to it)     */
    uint32_t menu_btn;       /* +0x31c small button: 1 HOMEBREW (MENU), 2 FRNK (MODE), 3 restore, 4 B-ICAT (QUICK) */
    uint32_t launch_req;     /* +0x320 the button was touched                                              */
    uint32_t launch_ok;      /* +0x324 LAUNCH.APP is on the card (checked when the card is read)           */
    uint32_t log_dec;        /* +0x328 BICAT.CFG log=: decoded lines to LOGS\YYMMDD.TXT (API 13)           */
    uint32_t log_tx;         /* +0x32c txlog=: transmissions to the same file                              */
    uint32_t log_spots;      /* +0x330 spots=: ICAP decoder spots to SPOTS.TXT                              */
    uint32_t log_lines;      /* +0x334 bytes written to the log                                            */
    uint32_t log_dropped;    /* +0x338 bytes dropped (ring full, no card)                                   */
    uint32_t cfg_reload;     /* +0x33c settings screen saved BICAT.CFG: read it again (not run=)            */
    uint32_t logs_dir;       /* +0x340 logs: 1 in LOGS\\, 2 in the Apps folder (LOGS could not be used)   */
    uint32_t hf_full_cfg;    /* +0x344 BICAT.CFG hfview=A: decoder apps may use the full screen (view A)    */
    uint32_t hf_mode;        /* +0x348 the running decoder app has the 120 KB carve heap + 8 KB ring (A ok) */
    uint32_t rx_wide;        /* +0x34c BICAT.CFG rxwide= (0 stock, 1 VHF to 225 / UHF to 510 MHz, 2 also 10 kHz) */
    uint32_t rx_wide_applied;/* +0x350 times the receive list was changed (Icom rebuilt it)                  */
    uint32_t cur_x, cur_y;   /* +0x354 / +0x358 mouse cursor position (panel pixels)                        */
    uint32_t cur_vis;        /* +0x35c cursor shown                                                          */
    uint32_t cur_moves;      /* +0x360 cursor updates (12 25 / 12 22 input handled)                         */
    uint32_t in_icom_keys;   /* +0x364 keys injected into Icom's key path (mouse right button)              */
    uint32_t dev_armed;      /* +0x368 BICAT.CFG dev=1: CI-V 12 2d may write RAM (12 2e read is always on)    */
    uint32_t panel_exits;    /* +0x36c panel apps stopped with the EXIT key                                 */
    uint32_t bi_screen;      /* +0x370 built-in pop-up: 0 none, 1 menu, 2 B-ICAT, 3 STATUS, 4 ABOUT (API 17)  */
    uint32_t bi_lines;       /* +0x374 lines in the pop-up's text                                           */
    uint32_t frnk_ok;        /* +0x378 FRANKEN.APP found on the card                                        */
    uint32_t frnk_req;       /* +0x37c FRNK touched on Icom's MODE panel (API 18, frnk.c)                   */
    uint32_t frnk_presses;   /* +0x380 FRNK presses handled                                                 */
    uint32_t frnk_mode_err;  /* +0x384 FRANKEN started but the radio was not in FM-D                        */
    uint32_t fault_kind;     /* +0x388 last app fault (API 19, crash.c): 0 data abort, 1 prefetch abort, 2 undefined */
    uint32_t fault_pc;       /* +0x38c   instruction address                                                    */
    uint32_t fault_addr;     /* +0x390   data address (DFAR / IFAR)                                             */
    uint32_t fault_fsr;      /* +0x394   fault status (DFSR / IFSR)                                             */
    uint32_t app_faults;     /* +0x398 apps stopped by a fault (the radio kept running)                       */
    uint32_t app_kills;      /* +0x39c apps stopped because they ignored should_stop for 3 s                  */
    uint32_t scope_panel;    /* +0x3a0 the running app's panel stays shown under Icom's scope (API 20)         */
    uint32_t frnk_dv_req;    /* +0x3a4 FRANKEN heard D-STAR (API 21, frnk.c)                                    */
    uint32_t frnk_dv;        /* +0x3a8 D-STAR handoff state: 0 none, 1..3 switching to DV, 4 holding in DV, 5..8 back */
    uint32_t frnk_dv_count;  /* +0x3ac handoffs to DV                                                           */
    uint32_t frnk_dv_thr;    /* +0x3b0 S-meter level (raw 0..1023) that counts as "D-STAR still there"          */
    uint32_t sysmon_s;       /* +0x3b4 BICAT.CFG sysmon=N: a line to LOGS\SYSMON.CSV every N s (0 off)         */
    uint32_t gpsloc;         /* +0x3b8 BICAT.CFG gpsloc=1: locator from the GPS fix (gps.c)                    */
    uint32_t launch_from;    /* +0x3bc the running app was started from HOMEBREW: its EXIT returns there        */
    uint32_t launch_pend;    /* +0x3c0 the launcher asked for an app (set in app_start, taken by the loader)    */
    uint32_t menu_close;     /* +0x3c4 ticks left to close Icom's MENU behind a newly started app               */
    uint32_t scr_hidden;     /* +0x3c8 full screen hidden by a long press; the restore button is shown          */
    uint32_t in_wakes;       /* +0x3cc presses / keys under a full screen that only woke Icom's screen saver     */
    uint32_t strip;          /* +0x3d0 SYSMON strip in Icom's status row (BICAT.CFG strip=0 off; strip.c)       */
    uint32_t strip_steps;    /* +0x3d4 ticks the strip stepped aside because Icom drew in its area              */
    uint32_t heap_used;      /* +0x3d8 app heap high-water, bytes (zeroed at load, highest non-zero word; ~1 s) */
    /* card-full protection (sd.c, docs/CARD_FULL.md); sizes in 512-byte blocks, as Icom counts them */
    uint32_t sd_free;        /* +0x3dc free blocks at the last refresh (Icom's own count, FS request 0x17)       */
    uint32_t sd_total;       /* +0x3e0 card size in blocks (0 = no figure: unguarded, as before)                */
    uint32_t sd_used;        /* +0x3e4 blocks B-ICAT wrote since that refresh (rounded up: an over-estimate)    */
    uint32_t sd_reserve;     /* +0x3e8 blocks B-ICAT never writes into: max(4 MiB, 1 % of the card)              */
    uint32_t sd_ref_ms;      /* +0x3ec bicat_ms() of the last refresh                                            */
    uint32_t sd_full;        /* +0x3f0 1 = a write was refused: logging paused until the space returns           */
    uint32_t sd_refused;     /* +0x3f4 writes / opens refused for the reserve                                    */
    uint32_t sd_refreshes;   /* +0x3f8 free-space refreshes (Icom's FUN_20065240)                                */
    uint32_t app_caps;       /* +0x3fc API 31: capability bits of the running app (.APP header flags & 0xff00)    */
    /* UI style (API 32, docs/UI_STYLES.md): where B-ICAT's entries sit in Icom's own screens */
    uint8_t  ui_style;       /* +0x400 BICAT.CFG uistyle=: 0 B-ICAT launcher (MENU > HOMEBREW), 1 Icom-integrated
                                       (QUICK > B-ICAT, hold the mode box), 2 both; FRANK on MODE in every style      */
    uint8_t  launch_via;     /* +0x401 how LAUNCH.APP was last asked for: 1 HOMEBREW, 4 QUICK, 5 mode box held      */
    /* Band plan (705J140 only, region.c; docs/rewrite/regionscope/DESIGN.md). Formerly ui_rsv[2]: zero on 705E140. */
    uint8_t  region;         /* +0x402 plan Icom's region function answers (hook.S): 0 Japan (stock), 1 USA, 2 Europe */
    uint8_t  region_st;      /* +0x403 bits 0-1 BICAT.CFG region= (0 jp, 1 us, 2 eu); bits 4-7 REGION_ST_* below   */
    /* Scope auto-level (API 33, scopeal.c; docs/rewrite/regionscope/DESIGN.md part B) */
    uint8_t  scope_al;       /* +0x404 BICAT.CFG scopeal=: 1 auto level (default, set at init), 0 Icom's REF only     */
    uint8_t  scope_ev;       /* +0x405 last sweep: 0 normal, 1 transmitting (frozen), 2 restart (band / span / mode)  */
    int16_t  scope_floor;    /* +0x406 floor line in Icom's raw sweep units (0.5 dB), -1 = none yet                    */
    uint32_t scope_sweeps;   /* +0x408 sweeps converted by B-ICAT (auto level on)                                      */
    /* Network service (net.c, docs/superpowers/specs/2026-12-19-beast-aprs-is-igate-design.md part 1) */
    uint32_t net_bind;       /* +0x40c bit 0: NET bind group verified; bits 8-14: bind_net_table entries that did not;
                                       bit 1: NETSRV verified (API 34); bits 16-20: bind_netsrv_table entries that did not  */
    uint32_t net_opens;      /* +0x410 net_open calls that connected                                                    */
    uint32_t net_fails;      /* +0x414 net_open calls that failed                                                       */
    uint32_t net_rx;         /* +0x418 bytes received                                                                   */
    uint32_t net_tx;         /* +0x41c bytes sent                                                                       */
    int32_t  net_last;       /* +0x420 last raw SimpleLink return code (net_error)                                      */
    uint8_t  net_sd[2];      /* +0x424 open sockets of the running app: SimpleLink sd + 1 (0 = free)                    */
    uint8_t  net_lsd;        /* +0x426 API 34: the app's listening socket (net_listen, handle 2): SimpleLink sd + 1     */
    uint8_t  net_udp;        /* +0x427 API 34: bit h = connection slot h is a UDP socket (net_open ICAP_NET_UDP)       */
    /* ---- API 35: runtime release RB (docs/RUNTIME_RB.md) ---- */
    uint32_t rb_bind;        /* +0x428 bit 0: RB bind group verified (vox_on, rf_band); bits 8-9: entries that did not */
    uint32_t tx_hb_ms;       /* +0x42c tx_heartbeat period of the running app, ms (0 = off: apps before API 35)       */
    uint32_t tx_beat;        /* +0x430 audio-clock ms of the last beat (a tx_audio_write that queued, tx_heartbeat)    */
    uint32_t app_txmax;      /* +0x434 the running app's own TX limit from its .APP header (rsv1 low 16 bits), s; 0 none */
    uint8_t  tx_boot_off;    /* +0x438 BICAT.CFG txboot=off: tx= does not arm at power-on (SETTINGS > SAVE arms)      */
    uint8_t  tx_pwr;         /* +0x439 BICAT.CFG txpwr= ceiling, % of Icom's RF POWER (1..100; 0 / 100 = no ceiling)   */
    uint16_t tx_idle_min;    /* +0x43a BICAT.CFG txidle= minutes without the operator before program keying is refused */
    uint32_t op_ms;          /* +0x43c audio-clock ms of the operator's last touch, key or PTT (txidle=)              */
    uint8_t  mic_cfg;        /* +0x440 BICAT.CFG miclisten=1: the mic listen service may be used (radio check MC1)    */
    uint8_t  mic_state;      /* +0x441 mic listen: BICAT_ML_* (0 off, 1 pending, 2 on, 3 VOX: held off, 4 leaving)     */
    uint8_t  cfg_src;        /* +0x442 who asked for the BICAT.CFG reload: 2 = LAUNCH.APP (SETTINGS > SAVE), 1 other   */
    uint8_t  tune_st;        /* +0x443 tune save: 0 none, 1 saved (restore at app end), 2 restore pending, 3 failed    */
    uint32_t tune_hz;        /* +0x444 frequency saved at the app's first tune with BICAT_TUNE_SAVE                   */
    uint8_t  tune_mode;      /* +0x448 Icom's mode nibble then (0x203e212f >> 4)                                      */
    uint8_t  tune_data;      /* +0x449 data flag then (0x203e2130 bit 0)                                              */
    uint8_t  tune_fil;       /* +0x44a filter then (0x203e212f low nibble, 0..2 = FIL1..3)                             */
    uint8_t  mic_reruns;     /* +0x44b routing re-runs asked by mic listen (CI-V 1A 05 01 18, current value)          */
    char     dv_app[16];     /* +0x44c API 35: the app that handed D-STAR to DV (frnk_dv), started again afterwards    */
};                           /* (struct ends at +0x45c; it sits in the image at 0x2036a080, see bicat.ld)            */
#define BICAT_ML_OFF     0u
#define BICAT_ML_PENDING 1u
#define BICAT_ML_ON      2u
#define BICAT_ML_VOX     3u
#define BICAT_ML_LEAVING 4u
#define REGION_ST_WAIT     0x00u  /* not looked at yet (no BICAT.CFG read, or transmitting)                        */
#define REGION_ST_JP       0x10u  /* region=jp (or none): Icom's own Japanese plan, nothing changed                 */
#define REGION_ST_ON       0x20u  /* the plan is active (lists rebuilt, repeater table / offsets in RAM)             */
#define REGION_ST_TRIM     0x30u  /* active; Icom's built TX list had to be clipped to the plan at least once        */
#define REGION_ST_REFUSED  0x40u  /* lists not as expected: back to Japan, nothing else changed                       */
#define REGION_ST_JPBACK   0x50u  /* region=jp and the duplex offsets still held a us / eu plan's: Japan's restored  */
void bicat_strip_tick(struct bicat_ctl *c);
extern struct bicat_ctl bicat_ctl;
void bicat_overlay_tick(struct bicat_ctl *c);
void bicat_bind_verify(struct bicat_ctl *c);
void bicat_task_try_start(struct bicat_ctl *c);
uint32_t bicat_cpu_mode(void);
void bicat_app_poll(struct bicat_ctl *c);
void bicat_app_stack_watch(struct bicat_ctl *c);
extern uint32_t bicat_app_limit;
int  rt_rec_open(const char *name);
int  rt_rec_write(const void *buf, uint32_t len);
void rt_rec_close(void);
void bicat_rec_task(struct bicat_ctl *c);
void bicat_rec_app_ended(void);
int  rt_icomrec_pause(uint32_t on);
void bicat_input_task(struct bicat_ctl *c);       /* input.c: grab expiry                             */
void bicat_input_app_ended(void);
int  bicat_screen_tick(struct bicat_ctl *c);      /* screen.c: 1 = full screen owns GR3 (overlay idle) */
void rt_screen_close(void);
int  bicat_logs_append(const char *file, uint32_t *fh, uint32_t *size);   /* log.c: LOGS\\ or Apps   */
void bicat_log_decode(const char *text);          /* log.c                                          */
void bicat_log_task(struct bicat_ctl *c);
int  bicat_menu_btn_hit(int x, int y);             /* overlay.c: inside the HOMEBREW button          */
int  bicat_t2_prepare(struct bicat_ctl *c);
void bicat_digi_app_loaded(const uint8_t *ext, int has_ext);   /* digi.c */
void bicat_digi_app_ended(void);
int  bicat_digi_on(void);
void bicat_digi_touch(int x, int y);
void bicat_digi_tick(void);
void bicat_digi_full_tick(struct bicat_ctl *c);
int  bicat_digi_full_on(void);       /* mod.c: tier-2 pages cached (idempotent); 0 ok   */
void bicat_icomrec_task(struct bicat_ctl *c);
int  rt_tx_gate(void);
int  rt_tx_begin(void);
int  rt_tx_write(const int16_t *buf, int n);
void rt_tx_end(void);
void rt_tx_stop(void);
void rt_tx_watchdog(void);
int  rt_spk_write(const int16_t *b, int n);
int  rt_spk_room(void);
void rt_spk_stop(void);
void bicat_spk_pump(void);
#define BICAT_STREAM_RX_     1u
#define BICAT_STREAM_MIC_    4u
#define BICAT_STREAM_MICD_   8u          /* DX_REC R, ring B (docs/MIC_PATH.md)                 */
#define BICAT_STREAM_NET_    0x10u       /* WLAN remote TX audio, during B-ICAT TX (tx.c)       */
void bicat_stream_feed(const int16_t *blk);
int  rt_spk_set_mute(uint32_t mode);
void bicat_mem_probe(struct bicat_ctl *c);       /* memprobe.c: MMU attributes, once            */
void bicat_t2_watch(struct bicat_ctl *c);        /* memprobe.c: tier-2 region, read-only scan   */
int  rt_tx_set_rate(uint32_t hz);
int  rt_tx_set_keying(uint32_t m);
int  bicat_mic_ptt(void);
int  bicat_operator_ptt(void);
uint32_t bicat_tx_reasons(void);
#define BICAT_KEY_IMMEDIATE_ 0x2u
#define BICAT_KEY_EXTERNAL_  0x4u          /* loader.c: called by the B-ICAT task              */
/* console (svc.c): the running app's text lines, drawn by the overlay */
#define CON_LINES 20
#define CON_COLS  60
/* Tier-0 carve 0x2082e400..0x2082f400 (freed from the task stack, 2026-11-27): console + log rings. Not zeroed at
 * boot: the console is cleared before its first draw (overlay.c), the log rings start from zero indices. */
#define bicat_con ((char (*)[CON_COLS + 1])0x2082e400u)         /* 20 x 61 = 1220 B                       */
#define BICAT_LOG_DR  ((char *)0x2082e900u)                     /* log decode ring 2048 B                 */
#define BICAT_LOG_TR  ((char *)0x2082f100u)                     /* log TX ring 256 B, ends 0x2082f200     */
/* 0x2082f200..0x2082f400 SYSMON.CSV line buffer 512 B (stats.c); 0x2082c200..0x2082c400 decoder lines 8 x 64 (digi.c,
 * after the overlay; until 2026-12-07 16 x 64 at 0x20830a40, which is Icom's exception-mode stacks). The carve ends at
 * 0x20830a40 (Icom's old malloc pool end); 0x20830a40..0x20830e40 are Icom's SYS/IRQ/FIQ/ABT/UND stacks: never use.
 * Every fixed buffer is listed in tools/check_ram_rule.py FIXED. */
/* after the task stack (0x2082f400..0x20830400): 0x20830400 cursor save table 944 B (cursor.c), 0x20830800 statistics
 * block (stats.c, API 22, <= 576 B) to 0x20830a40 */
extern volatile uint32_t bicat_con_gen;
uint32_t bicat_bind_addr(uint32_t idx);
uint32_t bicat_bind_net_addr(uint32_t idx);   /* NET bind table entry (BIND_NET_IDX_*); 0 = unavailable (idx out of range or NET not verified): callers must treat 0 as unavailable */
uint32_t bicat_ms(void);                       /* svc.c: the 48 kHz audio clock in ms */
int  rt_tx_power_raw(void);                    /* tx.c (API 35): Icom's RF POWER of the band, 0..255 or -1 */
uint32_t bicat_bind_rb_addr(uint32_t idx);    /* RB bind table entry (BIND_RB_IDX_*, API 35); 0 = not verified */
uint32_t bicat_os_delay(uint32_t ms);
uint32_t bicat_rtx_svc4(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
#endif
