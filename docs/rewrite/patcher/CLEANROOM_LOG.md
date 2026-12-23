# Firmware patcher clean room: log (spec side)

What the spec side read and ran, and exactly what crossed to the build side. Rules: `docs/REWRITE_PLAN.md`
(spec side / build side). Purpose: the owner wants a patcher that is entirely his own code, so the SD writer can be
licensed and sold. The current patcher is SQ6EMM's MIT `icom-custom-firmware` command-line patcher; our Go port of it
is `tools/sdwriter/patch.go`.

## Session a4a45e82, spec-side agent, 2026-12-05

### Read

| What | Why | Notes |
|---|---|---|
| `docs/REWRITE_PLAN.md`, `docs/PUBLIC_RELEASE_PLAN.md` | the method and the release plan | |
| `<work>/icom-custom-firmware/icom_patch.py`, `icom_rza1_decode.py`, `ic_rza1_repack.py` (all of each) | the reference: what it checks, in which order, and every byte-level rule needed to reproduce its output | **third-party (MIT, SQ6EMM)**. Nothing of their code, names, comments or docstrings went into a hand-over file; see "Expression check" below |
| `<work>/icom-custom-firmware/README.md`, `releases.json` (head) | where its patch JSONs come from; his published 705E140 output MD5 | |
| `<work>/icom-custom-firmware/patches/705E140_20261119v14.json`, `705E140_20261113v1.json` | only their top-level members, op member names and counts (structure), and file MD5s | used as compat vectors (data); op contents not read |
| `release/patches/*.json` (ours) | structure, MD5s | all ten use byte ops only, no bootstrap section |
| `tools/mkpatch.py` (ours) | how our patches are made (SPEC 8.5) | it imports the reference's functions by name; the build side does not need it |
| `docs/FIRMWARE_UPDATE_EMU.md`, `LESSONS_LEARNED.md` (firmware entries), `docs/05_build-install-runbook.md`, `docs/04_risk-and-recovery.md` (layout table), `docs/PROVENANCE.md` (patcher rows), `tools/verify_ic704_dump.py`, `emulator/live/mkflash.py` (docstring, via grep) | our own research, to mark which facts are confirmed independently (SPEC section 14) | `verify_ic704_dump.py` is ours but imports a second third-party module (`ic705-ic9700-ic905-bring-your-own-firmware/ic705_decode.py`, not opened) |
| `tests/golden/README.md`, `tests/golden/check.py` (head), `docs/rewrite/vocoder/CLEANROOM_LOG.md` | house conventions for vectors and logs | |

**Not read:** `tools/sdwriter/patch.go` (not in this worktree; not needed), anything under
`<work>/ic705-ic9700-ic905-bring-your-own-firmware/`, SQ6EMM's web patcher (`docs/` of his repository),
the IC-9700 / IC-905 patches.

### Ran

* The reference command line `icom_patch.py` (unmodified) on the official file with every release patch, SQ6EMM's
  two 705E140 patches and the identity patch: output MD5s and sizes only; outputs in temp folders, deleted.
* The reference's functions, from a spec-side script, on the official file: container constants (S, K, V, D, P, U,
  slot end) and MD5s of the body, bootstrap, packed stream, image, fixed region. Hashes, lengths and yes/no
  comparisons only (for example "body 0x4F00..0x4F0F equals `SX4075 V0.10-000`", "decoding with a space-filled
  window gives the same image MD5": no). No firmware bytes were printed.
* `<work>/golden_build/patcher/ref_adapter.py` (spec side, new): drives the reference's functions in
  the step order of SPEC section 9 and prints the classes of section 11; writes the section-12 values.
* `<work>/golden_build/patcher/gen_vectors.py` (spec side, new): builds the cases and writes
  `tests/golden/patcher/vectors.json`.
* `<work>/golden_build/patcher/spec_validate.py` (spec side, new): a Core-level patcher written **from
  SPEC.md only**, to prove the document is complete. Results below. It was written by an agent who had read the
  reference, so it is not a clean-room product and is **not handed over**; it lives in `golden_build/`, which the
  build side must not open.
* `tests/golden/patcher/check.py` against both of those (results below).

Derived damaged inputs exist only inside temp folders while a case runs. Nothing derived from the official file
was written into the worktree or committed.

### Handed over (build side may read)

| Path | Content |
|---|---|
| `docs/rewrite/patcher/SPEC.md` | the functional specification, written from scratch in our own words and notation |
| `tests/golden/patcher/vectors.json` | MD5s, sizes, container constants, refusal classes, recipes |
| `tests/golden/patcher/check.py` | comparison harness, our own code: derives inputs from recipes, runs a command, compares MD5s and classes |
| `tests/golden/patcher/README.md` | how to use them |
| this log | |

### Results

* Reference (adapter) through `check.py`, all levels: **41 PASS, 0 FAIL** of 41.
* `spec_validate.py` (from SPEC.md only) through `check.py`, core level: **33 PASS, 0 FAIL** of 33, including every
  release output MD5 and the `identity` encoder vector; its reported intermediates (body, packed stream, domain
  MD5s) matched too. So SPEC.md carries every rule needed for byte-identical output.
* `check.py` against deliberately wrong candidates (`cp input output`; always "REFUSED CONTAINER"): FAILs as it
  should; temp folders removed.
* Every release output MD5 equals the `output.md5` in its patch; SQ6EMM's v14 output equals the MD5 in his README.

### Expression check (what might still carry the original's expression)

* **Patch JSON member names** (`load_address`, `image_size`, `input.md5`, `main_md5`, `ops`, `at`, `hex`,
  `copy_from`, `len`, `bootstrap`, `input_md5`, `output_md5`): these are the data interface. Our own
  `tools/mkpatch.py` writes them and every published patch uses them; a patcher that reads existing patches must
  use them. Kept, as interface.
* **The encoder rules of SPEC 6.3** are the reference's match-finding behaviour (3-byte keys, nearest-first
  candidate order, 256-candidate cut, one-step look-ahead). They must be reproduced exactly, or no output MD5
  matches. The spec states them as properties of the result (definitions of `Cand`, `len`, `Best`, and a parse rule),
  not as the reference's data structures or loop; the build side is free in how it finds matches. Still, this is the
  part of the spec closest to the original's design choices.
* **The scrambler formula** (SPEC 4.1) is necessarily the same mathematics as the reference's docstring. It is
  written with our own symbols, as an equation over file offsets; confirmed independently by the emulator flash
  comparison.
* **Okumura LZSS** is cited from the public LZSS.C (1989), not from the reference.
* **Refusal checks**: the order of SPEC section 9 follows the reference's order for the MD5 gates (input,
  image, patched image, output); the class names, the container checks of 10.1 and section 16 are ours.
* The 16-byte bootstrap tag at `0x4F00` and the rule "first non-0xFF byte after the stream ends the main slot" come
  from the reference's behaviour and our measurement; our own research confirms the tag's value and role but not its
  offset.

## Session a4a45e82 (build side), build-side agent, 2026-12-05

Worktree `<work>/wt/patcher`, branch `rewrite/patcher`. Details: `BUILD.md` next to this file.

### Read

| What | Why |
|---|---|
| `docs/REWRITE_AGENT_BRIEF.md`, this folder's `SPEC.md` and this log, `tests/golden/patcher/` (README, `vectors.json`, `check.py`) | the task, the specification, the vectors |
| `docs/FIRMWARE_UPDATE_EMU.md`, `docs/rewrite/LESSONS.md`, `docs/rewrite/mkmod.md`, `docs/provenance.json` | own research, house style, provenance format |
| `release/patches/*.json` (ours) | data: structure, and expectations for `make_patch` (byte-identical rebuild) |
| `tools/sdwriter/go.mod` | the SD writer's Go version only |

**Not opened:** `tools/sdwriter/patch.go`, `tools/mkpatch.py`, `bicat/make_image.py`, `tools/verify_ic704_dump.py`,
`<work>/icom-custom-firmware/`, `<work>/ic705-ic9700-ic905-bring-your-own-firmware/`,
`<work>/golden_build/`, any patcher on the internet. No web pages were fetched.

**Flag for the lead:** the eight compat vectors need SQ6EMM's two published patch JSONs, which exist only in
`<work>/icom-custom-firmware/patches/`. That folder's path was given to `check.py --sq6emm-dir`; the checker
opened the two files named in `vectors.json`, checked their MD5s and passed them to the candidate as opaque input.
The build side did not list, open, print or grep anything there. The session scratchpad also holds files of earlier
(spec-side and other) work in the same session folder; none was opened.

### Made

`tools/bicatpatch/` (Python package), `tools/bicatpatch/go/` (Go module `bicat/bicatpatch` + `cmd/bicatpatch`),
`tests/bicatpatch/` (tests, synthetic data generator, patch-form cases), `docs/rewrite/patcher/BUILD.md`.

### Results

* `check.py --level all`: Python **41 PASS** of 41, Go **41 PASS** of 41; every reported intermediate matched
  (14 per core accepted case, 15 per compat case).
* `make_patch` (both languages) rebuilds all ten `release/patches/*.json` byte for byte.
* The encoder equals a brute-force transcription of SPEC 6.3 on synthetic data; Python and Go agree on a shared
  parity table and on 64 patch-form cases.

**Lead decision (2026-12-06) on the compat vectors:** acceptable. SQ6EMM's two patch JSONs are input data handed
to the build side's tool by the checker, not code the build side read.

## Session a4a45e82 (build side, part 2), 2026-12-06: own release-patch pipeline

Task: `tools/make_image_own.py` and `tools/mkpatch_own.py` on bicatpatch (`PIPELINE.md`), and the steps for the SD
writer (`SDWRITER_SWITCH.md`).

### Read (in addition to part 1)

| What | Why | Notes |
|---|---|---|
| `bicat/make_image.py`, `tools/mkpatch.py` (all of each) | our own tools to be replaced; allowed by the lead for this task | their imports into the reference (`ic_rza1_repack`, `icom_patch`, `ic705_decode.py`) were **not** followed: each call was read only as "decode the container" / "rebuild the container" / "check with a patcher" |
| `tools/mkrelease.sh`, `bicat/runtime/build.sh`, `bicat/bind/gen_bind.py` (imports only), `tools/mkrepos_prj.py` (file lists), `tools/emu_local.py` and `tools/mkrepos.sh` (grep for reference paths) | where the pipeline uses the reference | |
| main checkout `tools/sdwriter/`: file listing, `git status`, and the uncommitted `main.go` / `build.sh` diffs (lines about the patch only) | the four names `main.go` takes from `patch.go`, and how `build.sh --public` ships the patch | read-only; **`patch.go` and `patch_test.go` not opened**; nothing changed there |
| release folders `<work>/releases/*/BUILD.TXT` headers; MD5s of their `.dat`s | which runtime commit made which release | hashes only |

### Ran

* `bicatpatch extract` on the official file into the scratchpad: MD5 equals the reference-decoded
  `build/E140/main.application.bin` of the main checkout (`62fbe39f...`; hashes only).
* The runtime built from `git archive` of `530d847`, `d6a3de3`, `bbb1cc0` and main `7495bae`; then the two new tools.
  All three releases reproduce (image MD5, `.dat` MD5, patch JSON byte for byte); see `PIPELINE.md`.
* A scratch copy of the SD writer's own files (without `patch.go` / `patch_test.go`) with the adapter of
  `SDWRITER_SWITCH.md`: builds for linux and windows, applies 20261204a to the tested MD5. Deleted afterwards.

All images, `.dat`s, runtime builds and trial patches were in the session scratchpad and deleted.
