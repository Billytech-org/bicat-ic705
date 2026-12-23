# IC-705 firmware container and patch process: functional specification

Document: B-ICAT / PATCHER-SPEC, revision 1, 2026-12-05. Spec side of the clean-room patcher rewrite
(`docs/REWRITE_PLAN.md`; log: `CLEANROOM_LOG.md` next to this file). Owner: Billy G. Alexander.

This document defines, at the level of file formats and observable behaviour, how the B-ICAT SD builder turns the
user's own official Icom `705E140.dat` and a B-ICAT patch file into the patched firmware file. A build-side engineer
implements the patcher from this document and the golden vectors in `tests/golden/patcher/` alone. It contains no
program code. Where a description reads like an algorithm, it defines a result, not a way of computing it: any
implementation that produces the same bytes conforms.

## 1. Scope and conformance

1.1 The patcher takes three inputs: a container file (the official `.dat`), a patch file (JSON, section 8) and an
output location. It produces one output container or a refusal (section 11). Nothing else is written.

1.2 Supported input: the IC-705 E firmware 1.40 container, MD5 `2c9c1d7f3fc80ef173e01d841cd1248a`, 12 279 020 bytes,
and (revision 2) the IC-705 J firmware 1.40 container `705J140.dat`, MD5 `b605171288db4a74e0992a8f2afcb1c3`,
12 259 086 bytes: the same layout and constants except V (4.2), P / U and the image (docs/J140.md).
Every patch names the MD5 of the input it was made for (section 8), so the patcher never processes any other file.
The constants in section 3 are those of this file; section 15 says how they would be found for another release.

1.3 Two conformance levels:

| Level | Needed for | Covers |
|---|---|---|
| **Core** | every B-ICAT release patch (`release/patches/*.json`, made by `tools/mkpatch.py`) | byte-literal operations on the main image; all checks; full rebuild |
| **Compat** | patches in the same JSON format made by others (two published third-party 705E140 patches are in the vectors) | in addition: copy operations, and a bootstrap section (section 8.4) |

1.4 Requirement words: **shall** = required for conformance; **should** = recommended; **may** = allowed.

1.5 The output must be **byte-identical** to the file the patch's author tested (the patch carries its MD5). This
makes the compressor's choices part of the format (section 6.3): a different but valid compressed stream is a
valid firmware file, but it is refused as `OUTPUT_MD5`.

## 2. Notation

* Offsets and lengths are in bytes; `0x` prefixes hexadecimal. `[a, b)` is the half-open range a .. b-1.
* "u32" is an unsigned 32-bit little-endian integer.
* `x mod 256` is the non-negative remainder; `⊕` is bitwise exclusive or of two bytes.
* MD5 is RFC 1321; "the MD5 of" a byte range means the 16-byte digest of exactly those bytes; in JSON and in the
  vectors it is written as 32 lower-case hex digits.
* **Container** = the `.dat` file. **Domain** = its scrambled, digest-protected part (section 3). **Body** = the
  domain after descrambling (section 4). **Image** = the decompressed main-CPU program (section 6).

## 3. Container layout (705E140)

| Range (file offsets) | Length | Name | Content | Patcher |
|---|---|---|---|---|
| `[0, S)` with S = `0x64` | 100 | header | clear-text header; the u32 at offset `0x38` holds the domain length `0x9C0000` | copied unchanged |
| `[S, D)` with D = `0x9C0064` | `0x9C0000` (10 223 616) | domain | scrambled body (section 4) | rebuilt |
| `[D, D+16)` | 16 | digest | MD5 of the stored (scrambled) domain bytes `[S, D)` | recomputed |
| `[D+16, end)` = `[0x9C0074, 0xBB5CEC)` | 2 055 288 | trailer | further components (other processors' firmware; not examined) | copied unchanged |

3.1 The output container has the same length as the input and differs from it only in `[S, D+16)`.

3.2 Integrity: the digest is a plain MD5 over the domain **as stored** (after scrambling), not over the body. For the
official file the digest verifies; for the output the patcher writes the MD5 of the new stored domain.

3.3 The header and trailer may carry their own integrity data; the patcher never changes them, so they stay valid.
Nothing in the header depends on the domain's content (only on its length, which never changes).

## 4. Domain scrambling

4.1 The domain is a byte-wise stream transform with feedback on the **previous clear byte**. Let `c[n]` be the stored
byte at absolute file offset `n` and `p[n]` the clear (body) byte at the same offset, for `S <= n < D`; body offset
= `n - S`. With two per-file constants K (the key) and V (the initial feedback value):

    c[n] = p[n] ⊕ ((p[n-1] + n - K) mod 256)          for S <= n < D,  with p[S-1] := V

and therefore

    p[n] = c[n] ⊕ ((p[n-1] + n - K) mod 256)

Note that `n` is the **file** offset (S included), not the body offset.

4.2 For 705E140: **K = `0x19`**, **V = `0x9B`**. V is not the header's last byte; it is a constant of the file:
**V = the sum of the header bytes `[4, 12)` (the version field, `4.52-E00`) mod 256** (revision 2, 2026-12-08). This
holds for every official IC-705 file examined: E 1.10 `0x94`, 1.11 / 1.12 `0x97`, 1.20 `0x98`, 1.24 `0x9C`, 1.32
`0x9F`, 1.40 `0x9B`, and J 1.40 (`705J140.dat`, version field `4.52-J00`) `0xA0`; K is `0x19` in all of them. An
implementation shall derive V this way; a wrong V fails the vector check of 10.1 (`CONTAINER`).

4.3 Consequences an implementation shall respect:
* the feedback runs over the clear bytes, so a change to body byte `m` changes every stored byte from `m` to the end
  of the domain: the whole domain is re-scrambled from the new body (section 10), starting again from V at `n = S`;
* the transform is applied to the whole domain, including 0xFF fill areas and the parts the patcher does not change.

4.4 Self-check (informative). Where the body is 0xFF fill preceded by 0xFF, the stored bytes satisfy
`c[n] = (K - n) mod 256`: they count down by one per byte. Body offsets `0x0FFF` and `0xFFFF` hold 0xFF, and the
body starts with the ARM vector pattern of section 5.2. Section 15 uses these facts to find K and V.

## 5. Body layout (705E140)

| Body range | Length | Name | Content | Patcher |
|---|---|---|---|---|
| `[0x0000, 0x10000)` | 65 536 | bootstrap | first-stage boot code and the loader; written by Icom's updater to flash `0x000000` | unchanged (Core); may be replaced (Compat, 8.4) |
| `[0x10000, 0x10008)` | 8 | main header | u32 **P** = packed stream length, then u32 **U** = image length | rewritten |
| `[0x10008, 0x10008+P)` | P | packed stream | the main image, compressed (section 6) | rewritten |
| `[0x10008+P, 0x262000)` | rest | fill | all 0xFF | rewritten (0xFF) |
| `[0x262000, 0x9C0000)` | 7 725 056 | fixed region | further components at fixed offsets (the first byte is not 0xFF); includes everything from `0x600000` on | unchanged |

5.1 Official values: P = `0x1F9DA8` (2 071 976), U = `0x364DDC` (3 558 876). Decoding U image bytes uses
2 071 975 bytes of the stream; the one remaining byte inside P is 0xFF. The main image runs at address `0x20005000`
(the patch's `load_address`).

5.2 Bootstrap facts the patcher relies on:
* bytes `[0, 8)` are two ARM words `0xE59FF018` (`LDR PC, [PC, #0x18]`), stored little-endian as hex
  `18f09fe518f09fe5`; the decoded main image starts with the same 8 bytes;
* bytes `[0x4F00, 0x4F10)` are the 16-character ASCII tag `SX4075 V0.10-000`.

5.3 **Main slot.** The main header, the packed stream and the fill together occupy `[0x10000, 0x262000)`:
**0x252000 bytes (2 433 024)**, so a packed stream may be at most **2 433 016** bytes. The end `0x262000` is the
first non-0xFF body byte after the official packed stream; a rebuilt main section never moves the fixed region.

5.4 **Flash placement and the A/B slots** (behaviour of Icom's updater, for context; the patcher does not choose a
slot). The radio has two firmware slots and keeps the previous firmware in the slot not written:

| Body range | Written to flash | Notes |
|---|---|---|
| `[0, 0x10000)` | `0x000000` (single copy) | rewritten only where it differs from flash |
| `[0x10000, 0x600000)` | slot A `0x010000` or slot B `0x600000`: whichever is **not** running | the main section and the first part of the fixed region |
| `[0x600000, 0x9C0000)` | `0xC00000` | resources (fonts, DSP, WLAN data) |
| (not in the body) | `0xBF0000` slot marker | written by the updater: tag of 5.2 = boot slot B, erased = boot slot A |

The updater compares a 16-byte string in the new file's bootstrap with `SX4075 V0.10-000` to choose this A/B path;
otherwise it erases the marker and writes linearly from flash 0 over slot A. Hence the tag check in 10.3.

## 6. Compression of the main image

6.1 **Format.** A packed stream is a sequence of groups. Each group is one control byte followed by up to eight
items; bit k of the control byte (bit 0 first) describes item k: 1 = literal (one byte), 0 = reference (two bytes).
The decoder keeps a 4096-byte window, all bytes **0x00** at the start, and a write position starting at **`0xFEE`**
(4078). Every image byte produced is also stored at the write position, which then advances by one modulo 4096.

* Literal byte `b`: produce `b`.
* Reference bytes `x`, `y`: window position `q = x + 256 * (y >> 4)` (0..4095) and count `L = (y & 0x0F) + 3`
  (3..18). Produce, one at a time, the window byte at `(q + t) mod 4096` for t = 0 .. L-1. Because each produced byte
  is stored before the next is read, a reference may overlap its own output (runs).

6.2 **Decoding** produces exactly U bytes and stops at the U-th byte, even inside a reference or a group. The number
of stream bytes used shall not exceed P; the unused remainder of P is 0xFF (1 byte in the official file). A stream
that ends before U bytes are produced is a `CONTAINER` refusal.

> The format is the classic LZSS layout published by H. Okumura (LZSS.C, 1989, public domain: window 4096,
> longest match 18, matches of 3 or more, write position starting at 4096-18, control bits least significant first,
> 1 = literal), with one difference: **the window starts filled with 0x00, not with spaces.** This matters: the
> official stream refers 5 times to window bytes that were never written; with a space-filled window the decoded
> image is wrong (its MD5 no longer matches `input.main_md5`).

6.3 **Encoding (normative for the output MD5).** The rebuilt stream shall be exactly the stream defined here. Let
`X[0..N)` be the image to compress (N = the patched image length).

1. *Keys.* A position i with `i + 3 <= N` has the key `(X[i], X[i+1], X[i+2])`. Positions closer than 3 to the end
   have no key and are never candidates.
2. *Candidates.* For a position i and a limit r, `Cand(i, r)` lists the positions j that have a key, with
   `j < r`, the same key as i, and `i - j <= 4095`, **in decreasing order of j, cut to the first 256**. If i has no
   key, `Cand(i, r)` is empty.
3. *Match length.* `len(i, j)` is the largest l, `0 <= l <= min(18, N - i)`, with `X[j+t] = X[i+t]` for all t < l
   (the compared bytes may run past i: overlap is allowed).
4. *Best match.* `Best(i, r)` is the greatest `len(i, j)` over `Cand(i, r)` and, of the candidates that reach it,
   the **first in the list** (the nearest one). Its distance is `d = i - j`. With no candidates the length is 0.
5. *Parse.* Start at i = 0 and repeat while i < N. Let `(l, d) = Best(i, i)`.
   * If `l >= 3`, `i + 1 < N` and the length of `Best(i + 1, i)` is **greater than** l: emit the literal `X[i]`,
     i := i + 1. (The look-ahead at i+1 may only use positions **before i**, not i itself, and needs
     `(i+1) - j <= 4095`.)
   * Otherwise, if `l >= 3`: emit a reference of length l and distance d, i := i + l.
   * Otherwise: emit the literal `X[i]`, i := i + 1.
6. *Serialisation.* Items go into groups of eight in emission order; the last group may be shorter, and the control
   bits of its missing items are 0. For a reference, let `o = (0xFEE + number of image bytes produced by all earlier
   items) mod 4096` and `q = (o - d) mod 4096`; its two bytes are `q mod 256` and `16 * (q >> 8) + (l - 3)`. There is
   no end marker and no fill after the last item; P' (the new packed length) is the number of bytes emitted.

6.4 Remarks (informative): the encoder never refers to window bytes that were not written, so its output decodes
the same whatever the initial window; with the official image as input (no patch) it gives a stream of
2 033 048 bytes (the official stream, made by Icom's own tools, is 2 071 976). Ties and the 256-candidate cut are
what make the result unique; "greatest length, nearest first" and "look ahead one position, literal only if
strictly longer" are the two rules that most often go wrong.

## 7. The main image

7.1 The image is U bytes, loaded at address `0x20005000`. It begins with the ARM vector pattern of 5.2.

7.2 For 705E140 the image MD5 is `62fbe39f29bcf0b3cc341b861912047d`; every 705E140 patch names it as
`input.main_md5`.

## 8. Patch file

8.1 A patch file is a UTF-8 JSON object. Members not listed here are ignored. Example layout (values shortened):

    { "name": "705E140_bicat_20261204a", "description": "...",
      "load_address": 536891392, "image_size": 3638952,
      "input":  { "file": "705E140.dat", "md5": "2c9c...", "main_md5": "62fb..." },
      "output": { "md5": "5d61...", "main_md5": "2527..." },
      "ops": [ { "at": "0x20005024", "hex": "3ca036..." }, ... ] }

| Member | Type | Required | Meaning |
|---|---|---|---|
| `name`, `description` | string | no | shown to the user only |
| `load_address` | integer | no (default 0) | address of image byte 0; every `at` / `copy_from` is an address, image offset = address - load_address |
| `image_size` | integer | no (default: official image length) | length of the patched image |
| `input.file` | string | no | the official file's usual name, for messages |
| `input.md5` | 32 hex | yes | MD5 of the whole input container |
| `input.main_md5` | 32 hex | yes | MD5 of the decoded official main image |
| `output.main_md5` | 32 hex | yes | MD5 of the patched main image |
| `output.md5` | 32 hex | yes | MD5 of the whole output container |
| `ops` | array | yes (may be empty) | operations, section 8.3 |
| `bootstrap` | object | no (Compat) | section 8.4 |

8.2 Number strings: `at` and `copy_from` are strings of hex digits with an optional `0x` / `0X` prefix and nothing
else (no sign, spaces or separators). `hex` is a string of an even number of hex digits (either case, nothing else),
possibly empty. `len` is a non-negative JSON integer.

8.3 Operations, applied **in array order** to a working copy of the image:

1. The working copy starts as the official image, cut to `image_size` bytes, or extended to `image_size` with
   **0x00** bytes.
2. A **byte** op `{ "at", "hex" }` writes the decoded bytes at image offset `at - load_address`.
3. A **copy** op `{ "at", "copy_from", "len" }` (Compat) writes `len` bytes taken from the **official, unpatched**
   image at offset `copy_from - load_address` (never from the working copy, so earlier ops do not affect it).
4. An op that has both `hex` and `copy_from`, or neither, is malformed (`BAD_PATCH`).
5. A later op overwrites what an earlier op wrote. Ops may overlap.
6. Range: the target `[at - load_address, + length)` shall lie inside `[0, image_size)`, and for a copy op the source
   `[copy_from - load_address, + len)` inside `[0, official image length)`; negative offsets are out of range.
   Out of range = `OP_RANGE`. A zero-length op is in range if its offset is within `[0, image_size]`.

8.4 **Bootstrap section** (Compat). An object `{ "input_md5", "output_md5", "ops" [, "load_address"] [, "image_size"] }`
that patches the 64 KiB bootstrap (body `[0, 0x10000)`) with the rules of 8.3; its `load_address` defaults to 0
(addresses = bootstrap offsets) and its `image_size` to 0x10000; any other `image_size` is `BOOTSTRAP_INVALID`.
`input_md5` / `output_md5` are the MD5s of the official and the patched bootstrap.

8.5 Making a patch (informative, what `tools/mkpatch.py` does): compare the B-ICAT image with the official image
(zero-extended to the B-ICAT length), emit one byte op per run of differences (runs closer than 16 bytes merged),
and record the four MD5s, the last one from a full rebuild. Such a patch carries only the owner's bytes.

## 9. Patch process

The patcher shall carry out these steps in this order and stop at the first failure with the class shown. Nothing is
written before step 12.

| Step | Action | Refusal |
|---|---|---|
| 1 | Read and parse the patch; check every member of section 8 for presence, type and form. | `BAD_PATCH` |
| 2 | Read the input container; its MD5 shall equal `input.md5`. | `INPUT_MD5` |
| 3 | Check the container (10.1) and descramble the domain (section 4) into the body. | `CONTAINER` |
| 4 | Decode the main image (section 6.2) from the body. | `CONTAINER` |
| 5 | The image MD5 shall equal `input.main_md5`. | `MAIN_MD5` |
| 6 | Apply `ops` (8.3). | `OP_RANGE` |
| 7 | The patched image MD5 shall equal `output.main_md5`. | `PATCHED_MAIN_MD5` |
| 8 | Compat, if `bootstrap` is present: official bootstrap MD5 = `bootstrap.input_md5` | `BOOTSTRAP_MD5` |
|   | apply its ops | `OP_RANGE` |
|   | patched bootstrap MD5 = `bootstrap.output_md5` | `PATCHED_BOOTSTRAP_MD5` |
| 9 | Check the bootstrap to be written (10.3). | `BOOTSTRAP_INVALID` |
| 10 | Compress the patched image (6.3); `8 + P'` shall not exceed the main slot (5.3). | `SLOT_OVERFLOW` |
| 11 | Rebuild body, domain, digest and container (10.2); its MD5 shall equal `output.md5`. | `OUTPUT_MD5` |
| 12 | Write the output (section 11.3). | (I/O error) |

Because step 2 pins the input to one exact file, a damaged, truncated, extended or different input is always
refused at step 2. Steps 3-4 matter when a patch names a damaged file's MD5 (the vectors test this).

## 10. Container checks and rebuild

10.1 **Input checks** (step 3-4), each failure `CONTAINER`:
* the file is at least D + 16 bytes long and the header's u32 at `0x38` equals `D - S` (`0x9C0000`);
* the MD5 of `[S, D)` equals the 16 bytes at D;
* after descrambling: body `[0, 8)` is the ARM vector pattern and body `[0x4F00, 0x4F10)` is `SX4075 V0.10-000`;
* the main header: `0 < P`, `8 + P <= 0x252000`, `U > 0`; decoding gives U bytes within P stream bytes, and the
  image starts with the ARM vector pattern;
* body `[0x10008 + P, 0x262000)` is all 0xFF and body byte `0x262000` is not 0xFF.

An implementation may check more (for example the header and the total size against the official values); it shall
then refuse with `CONTAINER`.

10.2 **Rebuild** (steps 10-11):
1. New main section = u32 P', u32 U' (= `image_size`), the P' stream bytes, then 0xFF up to body offset `0x262000`.
2. New body = bootstrap (official, or the patched one of 8.4) + new main section + official body
   `[0x262000, 0x9C0000)`. Its length is `0x9C0000`.
3. New domain = the new body scrambled with K and V from `n = S` (4.1).
4. New digest = MD5 of the new domain.
5. Output = official header `[0, S)` + new domain + new digest + official trailer `[D+16, end)`.

10.3 **Bootstrap to be written** (Compat; the official bootstrap always passes): exactly 0x10000 bytes; `[0, 8)` is
the ARM vector pattern; `[0x4F00, 0x4F10)` equals the official bootstrap's bytes there (the A/B tag of 5.4).
Otherwise `BOOTSTRAP_INVALID`: a bootstrap without the tag would make the updater overwrite slot A.

## 11. Refusals and output

11.1 Classes (one per refusal; the vectors check the class, never the message):

| Class | Meaning |
|---|---|
| `BAD_PATCH` | patch file unreadable, not JSON, a required member missing, a member of the wrong type, malformed number or hex string |
| `INPUT_MD5` | the input file is not the one the patch was made for |
| `CONTAINER` | the container's structure does not verify (10.1) |
| `MAIN_MD5` | the decoded official image is not the one the patch was made for |
| `OP_RANGE` | an op writes outside the image or copies from outside the official image |
| `PATCHED_MAIN_MD5` | the patched image is not the tested one |
| `BOOTSTRAP_MD5` | (Compat) the official bootstrap is not the one the patch was made for |
| `PATCHED_BOOTSTRAP_MD5` | (Compat) the patched bootstrap is not the tested one |
| `BOOTSTRAP_INVALID` | (Compat) the bootstrap to be written lacks the vector table or the A/B tag, or has the wrong size |
| `SLOT_OVERFLOW` | the compressed image does not fit the main slot |
| `OUTPUT_MD5` | the rebuilt container is not the tested one |

11.2 The user-facing message is free. It should name the expected and the found MD5 for the MD5 classes and, for
`INPUT_MD5`, tell the user to download the official file from Icom.

11.3 **Output.** On success the patcher writes the output so that no partial file is ever left under the output
name (for example: write a temporary file in the same folder, then rename). On a refusal or an I/O error no output
file exists afterwards. An existing file of the output name is replaced only on success.

11.4 Resource limits: the patch is untrusted input. An implementation may refuse an `image_size` above 16 MiB or a
patch file above 64 MiB with `BAD_PATCH` before allocating memory.

## 12. Named intermediate values

The vectors give these values; a candidate may report any of them (section 13) to locate a fault. The `in_*` values
of the official file are in `vectors.json` → `container.intermediates`; the others per accepted vector.

| Name | Definition |
|---|---|
| `in_container_size`, `in_container_md5` | input file length and MD5 |
| `in_header_md5` | MD5 of `[0, S)` |
| `in_domain_md5` | MD5 of the stored domain `[S, D)` (equals `in_digest`) |
| `in_digest` | the 16 bytes at D, as hex |
| `in_trailer_md5` | MD5 of `[D+16, end)` |
| `in_body_md5` | MD5 of the descrambled body (`0x9C0000` bytes) |
| `in_bootstrap_md5` | MD5 of body `[0, 0x10000)` |
| `in_packed_len`, `in_image_len` | P and U |
| `in_packed_md5` | MD5 of body `[0x10008, 0x10008 + P)` (includes the 0xFF byte of 5.1) |
| `main_md5` | MD5 of the decoded official image |
| `tail_md5` | MD5 of body `[0x262000, 0x9C0000)` (the fixed region) |
| `patched_main_md5`, `patched_main_len` | the patched image |
| `patched_bootstrap_md5` | (Compat) the patched bootstrap |
| `out_packed_len`, `out_packed_md5` | P' and the MD5 of the new packed stream (P' bytes) |
| `out_body_md5`, `out_bootstrap_md5` | new body; its first 0x10000 bytes |
| `out_domain_md5`, `out_digest` | new stored domain (equal) |
| `out_header_md5`, `out_trailer_md5` | equal to the input's |
| `output_md5`, `output_size` | the output container |

## 13. Conformance interface (for the checker)

The product may embed the patcher in any form. For conformance testing it shall also be callable as one command that
takes the patch path, the input path, the output path and optionally a report path, and:
* exits with status 0 after writing the output, or
* exits with a non-zero status, writes no output, and prints the line `REFUSED <CLASS>` (class of 11.1) on standard
  output or standard error;
* if given a report path, may write there a JSON object with any of the names of section 12.

`tests/golden/patcher/check.py` drives such a command over every vector (`README.md` there).

## 14. Facts and their sources

"Own" = confirmed by our own research independently of the third-party patcher; "measured" = measured on the
official file by the spec side (hashes and comparisons only); "reference" = known only from the third-party
patcher's behaviour and its agreement with every MD5 in the patches.

| Fact | Source |
|---|---|
| Domain = `0x9C0000` bytes = the flash body; header u32 at `0x38` holds it; S = `0x64` | own: `LESSONS_LEARNED.md` 2026-11-25 ("main_body.clear.bin (0x9C0000, the flash body)"), `emulator/live/mkflash.py`, `tools/verify_ic704_dump.py`; measured |
| Body-to-flash placement, A/B slots, slot marker `SX4075 V0.10-000` at `0xBF0000`, the updater's 16-byte A/B test and its legacy path | own: `docs/FIRMWARE_UPDATE_EMU.md` (decompiled updater, emulator flash diffs), `LESSONS_LEARNED.md` 2026-11-28 (three entries) |
| The descrambled body equals what Icom's own updater writes to flash (bootstrap, slot `[0x10000, 0x600000)`, resources at `0xC00000`), byte for byte | own: `docs/FIRMWARE_UPDATE_EMU.md`, "Flash after the update" (2026-11-28 and 2026-12-04 runs). This confirms section 4 (K, V and the transform) on this file through Icom's code |
| The radio re-reads and MD5-checks the container, and accepts a rebuilt one | own: `LESSONS_LEARNED.md` 2026-11-28, `docs/FIRMWARE_UPDATE_EMU.md` ("Checking the file": accepted) |
| Rebuilt containers boot (Icom's loader decompresses our stream) | own: `docs/FIRMWARE_UPDATE_EMU.md` (B-ICAT runs from slot B); vectors `rel-20261128a` (`2255cbe1...`) and `rel-20261203c` (`e537b023...`) are the files tested there |
| Main image LZSS at body `0x10000`, 8-byte header (packed length, image length), stream at `0x10008`; ARM vectors at bootstrap 0 | own: `docs/04_risk-and-recovery.md`, `tools/verify_ic704_dump.py` (checks 4-5) |
| Main image runs at `0x20005000` | own: `docs/FIRMWARE_UPDATE_EMU.md` (addresses), the B-ICAT build, `tools/mkpatch.py` |
| Patch JSON layout (8.1-8.3, byte ops) and how a patch is made | own: `tools/mkpatch.py` (our tool); `LESSONS_LEARNED.md` 2026-11-28 ("Release as ... patch JSON") |
| K = `0x19`, V = `0x9B`, the transform of 4.1 | reference; confirmed indirectly by the flash comparison above; measured (both 0xFF anchors of 4.4 give the same V) |
| Digest = MD5 of the stored domain, at D | reference; measured (it verifies); radio acceptance above |
| Compression format, window 0x00, start `0xFEE`; the 5 references to unwritten window bytes | reference + public LZSS.C layout; measured (space-filled window gives a wrong image MD5) |
| Encoder rules of 6.3 | reference only: they are what reproduces every `output.md5`. No Icom requirement: any valid stream boots, but only this one matches the tested MD5 |
| Main slot end `0x262000`, the 0xFF byte inside P, tag at `0x4F00` | reference + measured |

## 15. Other firmware releases (informative)

The patcher is pinned to 705E140 by the input MD5. For a later Icom release, the constants can be re-established:
* S and D: the header's length and its u32 at `0x38` (D = S + that value); check that the MD5 of `[S, D)` equals the
  16 bytes at D. If the header layout changed, try candidate D in 4 KiB steps from S and take the first that verifies.
* K: find a run of stored bytes inside the domain that count down by one per byte (4.4); `K = (c[n] + n) mod 256`.
* V: from any body byte known to be 0xFF (bootstrap fill, for example body `0x0FFF`), run the transform backwards:
  `p[n-1] = ((c[n] ⊕ p[n]) + K - n) mod 256`, down to `n = S`; the value reached is V. Check: the body then starts
  with the ARM vector pattern.
* P, U: from the main header; the main slot end: the first non-0xFF body byte after the packed stream.

Other radios of the same family use the same two stages with other constants and, on some, other main-section layouts
(compressed blocks chained directly after the main stream, or several digests). They are out of scope.

## 16. Behaviour this specification sets on purpose

Where the reference patcher's behaviour on malformed input is accidental, this document defines it instead. The
vectors do not test the reference's accidental behaviour.

1. A malformed patch is `BAD_PATCH` (the reference stops with an unhandled error).
2. `at` / `copy_from` accept only hex digits with an optional `0x` prefix; `hex` only pairs of hex digits.
3. A negative copy source is `OP_RANGE`.
4. An op with both `hex` and `copy_from` is `BAD_PATCH`.
5. The order of steps 9 and 10 (bootstrap check before compression) is this document's; with one fault at a time the
   class is the same as the reference's.
6. The image length to decode is U (the second header word); the constants of section 3 replace searching for them.
