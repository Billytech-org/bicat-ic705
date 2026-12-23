# B-ICAT browser installer: `installer/`

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

One static page that makes the B-ICAT firmware file from the user's own official Icom file, in the browser, and
explains the whole install. It is the second install pathway next to the SD-card writer (`tools/sdwriter`, another
session's work, not touched here) and the `bicatpatch` command line. All three give the same file, byte for byte:
each checks the result against the `output.md5` the release patch carries.

Owner's direction (2026-12-08): where BI1BIF is ahead, pull ahead, and keep both pathways selectable. On install
BI1BIF is ahead with one browser page that converts the user's stock 1.40 file locally plus Icom's SD-card updater
(`docs/COMPETITIVE_BI1BIF.md`: section 3 "Install" row, section 5 "Install" row, section 7 item 3 "One-page
install", section 9 row 2, section 10 gap 3). None of BI1BIF's code was opened for this work; the facts above are the only input from them.

## What the user does

1. Opens `releases/<REL>/installer/index.html` (from the release folder on disk, from the downloaded repository,
   or later from GitHub Pages). It works offline; nothing is uploaded.
2. Picks `705E140.dat` (or `705J140.dat`). The page recognises the file by MD5 and picks the patch made for it.
3. The page applies the patch and runs every check; on success it offers the file as `705EBICT.dat`
   (`705JBICT.dat` for J), the same 8.3 name the SD-card writer uses (any `.dat` in `\IC-705\` is listed by
   Icom's updater: `docs/FIRMWARE_UPDATE_EMU.md`).
4. Downloads the app bundle (`BICAT-PRJ-apps-*.zip`, link with size and SHA-256) and follows the card layout.
5. Installs with Icom's SD-card Firmware Update, as the page describes.

The page also explains: backup first (BACKUP app once B-ICAT is installed; the clip guide for the first install),
Icom's update steps, the A/B slots and the boot key (hold POWER about 2.5 s at a cold power-on), the one-time
boot-block write and its power-loss risk (shown in red when the release's patch carries a `bootstrap` section,
i.e. the boot key), and the way back to Icom's firmware. Sources: `docs/rewrite/bootkey/DESIGN.md` (sections 1, 6,
7), `docs/rewrite/backup/DESIGN.md`, `docs/manual/BICAT_USER_MANUAL.md` 3r, `docs/FIRMWARE_UPDATE_EMU.md`,
`docs/incident/bench_guide/`. The release's HOLD notice is shown until `tools/mkinstaller.py --no-hold`.

## Messages (plain English, one per refusal class)

The page first identifies the file, then runs the patcher; nothing is offered to save unless every check passes.

| Case | Message (shortened) |
|---|---|
| MD5 matches a patch of the release | "Recognised: the official Icom 705E141.dat 1.41" (or 705E140.dat 1.40, ...) and the run |
| an IC-705 container of a known version the release has no patch for (header 4.52 = 1.40, 4.61 = 1.41; e.g. a 1.40 file and a 1.41-only release) | "This is Icom's IC-705 US/EU firmware 1.40. This release is made for 1.41 (...). Download one of those from Icom." |
| an IC-705 container, another MD5 (a changed copy, an unknown version) | "This is not the official Icom 705E141.dat: download it from Icom." plus the MD5s |
| a J (or E) container and the release has no patch for that region | "This is the IC-705 Japan firmware (705J). This release has no patch for it yet" |
| a zip (Icom ships the `.dat` zipped) | "This is a zip file. Unzip Icom's download first" |
| anything else | "This is not an IC-705 firmware file" |
| `CONTAINER` / `MAIN_MD5` | the file is damaged / not the 1.40 or 1.41 image the patch was made for: download again |
| `OP_RANGE`, `PATCHED_*`, `BOOTSTRAP_*`, `BAD_PATCH` | the patch is damaged or not for this file: nothing made |
| `SLOT_OVERFLOW` | the release is faulty, do not use it, report it |
| `OUTPUT_MD5` | the result is not the tested file, nothing offered; try another browser, report it |

The class and the technical detail (expected and found MD5) are shown under each message.

## Implementation choice: a JavaScript port, not Go compiled to WebAssembly

Both were allowed. Measured on 2026-12-08:

| | JavaScript port (`installer/bicatpatch.js`) | Go package as WebAssembly (`GOOS=js GOARCH=wasm`, Go 1.23.4, `-s -w`) |
|---|---|---|
| Size | 28 KB (9 KB gzip), plus nothing | 4.06 MB (1.11 MB gzip), plus Go's `wasm_exec.js` glue, which must match the Go version that built it |
| Loading from `file://` | a plain `<script>`: works | needs the `.wasm` bytes: `fetch()` / `instantiateStreaming` are blocked for `file://` in Chromium, so it would have to be base64-embedded (+33 %) |
| Same code in node for the vectors | yes, the same file | yes, through `wasm_exec_node.js` |
| Patch time, 705E140 (Chromium 9-10 s wall incl. MD5 and save; node about 2 s CPU) | measured | not measured (Go native is under 1 s) |
| Debuggable in the browser | yes, readable source | no |
| Risk | a second implementation to keep equal to Go/Python | none in logic, but the glue and the 1.1-4 MB download |

The JS port is **about 140 times smaller** and has no glue or version coupling, works from a double-clicked local
file, and is the same file node runs for the golden vectors. Its risk (a third implementation) is covered by the same
41 golden vectors and the shared unit tables the Python and Go versions pass. Hence the port.

`bicatpatch.js` follows `tools/bicatpatch/go` function by function (`openContainer`, `decode`, `encodeSteps`,
`parsePatch`, `applyOps`, `checkBootstrap`, `runSteps`), with these JavaScript-specific parts:

* **MD5** (RFC 1321) is our own: Web Crypto has no MD5. About 0.35 s for the 12 MB file in node.
* **JSON**: our own strict RFC 8259 parser. `JSON.parse` turns `3.0` and `3e0` into 3, so it cannot enforce "JSON
  integers only" (BUILD.md, "Patch file"); the parser keeps every number's source text. Objects have no prototype
  (a `"__proto__"` key is an ordinary member); a repeated key keeps the last value, as in Go and Python. The patch
  bytes are decoded with `TextDecoder('utf-8', {fatal: true})` (invalid UTF-8 = `BAD_PATCH`).
* **Numbers**: addresses saturate at 2^52 instead of Go's 2^62 (exact in a JS double; still above every image, so
  the class stays `OP_RANGE`).
* **Encoder**: the same `head[1 << 24]` / `link[n]` chains as Go (`Int32Array`, 64 MiB + 4 bytes per image byte),
  written as a generator that yields every 64 Ki positions so the page can draw progress without a Web Worker
  (workers from `file://` are not dependable). Peak memory of a run is about 130 MB (estimate from the buffers).
* **V per file**: the scrambler's initial value is taken from the header (sum of the version field `[4, 12)` mod
  256: `0x9B` for 705E140, `0xA0` for 705J140), as on branch `work/j140`. So a 705J140 patch works the day the
  release carries one; `release.js` simply lists it, and the page picks a patch by the file's MD5.
* **Compat** (copy ops, `bootstrap` section) is implemented too: every release since the boot key went on by
  default (2026-12-08) carries the frozen boot-key `bootstrap` section, and the page then shows the boot-block
  warning. `bicatpatch.js` gives the same output as Python and Go for such a patch (checked 2026-12-11: output MD5,
  patched bootstrap `6057284e...`).

## Files

| File | What |
|---|---|
| `installer/index.html` | the page (inline CSS and script; light and dark; phone width) |
| `installer/bicatpatch.js` | the patcher; a classic script (`window.BicatPatch`) and a CommonJS module |
| `installer/bicatpatch-cli.js` | `node bicatpatch-cli.js apply IN PATCH OUT [--report R]` (SPEC 13) and `parse PATCH` |
| `installer/release.js` | **generated** per release by `tools/mkinstaller.py` (not in the repository) |
| `tools/mkinstaller.py` | `mkinstaller.py releases/<REL> [--out DIR] [--no-hold] [--no-bootkey]`: copies the page and the patcher, writes `release.js`; refuses a patch without the frozen boot-key section (`--no-bootkey`: older releases) and always one whose section gives another block |
| `tests/installer/test_installer_js.py` | unit tests under node |
| `tests/installer/e2e_browser.py` | headless Chromium end-to-end test |

`release.js` sets `window.BICAT_RELEASE = {release, hold, bundle: {file, href, size, sha256}, patches: [JSON text,
...]}`. The patches are embedded as text (not fetched) because browsers block `fetch()` for `file://` pages; the
bundle is a relative link. Without `release.js` the page says it is the template and still accepts a patch file
under "Use another patch file (testers)".

## Packaging

`tools/mkrelease_prj.py` runs `tools/mkinstaller.py releases/<REL>` from the exported bicat-firmware-PRJ tree (so
the page passes the same provenance gate as everything else: `installer/**`, `tools/mkinstaller.py`,
`tests/installer/**` and this file are in `tools/mkrepos_prj.py`, the code files are "own" in
`docs/provenance.json`). Result: `releases/<REL>/installer/{index.html, bicatpatch.js, release.js}`, listed in
`SHA256SUMS`. The README's "What you need" points to it.

For GitHub Pages later: `tools/mkinstaller.py releases/<REL> --out docs` in bicat-release-PRJ gives a top-level
`docs/` copy whose bundle link (`../releases/<REL>/...zip`) stays relative.

The original line's bicat-firmware repository keeps sq6emm's web patcher page (third-party, MIT) unchanged.

## Tests (2026-12-08)

| Test | Command | Result |
|---|---|---|
| Golden vectors, JS patcher under node 22 | `python3 tests/golden/patcher/check.py --dat 705E140.dat --level all -j 6 --sq6emm-dir <sq6emm patches> --cmd 'node installer/bicatpatch-cli.js apply {input} {patch} {output} --report {report}'` | **41 PASS** of 41: 33/33 core, 8/8 compat; 35 s |
| Unit tests (bad-patch table 64 cases, MD5, encoder parity table 13 images, encoder = literal SPEC 6.3, limit, decode edges, scrambler for both V, identify, 705J140 round trip) | `BICATPATCH_DAT=... BICATPATCH_DAT_J=... python3 tests/installer/test_installer_js.py` | **8 OK** |
| 705J140 identity patch (no ops), JS vs the Go patcher of `work/j140` | both `apply` | output byte-identical (MD5 `5a1f881ea2c1148c3693b4ae656bff75`), all 25 report values equal |
| Browser end-to-end, headless Chromium (`/usr/bin/chromium`) over `file://` and `http://` | `python3 tests/installer/e2e_browser.py --release-dir .../PRJ-20261208 --dat 705E140.dat --wrong ...` | page result and the saved `705EBICT.dat` MD5 `98d4699115d8829acf759fa2d70f171f` = the release patch's `output.md5`, both modes; bundle link SHA-256 equal |
| Wrong files in the browser | `--wrong 705E132.dat 705_140.zip 705J140.dat random.bin` | each refused with its message, no Save button |
| Override patches in the browser | `--override j140-identity.json 705J140.dat --override sq6emm v14 705E140.dat` | `5a1f881e...` and `70af0dea...` (compat vector MD5); boot-block note shown only for the patch with a `bootstrap` section |

The official files are read in place; outputs are deleted after their MD5 is taken. Nothing derived from Icom's
firmware is committed.

## Limits

* Not tested in Firefox or Safari (headless Chromium only). The page uses only `File.arrayBuffer`, typed arrays,
  generators, `TextDecoder`, `Blob` URLs and `<a download>`.
* Phones: the run needs about 130 MB; a low-memory phone may fail with an out-of-memory message.
* The page cannot see the radio: the firmware version check (MENU > SET > Others > Information) is the user's.
