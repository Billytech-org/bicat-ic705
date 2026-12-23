// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: docs/rewrite/patcher/SPEC.md section 8 (patch file: members, number strings, operations, bootstrap
// section), 11.4 (resource limits), 16 (behaviour set on purpose).

package bicatpatch

import (
	"bytes"
	"encoding/hex"
	"encoding/json"
	"io"
	"regexp"
	"strconv"
	"strings"
	"unicode/utf8"
)

const (
	MaxPatchFile = 64 << 20
	MaxImageSize = 16 << 20
	MaxAddress   = 0xFFFFFFFF // load addresses are 32-bit (extra form check, BUILD.md)
	bootSize     = 0x10000
	addrSaturate = int64(1) << 62 // any `at` / `copy_from` above this is out of range anyway
)

var (
	addrRe = regexp.MustCompile(`^(?:0[xX])?([0-9A-Fa-f]+)$`)
	hexRe  = regexp.MustCompile(`^(?:[0-9A-Fa-f]{2})*$`)
	md5Re  = regexp.MustCompile(`^[0-9A-Fa-f]{32}$`)
	intRe  = regexp.MustCompile(`^-?(?:0|[1-9][0-9]*)$`)
)

// Op is one operation. Data != nil (possibly empty) for a byte op; otherwise a copy op (CopyFrom, Len).
type Op struct {
	At       int64
	Data     []byte
	IsCopy   bool
	CopyFrom int64
	Len      int64
}

// Section is a set of ops with its address base and size: the main image or the bootstrap (Compat).
type Section struct {
	LoadAddress int64
	ImageSize   int64 // -1 = default (official length)
	Ops         []Op
	InputMD5    string
	OutputMD5   string
}

// Patch is a parsed, checked patch file (SPEC 8.1).
type Patch struct {
	Name, Description, InputFile string
	InputMD5, InputMainMD5       string
	OutputMD5, OutputMainMD5     string
	Main                         Section
	Bootstrap                    *Section // nil without a bootstrap section
}

func bad(format string, a ...any) *Refusal { return refuse(BadPatch, format, a...) }

type obj = map[string]any

func getObj(parent obj, key, where string, required bool) (obj, error) {
	v, ok := parent[key]
	if !ok {
		if required {
			return nil, bad("%s: member %q missing", where, key)
		}
		return nil, nil
	}
	o, ok := v.(obj)
	if !ok {
		return nil, bad("%s.%s: not an object", where, key)
	}
	return o, nil
}

func getString(parent obj, key, where string, required bool) (string, bool, error) {
	v, ok := parent[key]
	if !ok {
		if required {
			return "", false, bad("%s: member %q missing", where, key)
		}
		return "", false, nil
	}
	s, ok := v.(string)
	if !ok {
		return "", false, bad("%s.%s: not a string", where, key)
	}
	return s, true, nil
}

func getMD5(parent obj, key, where string) (string, error) {
	s, _, err := getString(parent, key, where, true)
	if err != nil {
		return "", err
	}
	if !md5Re.MatchString(s) {
		return "", bad("%s.%s: not 32 hex digits", where, key)
	}
	return strings.ToLower(s), nil
}

// asInt accepts a JSON integer (no fraction, no exponent) within lo..hi.
func asInt(v any, where string, lo, hi int64) (int64, error) {
	num, ok := v.(json.Number)
	if !ok || !intRe.MatchString(string(num)) {
		return 0, bad("%s: not an integer", where)
	}
	n, err := strconv.ParseInt(string(num), 10, 64)
	if err != nil || n < lo || n > hi {
		return 0, bad("%s: %s outside %d..%d", where, num, lo, hi)
	}
	return n, nil
}

func getInt(parent obj, key, where string, def, lo, hi int64) (int64, error) {
	v, ok := parent[key]
	if !ok {
		return def, nil
	}
	return asInt(v, where+"."+key, lo, hi)
}

// ParseAddress reads an `at` / `copy_from` string (SPEC 8.2): hex digits with an optional 0x / 0X prefix.
// Values above 2^62 are saturated (they are out of range for every image).
func ParseAddress(s string) (int64, bool) {
	m := addrRe.FindStringSubmatch(s)
	if m == nil {
		return 0, false
	}
	digits := strings.TrimLeft(m[1], "0")
	if len(digits) > 16 {
		return addrSaturate, true
	}
	u, err := strconv.ParseUint("0"+digits, 16, 64)
	if err != nil || u > uint64(addrSaturate) {
		return addrSaturate, true
	}
	return int64(u), true
}

func parseOps(parent obj, where string) ([]Op, error) {
	v, ok := parent["ops"]
	if !ok {
		return nil, bad("%s: member \"ops\" missing", where)
	}
	arr, ok := v.([]any)
	if !ok {
		return nil, bad("%s.ops: not an array", where)
	}
	ops := make([]Op, 0, len(arr))
	for n, e := range arr {
		w := where + ".ops[" + strconv.Itoa(n) + "]"
		op, ok := e.(obj)
		if !ok {
			return nil, bad("%s: not an object", w)
		}
		atv, ok := op["at"]
		if !ok {
			return nil, bad("%s: member \"at\" missing", w)
		}
		ats, ok := atv.(string)
		at, ok2 := ParseAddress(ats)
		if !ok || !ok2 {
			return nil, bad("%s.at: not a hex address string", w)
		}
		_, hasHex := op["hex"]
		_, hasCopy := op["copy_from"]
		if hasHex == hasCopy {
			return nil, bad("%s: needs exactly one of \"hex\" and \"copy_from\"", w)
		}
		if hasHex {
			hs, ok := op["hex"].(string)
			if !ok || !hexRe.MatchString(hs) {
				return nil, bad("%s.hex: not an even number of hex digits", w)
			}
			data, _ := hex.DecodeString(hs)
			if data == nil {
				data = []byte{}
			}
			ops = append(ops, Op{At: at, Data: data, Len: int64(len(data))})
			continue
		}
		cs, ok := op["copy_from"].(string)
		src, ok2 := ParseAddress(cs)
		if !ok || !ok2 {
			return nil, bad("%s.copy_from: not a hex address string", w)
		}
		lv, ok := op["len"]
		if !ok {
			return nil, bad("%s: copy op without \"len\"", w)
		}
		ln, err := asInt(lv, w+".len", 0, MaxImageSize)
		if err != nil {
			return nil, err
		}
		ops = append(ops, Op{At: at, IsCopy: true, CopyFrom: src, Len: ln})
	}
	return ops, nil
}

// ParsePatch reads and checks a patch file (process step 1). Errors are *Refusal with class BAD_PATCH.
func ParsePatch(data []byte) (*Patch, error) {
	if len(data) > MaxPatchFile {
		return nil, bad("patch file larger than %d bytes", MaxPatchFile)
	}
	if !utf8.Valid(data) {
		return nil, bad("patch file is not UTF-8")
	}
	dec := json.NewDecoder(bytes.NewReader(data))
	dec.UseNumber()
	var raw any
	if err := dec.Decode(&raw); err != nil {
		return nil, bad("patch file is not JSON: %v", err)
	}
	if _, err := dec.Token(); err != io.EOF {
		return nil, bad("patch file is not JSON: data after the object")
	}
	root, ok := raw.(obj)
	if !ok {
		return nil, bad("patch file is not a JSON object")
	}
	p := &Patch{}
	var err error
	if p.Name, _, err = getString(root, "name", "patch", false); err != nil {
		return nil, err
	}
	if p.Description, _, err = getString(root, "description", "patch", false); err != nil {
		return nil, err
	}
	if p.Main.LoadAddress, err = getInt(root, "load_address", "patch", 0, 0, MaxAddress); err != nil {
		return nil, err
	}
	if p.Main.ImageSize, err = getInt(root, "image_size", "patch", -1, 0, MaxImageSize); err != nil {
		return nil, err
	}
	in, err := getObj(root, "input", "patch", true)
	if err != nil {
		return nil, err
	}
	if p.InputFile, _, err = getString(in, "file", "input", false); err != nil {
		return nil, err
	}
	if p.InputMD5, err = getMD5(in, "md5", "input"); err != nil {
		return nil, err
	}
	if p.InputMainMD5, err = getMD5(in, "main_md5", "input"); err != nil {
		return nil, err
	}
	out, err := getObj(root, "output", "patch", true)
	if err != nil {
		return nil, err
	}
	if p.OutputMainMD5, err = getMD5(out, "main_md5", "output"); err != nil {
		return nil, err
	}
	if p.OutputMD5, err = getMD5(out, "md5", "output"); err != nil {
		return nil, err
	}
	if p.Main.Ops, err = parseOps(root, "patch"); err != nil {
		return nil, err
	}
	b, err := getObj(root, "bootstrap", "patch", false)
	if err != nil {
		return nil, err
	}
	if b != nil {
		s := &Section{}
		if s.LoadAddress, err = getInt(b, "load_address", "bootstrap", 0, 0, MaxAddress); err != nil {
			return nil, err
		}
		if s.ImageSize, err = getInt(b, "image_size", "bootstrap", bootSize, 0, MaxImageSize); err != nil {
			return nil, err
		}
		if s.Ops, err = parseOps(b, "bootstrap"); err != nil {
			return nil, err
		}
		if s.InputMD5, err = getMD5(b, "input_md5", "bootstrap"); err != nil {
			return nil, err
		}
		if s.OutputMD5, err = getMD5(b, "output_md5", "bootstrap"); err != nil {
			return nil, err
		}
		p.Bootstrap = s
	}
	return p, nil
}

// ApplyOps builds the working copy (original cut / zero-extended to size) and applies the ops in order; copy ops
// read the original (SPEC 8.3). Errors are *Refusal with class OP_RANGE.
func ApplyOps(original []byte, s *Section, size int64, what string) ([]byte, error) {
	work := make([]byte, size)
	copy(work, original)
	olen := int64(len(original))
	for n, op := range s.Ops {
		off := op.At - s.LoadAddress
		if off < 0 || off+op.Len > size {
			return nil, refuse(OpRange, "%s op %d writes [0x%x, +%d) outside [0x%x, 0x%x)", what, n, op.At, op.Len, s.LoadAddress, s.LoadAddress+size)
		}
		if !op.IsCopy {
			copy(work[off:], op.Data)
			continue
		}
		src := op.CopyFrom - s.LoadAddress
		if src < 0 || src+op.Len > olen {
			return nil, refuse(OpRange, "%s op %d copies [0x%x, +%d) from outside the official %s", what, n, op.CopyFrom, op.Len, what)
		}
		copy(work[off:off+op.Len], original[src:src+op.Len])
	}
	return work, nil
}
