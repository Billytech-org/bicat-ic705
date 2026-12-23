// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: docs/rewrite/patcher/SPEC.md sections 8.1-8.4 (patch JSON members, byte ops, bootstrap section) and 8.5
// (how a patch is made); the output MD5 comes from a full rebuild (section 9 steps 1-11, RunPatch).

package bicatpatch

import (
	"bytes"
	"fmt"
	"strconv"
	"strings"
	"unicode/utf16"
)

// MergeGap: two runs of differing bytes separated by fewer equal bytes than this become one op (SPEC 8.5).
const MergeGap = 16

// ByteOp is one op of a made patch.
type ByteOp struct {
	At  string `json:"at"`
	Hex string `json:"hex"`
}

// DiffOps returns the byte ops that turn original (zero-extended / cut to len(newImage)) into newImage.
func DiffOps(original, newImage []byte, loadAddress int64, gap int) []ByteOp {
	n := len(newImage)
	old := make([]byte, n)
	copy(old, original)
	var runs [][2]int
	for i := 0; i < n; {
		if old[i] == newImage[i] {
			i++
			continue
		}
		s := i
		for i < n && old[i] != newImage[i] {
			i++
		}
		if len(runs) > 0 && s-runs[len(runs)-1][1] < gap {
			runs[len(runs)-1][1] = i
		} else {
			runs = append(runs, [2]int{s, i})
		}
	}
	ops := make([]ByteOp, len(runs))
	for k, r := range runs {
		ops[k] = ByteOp{At: "0x" + strconv.FormatInt(loadAddress+int64(r[0]), 16), Hex: fmt.Sprintf("%x", newImage[r[0]:r[1]])}
	}
	return ops
}

// MadePatch is a patch as written by MakePatch (member order of the release patches).
type MadePatch struct {
	Name, Description string // empty = member left out
	LoadAddress       int64
	ImageSize         int
	InputFile         string
	InputMD5          string
	InputMainMD5      string
	OutputMD5         string
	OutputMainMD5     string
	Ops               []ByteOp
	Bootstrap         *MadeBootstrap // nil = no bootstrap section
}

// MadeBootstrap is the Compat bootstrap section of SPEC 8.4 (addresses = bootstrap offsets).
type MadeBootstrap struct {
	InputMD5, OutputMD5 string
	Ops                 []ByteOp
}

// MakeOptions for MakePatch. Zero values: no name / description, input file "705E140.dat", load address
// 0x20005000, merge gap 16.
type MakeOptions struct {
	Name, Description string
	InputFile         string
	LoadAddress       int64
	Gap               int
	Bootstrap         []byte // a new 64 KiB bootstrap block (e.g. BootkeyBootstrap); nil or the official block: none
}

// MakePatch makes a patch from the official container and a new main image. output.md5 comes from a full rebuild,
// which also checks the patch end to end (a *Refusal, e.g. SLOT_OVERFLOW, is returned if it fails).
func MakePatch(officialDat, newImage []byte, opt MakeOptions) (*MadePatch, error) {
	if opt.InputFile == "" {
		opt.InputFile = "705E140.dat"
	}
	if opt.LoadAddress == 0 {
		opt.LoadAddress = LoadAddress
	}
	if opt.Gap == 0 {
		opt.Gap = MergeGap
	}
	c, err := OpenContainer(officialDat)
	if err != nil {
		return nil, err
	}
	official, err := c.DecodeMain()
	if err != nil {
		return nil, err
	}
	mp := &MadePatch{Name: opt.Name, Description: opt.Description, LoadAddress: opt.LoadAddress,
		ImageSize: len(newImage), InputFile: opt.InputFile, InputMD5: md5hex(officialDat),
		InputMainMD5: md5hex(official), OutputMainMD5: md5hex(newImage),
		Ops: DiffOps(official, newImage, opt.LoadAddress, opt.Gap)}
	if opt.Bootstrap != nil && !bytes.Equal(opt.Bootstrap, c.Bootstrap()) {
		if len(opt.Bootstrap) != BootLen {
			return nil, refuse(BootstrapInvalid, "bootstrap is %d bytes, must be 0x%x", len(opt.Bootstrap), BootLen)
		}
		mp.Bootstrap = &MadeBootstrap{InputMD5: md5hex(c.Bootstrap()), OutputMD5: md5hex(opt.Bootstrap),
			Ops: DiffOps(c.Bootstrap(), opt.Bootstrap, 0, opt.Gap)}
	}
	p, err := ParsePatch(mp.withOutputMD5(strings.Repeat("0", 32)).JSON())
	if err != nil {
		return nil, err
	}
	r := NewReport()
	_, err = RunPatch(p, officialDat, r)
	if rf := AsRefusal(err); err != nil && (rf == nil || rf.Class != OutputMD5) {
		return nil, err
	}
	mp.OutputMD5 = r.Get("output_md5").(string)
	return mp, nil
}

func (m *MadePatch) withOutputMD5(s string) *MadePatch { c := *m; c.OutputMD5 = s; return &c }

// JSON serialises the patch exactly as Python's json.dumps(indent=1) (bicatpatch.dumps) does: no final newline.
func (m *MadePatch) JSON() []byte {
	var b bytes.Buffer
	b.WriteString("{\n")
	if m.Name != "" {
		fmt.Fprintf(&b, " \"name\": %s,\n", pyString(m.Name))
	}
	if m.Description != "" {
		fmt.Fprintf(&b, " \"description\": %s,\n", pyString(m.Description))
	}
	fmt.Fprintf(&b, " \"load_address\": %d,\n \"image_size\": %d,\n", m.LoadAddress, m.ImageSize)
	fmt.Fprintf(&b, " \"input\": {\n  \"file\": %s,\n  \"md5\": %s,\n  \"main_md5\": %s\n },\n",
		pyString(m.InputFile), pyString(m.InputMD5), pyString(m.InputMainMD5))
	fmt.Fprintf(&b, " \"output\": {\n  \"md5\": %s,\n  \"main_md5\": %s\n },\n", pyString(m.OutputMD5), pyString(m.OutputMainMD5))
	writeOps(&b, " ", m.Ops)
	if m.Bootstrap != nil {
		fmt.Fprintf(&b, ",\n \"bootstrap\": {\n  \"input_md5\": %s,\n  \"output_md5\": %s,\n",
			pyString(m.Bootstrap.InputMD5), pyString(m.Bootstrap.OutputMD5))
		writeOps(&b, "  ", m.Bootstrap.Ops)
		b.WriteString("\n }")
	}
	b.WriteString("\n}")
	return b.Bytes()
}

// writeOps writes `"ops": [...]` at indent ind (json.dumps indent=1 layout), without a final newline.
func writeOps(b *bytes.Buffer, ind string, ops []ByteOp) {
	if len(ops) == 0 {
		b.WriteString(ind + "\"ops\": []")
		return
	}
	b.WriteString(ind + "\"ops\": [\n")
	for i, op := range ops {
		fmt.Fprintf(b, "%s {\n%s  \"at\": %s,\n%s  \"hex\": %s\n%s }", ind, ind, pyString(op.At), ind, pyString(op.Hex), ind)
		if i < len(ops)-1 {
			b.WriteString(",")
		}
		b.WriteString("\n")
	}
	b.WriteString(ind + "]")
}

// pyString quotes s like Python's json with ensure_ascii: every character outside ' '..'~' is escaped.
func pyString(s string) string {
	var b strings.Builder
	b.WriteByte('"')
	for _, r := range s {
		switch {
		case r == '"':
			b.WriteString(`\"`)
		case r == '\\':
			b.WriteString(`\\`)
		case r == '\n':
			b.WriteString(`\n`)
		case r == '\r':
			b.WriteString(`\r`)
		case r == '\t':
			b.WriteString(`\t`)
		case r == '\b':
			b.WriteString(`\b`)
		case r == '\f':
			b.WriteString(`\f`)
		case r >= ' ' && r <= '~':
			b.WriteRune(r)
		case r > 0xFFFF:
			hi, lo := utf16.EncodeRune(r)
			fmt.Fprintf(&b, `\u%04x\u%04x`, hi, lo)
		default:
			fmt.Fprintf(&b, `\u%04x`, r)
		}
	}
	b.WriteByte('"')
	return b.String()
}
