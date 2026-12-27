# Program size and storage budget (living document)

Started 2026-11-25 at the owner's request: track what has to stay resident, what can live on the SD card and be
pulled into RAM when needed, and what SD reads cost. **Update the tables whenever a build changes size.**

## 1. The spaces we have

| Space | Size | Holds | Notes |
|---|---|---|---|
| B-ICAT code gap `0x2036a000-0x2037fc00` | 88 KB | B-ICAT runtime code + data + bss | part of the flashed image; **705E141: `0x2036a200-0x2037fc00`, 86.5 KB** (Icom's 1.41 image ends at `0x2036a1a0`, docs/F141.md) |
| Bootstrap block, free flash `0x18005000-0x1800ffff` | 44 KB | boot key (in every release since 2026-12-08; `--no-bootkey` for tests): 560 B at `0x18008000` | frozen: never grows per release (docs/rewrite/bootkey/DESIGN.md) |
| App window `0x20831000-0x20845000` | 80 KB | one app: image + bss (stack separate, 16 KB) | ICAP-compatible; hard limit for an .APP with the classic stack |
| App window, big-stack apps `0x20831000-0x20849000` | 96 KB | image + bss; stack (up to 64 KB) carved from the app heap | B-ICAT 2026-11-26 (FRANKEN, VOXTEST, PARROT) |
| App heap `0x207f8000` | 96 KB | the app's objects, buffers, **tables loaded from SD**, **code modules** (planned) | ICAP-style `heap_base/heap_size`; while an app loads, its relocation table (<= 32 KB) sits at the bottom (2026-12-20; zeroed before the app runs), so the windows above hold image + bss only |
| Overlay `0x20810000` | 112.5 KB | 480 x 120 ARGB4444 | |
| RX ring `0x207f0000` | 32 KB | B-ICAT audio ring | |
| Fixed buffers in the Tier-0 carve `0x207f0000-0x20830a40` + `0x20830e40-0x20831000` | see `tools/check_ram_rule.py` FIXED | rings, overlay, decode lines, console, task stack, ... | never `0x20830a40-0x20830e40`: Icom's exception-mode stacks (2026-12-07) |
| SD card | GBs | everything that is not needed every millisecond | read through Icom's FS task |

## 2. Where the bytes are (measured 2026-11-25)

**B-ICAT runtime** (bicat.elf): 24.8 KB code + 20.9 KB bss = **45.7 KB of 88 KB** (42 KB free). **Update 2026-11-25 (API 4: modules, speaker, mute, mic, radio state):** 28.6 KB code + 28.5 KB bss = **57.1 KB of 88 KB** (31 KB free); the new speaker ring is 8 KB of that bss.

| Part | Code | BSS | Note |
|---|---|---|---|
| gfx + fonts (8x16, 12x24) | 8.2 KB | - | **shared-library candidate**: every graphical app carries a second copy today |
| tx (TX ring 16 KB) | 2.1 KB | 16.5 KB | ring could move to the heap region of B-ICAT |
| svc, loader, sd, cfg, bind, probe, task | ~7.5 KB | ~1.8 KB | resident (core) |
| frank_ui (built-in demo screen) | 2.3 KB | - | can go once FRANKEN draws itself everywhere |
| overlay guard + console | 1.7 KB | 2.4 KB | resident |

**B-Bit v0.1 (2026-11-27)**: BBIT.APP image 38.3 KB + bss 27.3 KB = **65.6 KB**, plus a 20 KB stack = **85.6 KB of
the 96 KB big-stack window** (10 KB left). Largest pieces: the three modems (PSK31 RX boxcar 2 KB, RTTY RX 4 boxcars
2.8 KB, Morse table), FFT 512 (8 KB of float buffers + 2 KB twiddles + 2 KB window), the waterfall averages, gfx +
fonts (~14 KB, the shared-service candidate again), TXMEM buffers (4 KB text + 6 KB parsed). Only one RX and one TX
modem state exist at a time (unions). Card: `BBIT.APP` 41 KB, `BBIT.CFG` < 100 B. Room for growth: move the FFT
buffers and TXMEM to the app heap (`icap_heap()`, 96 KB, unused by B-Bit today) - frees ~20 KB for HELL / SSTV /
FT8 inside B-Bit (plan: mode modules, docs/BBIT_PLAN.md).

**CW lab and CWDX (2026-11-27)**: CWMF 18.9 KB, CWFIT 19.8 KB, CWSKIM 35.0 KB, CWBAYES 29.9 KB, CWNN 20.5 KB app files;
engine state in the app heap: MF 41 KB, FIT 48 KB, SKIM 37 KB, BAYES 100 KB, NN 43 KB (each includes the shared front
end's 2 s replay buffer, 32 KB + 8 KB). **CWNN.BIN** (network weights, int8) 63.6 KB on the card, loaded into the heap:
with built-in weights CWNN.APP was 83 KB and too big for the B-ICAT app window. **CWDX.APP** 68.6 KB file; image
62.2 KB code + 4.1 KB data + 5.8 KB bss + 12 KB stack = 84 KB of the 96 KB window; heap: CWDX core (24 signals) 22 KB +
the largest engine state 48 KB + CWNN.BIN 64 KB = 134 KB of the 248 KB large heap (t2exec=1). A full-screen CWDX would
lose the large heap (96 KB carve): v1 is half-screen for that reason.
2026-11-28: **CWDX.APP** 71.4 KB file (SET button, spot detector +0.2 KB); **CWDXSET.APP** 4.4 KB (settings form,
full screen, 20 KB stack so the 248 KB region stays free for B-ICAT's screen); CWDX.CFG < 200 bytes.

**BillyBEAST (2026-11-29)**: BEAST.APP 64.7 KB file (decoder, parser, TX, UI, on-screen keyboard); 20 KB stack, so a big-stack
app: its stack comes off the top of the 96 KB heap, 76 KB left; tables 69 KB (decoder 34 KB incl. 24 KB per-bit
confidence for 9 slicers, 128 stations 26 KB, 48 heard lines, 32 messages). BEASTDEV.TXT 11.6 KB on the card, read in
2 KB chunks once per new station (not in RAM: it did not fit). BEAST.CFG < 300 bytes.
With the map (v0.3): BEAST.APP 74 KB file; image 69.6 KB code + 1.3 KB data + 11.1 KB bss (map row buffers 5.3 KB,
TX buffer, compose) = 82 KB of the 96 KB window. **Map packs**: about 50-65 KB per 256 px tile (8-bit palette, rows
PackBits-compressed; imagery barely compresses): the LA test area 33.4-34.8 N / 116.9-119.6 W at zoom 7-11 (255
tiles) is TOPO 15 MB, SAT 12 MB, RELIEF 13 MB, HEIGHT 16 MB. A 300 x 300 km area to zoom 12 is ~1000 tiles = ~60 MB
per layer; to zoom 14 ~15 000 tiles = ~0.9 GB per layer: fits a 32 GB card for all four layers.
v0.4 (NAV tab): BEAST.c built with -Os: image 57 KB code + 1.3 KB data + 12 KB bss = 71 KB of the 96 KB window
(with -O2 it was 91.5 KB). North America tier 1 (zoom 3-9, 30 067 tiles per layer): ~1.5 GB per layer, ~6 GB for the
four layers; ELEV for North America at zoom 10 ~0.7 GB. Road navigation data estimates: docs/BEAST_NAV.md.
v0.5 (road NAV, 2026-11-30): beast.c built **Thumb-2** (`-Os -mthumb`): image 63.4 KB code + 3.7 KB data + 14.9 KB bss
= **82 KB of the 96 KB window** (the same code as ARM -Os: 101 KB, over the window). BEAST.APP 72 KB file. The route
search borrows the decoder's 34 KB state while it runs; the route (up to 1 024 road segments, 4 KB) sits in the heap
after the station tables (72.9 KB of the 76 KB heap). **Card**: ROUTE.NAV 357 MB (format v4) for Alabama + Mississippi + Tennessee +
Georgia (car roads; 1.94 M junctions, 2.41 M segments, 18.7 M geometry points), VOICE.PAK 1.9 MB (138 prompt clips,
8 kHz mu-law, 241 s). A FAT32 file stays under 4 GB: all of North America would be ~8-10 GB of ROUTE.NAV, split by
region. The emulator's card grows to 512 MiB with these (`tools/emu_refresh.sh --nav`).
With search (v0.7): BEAST 69.6 KB code + 4.1 KB data + 16 KB bss = **89.6 KB of the 96 KB window** (6.5 KB left: the next
big feature needs a size pass). **SEARCH.NAV 163 MB** for the four states: 800 426 key records x 64 B (658 229 street
groups, 2 928 ZIP codes, 18 778 places, 120 493 points of interest) + 3 490 032 TIGER house-number ranges x 24 B + POI
grid. A query reads 20-110 card records (binary search + a short scan). Card total for NAV: ROUTE 357 + SEARCH 163 +
VOICE 2 MB = ~0.5 GB.
ROADS layer (v0.8): ROADS.MAP 84.5 MB (z8 0.7, z10 4.3, z12 12.4, z14 67 MB; 13.7 M points at z14). BEAST after a size
pass (one 2.6 KB scratch for device lookup and BEAST.CFG, was 5.8 KB in four buffers): 87.6 KB of the 96 KB window.
Map controls (ROADS overlay over any layer, zoom 3-17 everywhere, on-map + / -): 88.4 KB of the 96 KB window. Test packs for
the emulator's NAV card (apps/beast/maps_nav, not in git): Birmingham-Atlanta TOPO z8-13 119 MB, Birmingham SAT z8-15 91 MB.
APRS wish list (trails by time, course arrows / dead reckoning, position CSV + GPX, bulletins): **92.9 KB of the 96 KB
window (3.1 KB left)**; struct db 74.4 KB of the 76 KB heap (stations 232 B each: trail minute stamps), the route list
in the heap tail now holds ~850 segments per leg. Card: LOGS\PYYMMDD.CSV ~50 B per position (a busy APRS day ~1-3 MB),
LOGS\<call>.GPX on demand. The next feature needs code moved out first (companion module from the card).
Repeaters (RPT.TXT reader, tower markers, repeater cards): 94.0 KB of the 96 KB window (2.0 KB left). RPT.TXT for North
Alabama 5.5 KB (68 repeaters); ELEV.MAP North Alabama z12 5.4 MB.
**Map packs v3 + multi-pack (2026-12-02, docs/BILLYBEAST_PROPOSAL.md section 8):** BMAP v3 tiles (deflate in 16-row
bands, own `apps/common/inflate.h`) are 2.2-4.2x smaller than v2 (Birmingham test packs 239 -> 99 MB). The 5 KB map
buffers (v2 read window + row table / v3 inflater) moved into the heap (`struct db` member `mu`), paid for by the
station table 128 -> 104. Pack table 40 x 24 B in the window; map_fit_all's two 416 B arrays moved to the stack.
BEAST now 96.1 KB of the 96 KB window region (97.2 of 98.3 KB: ~1.1 KB left); struct db ~74.2 KB of the heap.
**B-ICAT runtime with API 25** (MAPS\ folders, dir_list; app_list now shares dir_list's code): 88,992 of 89,088 B in
the code gap - **96 B left**: the next runtime feature needs something moved out first.
**API 26 (2026-12-03): shared gfx.** B-ICAT's gfx + fonts are exported through `gfx_tab` (12 entries, 56 B in the
runtime: **44 B left in the gap**). An app that includes `bicat/gfx/gfx_shared.h` instead of linking gfx.c saves
~7.5 KB of its window (BEAST: 98.1 -> 90.8 KB). **Full-screen apps cannot use code modules**: the full screen borrows
the module region (section 4b), so `mod_load` is no way out for BEAST. With the gfx space BEAST got its APRS extras
(beastx.h: alerts, queries, status, home position, voice frequency, fill-in digi, objects, telemetry, filters; then BEACON NOW long press, map follow - 2026-12-03: **97,868 of 98,304 B, 436 B left**; after the heap moves, history, tuning, HF 300 Bd and partial MAP redraw: **97,961 B, ~340 B left**; BillyBEAST memory map, moves and the plan for the next room: docs/BEAST_MEMORY_MAP.md):
first 97.5 KB, now 97.9 KB (above). Next candidates: other apps (FRANKEN, CWDX, B-Bit) to gfx_shared.h (~7.5 KB each).
**2026-12-18: BEAST on the own app glue** (app_start.S / app.ld / mkapp_own.py, main 5a28847): image 91,648 + bss 6,240
= **97,888 of 98,304 B (416 B left**, was 97,961); BEAST.APP file 97,412 B (was 97,480). **Runtime ABOUT text per line:**
the own-code build (BICAT_LINE=prj) is 87,392 B, 16 B more than the original line's 87,376 B (unchanged).
**2026-12-20: BEAST APRS-IS feed + RX iGate + SmartBeaconing settings** (work/aprsis): image 97,780 + bss 428 =
**98,208 of 98,304 B (96 B left**, was 91,664 + 6,240 = 97,904 at the start of the task); BEAST.APP file 103,832 B
(1,497 relocations = 5,988 B). **The window rule changed with 1923868:** the loader reads the relocation table into the
bottom of the app heap (at most 32 KB, zeroed before the app runs), so the window holds image + bss only; before, it also
had to hold image + relocation table (97,780 + 5,988 would not have fit). Room came from 4.6 KB of window buffers moved
into the heap `struct db` and 1.3 KB of statics moved to the stack (docs/MEMORY_MOVES.md); stations in RAM 72 -> 56.
struct db 73,568 of the 77,824 B heap: NAV keeps its 1,024 route edges (4,096 B), 160 B spare. After the review fixes
(beacon copy only when queued, mycall normalised, IS_IO filled from the service table instead of 5 wrappers):
image 97,804 + bss 452 = **98,256 B (48 B left)**, 1,489 relocations.
Final-review cleanup (2026-12-20: settings help texts cut to the 26 visible characters, audio drained before each
connect): image 97,772 + bss 452 = **98,224 B (80 B left)**, 1,489 relocations, BEAST.APP file 103,792 B.

**2026-12-21: BEAST APRS-IS gaps (NAV.OVL, MSG IS mark, RF-first stations, IS->RF messages)** (work/isgaps): window
before 98,224 of 98,304 B; with the planner moved out (NAV.OVL) 93,576; 96,152 of 98,304 B (image 95,304 +
bss 848); after the final-review fixes (sender symbol check, inner destination check, NAV.OVL open texts and handle)
**96,512 of 98,304 B (image 95,664 + bss 848), 1,792 B free**, 1,514 relocations, BEAST.APP file 101,784 B. `NAV.OVL` (`rt_plan`, `ns_query` and their helpers) is 5,492 B in a 6,144 B area on the
card next to `BEAST.APP`. `struct station` 232 -> 236 B. Heap (HEAP_BASE 0x207f8000, 96 KB to 0x20810000): `struct db`
from 0x207f8000, 73,520 B against a limit of 73,728 (0x18000 - 20,480 stack - 4 x 1,024 route edges), 208 B spare, then
NAV's 1,024 route edges (4,096 B); `struct ig_rf` is 112 B. BEAST's 20 KB stack is 0x2080b000..0x20810000 (carved from
the heap top by the loader because it is over 16 KB; a stack of 16 KB or less would use ICAP's fixed stack and cut the
window to 80 KB). The `NAV.OVL` area is 0x2080b100..0x2080c900, 256 B above the stack bottom. Usable stack above it:
14,080 B; measured deepest use 5,748 B (same before and after the overlay). `isline` (384 B) moved from `struct db`
to window bss. The random-RAM gate on this build (BEAST.APP + NAV.OVL, `--app BEAST`) passes on E140, J140, E141 and
J141 (seeds 1, 2, 3 and the 0xFF fill). docs/MEMORY_MOVES.md, docs/BEAST_MEMORY_MAP.md.

**2026-12-21: BEAST.CFG save rewrite and `ssid=` (site setup wizard, work/wizard)**: `apps/beast/beastcfg.h` (key
reader, beacon clamp, the save that never writes more than 1,023 B, the call with `ssid=`: no SSID for a call with
`/`, the base cut to 6 characters), SETTINGS key 37. Packer (build from HEAD after the review fixes, a4d1550):
`image 96116 + bss 860 = 96976 of 98304 B, 1530 relocs ... NAV.OVL 5492 of 6144 B, build 4bf96641`: window
**96,976 of 98,304 B (image 96,116 + bss 860), 1,328 B free**, 1,530 relocations, BEAST.APP file 102,300 B;
`NAV.OVL` 5,492 of 6,144 B (unchanged). Against main's BEAST (image 95,664 + bss 848 = 96,512, 1,514 relocations,
file 101,784 B): image +452 B, bss +12 B (`mycall_raw[12]`; `ssid_v` starts at -1, so it is data in the image),
window +464 B, +16 relocations, file +516 B. The save's 64 B map-line buffer
and `bc_build`'s 96 B are on the stack during a SETTINGS save only. BEAST.APP runs from the card, not the flash: the
site release's random-RAM gate records (B-ICAT runtime, release/site_gates.json) are unchanged by it.

**2026-12-24: BEAST OpenStreetMap credit + search distance fix (road navigation delivery, work/beastnav)**: the MAP
shows "(c) OpenStreetMap contributors" whenever it draws ROADS.MAP vectors or a route line, the NAV page a credit row
while a road route is active (the steps list gives up one row), and the place search lists true distances (the city /
town rank score no longer reaches the list). Packer: `image 96292 + bss 860 = 97152 of 98304 B, 1532 relocs ...
NAV.OVL 5468 of 6144 B, build d76d7c2c`: window **97,152 of 98,304 B, 1,152 B free** (main 96,976: image +176 B,
bss +0), 1,532 relocations (+2), BEAST.APP file 102,484 B (+184); `NAV.OVL` 5,468 B (-24). Heap and stack unchanged
(no buffer moved). Road navigation files on the card, per pack (apps/beast/nav/navpack.py, OSM data 2026-12-23):
AL 152.9 MB, MS 97.1 MB, TN 155.7 MB, GA 211.9 MB, SE4 (all four, routed together) 607.8 MB (zip 284.2 MB); a pack is
`ROUTE.NAV` + `SEARCH.NAV` + `ROADS.MAP` + `VOICE.PAK` (1.9 MB) + `NAVDATA.TXT` in `\IC-705\Apps\`, one pack per
card. Sizes, limits and delivery: docs/BEAST_NAV_DELIVERY.md.

**2026-12-25: BEAST UI restyle (work/beastui2; design docs/superpowers/specs/2026-12-25-beast-ui-restyle-design.md,
moves in docs/MEMORY_MOVES.md).** Packer: `image 97164 + bss 1132 = 98296 of 98304 B, 1523 relocs, stack 26672 ...
NAV.OVL 18852 of 18944 B`: window **98,296 of 98,304 B (8 B free)**; NAV.OVL 5,468 -> 18,852 B (18,884 with the NIGHT partial-redraw fix of 2026-12-26; window unchanged) (the restyle's screens,
strings and tables joined the route planner and the search; loaded at start), its area 6,144 -> 18,944 B at
0x208098d0; stack 20,480 -> **26,672 B** (0x208097d0..0x20810000), 7,472 B of it above NAV.OVL = 1.3 x the 5,748 B
measured 2026-12-21 (`_Static_assert`). Heap: `struct db` 73,520 -> 68,048 B (stations 56 -> 48, HEARD lines 48 -> 40,
`scratch` into the map buffer union), route edges 1,024 -> 896 (3,584 B); 98,304 = 68,048 + 3,584 + 26,672.
Card files: **BFONT.PAK 11,687 B, BFONTL.PAK 11,885 B** (fonts + icons, tools/mkui.py; read once at start into the
module region's tail 0x208ab100..0x208ae000, 12,032 B, behind the 480 x 252 full screen), BFONT.TXT 4,880 B (OFL).
Measured on the emulator (rel-e3f509e08d.bin, four boots with random RAM seeds 7, 8, 9, 10, one instance; seed 10 = the final build): BEAST starts
with and without BFONT.PAK; **deepest stack 5,620 B** (place search, route plan, SIM, LOS; 1.33 x below the 7,472 B
above NAV.OVL; 4,060 B on map / lists, 5,204 B without the pack); a full MAP frame (tiles 25-36 ms of it) **31-46 ms**
in emulated time, the screen's `mapms=1` read-out. Host bench (test/t_ui.c): the chrome of a frame touches 42,793
pixels, 35,314 of them partial-alpha; the division-free blend handles the opaque ones.

Card: one folder per region `\IC-705\Apps\MAPS\<ID>\` (v3 estimates per state "Detail": 2.2-3.4 GB maps; US base
option A ~7 GB). Apps get 4 file handles in all: BEAST keeps one map file open at a time.


**B-ICAT 2026-11-27 (CI-V control characters)**: 53.4 KB code + 0.3 KB data + 29.6 KB bss = **83.3 KB of the 87 KB gap**.

**2026-11-27, space freed:** B-ICAT's task stack measured (painted 0xA5, read after FT8 + launcher + HELL + log
flushes): **904 bytes used of 16 KB**. Stack cut to 8 KB (`0x2082e400`), the 8 KB speaker ring moved out of the
code gap to `0x2082c400` (same Tier-0 carve, nothing new taken from Icom). B-ICAT: 47.2 KB code + 31.3 KB bss =
**80.7 KB of the 87 KB gap (8.4 KB free)**. Carve map now: RX ring 32 KB `0x207f0000`, app heap 96 KB `0x207f8000`,
overlay 112.5 KB `0x20810000`, speaker ring 8 KB `0x2082c400`, task stack 8 KB `0x2082e400`.

**B-ICAT API 11 (2026-11-26)**: 46.1 KB code + 0.3 KB data + 37.9 KB bss = **84.3 KB of 88 KB** (recording ring
16 -> 8 KB and the demo eye buffer 2.4 -> 0.8 KB freed 9.6 KB; digi.c, screen.c, civ.c built -Os).

**FRANKEN2 2.4 (2026-12-25, the bring-your-own AMBE+2 receive slot, work/ambe2)**: image 45,792 + bss 51,728 =
**97,520 of 98,304 B** (784 B left; 2.3 had 704). The slot's glue (look for `AMBE2RX.MOD`, load and check it, swap
it with the main voice module, `fec72` + `decode49`, turn a failing module off) is +1,040 B code; room from the voice
PCM frame moving into the module region (-960 B bss) and the badge buffer 2,048 -> 1,856 B (docs/MEMORY_MOVES.md).
With work/w1add's receive filters merged on top (+480 B code): 98,040 B (264 B left). Module region (248 KB):
VOXIMBE.MOD as before plus 512 B for FRANKEN's audio frame; AMBE2RX.MOD (user-supplied) must fit image + bss +
`state_size` + 512 B (`tools/a2rx_modcheck.py` adds it up); the stub is 704 B. Card: `AMBE2RX.MOD` is never on the
release card. The owner's private module (not in any repository): image 127,128 + bss 23,688 + state 73,356 (64 KB
allocator pool for mbelib-neo) + 512 = 224,684 of 253,952 B.

**FRANKEN2 2.3 (2026-12-24, the TH-D74 port: DMR mid-call colour code, `rxpol=`, YSF destination check, NXDN
preamble, the caller's country, NXDN contacts)**: image 44,720 + bss 52,824 = **97,544 of 98,304 B** (760 B left;
2.2 had 472). With the M17 / P25 terminator fix and the call-start frequency for LOG.CSV (+32 B code, +24 B bss:
a frequency per mode): **97,600 B** (704 B left). +1,712 B code (country lookup `apps/common/dv_country.h` and its FRNKCC.BIN reader, NXDNID.BIN through
the DMRID.BIN reader, the NXDN preamble, the receiver changes); room from two bss buffers moving to the stack of the
functions that use them: FRNK.CFG's text (1,280 B, `cfg_load` / `cfg_save`; worst path SETUP > SAVE ~5.2 KB of the
20 KB stack, not nested with the receive chain) and the eye samples (480 B, `draw`). docs/MEMORY_MOVES.md. Card:
`FRNKCC.BIN` 3,832 B (`tools/mkfrankcc.py`; on the release card), `NXDNID.BIN` (`tools/mkdmrid.py` over RadioID's
nxdn.csv, user-made: about 0.5 MB for the 20,800 records of 2026-12-22). LOG.CSV lines +3 B (country). RAM: the
country answer is 3 B and a 4-byte key; the table is never in RAM (one or two 2-byte reads per new caller).

**FRANKEN2 2.2 (2026-12-13, call setup / release frames, YSF FICH, deviation per mode)**: image 43,008 + bss 54,528
= **97,536 of 98,304 B** (768 B left); with the NXDN standard fixes and the FRNK.CFG length check (2026-12-16)
**97,704 B** (600 B left). +1,020 B code (P25 HDU / TDU, NXDN VCALL / TX_REL, M17 preamble / EOT, the
setup / release sequencer, deviation table); room from the main loop's 1 KB audio read buffer moving to the stack
(worst stack path ~10 KB of 20 KB).

**FRANKEN2 2.1 (2026-12-09, channel plan / repeater timing / encryption)**: image 41,988 + bss 55,556 = **97,544 of
98,304 B** (760 B left; before: 97,968). Room came from the ABOUT QR scratch moving to the stack (`QR_STACK`, 3.3 KB)
and from `run()` leaving the ARM `app_main` (Thumb-2). New RAM: channel plan 4 rows x 40 B, heard state 7 x 8 B,
plan reader shares the 1 KB DMR ID block buffer. Stack worst path ~9 KB (receive chain) of 20 KB. Card: `FRNKCH.CSV`
(~40 B per row; only the current frequency's rows are kept in RAM). LOG.CSV lines +25 B (mhz, route, enc).

**v0.17 (2026-11-26)**: FRANKEN.APP image 83.9 KB (0x13aec) + bss 13.6 KB (0x363c) = **92.3 KB of 96 KB** (3.7 KB
left; NXDN SACCH Viterbi + VCALL assembly 1.4 KB).

**v0.16 (2026-11-26)**: FRANKEN.APP image 82.6 KB (0x135c8) + bss 13.5 KB (0x3628) = **90.9 KB of 96 KB** (5.1 KB
left; added: per-mode identity, P25 LDU1 LC decode, heard list). B-ICAT +0.6 KB (append mode).

**API 9 (input, full screen, forms, 2026-11-26)**: B-ICAT 39.1 KB code + 45.9 KB bss = **85 KB of 88 KB** (3 KB
left: next growth needs a move, e.g. the TX ring or speaker ring into the app heap). FRANKEN.APP v0.15 (setup +
contacts): image 79.5 KB (0x12aa4) + bss 13.6 KB (0x351c, incl. 2.3 KB FRNK.CFG rewrite buffers) = **88 KB of the
96 KB big-stack window**. The full screen (240 KB) borrows the module region while open.

**FRANKEN.APP v0.8 (voice TX, drawing in B-ICAT, 2026-11-26)**: image 64.3 KB + bss 8.6 KB = **72.9 KB of 80 KB**;
stack 40 KB from the app heap (heap for the app: 56 KB, FRANKEN uses ~38 KB).

**FRANKEN.APP v0.7 (voice, 2026-11-26)**: image 72.9 KB + bss 6.6 KB = **79.4 KB of 80 KB** (2.4 KB left: the voice glue
+ DSD-FME bit tables cost ~5 KB). **The window is full**: the next feature needs the per-mode modules / shared gfx
service from section 3 first (candidates below; the 512-byte PN table can also be computed, only 104 entries are used).

**FRANKEN.APP v0.6**: image 66.0 KB + bss 6.4 KB = **72.4 KB of 80 KB** (largest symbols below).

| Part | Size | Needed when | Can go to |
|---|---|---|---|
| DMR slot-type Golay(20,8) decode table (`mmdvm/DMRSlotType`) | 8.0 KB | DMR receive (every data burst) | SD -> heap at start / at DMR selection |
| drawing (gfx.c) + fonts | 7.8 KB + 6.0 KB | screen | **B-ICAT shared service** (one copy for all apps) |
| Hamming FEC (MMDVMHost) | 4.0 KB | DMR header decode | heap module (DMR) |
| TX modulators NXDN/YSF/P25/DMR + test frames | ~7 KB | transmitting only | heap module per mode, loaded at TX setup |
| receivers NXDN 2.3, YSF 2.4, P25 3.4, DMR 2.5 KB + filters | ~11 KB | auto: all four; manual: one | per-mode heap modules (manual mode loads one) |
| frank_lc (YSF header, DMR LC) | 4.0 KB | headers | per-mode module |
| app_main + UI glue | ~10 KB | always | resident |
| bss: TX buffer 3 KB, eye 2.4 KB | 5.4 KB | always | eye can move to the heap |

**Hellbilly art on the card (2026-12-02):** launcher icons `NAME.BIC` 64 x 40, CLUT8+RLE, 2.0-3.2 KB each (21 on the
full card, ~50 KB); the launcher reads one at a time into its 6 KB buffer (no resident cost). SSTV pictures
`SSTV1-5.BMP` 240 KB each (1.2 MB, SD only, read row by row while sending). FRANKEN v0.21 header art: `FRANKLOG.BIC` 3.2 KB +
seven badges 1.5-1.8 KB on the card, 6 KB in FRANKEN's app heap; FRANKEN.APP window 96,128 of 98,304 B (2.2 KB left). Masters and the asset list: `art/README.md`.

**B-ICAT runtime, 2026-12-03:** 88,532 of 89,088 B (556 free; it was down to 44 after API 26). stats.c and strip.c
(once a second / 20 Hz text) are now Thumb (-1.1 KB), which paid for the task-name table (`bicat_tasks.h`) and the
SYSMON.CSV `busiest_tasks` column. More cold files would save more if needed: builtin.c ~1.0 KB, loader.c ~0.7 KB,
cfg.c ~0.4 KB (measured ARM vs Thumb, -Os).

## 3. Rules (decided 2026-11-25)

1. **Resident** = what runs every audio block or every UI frame in the current mode. Everything else is a candidate
   for the SD card.
2. **Tables** (FEC decode tables, filter coefficients, fonts, icons): stored as files, loaded into the heap once
   when the feature is first used, never re-read per frame.
3. **Code per mode** (receiver, transmitter, LC decoder of one mode): "module" files in the ICAP .APP format (same
   relocation + CRC rules), loaded by B-ICAT into the heap when the mode is selected. Auto mode keeps all four
   receivers resident (it has to); manual mode loads one. Needs a B-ICAT service `mod_load()` and a check that the
   heap region is executable on the real radio (MMU attributes), see Open questions.
4. **Shared services** in B-ICAT instead of a copy per app: drawing + fonts first (~14 KB saved per graphical app),
   then CRC / FEC helpers used by several apps.
5. **No SD access in a real-time path** (audio block, frame decode, TX fill). SD is touched only at app start, mode
   switch, transmission start (contact lookup) and by a low-priority writer task (recording, logs) with large
   buffered writes.

## 4. SD latency (to measure)

- Path: app/B-ICAT task -> Icom's file-system task (request queue) -> FAT -> card. Every call blocks the calling
  task in `fs_wait` until the FS task answers. Icom's own recorder and screen capture use the same task, so a read
  can wait behind their writes.
- Measured so far: emulator only (not representative of a real card). **To do on the radio**: time per 512 B and
  per 16 KB read, open/close cost, and the same while Icom's QSO recorder is writing. B-ICAT will expose
  `ctl.sd_last_us` / `sd_max_us` for this.
- Design targets until measured: a mode switch may take up to ~300 ms (load module + tables); a contact lookup at
  transmission start must stay under ~50 ms (2 reads: index block + record block, see the design doc); recording
  writes in 32 KB chunks from a buffer of >= 2 s.

## 4-contacts. DMRID.BIN (2026-11-26)

`tools/mkdmrid.py` layout: 512 B header ("FRID", counts, offsets, first ID of each index chunk, at most 120),
512 B index chunks (first ID of 128 blocks each), 1 KB data blocks of 42 records x 24 B (u32 id, call 8, name 12),
sorted by ID. Full RadioID list (250 000) = 6.1 MB on the card. RAM in FRANKEN: header 512 + block buffer 1 KB +
8-entry cache ~0.3 KB. Per lookup: header once per file open, then 1 seek + 512 B and 1 seek + 1 KB (API 8 `f_seek`).
Runs in FRANKEN's main loop after the header is decoded, never in the audio path. FRANKEN.APP v0.14: 76 360 bytes.

## 4a. Vocoder (decided 2026-11-25, docs/VOCODER_PLAN.md)

mbelib-neo on the A9 (-Os): AMBE+2 family ~200 KB, IMBE family ~250 KB (whole library 400 KB). Built as modules:
AMBE2 183 KB, IMBE 204 KB (section 4b). Only possible as
per-mode modules from the SD card in a RAM region larger than the heap: the RAM tiers and the executable-RAM check
move to the front of the queue.

## 4b. Code modules and the MMU (2026-11-25)

**MMU as Icom sets it up** (B-ICAT `memprobe.c`, read-only walk of the translation table at boot; emulator, same
firmware as the radio): TTBR0 = 0x20000009 (table at 0x20000000), SCTLR = 0x20c5187d (MMU, caches, AFE on).
| Region | Descriptor | Meaning |
|---|---|---|
| 0x203xxxxx (B-ICAT code gap), 0x207xxxxx (RX ring, app heap) | section `...5c06` | cached, **executable** |
| 0x20800000-0x2084bfff (overlay, task stack, app window) | L2 table 0x2084a400, pages `...176` | cached, **executable** |
| 0x2084c000 up (incl. tier 2, 0x20870000-0x208ae000) | pages `...133` | **uncached, execute-never** (Icom's uncached BSS: zero-filled 0x1a7380 bytes from 0x2084c000) |

So the app heap can hold code (tier 0), but a 180-200 KB vocoder does not fit there next to its 51 KB of state.
**Development:** BICAT.CFG `t2exec=1` lets B-ICAT rewrite the tier-2 page entries to cached + executable (`...176`,
after checking each one is still `va|0x133`), clean the table lines and flush TLB/branch predictor; `mod_load()` then
loads `NAME.MOD` at 0x20870000. **Production plan:** trim the module (section 4a), place it in tier 0/1 once tier 1
is measured on the radio, move the overlay into uncached memory after tier-2 probation, never remap without the
owner's setting.

Module file (`.MOD`, `tools/mkmod.py`): the ICAP .APP header + CRC, flags bit 31 = module (the app loader refuses it),
typed relocations (ABS32, ARM/Thumb MOVT; MOVW unchanged at a 64 KB-aligned base). mkmod refuses absolute linker
veneers: link with `-Wl,--pic-veneer`.

| Module | Image + bss | Heap at run time | Free in the 248 KB region |
|---|---|---|---|
| AMBE2.MOD | 147.9 + 23.1 = 171 KB (was 183) | 51 KB | 77 KB |
| IMBE.MOD | 154.9 + 5.4 = 160 KB (was 204) | decoder + encoder: did not fit in 44 KB, fits now | 88 KB |

2026-11-26: each codec's decoder and encoder now compile as one translation unit (`apps/vocoder/*_unity.c`), so the
static codebook tables they both include are linked once (IMBE: `bo` 30 KB + `hoba` 9.6 KB were in twice).

## 4c. Receive/transmit data flow and buffering (decided 2026-11-26, owner's questions)

```
 DSP -> B-ICAT hook -> RX ring (RAM, 0.68 s @ 24 kHz) -> 4 demodulators (resident, always on)
        -> FRAME QUEUE (RAM, ~16 KB = >10 s; all modes ~1 KB/s) -> vocoder (VOCDEC.MOD, resident) -> speaker ring (0.5 s)
                                     \-> recording ring (RAM, 16-32 KB) -> storage task -> SD (frames .FRK, optional WAV)
 PTT: microphone -> B-ICAT ring (2 s @ 8 kHz, filling while AMBE2E/IMBEE loads) -> encoder -> frames -> modulator
```
- **Buffer after the demodulators, before the vocoder.** Frames are ~50x smaller than audio (all modes ~1 KB/s vs
  48 KB/s of 24 kHz samples), so a 16 KB queue covers >10 s of loading, CPU jitter or SD stalls without loss; the
  same span of raw audio would need ~500 KB of RAM.
- **No codec loading on receive**: VOCDEC.MOD (both decoders, 199 KB) stays in the module area; only PTT loads an
  encoder (AMBE2E 123 KB / IMBEE 120 KB), with the microphone already buffering, and VOCDEC returns after the
  transmission (FRANKEN v0.9; verified in the emulator).
- **Record frames, not audio**: lossless (speech regenerates bit-exactly from frames), ~4 MB/hour; decoded WAV
  (8 kHz, 16 KB/s, ~58 MB/hour) optional.
- **One owner of the SD card**: a low-priority B-ICAT storage task does every read and write (module loads, recording
  flushes in 8-16 KB chunks); producers only append to RAM rings. Real-time code never waits on the card (rule 5).
  Icom's file-system task is single-queue anyway; Icom's QSO recorder is paused in FRNK mode (owner's decision).
- **SD write: done** (2026-11-26, docs/BICAT.md "SD writing"; emulator-verified byte for byte).
- **Recording ring + one writer: done** (B-ICAT API 6 `rec_*`, docs/BICAT.md); FRANKEN v0.10 `record=1` writes
  `.FRK` frame files (format in franken.cpp `rec_frame`).
- **Frame queue: done** (FRANKEN v0.11): 48 validated frames (~11 KB, app heap; ~2.9 s of DMR) between the
  demodulators and the vocoder, drained with an 8 ms budget per loop pass. Emulator, four-mode file: peak depth 1,
  0 dropped, every P25 frame received (33 of 33). Console line `voice ... q <peak>/<dropped>`.
- **FRANKEN.APP v0.10: 78.2 KB**; since B-ICAT gives big-stack apps a 96 KB window (2026-11-26) that is 17.8 KB of
  headroom. Moving code to modules stays on the list, no longer urgent.
- RAM: frame queue + recording ring fit the 56 KB app heap; longer PCM buffers wait for tier 1 (measure on the radio).

## 5. Open questions

- Is the heap region executable (code modules)? **Emulator: yes** (section 4b). Confirm with the same read-only
  walk on the radio (B-ICAT does it at every boot and stores it in the control block).
- Full-screen setup UI needs 480 x 272 (255 KB at 16 bpp): see docs/FRANKEN_DATA_SETTINGS_DESIGN.md section 6.

**2026-11-28, API 18 (FRNK on the MODE panel):** frnk.c 0.6 KB; the FRNK button reuses the HOMEBREW button's window
code and the MODE-panel detector sits next to the MENU detector. B-ICAT now **89,052 of 89,088 bytes (36 free)** -
the gap is full. Next feature needs space first: move the TX ring out of bss into the Tier-0 carve (plan: normal mode
at 0x207f4000 with a 16 KB RX ring; hfview=A uses the 8 KB tail of tier-2), about 8 KB.

**2026-11-28, API 19 (crash isolation):** the 16 KB TX ring left the code gap for the Tier-0 carve: normal mode RX ring
16 KB at 0x207f0000 (8192 samples, was 32 KB) + TX ring 16 KB at 0x207f4000; hfview=A decoders RX 8 KB, TX 8 KB at
0x207f2000, decoder heap 0x207f4000-0x20810000 (112 KB, was 120 KB). Crash isolation + forced stop +1.5 KB. B-ICAT
**74,304 of 89,088 bytes (14,784 free)**.

**2026-11-29, API 20 (scope_x / scope_panel for app tags on Icom's scope, CWDX v0.2):** +176 bytes. B-ICAT
**74,480 of 89,088 bytes (14,608 free)**.

**2026-11-29, API 21 (D-STAR handoff):** B-ICAT +0.6 KB: **75,128 of 89,088 bytes (13,960 free)**. FRANKEN v0.19
+0.9 KB (D-STAR detector): **95,516 of 96 KB (2,788 bytes left)**.

**2026-11-29, API 22 (statistics, IRQ sampler, GPS locator):** B-ICAT 8,744 bytes free (+5.2 KB incl. a 1 KB CSV
buffer). Statistics block 232 B at 0x20830800 (carve, after the cursor table). SYSMON.APP 9.0 KB (was 2 KB).

**2026-11-29, FT8 BAND button (freq.c, digi.c band list):** about 0.8 KB. B-ICAT ends at 0x2037e634: **about 5.5 KB of
89,088 bytes free**. FT8 / JT4 / PI4 rebuilt with DIGI_CAPBUF=4096 (buffered capture; app sizes unchanged within 4 KB
of bss).

**2026-11-29, owner's test fixes (apps):** HELL 17.0 -> 28.3 KB (waterfall, on-screen keyboard, ABOUT + QR), SSTV
18.7 -> 28.2 KB (five test images drawn in code, line-by-line preview, ABOUT), NIXIE 7.7 -> 30.2 KB (full screen,
themes, settings form, gfx text, ABOUT), PARROT 2.5 KB. Shared headers in `apps/common/` (about.h + qr.h about 3 KB per
app). No new card files: the test images and themes are code; NIXIE.CFG is written only by its SAVE.

**2026-11-29, API 24 (RX pop-up, CI-V set helper, JT4 text, UTC, screen-saver wake, GPS fields):** B-ICAT ends at
0x2037f9a0: **about 0.6 KB of 89,088 bytes free**. The next runtime feature needs space first (candidates: move the
digi band tables / ABOUT text into the carve, or the built-in ABOUT text onto the card). B-BIT is 77.7 KB of the
80 KB app window (load + bss).

**2026-11-30, SYSMON strip (strip.c, +1.2 KB; + RAM and heap high water +0.6 KB):** B-ICAT ends at 0x2037f908:
**about 760 bytes of 89,088 free**. The
next runtime feature needs room first: the B-ICAT extension module from the card (docs/MEMORY_MOVES.md "planned").

**2026-11-30, FT4.APP 0.1 (receive):** 44.3 KB image + 29 KB bss = 73 KB of the 96 KB big-stack window; stack 20 KB;
slot waterfall 68.5 KB in the app heap (76 KB left by the stack; 126 blocks, docs/MEMORY_MOVES.md). Every move is
now also listed in **docs/MEMORY_MOVES.md** (owner's request: from / to / risk, for later buffer and CPU debugging).

**2026-11-30, FT4.APP 0.2 (transmit):** 51.4 KB image + 36.8 KB bss = 88 KB of the 96 KB big-stack window (GFSK pulse
table 4.5 KB, ft8_lib's encoder, the sequence logic); heap unchanged (68.5 KB waterfall).

**2026-11-30, SSTV 0.3 (receive):** 38.5 KB image + 40.6 KB bss = 79 KB of the 96 KB big-stack window; the receiver
state (17 KB: 2 s frequency ring, filters, VIS history) lives in the app heap (76 KB, unused by SSTV before).

**2026-12-08, SSTV 0.5 (sstv24: 28 modes, own JPEG, docs/rewrite/sstv24.md):** image 47,592 + bss 46,424 =
**94,016 of 98,304 B** (SSTV 0.4: 33.1 + 43.5 = 76.6 KB); `sstv.c` now `-Os` (with `-O2` the image was 60.8 KB and
the app did not fit). New code: JPEG decoder ~4 KB, encoder ~3 KB, scaler ~1 KB, 19 modes ~3 KB, mode lists / picture
list / settings ~4 KB; bss +2.9 KB (TX line buffers 6 x 800 B, were 6 x 320; picture list 40 x 18 B). Heap (76 KB):
receiver state 25.6 KB (was 17 KB: 800-px line buffers, VIS power history) + RX JPEG encoder <= 29.7 KB (PD 290) =
55.3 KB worst; while sending a card picture the whole heap holds decoder 5.4 KB + scaler <= 48.3 KB + 4-row cache
9.6 KB = 63.3 KB (receiver re-initialised after TX). Card: received pictures `SRXnnn.JPG` 15-80 KB (quality 85;
320 x 256 ~ 18 KB, 800 x 616 ~ 80 KB) instead of `SRXnnn.BMP` 225 KB-1.48 MB; TX pictures can be camera JPEGs of any
size (read while sending, nothing written). `SSTV.CFG` < 40 B.

**2026-12-11, SSTV 0.5 closing run (sstv24):** image 48,100 + bss 46,428 = **94,528 of 98,304 B** (3,776 B free),
`SSTV.APP` 50,312 B (+508 B image since 12-08: the preview decode time in the daily log, the RX button following a
picture's start / end with the short mode name, wrapped refusal text, shorter hints; bss +4 B). No buffer moved. Heap measured on the emulator: PD 290 received
and saved as JPEG + BMP at once (800 x 616, the encoder's worst case) with no overrun. Card per received picture
(smooth test picture, quality 85): `SRXnnn.JPG` 5.0-8.9 KB at 320 wide, 30.5 KB for PD 290; `SRXnnn.BMP` 230,454 B
(320 x 240), 245,814 B (320 x 256), 184,374 B (AVT 90, 256 x 240), 1,478,454 B (PD 290). Rebuilt after the merge of main
(UI style, API 32): bit-identical (md5 b95b2ad9), same 94,528 B.

**2026-11-30, B-BIT QPSK:** +1.7 KB code, +3.9 KB bss (Viterbi history 64 x 64 in the RX union): 75.5 KB of the 96 KB
big-stack window.

**2026-11-30, B-BIT Olivia / Contestia:** +7.2 KB code, +5 KB bss (TX overlap buffer, RX input window): 85.7 KB of
the 96 KB window. The app heap now holds TXMEM (16 KB slot), the Olivia tables (8 KB), FFT work (8 KB) and the
search history (Olivia 32/1000: 43.5 KB): 76.3 of 76 KB at the largest mode (1.5 KB spare).

**2026-12-01, B-BIT DominoEX / THOR / MFSK:** with all modems -O2 came to 100.3 KB (over the 96 KB window); B-BIT is
built -Os now: 51.3 KB code + 29.7 KB bss = 81 KB. The IFK input ring (8 KB) shares the Olivia area of the app heap.

**2026-12-01, WEFAX.APP 0.1:** 26.7 KB code + 22.6 KB bss = 49 KB (decoder: 4 phasing profiles x 500 bins 8 KB, line
accumulators 7 KB). No heap; the chart goes straight to the card a line at a time.

**2026-12-01, JS8.APP 0.1:** 39.8 KB code (-Os) + 45.6 KB bss = 85 KB of the 96 KB window; heap: the slot waterfall
(Normal, 400-2600 Hz: 189 rows x 360 bins = 68 KB). Card: JS8.DIC 2.96 MB (JSC dictionary).

**2026-12-02, FREEDV.APP 0.2 (TX):** 44.3 KB code + 50.8 KB bss = 94.2 KB of the 96 KB window; the Codec 2 encoder and the
modulator (25 KB) are in the app heap.

**2026-12-02, FREEDV.APP 0.1:** 33.5 KB code + 48.3 KB bss = 82 KB of the 96 KB window (demodulator 25 KB: RRC taps,
baseband ring, acquisition buffer; Codec 2 decoder 10.5 KB). No heap.

**2026-12-02, FRANKEN.APP v0.20 (M17 receive):** 80.0 KB code + 15.0 KB bss = 95.6 KB of the 96 KB window (was 95.5:
the DMR slot-type table, 8 KB, became a search). Heap ~53 of 56 KB (+2 KB M17RX). VOCDEC.MOD 179 KB (+3.9 KB Codec 2).
B-ICAT runtime: +12 bytes (M17 badge on the FRANKEN screen).

**2026-12-01, Q65.APP 0.1:** 54 KB code (-O2; ft8_lib message packing included) + 36.4 KB bss = 90.4 KB of the 96 KB
window. The decoder's BP messages are 8-bit log ratios (65 + 151 rows x 64 = 13.8 KB; floats would be 55 KB and did
not fit). Heap (76 KB): front end 9.6-19 KB + the slot's spectrogram in 4-bit cells (e.g. 30A DEEP: 373 rows x 326
bins = 60.8 KB).

**2026-12-04, own app glue (clean-room rewrite, docs/rewrite/glue.md):** SYSMON and LAUNCH byte-identical; NIXIE -16 B,
SSTV -272 B, HELL -104 B, WEFAX -80 B, POCSAG -128 B (shorter service-call wrappers). bss unchanged in all seven, nothing
moved. B-ICAT runtime bit-identical (md5 d9c565c2...) with `bicat/sdk/icap.h` deleted.

**2026-12-04, BBIT2.APP (own-code PSK31/63/125, QPSK, RTTY, CW; docs/rewrite/bbit.md):** 49.7 KB on the card; 47.7 KB code +
19.1 KB bss = 66.8 KB of the 80 KB window (+20 KB stack); ~18.5 KB in the app heap (TX memories, 8 KB touch-to-tune audio).
Runs beside today's BBIT.APP until wave 2 (Olivia, Contestia, DominoEX, THOR, MFSK) is done.

**2026-12-07, BBIT2.APP 2.1 (wave 2: Olivia, Contestia, DominoEX, THOR, MFSK16/32; docs/rewrite/bbit.md):** 53.7 KB on
the card; 53.6 KB code + 19.1 KB bss = 72.8 KB of the 80 KB window (+20 KB stack), `bbit2.c` at -Os with -O2 inner
loops; app heap 64.4 of 76 KB (TXMEM 10.2 KB, one 53.3 KB work area = the touch-snap buffer or the wave-2 receiver,
0.9 KB wave-2 transmitter). Has every mode of today's BBIT.APP.

**2026-12-09, BBIT2.APP 2.2 (BAND, FREE / split, CQ repeat + ADIF + cooldowns, memory editor, SET; docs/manual/BBIT2_MANUAL.md):**
73.6 KB on the card; 69.3 KB code + 9.6 KB bss = **78.96 KB (78,960 B)**. Note on the window: an app with a stack
above 16 KB gets the **96 KB** window (`loader.c`: the stack comes off the heap and the app also gets ICAP's stack
area, `mkapp_own.py` WINDOW_BIG = 98,304 B); the "80 KB" of the 2.0 / 2.1 entries is the classic-stack window. So
78.8 of 96 KB, and still under 80 KB. Code grew 15.6 KB (all of it Thumb-2: the new features plus the app's existing
screen code, which also took in the modem wrappers gcc inlines); bss fell 9.5 KB through three moves (wave-1 receiver
3.6 KB to the heap, waterfall FFT scratch 4 KB and ABOUT's QR scratch 3.3 KB to the stack). App heap **75,392 of
77,824 B** (TXMEM 10.4 KB, work area 53.3 KB, wave-2 TX 0.9 KB, wave-1 RX 3.6 KB, FREE history 4.2 KB, station table
1 KB, band table 0.5 KB). New card files: `BBITBAND.TXT` (written by the app if missing, ~1 KB), `TXMEM.NEW` (the
editor's safe copy, the size of TXMEM.TXT). Ledger rows in MEMORY_MOVES.md.

**2026-12-04, NAVTEX.APP 0.2 (own SITOR-B receiver, docs/rewrite/navtex.md):** 18.9 KB file (0.1: 17.6 KB); 18.1 KB code +
9.1 KB bss, no heap (0.1 used a 28 KB calloc pool); receiver stack under 1 KB of the 20 KB reserved.

**2026-12-04, WSPR.APP (own code, apps/wspr; docs/rewrite/wspr.md):** 38.7 KB code + 55.3 KB bss = 94.0 of the 96 KB window
(-Os needed to fit); heap 75.5 of 76 KB (64.8 KB 114 s period store + 10.7 KB candidate); 20 KB stack. Not on the card yet
(the card ships the old sq6emm WSPR.APP until the owner switches it).

**2026-12-04, CWDX.APP on the own CW core (docs/rewrite/cwdx.md):** 48.8 KB file; 58.9 KB image + bss + 12 KB stack = 71 KB of the
window (was 84 KB; no SKIM, gfx_shared). Heap: decoder 61.8 KB (incl. a 2 s / 32 KB replay buffer) + engine state + CWNN.BIN
63.6 KB = ~174 of the 248 KB large heap. CWDXSET.APP 9.7 KB file, 15.4 KB image + bss.

**2026-12-04, FRANKEN2.APP (own DV stack apps/common/dv_*.h, receive only; docs/rewrite/franken.md):** -Os needed: image 38.1 KB +
bss 52.5 KB = 90.6 of 96 KB, 20 KB stack. Receiver bss 42.8 KB (capture buffers per mode 7.4 KB instead of 17.3 KB; YSF retry
reuses the shared scratch). Not on the card: it has no voice yet (vocoder track) and would install as FRANKEN.APP.

**2026-12-05, own FT8/FT4 core (apps/common/ftx_*.h; docs/rewrite/ftx.md):** FT8.APP 40.1 KB code + 33.3 KB bss = 73.5 of 80 KB;
heap: two capture buffers with the 248 KB heap, one with the 112 KB full-screen heap (111.7 KB used). FT4.APP 48.4 + 47.0 =
96.4 of 98.3 KB, heap 74.2 of 76 KB. The card keeps the old sq6emm FT8.APP until the owner switches it; FT4.APP on the card is
the new one (rebuilt in place, third-party ft8_lib copy removed).

**2026-12-05, FRANKEN2.APP + test TX, DMRID.BIN names, header art:** Thumb-2 (app_main ARM, no veneers): image 35.6 KB + bss
58.3 KB = 93.9 of 96 KB, 440 relocs. Voice still waits for the own vocoder module.

**2026-12-05, own vocoder module (docs/rewrite/vocoder/JOURNAL.md B12):** VOXIMBE.MOD (IMBE decode + encode) 19.6 KB image
+ 4.6 KB bss = 24.2 KB, 229.7 KB of the 248 KB region left; VOXOWN.MOD (IMBE + AMBE+2, both directions, PRIVATE, bench
only) 43.7 KB, 210.2 KB left. Plus 33.1 KB of state from init(); under 6 KB stack per call. Compare VOCDEC.MOD 179-199 KB
for decoders alone + an encoder module at PTT (120-123 KB). VOXPLAY.APP (test) 6 KB. Not yet wired into FRANKEN2.

**2026-12-06, FRANKEN2.APP with voice (own vocoder module):** image 39.5 KB + bss 58.4 KB = 97 880 of 98 304 B (424 B
left), 507 relocs; stack high-water 7.8 of 20 KB. Module region: VOXOWN.MOD 43.7 KB or VOXIMBE.MOD 24.2 KB + 33.1 KB
state, reloaded after SETUP / ABOUT (the full screen takes the region). New bss: voice PCM 960 B.

**2026-12-06, runtime hardening (docs/incident/HARDENING.md):** ready gate + init +448 B, cfg.c Thumb -444 B: B-ICAT
88,732 of 89,088 B (356 free). Icom's start-up table moved into the existing zero fill 0x20369de0-0x20369e20 (no space).

**2026-12-06, card-full protection (API 30, docs/CARD_FULL.md):** guard in sd.c (free space from Icom's
FUN_20065240, reserve max(4 MiB, 1 %), refusals, per-handle rewrite credit, emptying cut files), svc.c / rec.c /
log.c / stats.c / strip.c / builtin.c (pop-up, STATUS) +1.84 KB; sd.c and log.c built Thumb -1.36 KB. B-ICAT
**88,664 of 89,088 B (424 free)**, was 88,184 (904 free). bicat_ctl +32 B (+0x3dc..+0x3f8). Tier-0 carve: 240 B of paths at
0x20830e40 (208 B left there). Stats block version 3 (+20 B, 284 of 576 B). Apps: BACKUP.APP 24.3 KB image (+0.5),
SSTV.APP, WEFAX.APP, FRANKEN2.APP, SYSMON.APP a few dozen bytes each. Card: B-ICAT keeps max(4 MiB, 1 %) free.

**2026-12-07, decoder lines off Icom's exception stacks (docs/incident/HARDENING.md section 7):** digi.c's decode lines
were 16 x 64 B at 0x20830a40..0x20830e40, which is not carve at all: the carve ends at 0x20830a40 (Icom's old malloc
pool end) and the next 1 KB holds the CPU's mode stacks (SYS, IRQ/FIQ, ABT, UND; read from E140's reset code). They are
now **8 x 64 B at 0x2082c200..0x2082c400**, the 512 B the overlay buffer (480 x 120 x 2 = 115,200 B from 0x20810000) left
free before the speaker ring. The list shows at most 6 lines; a tag tap looks back 8 decodes instead of 16. Runtime
unchanged at **88,664 of 89,088 B (424 free)**. Carve after this: no free space left between the overlay and the speaker
ring; free are 0x2082e8c4..0x2082e900 (60 B), 0x208307b0..0x20830800 (80 B), the stats block's unused 292 of 576 B, and
0x20830f30..0x20831000 (208 B, past Icom's zero fill). 0x20830a40..0x20830e40 is Icom's: `tools/check_ram_rule.py` now
fails a build that places or addresses anything there (its FIXED list is the authoritative carve map).

**2026-12-08, ACARS.APP 0.1 (own VHF ACARS receiver, apps/common/acars_rx.h; docs/rewrite/acars.md):** 31.0 KB file;
image 30,236 B + bss 36,292 B = 66,528 of 98,304 B (big-stack window, 20 KB stack from the heap), 355 relocations, no
heap use. bss: receiver 11.0 KB (8 KB matched-filter ring), 48 messages 15.6 KB, 32 aircraft 1.5 KB, DETAIL lines
2.3 KB, ABOUT QR 1.1 KB. Card: ACARS.BIC 2.0 KB; ACARS.TXT grows ~150-400 B per message (append; paused by the card-full
guard). Runtime API 31 (tune capability, tune to AM): **88,676 of 89,088 B (412 free)**, +12 B; `bicat_ctl` +4 B
(`app_caps` at +0x3fc). BEAST.APP: header flags word only (capability bit), image unchanged.
**2026-12-08, QSO automation (apps/common/autoseq.h, docs/AUTOSEQ.md):** one shared module (Thumb-2, ~5.5-6 KB of code
in each app, 0.3 KB state, a 1 KB station table in the heap) in FT8, FT4, Q65, JT4 and JS8, plus AUTOSET.APP (the
settings form). Windows: **FT8 79,272 / 81,920** (was 73,376), **FT4 97,392 / 98,304** (was 96,224), **Q65 95,376 /
98,304** (was 94,168), **JT4 79,408 / 81,920** (was 72,928; PI4 41,536, was 42,384), **JS8 96,272 / 98,304** (was
88,880; 0.3 with the SETTINGS page and the decoder switch), **AUTOSET 14,896 / 98,304** (new), **JS8C (JS8 0.1,
original line) 83.9 KB** (was JS8.APP 0.1). Room was made by moving cold code to Thumb-2 and the ABOUT QR scratch
(3.3 KB) from the bss to the stack (MEMORY_MOVES.md 2026-12-08). Card: AUTOSET.APP 10 KB on both lines; JS8C.APP 37 KB
+ JS8.DIC 2.96 MB on the original line only. B-ICAT runtime unchanged (424 B free).

**2026-12-08 (later), autoseq "ahead" features** (queue, CQ schedule, per-band cooldown / worked, watch list, TX
state strip, QSO log line, statistics, classic style): **FT8 80,112 / 81,920, FT4 97,064 / 98,304, Q65 96,456 /
98,304, JT4 80,128 / 81,920, JS8 96,128 / 98,304, AUTOSET 16,048**. Paid for by the apps' own code to Thumb-2 (decode
paths stay ARM) and FT4's decode results into the heap (MEMORY_MOVES.md).

**2026-12-08, 705J140 (docs/J140.md):** the J140 runtime (`bicat/runtime/J140/bicat.bin`) is the same size as E140's,
**88,664 of 89,088 B (424 free)**: only addresses, hashes and one text differ. Icom's J140 image ends 800 B earlier
(`0x20369abc`), so its zero fill before the blob is 800 B larger; the blob still starts at `0x2036a000` and the moved
start-up table stays at `0x20369de0` (both variants). No storage change on the card (same apps for both). After main's 2026-12-10
runtime changes (merged 2026-12-11) both variants are **88,676 of 89,088 B (412 free)**, still equal.

**2026-12-09, user slots (FT8 / FT4 / Q65 / JT4 / JS8, AUTOSET 1.2; docs/AUTOSEQ.md section 8) and QSO scripts (BBIT2
2.3; docs/manual/BBIT2_MANUAL.md chapter 16):** **FT8 80,960 / 81,920** (was 80,112), **FT4 97,544 / 98,304** (was
97,064), **Q65 96,912 / 98,304** (was 96,456), **JS8 96,528 / 98,304** (was 96,128), **JT4 80,832 / 81,920** (was
80,128; PI4 40,296, was 40,808), **AUTOSET 33,184 / 98,304** (was 16,056), **BBIT2 95,152 / 98,304** (was 78,960: code
83.6 KB, bss 11.6 KB; over 80 KB now, inside the 96 KB window its 20 KB stack gives it). The autoseq apps paid for
their ~0.4-0.9 KB with one audio block instead of two or three (MEMORY_MOVES.md). Heaps unchanged (BBIT2 75,392 of
77,824 B). Card: `<APP>.CFG` + eight slot lines (~200 B), `AUTOSEND.TXT` (< 40 B, emptied when taken),
`BBITSCR.TXT` ~2 KB (written by BBIT2 if missing) + `BBITSCR.NEW` (the editor's safe copy), TXMEM.TXT + the
`[Scripts]` group (~0.5 KB, added once with the starter).

**2026-12-09, BBIT2 2.4 (measured signal report `{RST}` / `{SNR}`; docs/manual/BBIT2_MANUAL.md chapter 17):**
**BBIT2 97,416 / 98,304** (was 95,152: code +2,116 B Thumb-2 (`bbrpt.h` measurement 0.5 KB, the `{RST}` / `{SNR}`
expansion and report 0.85 KB with `rp_get` / `rp_fmt` inlined, SET rows, the editor's seventh button), bss +148 B (the
over's sums `struct rp` 52 B, `tx_rst`, three `BBIT.CFG` keys, four form rows). 888 B left in the window. No buffer
moved; heap unchanged (75,392 of 77,824 B). Card: three `BBIT.CFG` lines (`rstmode=`, `rstfix=`, `rsq=`, ~30 B).

**2026-12-10, open items (docs/testing/OPEN_ITEMS_2026-12-10.md):** **BBIT2 97,848 / 98,304** (was 97,416: the QPSK
off-tune fix in psk.h and the RTTY AFC gate in rtty.h +920 B, the PSK AFC search and the RTTY AFC step moved to
Thumb-2 -560 B, the script's given-up reason and the AFC range check +72 B; 456 B left), **Q65 97,624 / 98,304** (was 96,912: the strip fix +32, MODE / DEEP / marker kept in
Q65.CFG +680 with `as_cfg_put` / `as_cfg_write` now linked; 680 B left), **JS8 96,928 / 98,304** original line,
96,888 PRJ line (was 96,528: strip fix, the `CQ(n)` decode text, speed / TX Hz kept in JS8.CFG +344), **FT4 97,576**
(+32), **FT8 80,976 / 81,920** (+16), **JT4 80,848 / 81,920** (+16, the SET line at the start: one call), **AUTOSET
33,184** original line (unchanged, byte-identical) / **33,136** PRJ line (the five derived CQ names and the long
refusal text left out). Card: `Q65.CFG` + `q65mode=` `wide=` `marker=` (~35 B), `JS8.CFG` + `speed=` `txhz=` (~20 B).

**2026-12-11, small fixes (branch work/smallfixes):** **FT4 97,784 / 98,304** (was 97,576: narrower buttons and the
35-character status lines cost nothing; the long-message wrap into the second line +208 B incl. `msg_why[24]` bss;
520 B left), **BBIT2 98,080 / 98,304** (was 97,848: the call-less contest exchange setting `anycall=2` +232 B: the
report flag of the over, the WAIT-step test, the third SCRIPTS label, the `BBITSCR.TXT` header line; 224 B left),
**FREEDV (own, apps/freedv2) 93,368 / 98,304** (was 93,208: the EXIT button +160 B). No buffer moved. Card:
`BBITSCR.TXT` header +60 B.

**2026-12-13, FREEDV.APP 0.4.0: FreeDV 700D / 700E (own, apps/freedv2; branch work/fdv700, build journal
docs/rewrite/fdv700/JOURNAL.md B10):** one app, modes 1600 / 700D / 700E (MODE button). **Window 84,248 / 98,304**
(was 93,368): image 67,816 (code +27.0 KB: the OFDM modem, the LDPC decoder, Codec 2 700C, reliable text, the mode
glue) + bss 16,432 (was 52,532: every mode's state moved to the heap); 14.1 KB left. **App heap 75,024 of 77,824 B**
(20 KB stack): one union of the mode states, 34,064 B (largest: 700 RX = OFDM receiver 27,588 + 700C decoder 5,932 +
reliable text 544; 700 TX 20,192; 1600 RX 17,904; 1600 TX 18,224), then the 700C tables 40,960 B loaded from
**FDV700C.BIN** at the first 700D / 700E start; 2.8 KB spare. Not a module and not the large heap: FREEDV runs
full-screen, and the full screen borrows the module region. Card: `FDV700C.BIN` 40,976 B (full and owner cards, not
public: provenance.json, owner decision pending), `FREEDV.CFG` (mode, ~10 B). Emulator CPU (SYSMON, app task): see
the journal B11.

**2026-12-24, FREEDV.APP: 700D / 700E acquisition low-pass 32 -> 48 taps (branch work/fdvfilt; filter check
docs/research/WIDE_SCOPE_10MHZ.md 4.3 item 3):** **window 84,048 / 98,304** (was 84,280 for 0.4.1): image 67,612
(-232 B: the init loop that computed the 32-tap Hann sinc with sin / cos is gone; the 48 Kaiser coefficients are a
192 B const table `o7_lp[]` in the image) + bss 16,436 (same). **App heap unchanged**: `struct o7_rx` stays 27,600 B
(host) because the coefficient array `lp[32]` (128 B) left the state and the delay lines `xr` / `xi` grew 32 -> 48
(+128 B). CPU: +64,000 MAC / s (16 taps x I / Q x 2 kHz), see the journal.
The acquisition rule that follows (journal B13: the +-1 / Tf neighbours only near the coarse estimate) adds 24 B
of code: **window 84,072 / 98,304** (image 67,636 + bss 16,436). No buffer moved.

**2026-12-08 / 2026-12-11, UI style (API 32 after the merge with main; docs/UI_STYLES.md):** QUICK MENU button,
mode-box hold, `uistyle=`, probe `BICAT_F_UI`, loader return rule: +~0.6 KB of code; paid for by building
**overlay.c** (B-ICAT task, 20 Hz) and **input.c** (panel task, once per touch / key read) as Thumb-2 (-1.6 KB).
B-ICAT before the merge 87,692 of 89,088 B (1,396 free; main then 88,664). Main meanwhile added API 31 (tune
capability, +12 B, `app_caps` at +0x3fc) and J140. **After the merge: 87,704 of 89,088 B (1,384 free) for both
705E140 and 705J140** (text 78,040 + data 424 + bss 9,240; was main's 88,676, 412 free). Control block 0x400 -> 0x404 B
(`app_caps` +0x3fc from main, `ui_style` / `launch_via` / `ui_rsv[2]` +0x400..+0x403), in the image at 0x2036a080.
No new fixed buffer: the QUICK button borrows the overlay buffer's last rows like HOMEBREW / FRANK. **LAUNCH.APP**
13.2 -> 25.8 KB file (settings with help for 19 keys, the QUICK-style lists, the safe writer): image 24,208 + bss
16,968 = 41,176 of the 98,304 B big-stack window (20 KB stack). Card: `BICAT.SAV` (the last saved settings,
< 512 B) next to BICAT.CFG. BICAT.CFG must stay <= 511 bytes (cfg.c reads `char buf[512]`); the settings screen keeps
it there (a full settings file written by SAVE is about 270 B).

**2026-12-11, 1-vs-1 bench fix (branch work/bi1v1, docs/BENCH_1V1_BI1BIF.md):** **FT4 98,056 / 98,304** (was 97,784:
each decode now shows its SNR (dB in 2500 Hz, as FT8) and goes to `SPOTS.TXT` through `@SPOT` like FT8 +272 B; the
screen line drops the ` + ` separator so the longest line, with ` DX 10837km`, stays at 44 characters; 248 B left). No
buffer moved. Card: `SPOTS.TXT` gets one FT4 line per decode when SETTINGS: Spots is on (~50 B each).

**2026-12-11, FT8 ABOUT (owner request):** FT8.APP **81,912 of 81,920 B (8 B left)**, was 80,976: the list's first line
`ABOUT FT8 1.0`, a touch on it draws the ABOUT page in the decoder panel (text and the manual's address; closed by a
touch counted in @QSO or after 20 s, never bicat_input_get), gfx calls through B-ICAT's shared copy (gfx_shared.c,
Thumb-2, --gc-sections). No QR code: the encoder and its matrix (~7 KB) do not fit FT8's 80 KB window (16 KB ICAP stack,
the decoder heap depends on it). The next FT8 change needs room first (e.g. more of ft8.c to Thumb-2). No buffer moved.

**2026-12-11, CQ-word filter (`cqw=`, owner request: hunt POTA / SOTA activators):** `struct as_cfg` +24 B (`cqword`)
and the word check in every autoseq app; AUTOSET row *Only CQ words*. FT8 **81,584 / 81,920** (FT8DEC.TXT buffer
2,048 -> 1,536 B made the room, docs/MEMORY_MOVES.md), FT4 **98,232 / 98,304** (72 B left), Q65 97,792 / 98,304,
JT4 80,880 / 81,920, JS8 97,088 / 98,304, AUTOSET 33,280 / 98,304.

**2026-12-13, J140 band plans + scope auto level (API 33, branch work/regionscope, docs/rewrite/regionscope/DESIGN.md):**
the region code (`region.c` + `region_tab.h`, 0.94 KB Thumb-2, the two TX lists 224 B), its hook and STATUS line are
built into **705J140 only**. At the band-plan commit the 705E140 runtime was byte-identical (MD5 `72a85cd6`) and J140
was 89,016 / 89,088 B (72 free). The scope auto level (`scopeal.c`, the histogram 272 B bss, hook slot `0x48`, both
variants) was paid for by building frnk.c, gps.c and civ.c as Thumb-2 (-1.6 KB). **Runtime now: 705E140 87,272 of
89,088 B (1,816 free), 705J140 88,516 of 89,088 B (572 free).** Control block 0x404 -> 0x40c B (docs/MEMORY_MOVES.md).
**LAUNCH.APP** gains two SETTINGS rows (Scope auto level, Band plan): image 24,632 + bss 17,000 = 41,632 of 98,304 B.
BICAT.CFG with every key is about 230 bytes, well under the 511-byte limit.

**2026-12-19, Icom 1.41 (705E141 / 705J141, docs/F141.md):** the same runtime builds for 1.41; only addresses differ.
Icom's E141 image is 960 B longer than E140's and ends at `0x2036a1a0`, so the E141 runtime starts at `0x2036a200`
and its gap is 512 B shorter: **E141 87,376 of 88,576 B (1,200 free)**, J141 88,612 of 89,088 B (476 free, as J140),
E140 87,376 of 89,088 B (1,712 free). The tightest variant is still J140/J141; the next runtime feature must fit
476 B there, or move something out first. The 1.41 start-up table sits right after Icom's image (E141
`0x2036a1a0`-`0x2036a1e0`, J141 `0x20369e60`-`0x20369ea0`).


**2026-12-20, `svc.c` as Thumb-2 (room for the network service):** the app service table and every app service call
(`bicat/runtime/svc.c`, no inline asm) now compile with `-Os -mthumb`, like `sd.c`, `cfg.c` and `overlay.c`. Room in the
runtime's code gap (ends `0x2037fc00`), before and after: **E140 1,712 to 3,720 B free**, **J140 476 to 2,484 B**,
**E141 1,200 to 3,208 B**, **J141 476 to 2,484 B** (about 2,008 B gained on each). The runtime's own checks (RAM rule,
RAMTEST, CARDFULL) pass on all four, and the random-RAM gate passes on all four variants (seeds 1, 2, 3 and the 0xFF fill).

**2026-12-20, network service (`bicat/runtime/net.c`, Thumb-2, after the NET bind group):** icap_net_* on Icom's
SimpleLink driver (TCP, 2 sockets per app, 2-name DNS cache). `net.o` is 1,196 B of code and 24 B of .bss (with alignment); with the
svc.c and loader.c wiring the runtime grows about 1,272 B. Room in the code gap (ends `0x2037fc00`), before and after:
**E140 3,332 to 2,060 B free**, **J140 2,088 to 824 B**, **E141 2,820 to 1,548 B**, **J141 2,088 to 824 B**. RAM rule,
RAMTEST and CARDFULL pass on all four; SYSMON.APP is byte-identical. The tightest variant is again J140/J141 (824 B).

**2026-12-20, `net.c` review fixes (stop-aware polls, half-open socket in the slot, DNS cache dropped on failure,
`icap.h` recv codes, coarse app-pointer check, send -114 retried):** `net.o` 1,196 to 1,220 B. Free in the code gap:
**E140 2,036 B**, **J140 800 B**, **E141 1,524 B**, **J141 800 B**. RAM rule, RAMTEST and CARDFULL pass on all four.

**2026-12-25, runtime release RB (API 35, branch work/rb, docs/RUNTIME_RB.md):** room first: `bind.c` and the cold
control paths of `tx.c` as Thumb-2 -Os (MEMORY_MOVES.md). Then the heartbeat / HALT / limits / txpwr / txidle in `tx.c`
(2,656 B, was 3,016 in ARM), `tune.c` 418 B and `miclisten.c` 388 B (new, Thumb), hook slot 0x4c, the RB bind table,
the control block 0x428 -> 0x45c B. Runtime blob (with its .bss): **E140 / E141 86,496 B, J140 / J141 87,732 B**; room in
the code gap (`0x2037fc00 - __bss_end__`), main before RB / RB: **E140 3,768 / 2,592 B**, **J140 2,532 / 1,356 B**,
**E141 3,256 / 2,080 B**, **J141 2,532 / 1,356 B** (RB costs 1,176 B in each; without the two Thumb moves 2,576 B, more
than J140 had). RAM rule, RAMTEST, CARDFULL, tests/net, tests/scopewin and tests/runtime_rb pass on all four.
**LAUNCH.APP** with four more SETTINGS rows: image + bss 44,096 of 98,304 B. Test apps (never on a release card):
TXGT 1.5-2.4 KB each, MICLSTN 3.0 KB, TUNETST 2.3 KB, DVTEST 0.8 KB.

**2026-12-24, runtime release RA (API 34, branch work/rtra, docs/RUNTIME_RA.md):** room first: `digi.c` and `loader.c`
as Thumb-2 (MEMORY_MOVES.md). Then the NETSRV bind group (5 entries), UDP and server sockets in `net.c` (2,004 B, was
1,220), `scope_read` and the window service in `scopeal.c` (1,762 B, was 668), probes and service-table fields. Room in
the code gap (`0x2037fc00 - __bss_end__`), before / after Thumb-2 / after RA: **E140 2,044 / 6,292 / 3,808 B**,
**J140 800 / 5,036 / 2,572 B**, **E141 1,532 / 5,780 / 3,296 B**, **J141 800 / 5,036 / 2,572 B**. The tightest variant
is still J140 / J141, now with 2.5 KB. RAM rule, RAMTEST, CARDFULL, tests/net and tests/scopewin pass on all four.
**SCOPE3D.APP v2** (RADIO and WIDE sources): image + bss 80,207 of 81,920 B (1,713 left; v1 77,223, 4,697 left); the
sweep copy, the stitch bins and the raw copy (976 + 1,856 B) are in the heap, not the window.

**2026-12-22, app fixes from the manual screenshots (branch work/appfix; the B-ICAT runtime is not changed):**
FRANKEN2.APP details line (state first, whole fields only, the contact name drawn beside the call sign) and LAUNCH.APP
(Band plan row only on J firmware, no AUDMON tile when AUDMON is not on the card). Built with `build.sh`; the -PRJ
export trees build the same bytes.

| App | before (image + bss = total of 98,304 B) | after | change |
|---|---|---|---|
| FRANKEN2.APP (card: FRANKEN.APP) | 43,176 + 54,528 = **97,704** (600 B left); file 45,636 B | 43,296 + 54,536 = **97,832** (472 B left); file 45,776 B | +120 B code, +8 B bss (`L_info2`) |
| LAUNCH.APP | 24,632 + 17,000 = **41,632**; file 26,260 B | 25,124 + 17,036 = **42,160**; file 26,764 B | +492 B code, +36 B bss (row map) |

FRANKEN2 is now 472 B from its 96 KB window: the next feature there needs room made first.

**2026-12-23, CW noise characters (branch work/cwfix; B-BIT 2's CW receiver `apps/common/morse.h`, CWDX's selected
line and `cwdx_core.h` print guard):**

| App | before (image + bss = total of the window) | after | change |
|---|---|---|---|
| BBIT2.APP | 86,376 + 11,760 = **98,136** of 98,304 (168 B left); file 92,524 B | 86,448 + 11,760 = **98,208** (96 B left); file 92,604 B | +72 B code: the receiver's new dot / dash split, letter-gap tracker, mark-level hold and threshold floor (+~700 B) paid by `struct cw_rx` scalars first (short offsets, -208 B) and its per-mark step, AFC step, `cw__ld` and `cw_rx_set_hz` as Thumb-2 (`CW_COLD`, MEMORY_MOVES.md) |
| CWDX.APP | 47,356 + 11,572 = **58,928** of 81,920; file 48,836 B | 47,572 + 11,572 = **59,144**; file 49,080 B | +216 B code (the engine-copy choice `cdx_eng_shown`, the 66 WPM print guard) |
| CWDXSET.APP | 15,398; file 9,748 B | unchanged | |

Heaps unchanged: `struct cw_rx` grows 2,428 -> 2,476 B inside B-BIT 2's wave-1 receiver union, whose size is set by
`struct psk_rx` (3,648 B). No card files change. BBIT2 is now 96 B from its window: the next feature there needs room
made first.

**2026-12-23, CW 5 WPM trap after a tap (branch work/cwtrap; B-BIT 2's CW receiver `apps/common/morse.h`):**

| App | before (image + bss = total of the window) | after | change |
|---|---|---|---|
| BBIT2.APP | 86,448 + 11,760 = **98,208** of 98,304 (96 B left); file 92,604 B | 86,528 + 11,760 = **98,288** (16 B left); file 92,684 B | +80 B code: the retune reset in `cw_rx_set_hz` (+112 B, Thumb-2), the 12 WPM front-end cap and its debounce field in `cw__ld` (+48 B), the carrier check in `cw__mark` (+8 B); paid by regrouping `struct cw_rx` so the reset clears one range (the per-sample loop -28 B in `bbit_main`) and by `cw_rx_init` staying inlined in `rx_start` (-68 B; a first version that called `cw_rx_init` from `cw_rx_set_hz` made it an out-of-line copy and was 112 B over the window) |
| CWDX.APP, CWDXSET.APP | unchanged (morse.h's table only) | | |

Heaps unchanged: `struct cw_rx` grows 2,476 -> 2,484 B (`w0`, `deb`) inside the wave-1 receiver union, whose size is
set by `struct psk_rx` (3,648 B). No card files change. BBIT2 is now 16 B from its window: the next change there
needs room made first (candidates: ABOUT / QR, `about.h`, still ARM; the other wave-1 modem steps as Thumb-2).

**2026-12-24, SCOPE3D.APP (new; branch work/f8-scope3d; eight-features design F1 v1, audio source; no runtime change):**

| App | before | after | change |
|---|---|---|---|
| SCOPE3D.APP | (new) | 35,436 text + 4,279 rodata + 20 data + 37,488 bss = **77,223** of 81,920 B (4,697 B left); file 40,780 B; classic 12 KB stack | the own ftx_* core, the renderer (`horizon3d.h`), sweeps (`s3d_spec.h`), labels, panel; the decoder work in bss |
| SCOPE3D heap (t2exec=1) | (new) | **250,760** of 253,952 B: sweeps 31,636 + FFT 14,096 + channel 12,288 + 2 period buffers 192,736 | one period buffer (154,392 B) when the heap is smaller; under 154 KB: "needs t2exec=1" |
| LAUNCH.APP | 25,124 + 17,032 = 42,156 of 98,304; file 26,764 B | 25,160 + 17,032 = **42,192**; file 26,812 B | +36 B (catalogue row) |

Card: SCOPE3D.APP 40,780 B, SCOPE3D.BIC 2,492 B, SCOPE3D.CFG < 160 B (written only by its SAVE). Nothing moves in any
other app; no runtime change (v2, the radio's own sweep, needs `scope_read` in runtime release RA).

**2026-12-24, NIXIE v0.3, the MAP face (branch work/f8-mapscope; eight-features design F2 v1; no runtime change):**

| App | before (image + bss = total of 98,304 B) | after | change |
|---|---|---|---|
| NIXIE.APP | 21,560 + 5,520 = **27,080**; file 22,436 B | 39,732 + 5,844 = **45,576** (52,728 B left); file 41,144 B | +18.5 KB: the map renderer (`nixie_map.c` 4.9 KB, -O2), the Sun and own double maths (`nxsun.h`, `nxmath.h`), the log readers and the time bisection (`nxlog.h`), the MAP face's loop; `nixie.c` now -Os (it was -O2) |
| NIXIE heap | (none used) | `struct mapmem` **47,104** of 77,824 B: world map 24,576 + dots 1,024 x 20 = 20,480 + read buffer 2,048 | MAP off with a message if the heap is smaller |

The design estimated +6-8 KB of code; the double-precision Sun, the five log formats and the -O2 pixel loop came to
18.5 KB, which the 96 KB window holds easily. Card: `NIXWORLD.BIC` 10,268 B (tools/mkworld.py, Natural Earth 1:110m,
480 x 240 CLUT8 + RLE, decoded row by row while shading, never whole); NIXIE.CFG grows by three keys (`maphours`,
`mapmodes`, `utcoff`; the app's own save writes at most 717 B of the 1,023 its reader takes). The logs it reads are
not changed or moved. Nothing moves in any other app.
**2026-12-24, DTMF.APP and POTA.APP (new apps, branch work/f8-dtmfpota; the B-ICAT runtime is not changed).** Built
with Arm GNU Toolchain 13.3.rel1, both big-stack (20 KB) apps in the 96 KB window:

| App | image + bss = total of 98,304 B | heap | card files |
|---|---|---|---|
| DTMF.APP 1.0 | 17,844 + 13,924 = **31,768** (66,536 B left) | none | DTMF.APP, DTMF.BIC (2,578 B), DTMF.TXT (starter), DTMF.CFG (wizard, ~110 B), DTMF.KEY (user), DTMF.ACK (14 B) |
| POTA.APP 1.0 | 24,996 + 12,508 = **37,504** (60,800 B left) | 52,800 of 77,824 B (600 contacts x 88 B) | POTA.APP, POTA.BIC (2,128 B), POTA.CFG (~120 B); LOGS\POTALOG.ADI (~310 B per contact), LOGS\Pyymmddx.ADI exports, LOGS\POTAEXP.TXT |
| LAUNCH.APP | 25,124 + 17,036 = 42,160 -> 25,200 + 17,032 = **42,232** | | (two catalogue rows) |
| LAUNCH.APP (merge of the SCOPE3D and DTMF / POTA lanes, 2026-12-24) | 25,236 + 17,036 = **42,272** of 98,304; file 26,912 B | | three catalogue rows |
| LAUNCH.APP (after the MAIL merge, 2026-12-24) | 25,828 + 17,044 = **42,872** of 98,304; file 27532 B | | four catalogue rows, unread badge |

The design estimated a 12-14 KB classic-stack window for DTMF; it became a big-stack app (20 KB stack) so its full view
and ABOUT (QR code) can open, as POCSAG does. Runtime limits met on the way: B-ICAT's file service takes one folder
level under `LOGS` and names of 12 characters, so the POTA export cannot be `LOGS\POTA\<call>@<park>-<date>.adi`
(the design's name): 8.3 names plus the index file instead.

**2026-12-24, MAIL.APP (new; branch work/f8-mail; design docs/superpowers/specs/2026-12-24-eight-features-design.md F3 / F7 v1):**

| App | before | after | change |
|---|---|---|---|
| MAIL.APP (new) | - | 39,204 + 7,124 = **46,328** of 98,304 (51,976 B left); file 41,384 B | big-stack (20 KB), full screen; Thumb-2 -Os; BEAST's afsk1200.h / aprs_tx.h, ax25.h, mailstore.h, b2f.h, lzhuf.h, md5.h, osk.h, about.h; gfx through B-ICAT's table (API 26) |
| LAUNCH.APP | 25,124 + 17,036 = **42,160**; file 26,764 B | 25,716 + 17,044 = **42,760**; file 27,384 B | +592 B code, +8 B bss: the MAIL tile (catalogue row) and its unread badge (reads `LOGS\MAILNEW.TXT`) |
| BEAST.APP | unchanged, byte for byte | | `afsk1200.h` gained the `BM_MINFRAME` knob (default 18 as before; MAIL sets 17) |

MAIL's heap (77,824 B = 96 KB carve - 20 KB stack), `struct db` **68,424 B** (9,400 B left; a `_Static_assert` keeps
4 KB free):

| Part | Bytes | Note |
|---|---|---|
| union: AFSK receiver `struct bm_modem` (9 slicers) / Winlink session buffers | 34,020 | the session's buffers are LZHUF state 4,394 + plain message 16,384 (`UMAX`) + compressed 13,242 (`CMAX`); the receiver stops while a Winlink session runs and starts fresh after it |
| mail index `struct ms_store` (150 messages x 76 B) | 11,432 | `MS_MAX` 150; Mid, date, from, subject, folder, flags, offset, length |
| reader buffer | 6,144 | the first 6 KB of a message are shown |
| AX.25 link `struct ax25_link` | 4,288 | 8 x 256 B retransmission buffers + 2 KB send queue |
| terminal 48 x 60, monitor 40 x 78 (+ kinds) | 6,040 | |
| compose (To 64, Subject 64, text 2,048) | 2,188 | |
| Winlink session `struct wl_run` | 1,576 | B2F state, 512 B receive buffer |
| scratch 1,024, TX audio 512, frame 342, session log 9 x 64, classifier 200, counters | ~2,730 | |

Winlink limits that follow: a message of more than 16,384 B (plain) or 13,242 B (compressed) is left on the server
(answer `=`, "too big for MAIL"); MAIL never answers `-` for mail it did not get.

Card files (all in `\IC-705\Apps`; the runtime lets an app open only that folder and one level of `LOGS\`, and an app
cannot delete or rename, so the design's `MAIL\IN`, `MAIL\OUT`, `MAIL\SENT` folders became one log file):

| File | Size | Written |
|---|---|---|
| `LOGS\MAILA.DAT` / `LOGS\MAILB.DAT` | messages + change records; one is current, the other empty | each message received / composed (append), each read / delete / move (a 20-30 B record); copied into the twin when over half is deleted mail (and > 16 KB) |
| `LOGS\MAILNEW.TXT` | 3-5 B | the unread count, when it changes (for the launcher's badge) |
| `MAIL.CFG` | ~250 B (reader: 511) | SETUP > SAVE, connect (the BBS call) |
| `MAIL.KEY` | the user's own (reader: 79) | never by MAIL; the site wizard or the user |
| `MAIL.APP` 41,384 B, `MAIL.BIC` 2,318 B | | the release |

**2026-12-25, HOTSPOT.APP (new; branch work/hotspot; design docs/superpowers/specs/2026-12-24-eight-features-design.md F5 v1, listen only):**

| App | before | after | change |
|---|---|---|---|
| HOTSPOT.APP (new) | - | 21,924 + 13,460 = **35,384** of 98,304 (62,920 B left); file 23,440 B | big-stack (20 KB) for the full view, SETUP and ABOUT; Thumb-2 -Os; own m17ip.h, m17rx.h, own_c2dec.h (Codec 2 3200 decoder), view.h, about.h; gfx through B-ICAT's table (API 26); no t2exec needed |
| LAUNCH.APP | 25,828 + 17,044; file 27,532 B | 25,868 + 17,044; file 27,584 B | +40 B code: the HOTSPOT catalogue row (NET) |

HOTSPOT's memory is all bss (no heap use):

| Part | Bytes | Note |
|---|---|---|
| Codec 2 decoder `struct c2dec` | ~6,500 | 512-point FFT arrays (re, im, power, phase) + overlap |
| jitter buffer `struct mrx` | ~1,450 | 64 slots x 16 B payload + flags, two stream records (current, last) |
| link `struct m17_link`, counters, heard list (6), pending record | ~700 | |
| PCM frame 320 x 2 | 640 | one 40 ms frame (two Codec 2 frames) |
| FFT twiddles (own_c2dsp.h) | 1,028 | |
| settings, screen state, gfx surface | ~400 | |
| receive buffer (stack) | 1,500 | one datagram, on the app's stack in `hs_poll` |

Card files (`\IC-705\Apps`):

| File | Size | Written |
|---|---|---|
| `HOTSPOT.CFG` | ~120 B (reader: 255) | the site wizard, mkcard (call from mycall), SETUP > SAVE |
| `HOTSPOT.ACK` | 13 B | once, when the first-start notice is touched |
| `HOTSPOT.APP` 23,440 B, `HOTSPOT.BIC` 2,388 B | | the release |

Daily log: one line per link change and per stream heard (`M17 N0TEST -> M17-TST C 15.4 s, lost 2`).
**2026-12-25, SAT.APP, FOX.APP, SCOUT.APP and MORSE.APP (new apps, branch work/w1rx; the B-ICAT runtime is not
changed).** Built with Arm GNU Toolchain 13.3.rel1:

| App | image + bss = total | stack / heap | card files |
|---|---|---|---|
| SAT.APP 1.0 | 40,876 + 23,036 = **63,912** of 98,304 B (34,392 B left) | big stack 20 KB; no heap | SAT.APP (41 KB), SAT.BIC (1,892 B), SAT.CFG (wizard, ~60 B); TLE.TXT (yours, CelesTrak amateur group ~25 KB, read in 512 B pieces: any size), SATS.TXT (yours, ~30 B a line, 8 KB read at most) |
| FOX.APP 1.0 | 20,740 + 6,748 = **27,488** of 98,304 B (70,816 B left) | big stack 20 KB; no heap | FOX.APP (21 KB), FOX.BIC (1,987 B), FOX.CFG (~40 B); LOGS\FOXLOG.CSV ~60 B a reading: 216 KB an hour with log=1 |
| SCOUT.APP 1.0 | 42,536 + 36,552 = **79,088** of 81,920 B (2,832 B left) | classic 12 KB stack; t2exec heap: channel 12,288 B, decodes + call table ~4 KB, two FT8 period buffers 2 x 93,624 B | SCOUT.APP (43 KB), SCOUT.BIC (1,932 B), SCOUT.CFG (~30 B), SCOUT.TXT (yours, optional); decodes to the daily log and SPOTS.TXT (~60 B each), one activity line a visit |
| MORSE.APP 1.0 | 16,328 + 29,392 = **45,720** of 98,304 B (52,584 B left) | big stack 20 KB; no heap | MORSE.APP (17 KB), MORSE.BIC (1,622 B), MORSE.CFG (~120 B, written by the app); one score line a test in the daily log |
| LAUNCH.APP | file 27,532 -> 27,716 B, window **43,008** | | (four catalogue rows) |

Card total for the four apps with icons: about 130 KB, plus the user's TLE.TXT. SCOUT sits 2.8 KB from its window
(the shared FT8 core is most of it, as in SCOPE3D): the next SCOUT change needs room made first (candidates: its
drawing code is already Thumb-2; the heard list to the heap).

**2026-12-25, MAIL 1.1 (the answering mailbox), DTMF 1.1 (MQTT), apps/common/txguard.h (branch work/f8v2; the B-ICAT
runtime is not changed):**

| App | before | after | change |
|---|---|---|---|
| MAIL.APP 1.1 | 39,204 + 7,124 = **46,328**; file 41,384 B | 47,680 + 7,176 = **54,856** of 98,304 (43,448 B left); file 50,680 B | +8.5 KB code: pms.h (the mailbox, about 5.5 KB), txguard.h (about 0.9 KB), the arming, HALT and MONITOR's PMS switch; +52 B bss |
| DTMF.APP 1.1 | 17,844 + 13,924 = **31,768**; file 18,812 B | 21,280 + 14,608 = **35,888** of 98,304 (62,416 B left) | +3.4 KB code: mqtt311.h (about 1.6 KB), the mqtt= lines, the DTMF.CFG text keys; +684 B bss: the MQTT packet buffer 256 B, the password 64 B, DTMF.CFG read buffer 256 -> 512 B, the call |
| TXGT test apps (apps/txgtest, never on a card) | | 1.5-2.2 KB each | |

MAIL's heap, `struct db` **68,424 -> 72,836 B** of the 77,824 B heap (the `_Static_assert` keeps 4,096 B free, so
**892 B left** above that reserve). The mailbox costs 4,412 B (`struct pms`): its 2,048 B output FIFO, the 2,049 B body
of the message being left, line and subject buffers. Two things keep it that small (MEMORY_MOVES.md):
- it shares the one `struct ax25_link` (4,288 B) with LINK: they never run together;
- it borrows the reader's 6,144 B buffer as its work buffer.
A bigger mailbox (a larger FIFO, a second link) needs room taken from somewhere else first: the 150-message index
(11,432 B) or the monitor scroll-back.

Card files, new:

| File | Size | Written |
|---|---|---|
| `MAIL.CFG` | +2 keys (`pmstx=`, `pmsssid=`), about 290 B (reader: 511) | SETUP > SAVE, MONITOR's PMS ON / OFF |
| `LOGS\MAILA.DAT` | +1 message per `S` of a caller (at most 2 KB text + 300 B header, 20 per caller) | the mailbox |
| `LOGS\YYMMDD.TXT` | about 6-10 lines per mailbox session (B-ICAT's daily log) | the mailbox (`icap_decode_out`) |
| `DTMF.CFG` | +3 keys (`mqttka=`, `mqtt=`, `mqttuser=`), about 200 B (reader: 511, was 255) | the setup wizard |
| `DTMF.KEY` | +1 line (the MQTT password, at most 63 characters; reader: 159 B, was 63) | the user, on a PC |
| `DTMF.TXT` | lines may use `mqtt=` / `retain=` (same 255-byte line limit) | the user |

**2026-12-25, wave 1 logging lane: POTA/SOTA 1.1, CONTEST.APP 1.0, DXCLUS.APP 1.0 (branch work/w1log;
docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G26 / G27 / G30; no runtime change).** Arm GNU Toolchain 13.3.rel1, all
big-stack (20 KB), full screen (t2exec=1):

| App | before | after | heap | card files |
|---|---|---|---|---|
| POTA.APP 1.1 (SOTA in POTA, not a new app: the window had 60 KB free) | 24,996 + 12,508 = 37,504; file 26,524 B | 26,796 + 13,188 = **39,984** of 98,304 (58,320 B left); file 28,372 B | unchanged: 52,800 of 77,824 B (a summit reference fits the 12-byte reference field, `struct pl_qso` stays 88 B) | + `LOGS\Syymmddx.ADI` per summit and UTC day; POTA.CFG may hold 3 references (~140 B) |
| CONTEST.APP 1.0 (new) | - | 34,148 + 7,084 = **41,232** of 98,304 (57,072 B left); file 36,704 B | 72,000 of 77,824 B (900 contacts x 80 B; `_Static_assert`) | CONTEST.APP, CONTEST.BIC (2,472 B), CONTEST.CFG (wizard / SETUP, ~250 B, reader 1,023), CONTEST.STA (~110 B), `LOGS\CONTEST.ADI` (~330 B per contact, FIX / DEL add a record each), `LOGS\<kind><log>.LOG` (Cabrillo, ~85 B per contact) and `.ADI` |
| DXCLUS.APP 1.0 (new, `--cap tune`) | - | 22,544 + 10,440 = **32,984** of 98,304 (65,320 B left); file 24,024 B | none (the 64-spot store, 5,140 B, is window bss) | DXCLUS.APP, DXCLUS.BIC (2,434 B), DXCLUS.CFG (wizard / SETUP, ~120 B, reader 511); nothing written while it runs |
| LAUNCH.APP | 25,828 + 17,044 = 42,872; file 27,532 B | 25,908 + 17,044 = **42,952**; file 27,636 B | | the POTA/SOTA name, two catalogue rows |

Shared headers added: `apps/common/cabrillo.h` (Cabrillo 3.0 writer, ~1.5 KB Thumb in CONTEST), `apps/common/kvstr.h`
(table-driven settings, ~0.6 KB in each of CONTEST and DXCLUS). CONTEST includes POTA's `potalog.h` (bands, modes, the
ADIF writer / reader, the FT log reader); its unused parts (the pick-up seen table, 4.8 KB) are not linked.

**2026-12-25, BILLYSPT.APP (BillySpot, new; branch work/billyspot; design docs/superpowers/specs/2026-12-25-billyspot-design.md v1):**

| App | before | after | change |
|---|---|---|---|
| BILLYSPT.APP (new) | - | 68,060 + 25,116 = **93,176** of 98,304 (5,128 B left); file 72,624 B | big stack (20 KB); Thumb-2 -Os; FRANKEN's dv_rx / dv_tx / frame layers, the five gateways (net_hbp.h + sha256.h, net_ysf.h, net_p25.h, net_nxdn.h, net_m17.h on m17ip.h), spot_core.h, vox_imbe.h frame FEC (no vocoder), kvstr.h, txguard.h; `--cap tune` |
| LAUNCH.APP | 26,092 + 17,044 | 26,132 + 17,044; file +40 B | the BILLYSPOT catalogue row (NET+RF) |

The design estimated 50-56 KB of image; the real image is 68 KB (the DMR / P25 / NXDN / YSF / M17 frame layers with
their FEC and the five gateways inlined). There is room for small fixes only; TALK (v2) will need code moved to a
module (an encoder module, or the UI's SETUP table to an overlay).

Memory outside the window:

| Part | Where | Bytes | When |
|---|---|---|---|
| FRANKEN's receiver `struct dv_rx` | app heap (`icap_heap`, 96 KB minus the 20 KB stack) | 41,832 | only when the RF side is used (Bridge, Custom with a toggle on, or "show RF calls"); never in 705 only with rfshow=0 |
| SETUP form fields + values (74 x 16 + 74 x 48) | app heap, after the receiver | 4,736 | while SETUP is open |
| jitter queue (48 call units x 164 B) | bss (in `struct spot`) | 7,872 | always |
| voice module | module region (t2exec=1) | VOXIMBE.MOD (P25, M17) or AMBE2RX.MOD (DMR, NXDN, YSF DN; bring your own) | half view only; the full view owns the region |

Card files (`\IC-705\Apps`):

| File | Size | Written |
|---|---|---|
| `BILLYSPT.CFG` | ~700-900 B (reader: 2,559) | the site wizard, mkcard (705 only), SETUP > SAVE, PROFILE (the mode) |
| `BILLYSPT.KEY` | the user's own (reader: 511) | never by BillySpot; the site wizard or the user (passwords: never shown or logged) |
| `BILLYSPT.ACK` | 13 B | once, when the first-start notice is touched |
| `BILLYSPT.APP` 72,624 B, `BILLYSPT.BIC` 2,431 B | | the release |

Daily log: one line per link change, per call (`DMR NET>RF 3109999 -> 3100 4.2 s`, `... not sent: <reason>`), per
refusal (`NO TX: ...`) and per CW ID.

## NIXIE v0.4: local time from the position, HAM face (2026-12-25, branch work/w1add; gap G21)

| App | Before | After | Why |
|---|---|---|---|
| NIXIE.APP | 39,732 + 5,844 = **45,576**; file 41,144 B | 56,900 + 6,268 = **63,168** of 98,304 (35,136 B left; 62,416 before the MAP face's Moon marker, +752 B) | +16.4 KB code: the HAM face (`nixie_ham.c`, -Os), the Moon (`nxmoon.h`: position, phase, rise / set search), the half-size map (`nx_map_mini`, -O2), `tzgps.h` (table reader, POSIX rule evaluator, CRC-32), the per-minute time-zone lookup; +424 B bss: the table read buffer (256 B), the HAM face's `struct nx_face`, the tube cache |
| NIXIE heap | `struct mapmem` 47,104 of 77,824 B | unchanged | the time-zone table is read from the card a few dozen bytes a lookup (once a minute), never held |

Card: **`NIXTZ.BIN` 25,699 B** (new; tools/mktz.py: 1440 x 720 cells of 0.25 degree, 88 POSIX rules, identical rows
shared). NIXIE reads all of it once at the first lookup (CRC check, 256 B at a time), then about 40 B a minute.
Without it, local time is the hand-set offset as before. A 0.5 degree table would be ~11 KB but places zone lines up
to 55 km off; the card has room, so 0.25 degree was chosen. `NIXIE.CFG` grows by one key (`tz=`, ~8 B).

## WSPR 1.1: MarsChat receive (2026-12-25, branch work/w1add; gap G3)

| App | Before | After | Why |
|---|---|---|---|
| WSPR.APP | 38,516 + 55,644 = **94,160** of 98,304 | 41,168 + 56,032 = **97,200** of 98,304 (1,104 B left); file grows by ~2.7 KB | +2,652 B code: `marschat.h` (frame check, CRC-8, text, joining per station), the receiver hook (`WSPR_ALT_UNPACK`), the list / log lines; +388 B bss: `struct mc_mon` (4 stations x 64 characters) |

No heap change, no card files. WSPR is now 1.1 KB from its window: the next feature there needs room made first
(the app is -Os ARM; a Thumb-2 build of the UI would give several KB). Other users of `wspr_rx.h` (AUTOSET, the host
tools) do not define the hook and build byte-identical.

## FRANKEN2 2.4: per-mode receive filters (2026-12-25, branch work/w1add; gap G11)

| App | Before | After | Why |
|---|---|---|---|
| FRANKEN2.APP (card: FRANKEN.APP) | 44,752 + 52,848 = **97,600** of 98,304 (704 B left) | 45,232 + 52,896 = **98,128** (176 B left) | +480 B code (Thumb-2): five SETUP rows and keys (`rxcc`, `rxdg`, `rxnac`, `rxran`, `rxcan`, read by the form's own key loop: no new parser), `rx_want`, the per-call check in `heard_update`, the mute in `on_voice`, the `FILTERED` state; +48 B bss: the five fields (14 B) and two flags per mode in `struct heard` |

No heap change. Room was made by reusing the form's generic key loop and the hex / decimal readers already there
(nothing moved). FRANKEN2 is now 176 B from its window: the next feature there needs a room pass first (candidates:
the TH-D74 port's test strings, the D-STAR hand-off text).

## MAIL: FX.25 and IL2P (2026-12-25, branch work/w1add; gap G8)

| App | Before | After | Why |
|---|---|---|---|
| MAIL.APP | 39,204 + 7,124 = **46,328** of 98,304; file 41,384 B | 45,016 + 21,248 = **66,264** of 98,304 (32,040 B left); file 47,456 B | +5.8 KB code (Thumb-2 -Os): `rs8.h` (Reed-Solomon, Berlekamp-Massey / Chien / Forney), `fx25.h`, `il2p.h`, `mailfec.h` (the hook, de-duplication, transmit in the chosen format); +14.1 KB bss: one FX.25 receiver (~0.6 KB) and one IL2P receiver (~0.8 KB) per slicer (9), the GF tables (768 B), the transmit packet buffer (391 B) |
| MAIL heap | `struct db` 68,424 of 77,824 B | unchanged | the FEC receivers are in the window's bss, not the heap |
| BEAST.APP | unchanged, byte for byte | | `afsk1200.h` gained the `BM_RAW_HOOK` knob (undefined in BEAST) |

One receiver per slicer instead of one shared: with a shared one the first slicer to see a tag or sync word was
followed even when its gain did not suit the signal, and IL2P fell behind plain AX.25 in noise (24 of 30 frames where
plain got 30); per slicer it gets 30. MAIL.CFG grows by two keys (`fec=`, `il2pcrc=`, ~20 B).

**2026-12-25, MAIL 1.1 (mailbox, f8v2) + FX.25 / IL2P (w1add) merged:** MAIL.APP **53,508 + 21,308 = 74,816** of
98,304 (23,488 B left); file 56,752 B. Heap unchanged: `struct db` as MAIL 1.1 left it (72,836 of the 73,728 B its
`_Static_assert` allows, 4 KB reserve kept): the FX.25 / IL2P receivers are window bss, not heap. The mailbox's
answers and LINK's frames both go out through `link_tx` -> `mfec_tx`, so `fec=` applies to both.
**2026-12-25, wave 1 emulator fixes (branch work/w1emu; no runtime change).** The emulator check of SAT, FOX, SCOUT,
MORSE and DXCLUS (screen texts that ran into each other or off the screen, GPS time for FOX's log and SCOUT's slots,
DXCLUS's message expiry); Arm GNU Toolchain 13.3.rel1:

| App | before | after | file |
|---|---|---|---|
| SAT.APP 1.0 | 40,876 + 23,036 = 63,912 | 41,188 + 23,036 = **64,224** of 98,304 (34,080 B left) | 42,436 B |
| FOX.APP 1.0 | 20,740 + 6,748 = 27,488 | 21,096 + 6,744 = **27,840** of 98,304 (70,464 B left) | 22,188 B |
| SCOUT.APP 1.0 | 42,543 + 36,552 = 79,095 | 42,655 + 36,552 = **79,207** of 81,920 (2,713 B left) | 44,144 B |
| MORSE.APP 1.0 | 16,328 + 29,392 = 45,720 | 16,304 + 29,392 = **45,696** of 98,304 (52,608 B left) | 17,112 B |
| DXCLUS.APP 1.0 | 22,544 + 10,440 = 32,984 | 22,616 + 10,448 = **33,064** of 98,304 (65,240 B left) | 24,104 B |

Card files unchanged. `apps/common/txtfmt.h` gained `tf_wrap` / `tf_rest` (SAT's two-line message, ~0.1 KB).

## CWDX 1.1, CWDXSET 1.1, MORSE 1.1 (2026-12-25, branch work/cwpro; docs/research/CWKEY_PRO_COMPARISON.md)

| App | before (image + bss) | after (image + bss) | file |
|---|---|---|---|
| CWDX.APP 1.1 | 47,572 + 11,572 = 59,144 | 57,600 + 18,344 = **75,944** of 81,920 (5,976 B left) | 49,080 -> 59,776 B |
| CWDXSET.APP 1.1 | 9,250 + 6,148 = 15,398 | 9,496 + 6,288 = **15,784** of 98,304 | 9,748 -> 10,056 B |
| MORSE.APP 1.1 | 16,304 + 29,392 = 45,696 | 17,952 + 29,496 = **47,448** of 98,304 (50,856 B left) | 17,112 -> 18,892 B |

CWDX gained these pieces:

- **The call assistant** (`apps/common/cwcall.h`): ~3.3 KB of Thumb-2 code (`CC_FN`).
- **The pile-up tracker** (`apps/common/pileup.h`): ~0.7 KB of Thumb-2 code (`PU_FN`).
- **The call list reader** (`apps/common/scp.h`): ~1.6 KB of ARM code. `scp_has` is a tail call from the call
  assistant's callback, so it stays ARM: a Thumb-2 copy made linker veneers that the loader does not rebase.
- **The rest:** title, PILE line, alert and trust filter, ~1.6 KB. The word list adds ~1 KB of rodata.
- **bss +6.8 KB:** a `struct cc_lane` per signal, about 280 B per signal in `S[]` (24 signals), plus the tracker and list state.

**Heap.** If `MASTER.SCP` is on the card, its index (256 × 16 B = 4 KB) and a one-block cache (8 KB) go after
CWNN.BIN in the large heap: 134 + 12 = 146 KB of 248 KB.

**On the card.** `MASTER.SCP` is optional and copied there by the user. It is not shipped. Lists up to 256 blocks ×
8 KB (about 2 MB) can be read; the real list is about 0.3 MB. CWDX reads it once at the start and then reads one
block per lookup that misses the cache. On the host test, 3,053 lookups for 252 files needed 757 block reads.
CWDX.CFG gains 4 keys and stays under 300 bytes. MORSE.CFG gains 2 keys.
**2026-12-25, BI1BIF wave 1 rows (branch work/bfgap: G45 weather, G46 propagation, G48 late decodes, G49 SSTV
history, G56 broadcast list; no runtime change).** Arm GNU Toolchain 13.3.rel1:

| App | before | after | file | what |
|---|---|---|---|---|
| WX.APP 1.0 (new) | - | 43,448 + 26,952 = **70,400** of 98,304 (27,904 B left) | ~45 KB | weather (Open-Meteo over HTTP), PROP page: NIXIE's `nixie_map.c` linked as is (~9 KB code with `nxmath.h` / `nxsun.h`), 12,288 B bss for NIXWORLD.BIC, 6 KB answer buffer, 2 KB wwv.txt buffer |
| SWLIST.APP 1.0 (new) | - | 14,352 + 18,920 = **33,272** of 98,304 (65,032 B left) | ~15 KB | 200 shown entries x 48 B (9.6 KB) + a 4.8 KB read chunk in bss |
| DXCLUS.APP 1.1 | 22,616 + 10,448 = 33,064 | 25,528 + 10,448 = **35,976** of 98,304 (62,328 B left) | ~27 KB | PROP page, `propest.h`, SOLAR.TXT (+2,912 B code) |
| SSTV.APP 0.6 | 48,100 + 46,428 = 94,528 | 49,912 + 46,864 = **96,776** of 98,304 (**1,528 B left**) | ~51 KB | HIST page and SSTV.IDX (+1,812 code, +436 bss: the ten-line ring) |
| FT4.APP | 55,500 + 42,732 = 98,232 | 55,516 + 42,732 = **98,248** of 98,304 (**56 B left**) | | G48 late-start cut-off (+16 B) |
| LAUNCH.APP | 43,208 | 26,200 + 17,040 = 43,240 of 98,304 | | WX and SWLIST tiles |
| FT8, Q65, JT4 / PI4, AUTOSET | | byte-identical | | `autoseq.h` gained constants only |

Card files: `WX.CFG` (~250 B, the wizard's or WX's own writes), `WX.BIC` 1,772 B, `SWLIST.BIC` 2,050 B, `SOLAR.TXT`
(~30 B, written by WX or DXCLUS when the solar numbers change), `SSTV.IDX` (~45 B per picture received or sent,
appended), `SWLIST.CFG` (optional, < 60 B), `SWLIST.BIN` (EiBi season B26: 8,848 entries, 424,720 B; made by
`tools/mkswlist.py`, not committed). The WX PROP map reads NIXIE's NIXWORLD.BIC (10,268 B) when it is on the card.
WSPR, FRANKEN2 and SCOUT were not touched.

**2026-12-25, JT65 / JT9 (branch work/jtk, gap G4; no runtime change).** Arm GNU Toolchain 13.3.rel1, classic 8 KB
stack (80 KB window):

| App | before | after | file | what |
|---|---|---|---|---|
| JT65.APP 1.0 (new; with the false-decode checks of 2026-12-26) | - | 43,808 + 19,416 = **63,224** of 81,920 (18,696 B left) | 45,656 B | RS(63,12) + soft search (`rs63.h`), receiver (`jt65_rx.h`), JT4's panel / automation code |
| JT9.APP 1.0 (new) | - | 43,948 + 19,340 = **63,288** of 81,920 (18,632 B left) | 45,580 B | the same source with `-DJT_JT9` |
| AUTOSET.APP | 25,584 + 7,976 | 25,632 + 7,976 = 33,608 of 98,304 | 26,964 B | JT65 / JT9 in its app list (72-bit slots) |
| LAUNCH.APP | 26,200 + 17,040 | 26,264 + 17,040 = 43,304 of 98,304 | 28,112 B | JT65 and JT9 tiles |

Decoder heap (248 KB, `t2exec=1`): the receiver's work area 41,028 B at the top (periodogram 4096-point FFT, then the
sync dumps, then JT65's 63 x 64 tone energies), autoseq's station table 1 KB below it, the capture below that: 3 bits
per sample (JT65 52 s = 162,505 B, JT9 54 s = 168,755 B; 49 / 43 KB left). 4 bits would need 214,505 / 222,755 B and
does not fit beside this work area (a real-input FFT would halve it; the measured gain of 4 bits is ~0.1 dB). The
full-screen view's 112 KB heap is too small for either app: they say "needs t2exec=1 (decoder heap)".
Card files: `JT65.BIC` 2,114 B, `JT9.BIC` 2,289 B, `JT65.CFG` / `JT9.CFG` (the wizard's or AUTOSET's, < 800 B),
`JT65DEC.TXT` / `JT9DEC.TXT` (the newest ~2 KB of decodes, rewritten).

**2026-12-25, MAIL 1.2: KISS TNC over TCP (G53) and HF packet (G57)** (branch work/jtk; no runtime change):

| App | before | after | file | what |
|---|---|---|---|---|
| MAIL.APP 1.2 | 53,508 + 21,308 = 74,816 of 98,304 | 56,836 + 25,156 = **81,992** of 98,304 (16,312 B left) | 60,440 B | `kiss.h` + `mailkiss.h` (+3.3 KB code); bss +3.8 KB: the TNC state (4 queued frames x 340 B, 2,048 B of KISS bytes waiting for the PC, the KISS decoder 345 B); HF: BillyBEAST's existing 300 Bd settings, a few bytes |
| MAIL heap | `struct db` 72,836 of 73,728 B | unchanged | | nothing of the TNC in the heap (892 B left there) |

`MAIL.CFG` grows by four keys (`kiss=`, `kissport=`, `kisstx=`, `hf=`, ~40 B; worst case still inside the 511 B read).
BillyBEAST is unchanged: its HF 300 Bd modem (2026-12-03, d6a3de3) is the one MAIL now uses.
