# Publication checklist

Prepared 2026-12-23 for release PRJ-20261223 from the development repository's main line at `86cd28f` (committed files
only, never a working tree), by `tools/mkrepo_public.py`. The public home is https://github.com/Billytech-org/bicat-ic705.

## Source and method

* **Own code only:** the -PRJ export (`tools/mkrepos_prj.py`): only files listed `own` in `docs/provenance.json`, then
  owner-approved own files the -PRJ repositories do not carry (BillyBEAST, the APRS symbol masters, the site data
  tools, the setup wizard's sources in `installer/site/`).
* **Fresh history:** one commit per publication, author and committer `B-ICAT contributors <noreply@invalid>`.
* **Scrubbed:** the owner's call sign became `N0CALL`; development paths became `<work>/`, `<site>/`, `~/`; build
  scripts take the toolchain from `PATH` and your own firmware file from `FW_DAT`.
* 974 files. Files with `#!` are committed `100755`, all others `100644`. No submodules.

## Must-fix items

| # | Item | How it is checked |
|---|---|---|
| C1 | No personal GitHub account anywhere | deny rule over every blob, path and commit message; removed from the tools, docs and the site |
| C2 | No owner call sign or ids | scrubbed to `N0CALL`; deny rule |
| C3 | No Icom firmware or anything decoded from it | file types, Icom's container magic, the MD5s of the official files and main images; the runtime build reads your own file |
| C4 | No AMBE / AMBE+2 | excluded by path; no `vambe_*` / `vox_ambe2*.h` outside `#if VOXOWN_AMBE2`; no AMBE symbol in any binary or build |
| C5 | No held journey chapter | the journey is not in this tree; deny rule on its names |
| C6 | No real calls or captures | golden captures and recordings excluded; every call-shaped token is a test call (`N0...`) or on the reviewed allow-list (`tools/publish_allow.json`) |
| C7 | No private paths, hosts, addresses or e-mail | scrub, deny rules, IPv4 and e-mail rules; the owner's private list (kept out of this repository) |
| C8 | Provenance | own files only; the data gate removed data that is not own; `docs/provenance.json` filtered to this tree |
| C9 | Licence | `LICENSE` is the TH-D74 Personal-Use text adapted to B-ICAT; the owner read the difference before publishing |
| C10 | Secrets | gitleaks over the full history and over the tree |

## Excluded, and why

- `**/*.APP`: 16 files
- `**/*.OVL`: 1 file
- `**/*.ogg`: 1 file
- `**/*.wav`: 1 file
- `*_PRIVATE*`: 2 files
- `*vox_ambe2*`: 3 files
- `apps/acars/test/data/**`: 1 file
- `apps/freedv2/FDV700C.BIN`: 1 file
- `bicat/gfx/test/preview_sheet.png`: 1 file
- `docs/PROVENANCE.md`: 1 file
- `docs/PUBLIC_RELEASE_PLAN.md`: 1 file
- `docs/REWRITE_PLAN.md`: 1 file
- `docs/manual/BICAT_USER_MANUAL.md`: 1 file
- `docs/rewrite/vocoder/**`: 21 files
- `tests/golden/**`: 28 files
- `tests/golden/vocoder/**`: 8 files
- `tools/vox_own/build.sh`: 1 file
- `tools/vox_own/check_fec.py`: 1 file
- `tools/vox_own/research/**`: 47 files
- `tools/vox_own/roundtrip.py`: 1 file
- `tools/vox_own/run_golden.py`: 1 file
- `tools/vox_own/score1.sh`: 1 file
- `tools/vox_own/summarize.py`: 1 file
- `tools/vox_own/vox_own.c`: 1 file
- `tools/vox_score.py`: 1 file

## Scan results

`tools/publish_scan.py` over every blob, path, author and commit message of this repository, gitleaks 8.30.1 over the history (`--log-opts=--all`) and over the tree (`dir`), the owner's private list (kept out of this repository, since it would republish what it searches for), printable strings of every binary, the text of every PDF and OCR of every picture:

    publish_scan: clean (binary 36, blobs 936, bytes 12509562, commits 1, files 972, image 344, text 556; 41 to review)

41 items were listed for review (OCR readings of emulator screenshots: N0CALL, clock and grid fragments); the owner reviewed them before publication.

## Build and tests from a fresh clone

Run in a fresh `git clone` of this repository with no Icom firmware in the environment (Arm GNU Toolchain 13.3.rel1):

* `sh build.sh apps`: every app and VOXIMBE.MOD built; no AMBE in FRANKEN2.APP or VOXIMBE.MOD.
* `sh test.sh`: test.sh: ALL PASSED
* Card files against the release the site serves (PRJ-20261223):
  * same 28: ACARS.APP AUTOSET.APP BACKUP.APP BBIT2.APP BEAST.APP CWDX.APP CWDXSET.APP FRANKEN.APP FREEDV.APP FT4.APP FT8.APP HELL.APP JS8.APP JT4.APP LAUNCH.APP NAV.OVL NAVTEX.APP NIXIE.APP PI4.APP POCSAG.APP Q65.APP SSTV.APP SYMAPRS.PAK SYMBILLY.PAK SYSMON.APP VOXIMBE.MOD WEFAX.APP WSPR.APP
  * differ 0: 
  * not built here 0: 
  * E140 build exit 0
  * E140 patch: same
  * J140 build exit 0
  * J140 patch: same
  * E141 build exit 0
  * E141 patch: same
  * J141 build exit 0
  * J141 patch: same
  * E140 log: bicatpatch (Python) check: OK; bicatpatch (Go) check: skipped (no Go toolchain); image build .dat check: OK; network service host test not run (needs the third-party SDK header)
  * J140 log: bicatpatch (Python) check: OK; bicatpatch (Go) check: skipped (no Go toolchain); image build .dat check: OK; network service host test not run (needs the third-party SDK header)
  * E141 log: bicatpatch (Python) check: OK; bicatpatch (Go) check: skipped (no Go toolchain); image build .dat check: OK; network service host test not run (needs the third-party SDK header)
  * J141 log: bicatpatch (Python) check: OK; bicatpatch (Go) check: skipped (no Go toolchain); image build .dat check: OK; network service host test not run (needs the third-party SDK header)

## Release assets

The GitHub Release `PRJ-20261223` carries these files, made by `tools/mkrelease_assets.py` from the site release and checked with `--check` (identical, SHA-256):

| File | SHA-256 |
|---|---|
| `705E140_bicat_PRJ-20261223.json` | `fb32843da00f8911...` |
| `705E140_factorykey_PRJ-20261223.json` | `d248b8b6a0e719f8...` |
| `705E141_bicat_PRJ-20261223.json` | `1d529adff9d54cb6...` |
| `705E141_factorykey_PRJ-20261223.json` | `69b256ca58cac997...` |
| `705J140_bicat_PRJ-20261223.json` | `3c909566816ad1c8...` |
| `705J140_factorykey_PRJ-20261223.json` | `56b94772b7d5f9f7...` |
| `705J141_bicat_PRJ-20261223.json` | `6ad5da31ac1d5b3d...` |
| `705J141_factorykey_PRJ-20261223.json` | `0f0fd01d8219fbda...` |
| `BICAT-apps-705-PRJ-20261223.zip` | `70c13faba314f609...` |
| `BICAT-defaults-705-PRJ-20261223.zip` | `5abf83669141c7a1...` |
| `SHA256SUMS` | `3bf2d73a81dab264...` |
| `bicatpatch.js` | `a9eab915a00f9cab...` |
| `bootcheck.js` | `556addc336f76279...` |
| `patch-worker.js` | `82a0e2c515ede9d7...` |
| `release.json` | `d4ba36eed1712c93...` |
| `settings.json` | `17c639821be4b094...` |

## Manuals

The Operating Manual and the Quick Start Guide are assets of the GitHub Release PRJ-20261223 and are on https://billytech.org/ham/icom/ic705/manuals/ (each PDF is larger than this tree's 1 MiB limit for binaries): `IC705_BICAT_QS.pdf` 14 pages, SHA-256 `d544fab7a2363590...`; `IC705_BICAT_OM.pdf` 140 pages, SHA-256 `78cbda3b9e02cf5e...`.

Not machine-checkable and therefore not certified: pictures the OCR could not read. The scan lists every picture it
read; the owner looked at the ones it listed for review.
