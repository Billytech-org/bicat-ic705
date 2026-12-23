// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: docs/rewrite/patcher/SPEC.md section 9 (patch process, step order), 10 (checks, rebuild),
// 11.3 (output written atomically), 12 (named intermediate values).

package bicatpatch

import (
	"bytes"
	"crypto/md5"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
)

// Report collects the named values of SPEC section 12 in the order they appear. It may be nil.
type Report struct {
	keys []string
	vals map[string]any
}

func NewReport() *Report { return &Report{vals: map[string]any{}} }

func (r *Report) Set(k string, v any) {
	if r == nil {
		return
	}
	if _, ok := r.vals[k]; !ok {
		r.keys = append(r.keys, k)
	}
	r.vals[k] = v
}

func (r *Report) Get(k string) any {
	if r == nil {
		return nil
	}
	return r.vals[k]
}

func (r *Report) Keys() []string { return append([]string(nil), r.keys...) }

// MarshalJSON writes the values as one JSON object, in order.
func (r *Report) MarshalJSON() ([]byte, error) {
	var b bytes.Buffer
	b.WriteString("{")
	for i, k := range r.keys {
		if i > 0 {
			b.WriteString(",")
		}
		kj, _ := json.Marshal(k)
		vj, err := json.Marshal(r.vals[k])
		if err != nil {
			return nil, err
		}
		b.WriteString("\n ")
		b.Write(kj)
		b.WriteString(": ")
		b.Write(vj)
	}
	b.WriteString("\n}")
	return b.Bytes(), nil
}

// Result of steps 1-11.
type Result struct {
	Output []byte
	Report *Report
}

func md5hex(b []byte) string { s := md5.Sum(b); return hex.EncodeToString(s[:]) }

func inputIntermediates(c *Container, r *Report) {
	r.Set("in_container_size", len(c.Data))
	r.Set("in_container_md5", md5hex(c.Data))
	r.Set("in_header_md5", md5hex(c.Header()))
	r.Set("in_domain_md5", md5hex(c.Domain()))
	r.Set("in_digest", hex.EncodeToString(c.Digest()))
	r.Set("in_trailer_md5", md5hex(c.Trailer()))
	r.Set("in_body_md5", md5hex(c.Body))
	r.Set("in_bootstrap_md5", md5hex(c.Bootstrap()))
	r.Set("in_packed_len", c.PackedLen)
	r.Set("in_image_len", c.ImageLen)
	r.Set("in_packed_md5", md5hex(c.Stream()))
	r.Set("tail_md5", md5hex(c.Fixed()))
}

// Info fills r with the section-12 values of an input container (in_*, tail_md5, main_md5).
func Info(data []byte, r *Report) (*Container, []byte, error) {
	c, err := OpenContainer(data)
	if err != nil {
		return nil, nil, err
	}
	inputIntermediates(c, r)
	img, err := c.DecodeMain()
	if err != nil {
		return c, nil, err
	}
	r.Set("main_md5", md5hex(img))
	return c, img, nil
}

func expect(class, what, want, got string) error {
	if want != got {
		return refuse(class, "%s: expected MD5 %s, found %s", what, want, got)
	}
	return nil
}

// CheckBootstrap is step 9 / SPEC 10.3. Errors are *Refusal with class BOOTSTRAP_INVALID.
func CheckBootstrap(boot, official []byte) error {
	if len(boot) != BootLen {
		return refuse(BootstrapInvalid, "bootstrap is %d bytes, must be 0x%x", len(boot), BootLen)
	}
	if !bytes.Equal(boot[:8], ARMVectors) {
		return refuse(BootstrapInvalid, "bootstrap does not start with the ARM vector pattern")
	}
	if !bytes.Equal(boot[TagAt:TagAt+len(Tag)], official[TagAt:TagAt+len(Tag)]) {
		return refuse(BootstrapInvalid, "bootstrap A/B tag at 0x%x changed: the updater would overwrite slot A", TagAt)
	}
	return nil
}

// Run carries out steps 1-11 on a patch file's bytes and the input container's bytes.
func Run(patchJSON, input []byte, r *Report) (*Result, error) {
	p, err := ParsePatch(patchJSON)
	if err != nil {
		return nil, err
	}
	return RunPatch(p, input, r)
}

// RunPatch carries out steps 2-11 with an already parsed patch. Errors are *Refusal. r may be nil.
func RunPatch(p *Patch, input []byte, r *Report) (*Result, error) {
	if r == nil {
		r = NewReport()
	}
	// 2.
	if got := md5hex(input); got != p.InputMD5 {
		name := p.InputFile
		if name == "" {
			name = "the official firmware file"
		}
		return nil, refuse(InputMD5, "input MD5 %s, the patch was made for %s (MD5 %s). Download %s from Icom and use it unchanged.", got, name, p.InputMD5, name)
	}
	// 3.-4.
	c, img, err := Info(input, r)
	if err != nil {
		return nil, err
	}
	// 5.
	if err := expect(MainMD5, "decoded official main image", p.InputMainMD5, md5hex(img)); err != nil {
		return nil, err
	}
	// 6.-7.
	size := p.Main.ImageSize
	if size < 0 {
		size = int64(len(img))
	}
	patched, err := ApplyOps(img, &p.Main, size, "image")
	if err != nil {
		return nil, err
	}
	r.Set("patched_main_md5", md5hex(patched))
	r.Set("patched_main_len", len(patched))
	if err := expect(PatchedMainMD5, "patched main image", p.OutputMainMD5, md5hex(patched)); err != nil {
		return nil, err
	}
	// 8.
	official := c.Bootstrap()
	boot := official
	if b := p.Bootstrap; b != nil {
		if err := expect(BootstrapMD5, "official bootstrap", b.InputMD5, md5hex(official)); err != nil {
			return nil, err
		}
		if boot, err = ApplyOps(official, b, b.ImageSize, "bootstrap"); err != nil {
			return nil, err
		}
		r.Set("patched_bootstrap_md5", md5hex(boot))
		if err := expect(PatchedBootstrapMD5, "patched bootstrap", b.OutputMD5, md5hex(boot)); err != nil {
			return nil, err
		}
	}
	// 9.
	if err := CheckBootstrap(boot, official); err != nil {
		return nil, err
	}
	// 10.
	stream := Encode(patched, SlotLen-8)
	if stream == nil {
		return nil, refuse(SlotOverflow, "compressed image exceeds the main slot (%d bytes for the stream)", SlotLen-8)
	}
	r.Set("out_packed_len", len(stream))
	r.Set("out_packed_md5", md5hex(stream))
	// 11.
	out, body, domain := c.Rebuild(boot, stream, len(patched))
	r.Set("out_body_md5", md5hex(body))
	r.Set("out_bootstrap_md5", md5hex(body[:BootLen]))
	r.Set("out_domain_md5", md5hex(domain))
	r.Set("out_digest", hex.EncodeToString(out[DomainEnd:DomainEnd+DigestLen]))
	r.Set("out_header_md5", md5hex(out[:HeaderLen]))
	r.Set("out_trailer_md5", md5hex(out[DomainEnd+DigestLen:]))
	r.Set("output_md5", md5hex(out))
	r.Set("output_size", len(out))
	if err := expect(OutputMD5, "rebuilt container", p.OutputMD5, md5hex(out)); err != nil {
		return nil, err
	}
	return &Result{Output: out, Report: r}, nil
}

// WriteAtomic writes data under path via a temp file in the same folder and a rename (step 12, SPEC 11.3).
func WriteAtomic(path string, data []byte) error {
	f, err := os.CreateTemp(filepath.Dir(path), ".bicatpatch_*.part")
	if err != nil {
		return err
	}
	tmp := f.Name()
	if _, err = f.Write(data); err == nil {
		err = f.Sync()
	}
	if cerr := f.Close(); err == nil {
		err = cerr
	}
	if err == nil {
		err = os.Rename(tmp, path)
	}
	if err != nil {
		os.Remove(tmp)
	}
	return err
}

// ApplyFile carries out steps 1-12 on files. A refusal is a *Refusal; any other error is I/O. No output file is
// written unless the result is returned.
func ApplyFile(inputPath, patchPath, outputPath string, r *Report) (*Result, error) {
	pf, err := os.Open(patchPath)
	if err != nil {
		return nil, bad("cannot read the patch file: %v", err)
	}
	pdata, err := io.ReadAll(io.LimitReader(pf, MaxPatchFile+1))
	pf.Close()
	if err != nil {
		return nil, bad("cannot read the patch file: %v", err)
	}
	p, err := ParsePatch(pdata)
	if err != nil {
		return nil, err
	}
	input, err := os.ReadFile(inputPath)
	if err != nil {
		return nil, err
	}
	res, err := RunPatch(p, input, r)
	if err != nil {
		return nil, err
	}
	if err := WriteAtomic(outputPath, res.Output); err != nil {
		return nil, err
	}
	return res, nil
}

// AsRefusal returns the *Refusal inside err, or nil for an I/O error.
func AsRefusal(err error) *Refusal {
	var r *Refusal
	if errors.As(err, &r) {
		return r
	}
	return nil
}
