# Own firmware patcher: `tools/bicatpatch/` (Python) and `tools/bicatpatch/go/` (Go)

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

Build side of the clean-room patcher rewrite (`docs/REWRITE_PLAN.md`). Written from `SPEC.md` (next to this file),
the golden vectors in `tests/golden/patcher/`, our own research (`docs/FIRMWARE_UPDATE_EMU.md`) and our release patch
JSONs as data. The SD builder's current patcher (`tools/sdwriter/patch.go`, a port of SQ6EMM's MIT patcher) and every
other patcher were **not** opened; see "Clean room" below.

## Result

| Implementation | `check.py --level all` (41 vectors) | Time for the whole set (`-j 8`) | One patch |
|---|---|---|---|
| Python package `tools/bicatpatch/` (stdlib only, Python 3) | **41 PASS** (13 accepted byte-exact, 28 refusals right class); all 14 (core) / 15 (compat) reported intermediates match | 45 s | about 14 s |
| Go package `bicat/bicatpatch` + `cmd/bicatpatch` (Go 1.23, stdlib only) | **41 PASS**, same intermediates | 4 s | under 1 s |

Beyond the vectors (`tests/bicatpatch/`, `go test`):
* `make_patch` / `MakePatch` rebuilds **all ten** `release/patches/*.json` **byte for byte** from the official file
  and the patched image (ops, MD5s, member order, formatting), in both languages;
* the encoder equals a literal transcription of SPEC 6.3 (slow brute-force `Cand` / `Best` / parse in the test) on
  synthetic data, including dense 2-symbol data whose candidate chains are far longer than 256;
* Python and Go give the same stream on a shared table of 13 synthetic images (0 .. 300 000 bytes, edge lengths
  0-4, 17-21), and decode it back;
* 64 patch-form cases (`tests/bicatpatch/bad_patches.json`) give the same answer in both languages.

Commands (the official file is the user's own copy; nothing derived from it is kept):

    # Python
    python3 tests/golden/patcher/check.py --dat <work>/firmware/705E140.dat --level all -j 8 \
      --sq6emm-dir <folder with SQ6EMM's two published 705E140 patch JSONs> \
      --cmd 'env PYTHONPATH=<work>/wt/patcher/tools python3 -m bicatpatch apply {input} {patch} {output} --report {report}'
    BICATPATCH_DAT=<work>/firmware/705E140.dat python3 tests/bicatpatch/test_bicatpatch.py
    # Go
    cd tools/bicatpatch/go && go build -o /tmp/bicatpatch ./cmd/bicatpatch && BICATPATCH_DAT=... go test ./...
    python3 tests/golden/patcher/check.py ... --cmd '/tmp/bicatpatch apply {input} {patch} {output} --report {report}'

## Command line (both implementations)

    bicatpatch apply IN.dat PATCH.json OUT.dat [--report R.json]   # SPEC 13; writes OUT.dat atomically or nothing
    bicatpatch verify FILE.dat [--patch PATCH.json]               # 10.1 checks; with a patch: dry run (input) or
                                                                  # output.md5 + output.main_md5 check (output)
    bicatpatch info FILE.dat [--json]                             # section-12 in_* values, P, U, image MD5
    bicatpatch make OFFICIAL.dat NEW_IMAGE.bin OUT.json [--name N] [--description D]
    python3 -m bicatpatch extract OFFICIAL.dat MAIN.bin [--body BODY.bin]   # Python only: build input (PIPELINE.md)

Python: `python3 -m bicatpatch ...` with `tools/` on `PYTHONPATH`. Exit status 0 ok, 1 refused (`REFUSED <CLASS>`
on stdout, message on stderr), 2 usage, 3 I/O error. Only MD5s, sizes and offsets are printed.

## Design and SPEC map

| Part | Python | Go | SPEC |
|---|---|---|---|
| Refusal classes | `errors.py` (`Refusal.cls`) | `errors.go` (`*Refusal`, `.Class`) | 11.1 |
| Container constants, split, checks | `container.py` `open_container` | `container.go` `OpenContainer` | 3, 5, 10.1 |
| Scrambler | `scramble`, `descramble` | `Scramble`, `Descramble` | 4.1, 4.2 |
| LZSS decoder | `lzss.decode` | `Decode` | 6.1, 6.2 |
| LZSS encoder | `lzss.encode` | `Encode` | 6.3 |
| Patch JSON form checks | `patchfile.parse_patch` | `ParsePatch` | 8.1, 8.2, 8.4, 11.4, 16.1-16.4 |
| Ops | `patchfile.apply_ops` | `ApplyOps` | 8.3, 8.4 |
| Steps 1-11 in order | `process.run` | `Run`, `RunPatch` | 9 |
| Bootstrap check | `process.check_bootstrap` | `CheckBootstrap` | 10.3 |
| Rebuild | `container.rebuild` | `(*Container).Rebuild` | 10.2 |
| Atomic write | `process.write_atomic` | `WriteAtomic` | 11.3 |
| Report | dict, names of section 12 | `*Report` (ordered) | 12, 13 |
| Make a patch | `makepatch.make_patch`, `diff_ops`, `dumps` | `MakePatch`, `DiffOps`, `(*MadePatch).JSON` | 8.5 |
| Container for a new image, no patch (release build) | `process.repack` | (not needed) | 10.1, 10.3, 6.3, 10.2 |
| CLI | `__main__.py` | `cmd/bicatpatch/main.go` | 13 |

### Scrambler (SPEC 4)

Descrambling is a plain loop: the feedback is the previous *clear* byte, so it is sequential (Python 1.7 s for the
domain). Scrambling knows every clear byte, so the Python version builds the keystream `(p[n-1] + n - K) mod 256` at
once: the shifted body is split into the 256 residue classes of `n mod 256`, each class is mapped by one
`bytes.translate` table (add a constant), and the result is XORed with the body as two big integers (0.3 s). Go does
both in a simple loop.

### Decoder (SPEC 6.2)

The window is not kept as a separate array: window position `q`, read after `k` image bytes, is image byte
`k - d` with `d = (0xFEE + k - q) mod 4096` taken in 1..4096; a negative index is a byte never written, which is
0x00 (SPEC 6.2: the official stream reads 5 of those). Non-overlapping references are slice copies. Decoding stops at
the U-th byte even inside a reference or a group, and refuses a stream that runs past P.

### Encoder (SPEC 6.3)

The rules are what fixes the output MD5, so the code follows the definitions closely:

* positions are put in per-key candidate lists **as the parse passes them**, so when `Best(i, i)` and the look-ahead
  `Best(i+1, i)` are computed, the lists hold exactly the positions `< i`; nothing has to be filtered by `r`;
* a list is walked from its newest entry: decreasing `j`, stop after 256 entries of that key or at `i - j > 4095`;
* a candidate replaces the current best only if **strictly longer**, which gives "nearest first" among equal
  lengths; the walk stops early at `min(18, N - i)`;
* the parse: literal if `l < 3`, or if `l >= 3`, `i + 1 < N` and the look-ahead is strictly longer; otherwise a
  reference; reference bytes from `o = (0xFEE + bytes produced so far) mod 4096`, `q = (o - d) mod 4096`.

Python keeps a `dict` of key bytes to position lists; the inner test first compares the one byte that would make the
candidate longer, then the prefix as a slice (C speed). Go keeps `head[1<<24]` (newest position + 1 per 24-bit key)
and `link[n]` (previous position of the same key): exact keys, so every chain entry counts toward the 256. With a
`limit` the encoder gives up as soon as the stream is longer than the slot allows (SLOT_OVERFLOW without compressing
the rest).

### Patch file (SPEC 8, step 1)

Every member of section 8 is checked for presence, type and form before the input is read. Integers are JSON
integers only (no fraction, no exponent, no booleans). `at` / `copy_from` match `(0x|0X)?[0-9A-Fa-f]+` and nothing
else; `hex` matches pairs of hex digits (empty allowed); the MD5s are 32 hex digits, either case, compared in lower
case. An op needs exactly one of `hex` and `copy_from`; a copy op needs `len`. Unknown members are ignored. NaN /
Infinity, trailing data after the object and invalid UTF-8 are not JSON.

Checks this implementation adds (SPEC 10.1 and 11.4 allow it), identical in both languages:

| Check | Class |
|---|---|
| `load_address` (main and bootstrap) within 0 .. 0xFFFFFFFF (addresses of this CPU are 32-bit) | `BAD_PATCH` |
| `image_size` (main and bootstrap) and a copy op's `len` at most 16 MiB; patch file at most 64 MiB | `BAD_PATCH` |
| the main header's U at most 16 MiB | `CONTAINER` |

An `at` / `copy_from` larger than any image is not malformed: it is `OP_RANGE` at step 6 (Go saturates such values
at 2^62 so the arithmetic cannot overflow; the class is the same as Python's).

### Process (SPEC 9)

Steps 1-11 run in memory in the order of the table; the first failure raises/returns the refusal and nothing is
written. A bootstrap section's `image_size` other than 0x10000 is applied as given (8.3 rule 1) and then refused as
`BOOTSTRAP_INVALID` by step 9 (unless its MD5 check at step 8 refuses first). Step 12 writes a temp file in the
output's folder, fsyncs and renames it; on any error the temp file is removed. A file already present under the
output name is left untouched on a refusal (SPEC 11.3, "replaced only on success").

Not a refusal class: an unreadable or missing **input** file is an I/O error (exit 3, `ERROR ...`). An unreadable
patch file is `BAD_PATCH` (SPEC 11.1). The `gate-header-byte` and `gate-truncated-trailer` vectors give
`OUTPUT_MD5`: no header or size checks beyond SPEC 10.1 were added.

### Making a patch (SPEC 8.5)

`make_patch(original, new_image)` compares `new_image` with the official image zero-extended (or cut) to its length.
One byte op per run of differing bytes; two runs separated by **fewer than 16** equal bytes are merged (a gap of 15
or 16 reproduces all ten release patches, 17 does not; 16 is the reading of "closer than 16 bytes"). It fills the
four MD5s; `output.md5` comes from one full run of the patch process. `original` is the official `.dat` (usual) or the
decoded official image plus `container=` the `.dat`. `dumps()` / `JSON()` writes the release layout: members in the
order `name, description, load_address, image_size, input{file, md5, main_md5}, output{md5, main_md5}, ops`,
one-space indent, ASCII with `\uXXXX` escapes, no final newline.

## Using the Go package from the SD writer (API only)

Module `bicat/bicatpatch` (no dependencies). From `tools/sdwriter/go.mod`:
`require bicat/bicatpatch v0.0.0` + `replace bicat/bicatpatch => ../bicatpatch/go`.

| Need | Call |
|---|---|
| Patch files on disk, atomic output | `res, err := bicatpatch.ApplyFile(datPath, patchPath, outPath, rep)` |
| In memory (bytes in, bytes out) | `res, err := bicatpatch.Run(patchJSON, datBytes, rep)` → `res.Output` (12 279 020 bytes) |
| Parse first (show name / description, check MD5 before reading the 12 MB file) | `p, err := bicatpatch.ParsePatch(b)`; `p.Name`, `p.Description`, `p.InputFile`, `p.InputMD5`, `p.OutputMD5`; then `bicatpatch.RunPatch(p, datBytes, rep)` |
| Refusal class for the UI | `if r := bicatpatch.AsRefusal(err); r != nil { r.Class /* "INPUT_MD5", ... */; r.Message }`; `nil` = I/O error |
| Class constants | `bicatpatch.BadPatch, InputMD5, ContainerBad, MainMD5, OpRange, PatchedMainMD5, BootstrapMD5, PatchedBootstrapMD5, BootstrapInvalid, SlotOverflow, OutputMD5` |
| Diagnostics | `rep := bicatpatch.NewReport()` (may be `nil`); `rep.Get("output_md5")`, `rep.Keys()`, `json.Marshal(rep)` |
| Check a file the user picked | `bicatpatch.Info(datBytes, rep)` → `(*Container, image, error)`; refusal class `CONTAINER` |
| Write a file atomically | `bicatpatch.WriteAtomic(path, data)` |

Messages: `INPUT_MD5`'s message already says to download the official file from Icom (SPEC 11.2). The call is
synchronous; one patch takes under a second and about 150 MB peak resident memory (measured; the 64 MB key table is touched sparsely
and allocated lazily by the OS). For a progress bar the SD writer can simply run it in a goroutine.

## Clean room

* **Read:** `SPEC.md`, `CLEANROOM_LOG.md`, `tests/golden/patcher/` (README, `vectors.json`, `check.py`),
  `docs/FIRMWARE_UPDATE_EMU.md`, `docs/REWRITE_AGENT_BRIEF.md`, `docs/rewrite/LESSONS.md`, `docs/provenance.json`
  (format and the patcher rows), `docs/rewrite/mkmod.md` (house style), `release/patches/*.json` (data; used as test
  expectations for `make_patch`), `tools/sdwriter/go.mod` (Go version only).
* **Not opened:** `tools/sdwriter/patch.go` (not even present in this worktree), `tools/mkpatch.py`,
  `bicat/make_image.py`, `tools/verify_ic704_dump.py`, anything under `<work>/icom-custom-firmware/`,
  `<work>/ic705-ic9700-ic905-bring-your-own-firmware/`, `<work>/golden_build/`, and no patcher
  from the internet. No web lookups were needed: Okumura's LZSS layout and the MD5 (RFC 1321) are as SPEC states them,
  MD5 is the language's standard library.
* **The compat vectors.** `check.py` needs SQ6EMM's two published 705E140 patch JSONs (`--sq6emm-dir`); they exist
  only in `<work>/icom-custom-firmware/patches/`. The build side never listed, opened, printed or grepped
  that folder: its path was passed to `check.py`, which opens the two files named in `vectors.json`, checks their MD5s
  and hands them to the candidate as an opaque input in a temp folder. They are data (patch JSONs, no code). This is
  the one place where the forbidden tree was touched, by the checker, and it is flagged for the lead.
* **Where the code may resemble the original:** the encoder's tie rules (SPEC 6.3) and the step order (SPEC 9) are
  fixed by the spec and the MD5s; any conforming implementation has them. The data structures (Python key-to-list
  dict, Go head/link arrays over exact 24-bit keys), the window-free decoder, the vectorised scrambler, the patch
  checks and the names are this side's own. The JSON member names are the data interface (SPEC 8, CLEANROOM_LOG).
  The release patch layout (`dumps`) was matched to our own release files, not to any tool.
* **Firmware:** the official file was read in place, read-only. Outputs went to the session scratchpad and were
  deleted; only MD5s and sizes were printed. Nothing derived from it is in the worktree.
