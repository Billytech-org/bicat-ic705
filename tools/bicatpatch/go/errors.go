// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: docs/rewrite/patcher/SPEC.md section 11.1 (refusal classes).

// Package bicatpatch is B-ICAT's own IC-705 (705E140) firmware patcher: container, LZSS, patch JSON, process.
// It implements docs/rewrite/patcher/SPEC.md; design notes in docs/rewrite/patcher/BUILD.md.
package bicatpatch

import "fmt"

// Refusal classes (SPEC 11.1).
const (
	BadPatch            = "BAD_PATCH"
	InputMD5            = "INPUT_MD5"
	ContainerBad        = "CONTAINER"
	MainMD5             = "MAIN_MD5"
	OpRange             = "OP_RANGE"
	PatchedMainMD5      = "PATCHED_MAIN_MD5"
	BootstrapMD5        = "BOOTSTRAP_MD5"
	PatchedBootstrapMD5 = "PATCHED_BOOTSTRAP_MD5"
	BootstrapInvalid    = "BOOTSTRAP_INVALID"
	SlotOverflow        = "SLOT_OVERFLOW"
	OutputMD5           = "OUTPUT_MD5"
)

// Refusal is the error returned when the patcher refuses. Class is one of the constants above.
type Refusal struct {
	Class   string
	Message string
}

func (r *Refusal) Error() string { return r.Class + ": " + r.Message }

func refuse(class, format string, a ...any) *Refusal {
	return &Refusal{Class: class, Message: fmt.Sprintf(format, a...)}
}
