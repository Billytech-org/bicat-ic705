# App rules: sq6emm's ICAP loader vs B-ICAT (checked against the code, 2026-11-28)

sq6emm's rules for ICAP apps, and how B-ICAT handles each one today (`bicat/runtime/loader.c`, `svc.c`, `tx.c`,
`task.c`).

| ICAP rule / guarantee | B-ICAT today | Status |
|---|---|---|
| Stay in your own memory (image, BSS, stack, free gap from `icap_mem_info()`) | `mem_info` implemented. Apps get the 96 KB app heap (`0x207f8000`), their own stack (painted, high-water measured every second) and, on request, the tier-2 module region. Nothing *enforces* it: no MMU protection. ICAP does not enforce it either; it only recovers from the fault (see the last row) | same rule; not enforced |
| Never call firmware directly, never disable interrupts or touch CPU / MMU / caches / peripherals; only the API | Same rule: the SDK exposes only the service table (ICAP-compatible block plus B-ICAT services) | same |
| Poll `should_stop()` at least every 500 ms; **force-kill after ~3 s** | `should_stop` is implemented (EXIT, the launcher, CI-V `12 23`, FRANK, another app). **API 19:** an app still running 3 s after the request is ended by B-ICAT's task (`osThreadTerminate`) and cleaned up; the message reads "ended - did not stop within 3 s" | **done** (emulator: HANG.APP) |
| Don't hog the CPU: the app runs below every stock task; `yield` / `sleep_ms` | App task priority 10, the same as ICAP's app task; `yield` and `sleep_ms` implemented | same |
| Always close files before returning | Not checked. Files an app leaves open stay open (recordings are closed by B-ICAT itself) | **missing** (close on exit) |
| TX opt-in and gated; only through `icap_tx_*` while the owner allows it | Stricter than ICAP. `tx=1` in BICAT.CFG, USB-D / FM-D only, DATA MOD check, Icom's own `tx_permitted()`, hard limit `txmax` (default 120 s), never cuts another keying source. Unkeyed on app exit, `should_stop`, or `tx_end` | same or stricter |
| An app can never change frequency or mode - **except with the tune right (API 31)** | No service sets frequency or mode for apps by default (`radio_state` only reads). B-ICAT itself sets FM-D for the FRANK button and tunes for the decoders' BAND button (owner's rules; operator's touch only, never in TX). **Owner's decision 2026-12-03:** BillyBEAST tunes the radio to its APRS frequency (`freq=` in BEAST.CFG, default 144.390, FM-D) when it opens and when the operator touches the frequency row. **API 31 (2026-12-08, docs/rewrite/acars.md section 7):** the right is a capability bit in the .APP header (`BICAT_CAP_TUNE`, flags bit 8; `mkapp_own.py --cap tune`, `tools/appcap.py`) instead of the file name BEAST.APP; `tune` refuses every app without it and refuses while transmitting; fmd 3 = AM. Built with it: BEAST, ACARS (airband receive, AM). Any other app gets it only by the owner's decision. **API 35 (RB, docs/RUNTIME_RB.md 5):** the modes USB, LSB, CW, FM, LSB-D, AM-D, CW-R join FM-D / USB-D / AM, all through Icom's own CI-V 26 handler and never while transmitting; with `BICAT_TUNE_SAVE` B-ICAT puts the user's frequency, mode and filter back when the app ends. `BICAT_CAP_DV` (`--cap dv`) lets an app hand D-STAR to the radio's DV mode (as FRANKEN), also only by the owner's decision | same |
| **Faults kill only the app**: the radio keeps running and shows the reason | **API 19:** data-abort, prefetch-abort and undefined-instruction vectors go to B-ICAT first (`crash.c`, `hook.S`). A fault in the app's task (User/System mode, running task = app task, not a VFP/NEON lazy-enable trap) ends the app with "stopped by a fault", the fault type, PC and data address; everything else goes to Icom's handler unchanged | **done** (emulator: CRASHD / CRASHP / CRASHU.APP) |
| The radio keeps priority for RX, TX, CI-V, display, DSP | Yes: Icom's tasks run above the app; B-ICAT's overlay steps aside whenever Icom draws; the TX watchdog runs in B-ICAT's task, not the app's | same |

## Status 2026-11-28 (API 19)

Steps 1, 2 and 4 below are done: the TX ring moved to the carve (16 KB free in the gap), forced stop and fault
isolation are built and tested in the emulator (`apps/crashtest`, manual chapter 3, screens `12_crash`). Still open:
step 3 (close files the app left open) and step 5 (stack guard). Known limit: an app that faults while holding a lock
(SD card, display) leaves it held.

## To close the gaps (in order)

1. **Space first.** The B-ICAT gap has 32 bytes free. Move the TX ring to the Tier-0 carve (about 8 KB).
2. **Forced stop.** If `app_stop` has been set for 3 s and the app is still running, B-ICAT's task calls
   `osThreadTerminate` on the app task. That function is already bound (`BIND_IDX_OSTHREADTERMINATE`). It then runs the
   same cleanup as a normal exit: unkey, speaker stop, recorder, input, tier-2, mute, state 3. About 150 bytes.
3. **Close files on exit.** B-ICAT's `f_open` records the app's handles, and the exit path closes any left open.
   About 100 bytes.
4. **Fault isolation**, the big one:
   - hook the data-abort, prefetch-abort and undefined vectors;
   - if the faulting task is the app task, record the reason (address, PC) and switch to B-ICAT's cleanup instead of
     Icom's handler;
   - show "APP stopped: data abort at ..." on the panel.
   This needs RE of Icom's vector setup and RTX's task switch (ICAP v14 does it; its handler is a map). Estimate
   0.5-1 KB. Test in the emulator with an app that writes through a NULL pointer.
5. Optional: a stack guard. Fill the app stack's bottom 64 bytes and check them every second, the way the high-water
   watch already does; if they are overwritten, stop the app before it corrupts its neighbour.
