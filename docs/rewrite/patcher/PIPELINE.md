# Own release-patch pipeline: `tools/make_image_own.py`, `tools/mkpatch_own.py`

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Until now a release went through three steps that import the reference patcher (SQ6EMM's `icom-custom-firmware`)
or the `ic705-ic9700-ic905-bring-your-own-firmware` decoder:

| Step | Old tool | Reference use |
|---|---|---|
| decoded stock main image `build/E140/main.application.bin` (read by `bicat/bind/gen_bind.py` in `bicat/runtime/build.sh` for the binding table, and by `make_image.py`) | made once with the third-party `ic705_decode.py` | decode the container |
| new main image + test `.dat` | `bicat/make_image.py` | `ic_rza1_repack.repack` (container rebuild), `ic705_decode.py` (re-decode check) |
| release patch JSON | `tools/mkpatch.py` | `icom_patch.extract` (decode), `ic_rza1_repack.repack` (output MD5), `icom_patch.py` (check) |

All three now run on our own patcher `tools/bicatpatch` (`BUILD.md`), standard library only:

| Step | Own tool | Command |
|---|---|---|
| decoded stock image | `bicatpatch extract` | `python3 -m bicatpatch extract 705E140.dat build/E140/main.application.bin` (with `tools/` on `PYTHONPATH`) |
| new main image + test `.dat` | `tools/make_image_own.py` | `make_image_own.py OUTDIR` (same as `make_image.py OUTDIR`) |
| release patch JSON | `tools/mkpatch_own.py` | `mkpatch_own.py RELEASE [--dat] [--image] [--out] [--api]` (same as `mkpatch.py`) |

The old tools were opened for this work (our own code), their imports into the reference were not followed: each
reference call was treated as "decode the container" or "rebuild the container / write a patch" and replaced by
`bicatpatch.open_container` + `decode_main`, `bicatpatch.repack` and `bicatpatch.make_patch`.

## `tools/make_image_own.py OUTDIR`

Same behaviour and outputs as `bicat/make_image.py`:

1. reads the official `705E140.dat` (`--dat`, default `<work>/firmware/705E140.dat`), checks the container
   (SPEC 10.1) and decodes the stock main image; refuses unless its MD5 is the official `62fbe39f...`;
2. appends `bicat/runtime/bicat.bin` (`--blob`; default: the repo the script is in) at `0x2036a000` (zero fill
   before it; must end before `0x2037fc00`);
3. writes the 15 hook words (the same sites and values as `make_image.py`, table `HOOKS`), each after checking
   the stock word it replaces;
4. writes `OUTDIR/bicat_main.bin`, rebuilds the container with `bicatpatch.repack` and writes
   `OUTDIR/705E140_bicat.TESTONLY.dat`; prints `repacked <size> md5 <md5>`;
5. reads that file back, checks it as an input container and decodes it; prints `re-decode check: identical`
   (the line `mkrelease.sh` looks for);
6. writes `OUTDIR/ic705_bicat_flash.bin` if the stock flash template exists (`--flash-template`, default
   `<tmp>/stock_flash.bin`), as before.

Differences from the old tool: paths default to the script's own repo (the old one hard-coded
`<work>/usb-debug-monitor`, so a worktree build read the main checkout's `bicat.bin`); the re-decode check
uses our own decoder instead of the third-party one (it is still a separate path: decoder of the written file vs
the encoder that made it); and it no longer writes the `decoded/` folder (`bicatpatch extract FILE main.bin --body
body.bin` gives the clear body for `mkflash.py`).

## `tools/mkpatch_own.py RELEASE`

Same command line, name, description (`IC-705 E 1.40 + B-ICAT runtime (API N), release RELEASE`; N from
`bicat/sdk/bicat.h` or `--api`), same ops (runs of differing bytes, runs closer than 16 bytes merged), same JSON
layout (one-space indent, no final newline). Checks after writing, exit status 1 if one fails:

1. the written patch applied by bicatpatch (Python) gives `output.md5`;
2. the Go implementation (`tools/bicatpatch/go`, built into a temp folder) gives the same file (`--go auto|yes|no`;
   auto = if `<work>/tools/go/bin/go` or `go` on `PATH` exists): two independent implementations of SPEC
   replace the old check with the reference's command line;
3. if `705E140_bicat.TESTONLY.dat` is next to `--image` (written by `make_image_own.py`), its MD5 equals
   `output.md5`.

Defaults (`--image <repo>/build/E140_bicat_emu/bicat_main.bin`, `--out <repo>/release/patches`) are the old ones,
taken relative to the script's repo.

## Acceptance (2026-12-06)

Each runtime was rebuilt from `git archive <release commit> bicat apps/common` in a scratch folder with
`STOCK_MAIN=<bicatpatch extract output>` and the same toolchain, then `make_image_own.py` and `mkpatch_own.py`
(`--api` from that commit's `bicat.h`). Release folder = `<work>/releases/<date>-<commit>/`, matched by its
`FIRMWARE/705E140_bicat.TESTONLY.dat` MD5.

| Release | Runtime commit (folder) | `bicat.bin` | New main image MD5 = patch `output.main_md5` | Output `.dat` MD5 = patch `output.md5` = release folder `.dat` | Patch JSON |
|---|---|---|---|---|---|
| 20261203b | `530d847` | 79 500 B, `24e1c93a...` | `7618bdb83775905a179c36549b012386` | `66985e9924373b8544f517b8d89baa1c` | byte-identical to `release/patches/705E140_bicat_20261203b.json` |
| 20261203c | `d6a3de3` | 79 528 B, `be179427...` | `cb78f9b83e040f08dc3fd570e40c5f8b` | `e537b0231fc02f24faa77c22edb936a3` | byte-identical |
| 20261204a | `bbb1cc0` | 79 528 B, `d9c565c2...` | `25273c8cdede0d3a99187737723c95b9` | `5d617c6b5ab2b60e463a06aa7a92f98b` | byte-identical |
| current main (own font) | `7495bae` | 79 528 B, `1f4f424d782722485d2c4a8a314cc302` | `4a91adea4a79c3feb74316f1582c551e` (3 638 952 B, packed 2 088 487) | **`c98027fb1c89132e437e1c55249083e3`** | 108 ops, 76 410 bytes (API 28; trial name `20261206own`, not committed) |

All three checks of `mkpatch_own.py` (Python apply, Go apply, image-build `.dat`) passed in every row. The stock
image made by `bicatpatch extract` has the same MD5 as the reference-decoded `build/E140/main.application.bin`
(`62fbe39f...`), so the binding tables of the runtime build are unchanged. Nothing derived from the official file
was kept: images, `.dat`s and trial patches were in the session scratchpad and deleted.

## What `tools/mkrelease.sh` needs to change (not edited here: another session uses it)

1. The stock image for the runtime build, once per machine (or when `build/E140/` is missing), instead of the
   third-party decoder:

        [ -f build/E140/main.application.bin ] || PYTHONPATH=tools python3 -m bicatpatch extract \
            <work>/firmware/705E140.dat build/E140/main.application.bin

2. Step 1, one line:

        (cd bicat && python3 make_image.py build/E140_bicat) > /tmp/mkrel_img.log 2>&1
     becomes
        (cd bicat && python3 ../tools/make_image_own.py build/E140_bicat) > /tmp/mkrel_img.log 2>&1

   (output folder, file names and the `re-decode check: identical` line are unchanged).

3. The patch (today run by hand after the release, `tools/mkpatch.py RELEASE`):

        python3 tools/mkpatch_own.py RELEASE --image bicat/build/E140_bicat/bicat_main.bin

   With `--image` pointing at the release build, check 3 also ties the patch to the release's `.dat`.

Elsewhere:
* `tools/mkrepos_prj.py`: `bicat-firmware-PRJ` can now export `tools/bicatpatch/**` (Python and Go),
  `tools/make_image_own.py`, `tools/mkpatch_own.py` and `tests/bicatpatch/**`; its `build_links` for `build/E140` can
  be documented as "made by `bicatpatch extract`".
* `tools/sdwriter/build.sh --public`: its error text says "run tools/mkpatch.py"; read `mkpatch_own.py`
  (`SDWRITER_SWITCH.md`).
* Still using the reference, outside the release path: `tools/emu_local.py` (`DECODER`, the emulator's decoded
  image), `tools/mkrepos.sh` (the original-line export copies SQ6EMM's licence and names his repository), and the old
  `bicat/make_image.py`, `tools/mkpatch.py`, `tools/verify_ic704_dump.py`. They can stay for the original line or be
  pointed at `bicatpatch extract` later.
