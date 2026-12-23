# Switching the SD writer from `patch.go` to `bicat/bicatpatch`

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

For the session that owns `tools/sdwriter/`. Nothing in `tools/sdwriter/` was changed by the patcher work.

**State seen on 2026-12-06** (read-only, main checkout `<work>/usb-debug-monitor`): `patch.go` and
`patch_test.go` are untracked; `main.go`, `build.sh`, `page.html` are modified and not committed. `patch.go` was not
opened. `main.go` uses exactly four names from it:

| Name in `main.go` | Use |
|---|---|
| `type fwPatch` with `.Name`, `.Description`, `.Input.File`, `.Input.MD5` | `loadPatch()`, the `/api/state` patch info |
| `parsePatch(b []byte) (*fwPatch, error)` | `loadPatch()` on `payload/PATCH.JSON` |
| `applyFirmwarePatch(p *fwPatch, raw []byte, logf func(string, ...interface{})) ([]byte, error)` | `/api/firmware` (the user's official `.dat`) |
| `md5hex(b []byte) string` | log lines and the `/api/firmware` answer |

The adapter below provides the same four names on `bicat/bicatpatch`, so `main.go` does not change. Checked on a
scratch copy of the current `main.go`, `data.go`, `util.go`, `drives_*.go`, `page.html` (without `patch.go` /
`patch_test.go`): `go vet` clean, builds for linux and windows/amd64; a test through `parsePatch` +
`applyFirmwarePatch` with release 20261204a gives `5d617c6b5ab2b60e463a06aa7a92f98b` (the tested build), and a
truncated input gives the error `INPUT_MD5: input MD5 ..., ... Download 705E140.dat from Icom ...`.

## Steps

1. **Remove** `tools/sdwriter/patch.go` and `tools/sdwriter/patch_test.go` (the derived port; provenance row
   `tools/sdwriter/patch.go`, `public_blocker: true`).

2. **`tools/sdwriter/go.mod`** becomes:

        module bicat/sdwriter

        go 1.23

        require bicat/bicatpatch v0.0.0

        replace bicat/bicatpatch => ../bicatpatch/go

   (`go build` needs nothing else: bicatpatch has no dependencies, and a local `replace` needs no `go.sum` entry;
   checked with the scratch build above.)

3. **Add `tools/sdwriter/fwpatch.go`:**

```go
// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Firmware patch for the SD writer on our own patcher bicat/bicatpatch (docs/rewrite/patcher/SDWRITER_SWITCH.md).

package main

import (
	"crypto/md5"
	"encoding/hex"
	"fmt"

	bp "bicat/bicatpatch"
)

// fwPatch is the embedded PATCH.JSON. Name and Description come from bicatpatch.Patch.
type fwPatch struct {
	*bp.Patch
	Input struct{ File, MD5 string }
}

func parsePatch(b []byte) (*fwPatch, error) {
	p, err := bp.ParsePatch(b)
	if err != nil {
		return nil, err
	}
	f := &fwPatch{Patch: p}
	f.Input.File, f.Input.MD5 = p.InputFile, p.InputMD5
	return f, nil
}

// applyFirmwarePatch makes the B-ICAT .dat from the user's official file (SPEC section 9, steps 2-11).
func applyFirmwarePatch(p *fwPatch, raw []byte, logf func(string, ...interface{})) ([]byte, error) {
	rep := bp.NewReport()
	res, err := bp.RunPatch(p.Patch, raw, rep)
	if err != nil {
		if r := bp.AsRefusal(err); r != nil {
			return nil, fmt.Errorf("%s: %s", r.Class, r.Message)
		}
		return nil, err
	}
	logf("official file OK (MD5 %s), main image %v", rep.Get("in_container_md5"), rep.Get("main_md5"))
	logf("patched image %v bytes, MD5 %v; packed %v bytes", rep.Get("patched_main_len"), rep.Get("patched_main_md5"), rep.Get("out_packed_len"))
	logf("output %v bytes, MD5 %v = the tested build", rep.Get("output_size"), rep.Get("output_md5"))
	return res.Output, nil
}

func md5hex(b []byte) string { s := md5.Sum(b); return hex.EncodeToString(s[:]) }
```

   The page shows `err.Error()`; with this adapter it starts with the refusal class (`INPUT_MD5: ...`,
   `MAIN_MD5: ...`). If the page should show friendlier text per class, switch on `bp.AsRefusal(err).Class` there.

4. **`tools/sdwriter/build.sh`:** nothing has to change for the build (`go build` follows the `replace`). In the
   `--public` branch, change the hint `run tools/mkpatch.py for this release` to `run tools/mkpatch_own.py for this
   release` (`PIPELINE.md`). If the public build should no longer depend on the original-line export
   (`<work>/repos/bicat-firmware/docs/patches/`), take `PATCH` from `release/patches/` of the repo.

5. **Test** (replaces `patch_test.go`): `cd tools/bicatpatch/go && BICATPATCH_DAT=/path/705E140.dat go test ./...`
   covers the patcher; the golden vectors: `BUILD.md`. For the writer itself: build, start with
   `SDWRITER_TEST_ROOT=/some/dir`, pick the official file in step 4, write, and compare the card's
   `IC-705/705EBICT.dat` MD5 with the patch's `output.md5`.

6. **Provenance:** drop the `tools/sdwriter/patch.go` / `patch_test.go` rows, add `tools/sdwriter/fwpatch.go`
   (own, LicenseRef-BICAT-Proprietary, `linked_into: BICAT_SDWriter.exe`), and set `linked_into` of the
   `tools/bicatpatch/go/*.go` sources to `BICAT_SDWriter.exe` (now "planned").

## Behaviour notes for the writer

* `RunPatch` does all checks of SPEC section 9 in order and returns the output only if its MD5 is the patch's
  `output.md5`; nothing is written by it. The writer keeps writing the result with its own read-back check.
* Memory: about 150 MB peak resident during the call (12 MB input, 10 MB body, 64 MB sparse key table); time under
  1 s on this machine.
* `ApplyFile(datPath, patchPath, outPath, rep)` and `WriteAtomic(path, data)` exist if the writer ever wants the
  file-to-file form; the adapter above does not need them.
* Third-party patches (SQ6EMM's, copy ops and a bootstrap section) are applied too (compat level); the writer only
  embeds ours.
