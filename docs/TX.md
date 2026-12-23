# Transmit in the emulator: status

2026-11-24. **Transmit works in the emulator.** CI-V `1C 00 01` keys the radio (FB, TX indicator lit, Po meter
shown), `1C 00` reads back 01, `1C 00 00` unkeys it (FB, read-back 00, indicator off). Journal:
`tx_test_tgff`, `tx_test_patemp_default`. Screens: `emulator/screens/19_*`.

## The chain

1. CI-V `1C 00 01` (TX on): set handler `FUN_200224f0` (table index 132) → `FUN_2007f448(1,2)` → permission
   `FUN_201093d8()`.
2. Every condition in `FUN_201093d8` passed except **`0x203806f6` bit 0 = TX inhibit**.
3. That bit is set by `FUN_20060788`: it reads a sensor through `FUN_200b4c84` → state `0x203e1dd0`
   (`+0x2a0`), fed from the **sub-CPU status mirror offsets 0x2B/0x2C** (7-bit hi/lo). A reading
   ≤ 6 or ≥ 0x3D7 means a faulted sensor, so TX is inhibited. The emulated sub-CPU never reported it (0).
4. Bands (`0x202e0562`): < 0x173 cool (fan off), < 0x213 fan on, < 0x256 hotter, above that TX inhibited.
   Almost certainly the **PA temperature** thermistor.

## The three emulator fixes

| # | File | What was wrong |
|---|---|---|
| 32 | `scif.c` | The sub-CPU never reported the PA temperature. Now reports raw 0x120 (cool) by default; QOM `/machine/scif3 patemp` changes it live (try 0x220 for "fan", 0x300 for "too hot, TX inhibited"); env `RZA1H_PATEMP=0` turns it off. |
| 33 | `scif.c` | **The "valid temperature hangs the radio" bug.** SCIF3 FDR returned the queued count `& 0x1f`. The extra 5-byte frame made the queue 34 bytes; after two reads it read 32 & 0x1f = **0**, so the sub-CPU receive ISR `FUN_20120cac` stopped reading while RXI stayed asserted. The resulting interrupt storm filled the firmware's ISR→task event ring (`FUN_202d5540`), which calls the fatal trap with error 2 (`b .` at `0x201255f4`, via the Thumb veneer at `0x202d1800`). FDR now reports min(count, 16), the real FIFO depth. |
| 34 | `mtu2.c` | After keying, the T/R switch sequence (`0x201225cc`) calls the short busy-delay `FUN_20006188(n)`: flag `0x20380005`=1, `TGRF_0 = TCNT_0 + n`, clear `TSR2_0.TGFF`, poll TGFF. MTU2 ch0 compare F wasn't modelled, so the task spun forever and CI-V stopped answering. Now TGRF_0 arms a deadline and TSR2_0 bit 1 sets when it passes. |

How #33 was found: sample the PC (`usbhost.py pcs N`); every sample sat on `b .`; GICD_ISACTIVER said IRQ 154
(the OS tick) was active; a branch scan of the firmware for targets of `0x201255f4` found the veneer and the
ring-push overflow path (r0 = 2 matched); the `scif3` trace showed SCR toggling thousands of times at one
virtual instant with `rxq 34`.

## Audio out: the DR_AF recorder (#35)

(Correction, see above: on the IC-705 the app/WLAN TX audio is on **L**.)


`RZA1H_AF_REC=path.wav` (or live: `usbhost.py qomset /machine/ssif rec /path.wav`, `none` to stop) records the
CPU → DSP **DR_AF** stream as 16-bit stereo at 48 kHz: **L = speaker playback, R = transmitter audio**. Verified
exact rate (10.03 s → 481 212 frames). On this radio the CPU only puts *its own* audio there (beeps, voice
playback, USB/WLAN/app TX audio); receiver and mic audio stay inside the DSP, so a plain RX + CI-V TX run records
silence on both channels. An ICAP app's `icap_tx_write()` audio goes to R (ICAP requires DATA MOD = WLAN).

## ICAP app transmit in the emulator: WORKS (2026-11-24, second pass)

FRNKTEST, in mode FRNK, got `icap_tx_begin()` = 53916 (ms to the slot), keyed at the 60 s slot, streamed its 3 s
1 kHz tone and ended with `@TX n=1 err=0 under=0`. The tone is in the DR_AF recording for exactly those 3 s:
**1001 Hz on the L channel** (peak 823/32767, i.e. ICAP's TX level), R silent. So on the IC-705 the WLAN/app TX
audio rides DR_AF **L**; the "L = speaker, R = transmitter" labels came from the IC-7300 and are wrong here.
Screens `24_*` (clock locked), `25_*` (TX granted), `26_*` (after TX). Tool: `emulator/tools/wavscan.py`.

What it took (the ICAP gate, in the order it refuses):
1. **Clock lock (`L`)**: ICAP watches the radio clock's seconds (`0x20380657..59`) and needs every consecutive
   second, each arriving within ±30 ms of a steady phase against its ms tick (`0x2037e4a6`..`0x2037e546`). Four
   emulator fixes:
   - **#37** RIIC1 (the RTC's bus) had two unanswered chips (0x35, 0x6B); a NACKed transfer left the bus busy
     forever, every RTC read timed out (`0x20380799` = -6). Register-file slaves + 1-byte register addressing on RIIC1.
   - `usbhost.py` runs QEMU with `-rtc base=utc,clock=vm`, so the RTC follows guest time.
   - **#39** the RTC's 1 Hz output: the firmware polls INTC IRQRR.IRQ0F (`FUN_200e4588`) to re-read the time.
   - **#40** the firmware keeps LOCAL time in the RTC and sets it from GPS; the RTC model ignored writes, so the
     clock flipped between UTC and local on every read. Writes now stick (offset vs the RTC's own clock;
     `qemu_timedate_diff()` measures against the host clock, so it can't be used).
   - (#38 adds a late-tick catch-up for the OS tick and a `vt-ns` QOM property; the OS tick was in fact accurate.)
2. **Beacon armed**: `beacon=1` in **`FRNK.CFG`** (ICAP reads `<MODE>.CFG`). The long press can't be reproduced
   on the MODE popup's tile: that tile acts on touch-down (checked: the touch struct shows a steady press), so the
   owner-facing long press is probably elsewhere; the config key is the supported bench gate.
3. **Gate code 7 = mode / modulation source**: radio in USB-D and **DATA MOD = WLAN** (`0x203eaac9` = 3). On the
   radio: MENU › SET › Connectors › MOD Input › DATA MOD = WLAN. Bench poke in the emulator for now.

Gate codes from `0x20373d38` (`@TX gate=`): 3 not a decoder mode/app state, 1 busy, 9 TX/PTT/lock state, 10/11
radio not ready, 7 mode or DATA MOD, 8 other, 0 OK.

## ICAP app transmit in the emulator: first pass (2026-11-24)

FRNKTEST (`apps/frnktest/`) shows ICAP's TX gate on the FRNK DECODE screen. In order:
- `beacon=0` → `ICAP_E_PERM` (-5). The owner arms it by holding the mode tile in the MODE popup until a red
  frame appears. In the emulator a held touch selects the tile on press-down, so the long press never registers
  (touch-model limitation, open). Bench override: poke ICAP state `0x2037ed78+0x3d4` = 1 (`beacon=1` sticks).
- `L=0` (clock not locked) → `ICAP_E_BUSY` (-8). Needs GPS time: **#36** adds the GPS receiver, and the radio now
  gets a fix and sets its clock, but ICAP still recomputes `L` to 0 (`+0xb10`; a poke to 1 is overwritten).
  `K` grows like "ms since an event that never happened", so the likely missing input is the GPS **1PPS** pulse
  (an IRQ pin). Next step for app TX in the emulator.

## Not modelled yet

- Beacon long-press (touch model), DATA MOD set through the menu instead of a poke.
- Sub-CPU command DMA (bank-1 ch15) is still ignored (`DMACHI_CHMASK`); keying works without it.
- Real power/SWR/ALC meter values in TX (the DSP meter words are the receive ones).
