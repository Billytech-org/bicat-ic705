# B-ICAT app layout and touch conventions (owner's test 2026-11-29: "apps as congruent as possible")

One look and one set of gestures for every B-ICAT app. Shared code in `apps/common/` (header-only, no libc):

| Header | What | Used by |
|---|---|---|
| `about.h` | the ABOUT screen: name, version, text, the QR code of `https://billytech.org/ham/icom/ic705/<app>` | HELL, SSTV, NIXIE, B-BIT, SYSMON |
| `qr.h` | QR encoder (byte mode, level L, versions 1-4); host check `apps/common/test/qr_verify.py` | about.h |
| `osk.h` | on-screen keyboard (5 x 10 keys, SPACE / DEL / OK), same codes as a PC keyboard | HELL |
| `wf.h` | audio waterfall strip 0-3000 Hz with a scale and a marker (from B-BIT's) | HELL |
| `txmem.h` | TX memories from TXMEM.TXT | HELL, SSTV, B-BIT |
| `tone.h` | tone generator for TX apps | HELL, SSTV |

## Full screen (480 x 252 under Icom's status bar)

Since API 28 (2026-12-04, owner's request) the full screen starts at panel line 20, below the whole status bar
(lines 0-19: TX, SD, USB COM, GPS, B-ICAT CPU / RAM, clock, kHz); it was 480 x 256 from line 16, which hid the
bar's bottom 4 lines. Use `g.h` / `BICAT_SCREEN_H` (252) and touches `e.y - BICAT_SCREEN_Y` (20); nothing may end
below y 252.

```
y 0-19    title bar: APP NAME   14.0740 MHz  USB-D   (warning, e.g. "needs USB-D")   status   CALL  ?
y 20-...  the app (scale + waterfall where it helps, content)
y ~222    button row (ends by y 252): up to 5 buttons, the last one EXIT; the action button green (SEND), red while active (STOP)
```

- Colours: background `#101418`, bars `#202830`, accent orange `#ff9a2e`, text `#f0f0f0`, dim `#98a0a8`, buttons
  `#2c3440`, selected `#283c58`, edges `#606c78`, active green `#209040`, TX red `#c03020`.
- Font: 8 x 16 (`GFX_FONT_S`) for everything; 12 x 24 (`GFX_FONT_L`) only for headlines.
- Frequency and mode from `icap_radio_state()` (`freq_hz` since 2026-11-29), refreshed about twice a second.

## Touch and keys

| Gesture | Meaning |
|---|---|
| touch the title bar | ABOUT (any touch or EXIT returns) |
| short touch | the app's action (button, list line, half <-> full where the app has both) |
| hold ~0.7 s, then release | the app's second action (NIXIE: settings). Show a hint when the hold is recognised |
| hold 2 s on a full screen | B-ICAT hides the app (it keeps running; "^ NAME" box brings it back). Apps never use holds this long |
| EXIT key | closes the app's pop-up first (keyboard, ABOUT, list), then the app |
| PC / phone keyboard (CI-V 12 20) | the same characters as the on-screen keyboard; Enter = OK / SEND, Esc = stop / close |

## Half screen (B-ICAT panel, 480 x 120)

Apps that also make sense small (NIXIE, the decoders, SYSMON) offer both: a short touch switches; the start view is
a setting. The status strip (frequency / BW / PBT, owner's A7) comes next as a shared header once filter / PBT are
located in Icom's RAM.

## Still to bring in line

B-BIT, CWDX, FRANKEN-Verter, SYSMON, AUDMON, PARROT, the decoders' views: the title bar with frequency + ABOUT, and
EXIT placement. Tracked in `docs/OWNER_TEST_2026-11-29.md` (A6, A7, A9, A10).
