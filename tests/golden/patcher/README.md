# Golden vectors: firmware patcher (705E140)

Spec side, 2026-12-05, for the clean-room patcher rewrite (`docs/rewrite/patcher/SPEC.md`, log
`docs/rewrite/patcher/CLEANROOM_LOG.md`). Build-side agents may read everything in this folder.

**No firmware is here.** The official `705E140.dat` and every decoded or patched image are Icom's. This folder holds
MD5s, sizes, refusal classes and *recipes* (how to derive a damaged input or a modified patch from the user's own
official file and a release patch). `check.py` derives those files in a temp folder while a case runs, then deletes
them; it prints MD5s and sizes only.

| File | What |
|---|---|
| `vectors.json` | 41 vectors: 13 accepted cases with output MD5 / size and the intermediate values of SPEC section 12; 28 refusals with their class |
| `check.py` | runs a candidate patcher over the vectors and compares (data only, no patcher code) |

## How the vectors were made

The current patcher of the SD builder (third-party, MIT, unmodified) was run on the official file
(`2c9c1d7f3fc80ef173e01d841cd1248a`, 12 279 020 bytes) through a spec-side adapter that follows the step order of
SPEC section 9 and prints the classes of section 11. Every accepted case was also confirmed with that patcher's own
command line (same MD5). Every release output MD5 equals the `output.md5` inside its patch file; `rel-20261128a` and
`rel-20261203c` are the files that went through Icom's own updater in the emulator (`docs/FIRMWARE_UPDATE_EMU.md`).
A second, independent implementation written only from SPEC.md (spec side, not handed over) reproduced every
core-level vector, which shows that SPEC.md is complete.

## Accepted cases

| Vector | Level | Patch MD5 | Patched image MD5 / length | Packed length P' | Output MD5 |
|---|---|---|---|---|---|
| `rel-20261128a` | core | `2a67097971f8458b6ddf874ee49c83bd` | `4bc3a1a280b273cad8c8c9a7f4537a4d` / 3622272 | 2075891 | `2255cbe1d99118c95b6f53cb3c6885b8` |
| `rel-20261128b` | core | `df33832b6a5e3e69c81331496ba51975` | `0c24707ea8c39b5a94c9c8874461fea8` / 3623892 | 2077028 | `9cdd6b2ad7af6ce9f3000f1fd7553193` |
| `rel-20261129a` | core | `bcd5275b2f32a1c5c7a4cdd7177d086b` | `a56bac3b4d5d5324e5ddaeaacd78ef3b` / 3624068 | 2077154 | `f1030827ea6979f5dc171d7e140a42ac` |
| `rel-20261129b` | core | `69af4daab689729ebe4b1def601c3243` | `cf5662fdf58efd8bf8812b3ec6b5c96d` / 3629208 | 2080902 | `461e6853f9bc20822e790a5354d2751c` |
| `rel-20261129c` | core | `1068e9ab7f49068a95a78f389c0634c1` | `3c5f80373a2b60da35d73281d56937b1` / 3630084 | 2081430 | `e74ebb3d695cef828a8a7cf0715f3cd7` |
| `rel-20261202a` | core | `e9009faa90efbf67de7b26573b99a9e5` | `03251fab28d4fc1d49a378260d67eb73` / 3639216 | 2088320 | `5b473d63036d4ee41084c651c09e6eae` |
| `rel-20261203a` | core | `c6d7713d50ec3b458bf679654782e6b0` | `70279f000f01105a8e70dbed97899bed` / 3639268 | 2088368 | `a3c629f439826d15a2b5a344f960e6cd` |
| `rel-20261203b` | core | `0652c6af2e3afc50f84ad36b6e889156` | `7618bdb83775905a179c36549b012386` / 3638924 | 2088856 | `66985e9924373b8544f517b8d89baa1c` |
| `rel-20261203c` | core | `bff001829796732d5c3f86d696d154d6` | `cb78f9b83e040f08dc3fd570e40c5f8b` / 3638952 | 2088900 | `e537b0231fc02f24faa77c22edb936a3` |
| `rel-20261204a` | core | `21e3cf7a22f01a602ab73a193c0d39c7` | `25273c8cdede0d3a99187737723c95b9` / 3638952 | 2088885 | `5d617c6b5ab2b60e463a06aa7a92f98b` |
| `identity` | core | (inline, no ops) | `62fbe39f29bcf0b3cc341b861912047d` / 3558876 | 2033048 | `3fa7ef7ba63479555e7bf4f7121fcb87` |
| `sq6emm-v14` | compat | `1514b74b8357ab9da99beee693cf4657` | `290c76af32ecc54c23aa0b9a0aa797a3` / 3648512 | 2073379 | `70af0dea75a3b6cc3c555cbe35d21c36` |
| `sq6emm-v1` | compat | `de511f2d8f409aec8562593cc48d3af2` | `9b6e3ece0b92845de10f6a17dab9a41f` / 3629056 | 2058080 | `1a4577ca926089198bcdf63155ac7410` |

Every output is 12 279 020 bytes. `identity` re-compresses the official image unchanged: it tests the encoder of
SPEC 6.3 on its own, and is the first vector to get right. The official file's own values (S, K, V, D, P, U, the
body / bootstrap / packed-stream / fixed-region MD5s) are in `vectors.json` → `container`.

The two `sq6emm-*` vectors are SQ6EMM's published 705E140 releases (`patches/` folder of his public
`icom-custom-firmware` repository): the only patches with copy ops and a bootstrap section. They are compat level;
pass the folder with `--sq6emm-dir`, or they are skipped. Only their MD5 is pinned here.

## Refusals

Recipes refer to the official file (offsets are file offsets) and to the newest release patch (`rel-20261204a`),
or for compat cases to `sq6emm-v14`. "Gate bypassed" means the derived patch names the damaged file's own MD5 as
`input.md5`, so that the container checks behind the input check are exercised.

| Vector | Level | Case | Expected class |
|---|---|---|---|
| `in-truncated` | core | official file minus its last 4096 bytes | `INPUT_MD5` |
| `in-byte` | core | one bit flipped inside the domain (file offset 0x100000) | `INPUT_MD5` |
| `in-appended` | core | one zero byte appended | `INPUT_MD5` |
| `in-empty` | core | empty file | `INPUT_MD5` |
| `gate-domain-byte` | core | bit flip in the domain, gate bypassed: the digest no longer verifies | `CONTAINER` |
| `gate-digest-byte` | core | bit flip in the stored digest, gate bypassed | `CONTAINER` |
| `gate-bootstrap-byte` | core | bit flip in the bootstrap part of the domain (file offset 0x2000), gate bypassed | `CONTAINER` |
| `gate-truncated-domain` | core | file cut to 0x800000 bytes, gate bypassed | `CONTAINER` |
| `gate-trailer-byte` | core | bit flip in the trailer, gate bypassed: carried into the output | `OUTPUT_MD5` |
| `gate-header-byte` | core | bit flip in the clear header (offset 0x10), gate bypassed | `OUTPUT_MD5` or `CONTAINER` |
| `gate-truncated-trailer` | core | file cut 1000 bytes after the digest, gate bypassed | `OUTPUT_MD5` or `CONTAINER` |
| `patch-main-md5` | core | patch made for another original image (`input.main_md5` differs) | `MAIN_MD5` |
| `patch-op-byte` | core | one bit of an op's bytes changed | `PATCHED_MAIN_MD5` |
| `patch-output-main-md5` | core | `output.main_md5` differs | `PATCHED_MAIN_MD5` |
| `patch-output-md5` | core | `output.md5` differs, all other checks pass | `OUTPUT_MD5` |
| `patch-op-past-end` | core | op running one byte past `image_size` | `OP_RANGE` |
| `patch-op-below-base` | core | op below `load_address` | `OP_RANGE` |
| `patch-slot-overflow` | core | 1 000 000 incompressible bytes written at +0x100000, image MD5 consistent | `SLOT_OVERFLOW` |
| `patch-missing-ops` | core | no `ops` member | `BAD_PATCH` |
| `patch-odd-hex` | core | an op with an odd number of hex digits | `BAD_PATCH` |
| `patch-not-json` | core | patch file is not JSON | `BAD_PATCH` |
| `patch-no-input-md5` | core | no `input.md5` | `BAD_PATCH` |
| `copy-outside` | compat | `copy_from` reaching past the end of the official image | `OP_RANGE` |
| `boot-input-md5` | compat | `bootstrap.input_md5` differs | `BOOTSTRAP_MD5` |
| `boot-op-byte` | compat | one bit of a bootstrap op changed | `PATCHED_BOOTSTRAP_MD5` |
| `boot-op-range` | compat | bootstrap op past 0x10000 | `OP_RANGE` |
| `boot-tag` | compat | bootstrap op changing the A/B tag at 0x4F00, bootstrap MD5s consistent | `BOOTSTRAP_INVALID` |
| `boot-vectors` | compat | bootstrap op breaking the ARM vectors at 0, bootstrap MD5s consistent | `BOOTSTRAP_INVALID` |

Where two classes are allowed, the reference gives `OUTPUT_MD5`; SPEC 10.1 lets an implementation check the header
and the size itself and refuse earlier with `CONTAINER`.

Seeded bytes (`append_seeded_op`): SHA-256 of the seed's UTF-8 bytes followed by a 4-byte big-endian counter
(0, 1, 2, ...), concatenated and cut to the length.

## Running the checker

    python3 tests/golden/patcher/check.py --dat /path/to/705E140.dat \
        --cmd 'your_patcher {patch} {input} {output} --report {report}' [--level core] [-j 8]

The candidate command follows SPEC section 13: exit 0 with the output written, or a non-zero exit, no output file
and a line `REFUSED <CLASS>`. `{report}` is optional; if the candidate writes a JSON object there with any names of
SPEC section 12, they are compared too (`intermediates_matched` in `--json` results). The checker refuses to start
if `--dat` is not the official file. `--list` prints the vectors; `--only ID,ID` runs some.

Pass = every selected vector PASS (SKIP is allowed for compat vectors without `--sq6emm-dir`). For the product,
**core** must pass completely; **compat** is required only if the SD writer is to apply third-party patches.

Run time with the reference: about 25 s per accepted case (the compressor dominates); with `-j 8` the whole set
takes about 4 minutes.
