# billytech.org install page: patcher, boot-loop gate, SD-card builder

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Owner's request (2026-12-18): "prepare billytech.org with an Icom image patcher that patches the user's own image in
their browser so it's fully legal on the user's system, with options of what to patch and what to install, similar
to Ferrite or Spark; plus the SD-card builder, so they pick what gets written to the card; plus a full RAM and flash
check and the flash A/B swapper as standard." Asked what the RAM / flash check meant: "pre build, to ensure the flash
doesn't boot loop".

Page: `https://billytech.org/ham/icom/ic705/install/` (site repo `<site>`:
`app/ham/icom/ic705/install/page.tsx`, `components/ic705/Installer.tsx`). Built locally; **deploy needs the owner's
OK** (`deploy/deploy.sh`), and the page shows the release's HOLD notice until `--no-hold`.

## Legal shape

* The site never holds Icom firmware. It serves the release's patch JSON (only our bytes: diff ops of our runtime,
  and the 567 boot-key bytes), the patcher (`installer/bicatpatch.js`) and the card files (own-code -PRJ line only).
* The user downloads `705E141.dat` / `705E140.dat` / `705J141.dat` / `705J140.dat` from Icom; the browser builds the
  firmware file in the tab (Web Worker). Nothing is uploaded. Each patch is pinned to the MD5 of one Icom file.
* Ferrite and Spark (both RT-950 Pro firmware) never ship vendor code either; neither uses clean-room wording, both
  say "independent, not affiliated". The page says the same about Icom, plus PolyForm Noncommercial, as is.

## Choices

| What | Options |
|---|---|
| Region | from the file's MD5 (E or J) |
| Firmware ("what to patch") | **B-ICAT** (the release patch: runtime + boot key) · **Icom 1.40 / 1.41 + boot key only** (`factorykey`: no main op, the frozen boot-key bootstrap section; made by `bicatpatch make` from the extracted official image, so the JSON holds only our 567 bytes) · **no firmware** (card only) |
| Standard, cannot be switched off | the A/B boot key, the flash check, the RAM check (below) |
| Card ("what to install") | catalogue in `tools/mksite_ic705.py` `APPS`: standard (launcher + art + LOGS, BACKUP), weak-signal (FT8 FT4 WSPR Q65 JT4 PI4 JS8), keyboard (B-BIT 2, CWDX with CWDXSET + CWNN.BIN, HELL), pictures (SSTV, its 5 cards, WEFAX), receive (NAVTEX POCSAG ACARS), voice (FreeDV), tools (SYSMON NIXIE). Shared files follow their apps (AUTOSET with the QSO modes, TXMEM with HELL / SSTV / B-BIT 2). BICAT.CFG is made from the release's file with call / locator / tx (same rule as the Windows SD writer). |
| Card output | **Write to SD card** (Chrome / Edge: File System Access API; every file read back and SHA-256 compared; BICAT.CFG / TXMEM.TXT kept if present, new ones as `.NEW`) or **Download .zip** (stored zip, any browser). The firmware file goes to `IC-705\705EBICT.dat` / `705EFKEY.dat` only after the backup tick. |

## The boot-loop check ("pre build")

`installer/bootcheck.js` runs on the BUILT file, in node on the owner's machine (`tools/mksite_ic705.py`, before a
release goes on the site) and in the browser (after the user's build, before Save / card). A file that fails any
check is not offered.

| Id | Group | Check | Rules out |
|---|---|---|---|
| F1 | flash | container opens (digest, vectors, A/B tag, P/U, fill), same size, header and trailer unchanged | a file Icom's updater refuses or misreads |
| F2 | flash | fixed region (resources, fonts, DSP) = the official file's | damage outside the main program |
| F3 | flash | boot block MD5 is Icom's `9f97d000` or the frozen boot-key `6057284e`, and the patch's | an unknown single-copy boot block (no start at all) |
| F4 | flash | A/B tag `SX4075 V0.10-000` in the boot block | the updater's legacy path writing slot A over the running firmware |
| F5 | flash | the new stream unpacks (independent decoder) to `output.main_md5`, ARM vectors | a program the loader can't unpack, or not the tested one |
| F6 | flash | 8 + P' within the 0x252000 slot | slot overflow |
| F7 | flash | whole-file MD5 = `output.md5` | anything else |
| R1 | RAM | `bicat`: a random-RAM emulator gate record for exactly this output MD5, result PASSED, 4 fills (3 random seeds + 0xFF), every fill pass. `factorykey`: main program = Icom's (MD5 equal) | the 2026-12-06 black-screen class (RAM the runtime uses but nothing clears) |
| K1 | A/B | boot block = the frozen boot-key block | no way back by key |

The gate records live in `release/site_gates.json` (output MD5, main MD5, date, per-fill pass/fail; no firmware
bytes). `tools/mksite_ic705.py --gate` runs `tools/gate_randomram.sh` where no PASSED record exists
(about 10 minutes per fill for E140; J140 boots far slower in the farm: `--gate-regions E` leaves J for later). A
choice without a record is listed on the page as "not offered" with the reason.

Tests: `tests/installer/test_bootcheck.py` (13 cases: good file; unknown boot block; tag changed; flipped byte;
resource byte; wrong main MD5; Icom block without key; bicat with a passing / missing / failed / short / foreign
gate record; factorykey whose main is not Icom's).

## Making the site data

    python3 tools/mksite_ic705.py <work>/repos-prj/bicat-release-PRJ/releases/PRJ-YYYYMMDD [--gate]
        [--no-hold] [--hold-fw E141,bicat-J141] [--keep-previous N]

It reads the official files in place, builds every choice into `<work>/emufarm/site_gate/<REL>/`, runs
the checks, deletes the built files, and writes `public/ic705-release/<REL>/` + `current.json` in the site. The
release is written into `.<REL>.staging` and moved into place only after every check and the private scan passed,
so a run that stops leaves the live folders as they were. Rollback (2026-12-24): the newest `--keep-previous`
(default 1) other release folders are kept, by release name (`made` is local time of whichever machine ran mksite,
so it does not order); older ones and folders that are not a release are removed. `releases.json` lists them:
`{"current", "made", "previous": [{"release", "made", "hold"}]}`. `current.json` stays the page's pointer, so an
older page or tool reads the site as before. Per-choice hold: `--hold-fw` names variants (both choices of it) or
choice ids; each firmware entry gets `"hold": true/false` (nothing held unless named), and `output_sha256` (the
tested file's SHA-256, for the card check). Stops if a release file is missing from the catalogue, if the release's `bicatpatch.js`
differs from `installer/bicatpatch.js`, on any private string (account name, paths, internal addresses) in a text
file, and on any `.dat` or file over 2 MiB. Then `npx next build` in the site, and the owner's deploy.

## FRANKEN-Verter (owner 2026-12-18)

"I want franken verter to ship with the site." Asked: voice **without AMBE+2** (DVSI patent until ~2028-05) and
transmit **behind tx=1** with a "not yet measured on the air" warning.

* `tools/mkrelease_prj.py` builds FRANKEN2 from franken-verter-PRJ (card name FRANKEN.APP), VOXIMBE.MOD only (the
  module build script is filtered to the VOXIMBE lines; the build stops on any `ambe` symbol in the module), the
  FRANKEN art and the starter FRNK.CFG from `tools/mkcard.py`. First release with it: PRJ-20261218.
* Catalogue: `franken` in the voice group, off by default; FRNK.CFG is a user file (kept, `.NEW` beside it) and gets
  `call=` from the page.
* Voice needs `t2exec=1`: the page offers "Module region on" as an advanced tick, off by default, marked as a
  development setting not yet proven on a real radio.
* The random-RAM gate starts FRANKEN as the second app (SYSMON + FRANKEN) when the card has it.

## BillyBEAST (owner 2026-12-18)

* BEAST is MIT (not the PRJ licence), so it is not in the PRJ release line. `mksite_ic705.py` builds it itself
  (`build_beast`): `git archive HEAD` of `apps/beast`, `apps/common/{inflate.h,app_api.h,app_start.S,app.ld}`,
  `bicat/sdk`, `bicat/gfx`, `tools/mkapp_own.py`, `art/radio/BEAST.BIC`, then `apps/beast/build.sh`. The build from
  HEAD is byte-identical to the committed BEAST.APP; the generator says so on every run.
* Since main 5a28847 (2026-12-18, owner) BEAST uses the own app glue (`app_api.h`, `app_start.S`, `app.ld`,
  `mkapp_own.py --cap tune`) instead of the ICAP SDK's `icap.h` / `icap_start.S` / `app.ld` / `mkapp.py`: 97 412
  bytes. `build_beast` stops if anything under `apps/beast` names the ICAP SDK. The site no longer credits SQ6EMM's
  glue for BEAST.
* Card files: BEAST.APP, BEAST.BIC, BEAST.CFG (`mksite_ic705.py beast_cfg()`: tools/cfgwrite.py at the wizard's start
  values; the wizard writes the user's own), BEASTDEV.TXT
  (aprs-deviceid, CC BY-SA 2.0, header names it), SYMBILLY.PAK (own), SYMAPRS.PAK + SYMAPRS.TXT (hessu/aprs-symbols,
  terms travel in the .TXT). About 0.8 MB. Map packs are not shipped (hundreds of MB per area).
* release.json app fields added for every app: `licence` (shown as a chip when it differs from the release's),
  `needs_t2` (BEAST: full screen, refused without t2exec; FRANKEN: voice) and `credits` (third-party data with links).
  The page warns under a ticked app that needs t2exec while the tick is off.
* Group "APRS, maps and navigation", off by default.

## What is flashed vs what goes on the card

The page states it three times, short: two boxes at the top (flashed: one .dat via Icom's Firmware Update; card:
everything in `IC-705\Apps\`, loaded from the card by B-ICAT, never flashed), the step headings ("2. What gets
flashed", "3. What goes on the SD card"), and a live summary above the write buttons listing the flashed file and the
apps on the card.

e2e (`tests/installer/e2e_site.py`) ticks BEAST, checks the MIT chip and credits, the t2exec warning appearing and
going away, the summary, BEAST's files in the zip, and `t2exec=1` in BICAT.CFG.

## Runtime credits per line (owner 2026-12-18)

The ABOUT screen inside the runtime used to credit SQ6EMM's decoder apps, MMDVM, mbelib and ft8_lib, which the
own-code line does not contain. `bicat/runtime/build.sh` takes `BICAT_LINE=prj` (set by `tools/mkrelease_prj.py`,
which also stops unless the built runtime carries the own-line text): the PRJ ABOUT lists the PRJ card and credits own
code plus "App format compatible with ICAP (SQ6EMM)". The default (`orig`) builds byte-identical to before (E140
61e3cf4c, J140 f286673c), so the original line keeps its third-party credits. First release with it: PRJ-20261218b.

## J140 B-ICAT gated (2026-12-19)

705J140_bicat_PRJ-20261218b (output MD5 ad575f81…) passed the random-RAM gate 4/4 (seed1, seed2, seed3, ff; SYSMON +
FRANKEN, zero faults). The four fills ran in parallel on emu1-4 (`qemu-system-arm-subJ`), one `gate_randomram.sh`
per fill (`--seeds N --no-ff`, and `--seeds "" ` for the 0xFF run), each on its own copy of the .dat so the work
folders (named after the input file and the second) don't collide: about 2 h wall time instead of ~3 h serial. The
record went into `release/site_gates.json` by hand with the same fields mksite writes, plus a `note`. All four
firmware choices are now offered.

## Icom 1.41 (2026-12-19, docs/F141.md)

The site and the release's own installer page offer B-ICAT and "Icom + boot key only" for all four Icom files:
705E140, 705J140, 705E141, 705J141.
- **mksite_ic705.py** works per variant: choice ids `bicat-E141`, `factorykey-J140`, ..., with new fields `fw` and
  `version`. It finds patches as `705[EJ]14[01]_bicat_*.json`, and `--gate-fw` limits which variants the gate may run.
- **Installer.tsx** offers the choices made for exactly the picked file (its MD5), not every choice of its region,
  and names the version everywhere. A file of another version is identified by Icom's header version
  (`BicatPatch.headerVersion`: 4.52 = 1.40, 4.61 = 1.41).
- **The release's own page** (installer/index.html) has the same rules; `mkinstaller.py` embeds `705?14?` patches.
- **mkrelease_prj.py** builds all four variants.
- `bootcheck.js` is unchanged: the boot block, A/B tag and container rules are the same in 1.41.

Tested 2026-12-19 on a scratch site and a scratch release, without touching the real site data:
- the patches came from `mkpatch_own.py`, with the same output MD5s as the gated 1.41 images;
- `e2e_site.py` passed bicat E141, bicat J141, factorykey E141 and bicat E140;
- `e2e_browser.py` passed E140, J140, E141 and J141 (file:// and http);
- `test_installer_js.py` passed on all four official files.

A real release still needs the 1.41 work committed on main: `mkrepos_prj.py` exports HEAD only.

Release PRJ-20261219 (2026-12-19, main e9de3f8) carries all four variants. Its 1.41 outputs were gated by hand in
parallel; the records went into `release/site_gates.json`. mksite_ic705.py staged the site data, and the local build
passed every e2e. **Deployed 2026-12-19** (owner: "Deploy"). The site folder also held another session's unapproved
blog post, so the deploy ran from a scratch copy with that post removed (LESSONS_LEARNED 2026-12-19). Live checks:
`e2e_site.py --url https://billytech.org --choice bicat` passed for E141, J141, E140 and J140; `e2e_maps.py` passed.

## Setup wizard (2026-12-21, docs/superpowers/specs/2026-12-21-site-setup-wizard-design.md)

The install page is a wizard of eight steps (`components/ic705/wizard/`, one file per step; `store.ts` holds the
state, `logic.ts` the pure rules (no React, no browser; node runs it), `card.ts` writes the card or the zip,
`cfgwrite.ts` the settings files). The plan's section "Spec points this plan does differently" lists where the page
differs from the spec, and why.

0. Back up first: BACKUP app, Icom's Save Setting, a flash read with a clip. Next waits for an answer on every line
   (a skip counts: an SD card without firmware needs no backup). The build in step 2 and the firmware on the card
   need more (`logic.ts fwBackupBlock`, since 2026-12-24): the BACKUP app done or "first install" (no B-ICAT on the
   radio yet, so no BACKUP app), Icom's Save Setting done (every radio can), the clip read done or knowingly
   skipped.
1. Your Icom file. 2. What gets flashed (choice, build, boot-loop check). 3. Your station: every `id` key of every
   file whose app is in the release (call sign, locator, DMR / YSF / P25 / NXDN IDs, APRS SSID, symbol, comment,
   home, APRS-IS passcode); only the ticked apps' fields hold back Next. D-STAR is set on the radio. The APRS SSID
   refuses a leading zero (`05`), and with BEAST ticked an SSID 1-15 is refused while BICAT `mycall` has a `/`
   (BEAST sends such a call without an SSID), and so is a `mycall` over 9 characters (BEAST keeps 9: beast.c
   `mycall[10]`; every other app keeps 11 or more, tests/cfgschema/test_schema.py test_mycall_readers). 4. Apps on the card. 5. Transmit and safety: `tx`, `txmax`, `txgain`,
   `t2exec` and every `auto` key of the ticked apps (the keys that make an app transmit by itself). While `tx=0`
   they are read-only at their start (off) values, and both writers write them so (`cfgschema.TX_GATE`, the schema's
   `tx_gate`; `cfgwrite.value` / `valueOf`); the user's own values stay in SETUP.JSON. 6. Every other key of the
   ticked apps, one section per file; a `run=` app that is not on the card holds back Next. 7. Review and write:
   what is flashed, what is on the card, every setting that differs from the code's default (an `auto` key at its
   start value is not listed), the passcode masked, a note that SETUP.JSON holds the passcode.
   "Write to SD card" and "Download as .zip" need every check of steps 0-6 clear (a SETUP.JSON loaded on step 7
   changes them; `logic.ts writeBlock`), and `card.ts` stops on the same checks.

The firmware file goes on the card only from a passed build of exactly the choice and the Icom file now picked
(`logic.ts fwReady`: the build's own choice id and input MD5): a build for another choice or file never goes on the
card. On a held release, or for a held choice, it also needs the hold notice ticked (`fwCardBlock`, `heldFw`).

## Safety steps (2026-12-24, publish/reports/patcher-safety-sweep.md section 3)

- **First install = Icom + boot key.** Step 2 asks "Has this radio had B-ICAT before?" (Next waits for it while an
  Icom file is loaded; `flashBlocker`). No (or not sure, or back on Icom's own file since): the default is the
  `factorykey` choice, with the reason (the first boot-key file rewrites the boot block, the one moment a power cut
  needs a programmer; later installs skip it). Yes: B-ICAT. A held or not-offered choice is never the default
  (`defaultChoice`); B-ICAT stays selectable.
- **Power rules on steps 2 and 7** (`PowerRules.tsx`): battery charged and DC on, hands off POWER, hold [YES] 1 s at
  "Start updating?", and a frozen radio: battery and DC out, then the boot key (never during the update).
- **Card check.** The build's SHA-256 is shown and must equal `output_sha256` when the release has one. "Write to SD
  card" reads the firmware file back after every write and shows PASS / FAIL (`cardCheck`); the zip path shows the
  SHA-256 and a `certutil` / `shasum` line. A small card freshly formatted in the radio is recommended.
- **Rollback.** A small link above the wizard opens a previous release from `releases.json` (`?release=NAME`, a full
  page load; `pickRelease` takes only a listed name). The previous release keeps its own scripts and patches.
- **Per-choice hold.** A held choice is marked "held", is not the default, and needs the same hold tick, shown in
  step 2 (`heldFw`).

Data: `tools/cfgschema.py` is the one list of every key of the 15 settings files (defaults and ranges from the C,
`tests/cfgschema/test_schema.py` parses the C and fails on a difference). `mksite_ic705.py` writes it as
`settings.json` next to `release.json`, which names it (`settings: {href, sha256}`); the page refuses to start
without it or with another hash. `user_files` is every settings file and `TXMEM.TXT`.

Files: `cfgwrite.ts` and `tools/cfgwrite.py` write the same bytes (`tests/cfgschema/test_twin.py`): a header line
`# <FILE> made by the billytech.org setup wizard <date>; see the manual` (not in LAUNCH.CFG and FREEDV.CFG, whose
readers cannot skip it), then every key in schema order, CRLF. Every file fits its reader with every key at its
longest value (`write: all` everywhere; `test_cfgwrite.py test_sizes`). `SETUP.JSON` (version, release, date,
firmware, apps, `{file: {key: value}}`) goes to `IC-705\Apps\`.

Load my settings (every step; from the card or a picked file): refuses a file over 256 KB and a SETUP.JSON of
another schema version; takes only the schema's own file names (`Object.hasOwn`: JSON.parse makes an own `__proto__`
key); drops and lists keys the schema no longer has; loads and lists values that no longer validate (their step
marks them) and lists apps the release does not have.

Keep my settings ("Write to SD card" only; the zip always holds fresh files): a user file already on the card is
kept and the new one goes beside it as `<name>.NEW`. The kept file gets the step-3 identity keys the user filled in
(a blank ID leaves the kept value) and every step-5 key, nothing else (`keep_values` / `keepValues`; step 7 lists the
keys per file). It works on the old file's bytes as latin1 (`keep_file` / `keepFile`; the page maps bytes by hand,
since `TextDecoder('latin1')` is windows-1252): a missing key goes right after the leading comment lines, before the
old body; every copy of a key is set, matched the way any reader takes it (leading spaces or tabs: cfg.c; either case
and spaces before `=`: digi4.c); lines end at CR LF, LF or a lone CR, and each keeps its own ending. A file whose
result would not read right is not kept: over the reader's limit, a key line past its own reader's window (JT4
`sub=`: digi4.c reads 511 B of the 767; schema `window`), or a lone CR where the reader ends lines at LF only (schema
`cr_eol`). Then the fresh file is written and the old one saved as `<name>.OLD` (`.OLD2` ... `.OLD99` when that
exists; never over an older one), and the log says so. Every file written, `.NEW` and `.OLD` too, is read back and
compared (SHA-256).

Release data: `release.json` `input_file` is each variant's own official file. `bicatpatch make` (Python and Go CLI)
records the input file it really read; before, every patch said `705E140.dat`. `mksite_ic705.py` refuses a patch that
names another file than its variant's (`input_file`, `test_cardtools.py test_site_input_file`).

Tests:
- `python3 tests/cfgschema/test_schema.py` (21; bounds the C does not state sit in its `SCHEMA_ONLY` table);
- `sweep_schema.py` (changes every schema value in turn, 713 changes; some test must fail on each);
- `test_cfgwrite.py` (20, with host builds of the C readers; keep my settings against each reader's line rules);
- `test_cardtools.py` (7);
- `test_twin.py --site SITE` (212 cases and the 35 refusal texts; node runs the .ts);
- `node tests/installer/t_wizard_logic.mjs SITE SETTINGS_JSON` (78 checks of `logic.ts` and `setup.ts`;
  SETTINGS_JSON from `python3 tools/cfgschema.py --json OUT`);
- `python3 -m pytest tests/publish/test_mksite_releases.py`
  (15: keep N previous releases by name, releases.json, current.json untouched, --hold-fw by variant or choice id);
- `tests/installer/e2e_site.py --www SITE/out [--release PREVIOUS]` (80 PASS lines since 2026-12-24; the test profile of `tests/cfgschema/profiles.py`:
  N0TEST, SSID 10, DMR ID 9990001, passcode 12345; every settings file byte for byte; the SETUP.JSON round trip;
  the step 0, step 6 and step 7 gates, tx=0 read-only, no stale firmware on the card).

Release PRJ-20261221b (from main 085155b, with the site's BEAST.APP and settings.json from `work/wizard`): the B-ICAT builds
of E140, E141, J140 and J141 passed the random-RAM gate (seeds 1, 2, 3 and the 0xFF fill; records in
`release/site_gates.json`).

Built in a copy of the site (`<work>/wt/wizard-site`, with node_modules linked); the site folder gets it
only at the end, with the owner's OK: other sessions deploy the site folder (LESSONS_LEARNED 2026-12-19).

## Windows: .CFG names refused (2026-12-27)

Chrome and Edge on Windows refuse `.CFG` names in the File System Access API ("Name is not allowed"): Chromium's
download_file_types list marks cfg DANGEROUS there. "Write to SD card" used to stop at BICAT.CFG with half a card. Now
`card.ts` looks up every name first (`logic.ts refusedNames`, no create) and stops with the card untouched; on Windows
step 7 has a note and the zip is the main button. A settings file on the card that cannot be read is no longer taken
for missing and written over. Deployed 2026-12-27. Test: `tests/installer/e2e_wincard.py` (a mock card that refuses the
names; not run on a real Windows PC). Run `e2e_site.py` with the tools of the commit the live release was made from:
a newer settings schema gives false "byte for byte" failures.
