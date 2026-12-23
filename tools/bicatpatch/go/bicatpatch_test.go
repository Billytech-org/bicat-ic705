// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: docs/rewrite/patcher/SPEC.md sections 4, 6, 8, 9; own test data (tests/bicatpatch/synth.py,
// bad_patches.json). The parity table is the same as in tests/bicatpatch/test_bicatpatch.py.
//
//	go test ./...                                              unit tests, no firmware
//	BICATPATCH_DAT=/path/705E140.dat go test ./...             + MakePatch == release JSONs, Python/Go parity

package bicatpatch

import (
	"bytes"
	"crypto/md5"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
)

type synthStream struct {
	seed []byte
	ctr  uint32
	buf  []byte
}

func (s *synthStream) byte() byte {
	if len(s.buf) == 0 {
		var c [4]byte
		binary.BigEndian.PutUint32(c[:], s.ctr)
		h := sha256.Sum256(append(append([]byte{}, s.seed...), c[:]...))
		s.buf = h[:]
		s.ctr++
	}
	b := s.buf[0]
	s.buf = s.buf[1:]
	return b
}

// synth mirrors tests/bicatpatch/synth.py.
func synth(seed string, n int) []byte {
	r := &synthStream{seed: []byte(seed)}
	var d []byte
	for len(d) < n {
		t := r.byte() % 4
		ln := int(r.byte()) + 1
		switch {
		case t == 0:
			for k := 0; k < ln; k++ {
				d = append(d, r.byte())
			}
		case t == 1:
			b := r.byte()
			for k := 0; k < ln*3; k++ {
				d = append(d, b)
			}
		case t == 2 && len(d) > 0:
			off := (int(r.byte())<<8 | int(r.byte())) % len(d)
			for k := 0; k < ln; k++ {
				d = append(d, d[off+k])
			}
		default:
			for k := 0; k < ln; k++ {
				d = append(d, r.byte()%4)
			}
		}
	}
	return d[:n]
}

var parity = []struct {
	n             int
	imgMD5, stMD5 string
	stLen         int
}{
	{0, "d41d8cd98f00b204e9800998ecf8427e", "d41d8cd98f00b204e9800998ecf8427e", 0},
	{1, "9e688c58a5487b8eaf69c9e1005ad0bf", "0cb988d042a7f28dd5fe2b55b3f5ac7a", 2},
	{2, "441077cc9e57554dd476bdfb8b8b8102", "a5bb83b82b98f41b359f20dbf9db6e44", 3},
	{3, "30a024b966b392d90a0c2d05e7ec3804", "5e3a99b9e78097c0d5accbf166b09a28", 4},
	{4, "d12dacf27ed8d8a43c50097f9917d95c", "57051d9279724595b13f109335a1bcfa", 5},
	{17, "4e591fac343d7277b84633f751f44bb4", "3abec18cdb9b599a85890fedbfa295c7", 20},
	{18, "dc9b3920f8e99247338f873fb393ff56", "b8e5bfc5addac6b2d4502887eea659fb", 17},
	{19, "02759c4c82e6896b1f60ee4daca18849", "64cf12141528cf37c05ebe4d82874cd9", 17},
	{21, "1f9b9227e2ef346b9fe370cbaabab034", "dd3a3514368ca455b3047cace36f1665", 24},
	{100, "d9914ce425805716decd80ec6d65c780", "dee0531db1c82bba738075e4e553b564", 78},
	{5000, "acafedea5894b79452f31e1db25e0fa9", "4997ec77a68fa9917abb9b56b4c96f3f", 1999},
	{70000, "2ba946171a83fd06608230e1a8715caa", "f77411e454be8491724b026ffd4b9d49", 28604},
	{300000, "073bd4b231ea50634557040588cdd6f4", "6abef5c0efaf35264b23bdb89671bb2e", 118304},
}

func TestEncoderParity(t *testing.T) {
	for _, c := range parity {
		x := synth("bicatpatch-parity-"+strconv.Itoa(c.n), c.n)
		if md5hex(x) != c.imgMD5 {
			t.Fatalf("n=%d: synthetic image MD5 %s, want %s (generator differs from synth.py)", c.n, md5hex(x), c.imgMD5)
		}
		s := Encode(x, -1)
		if md5hex(s) != c.stMD5 || len(s) != c.stLen {
			t.Errorf("n=%d: stream MD5 %s len %d, want %s len %d", c.n, md5hex(s), len(s), c.stMD5, c.stLen)
		}
		img, used, err := Decode(s, c.n)
		if err != nil || !bytes.Equal(img, x) || used != len(s) {
			t.Errorf("n=%d: round trip failed (%v)", c.n, err)
		}
	}
}

func TestEncodeLimit(t *testing.T) {
	x := synth("bicatpatch-parity-5000", 5000)
	if Encode(x, 1998) != nil || len(Encode(x, 1999)) != 1999 {
		t.Fatal("limit")
	}
}

func TestDecodeEdges(t *testing.T) {
	img, used, err := Decode([]byte{0, 0, 0}, 3)
	if err != nil || !bytes.Equal(img, []byte{0, 0, 0}) || used != 3 {
		t.Fatal("unwritten window bytes must read 0x00")
	}
	if img, _, _ = Decode([]byte{0, 0, 0x0F}, 5); !bytes.Equal(img, make([]byte, 5)) {
		t.Fatal("stop at U inside a reference")
	}
	s := Encode([]byte("abcabcabcabcabc"), -1)
	if _, _, err := Decode(s[:len(s)-1], 15); err == nil {
		t.Fatal("short stream accepted")
	}
}

func TestScramble(t *testing.T) {
	body := synth("bicatpatch-scramble", 70000)
	st := Scramble(body)
	if !bytes.Equal(Descramble(st), body) {
		t.Fatal("round trip")
	}
	p := ScrambleInit
	for i := 0; i < 2000; i++ {
		n := HeaderLen + i
		if int(st[i]) != int(body[i])^((p+n-ScrambleKey)&0xFF) {
			t.Fatalf("formula at %d", i)
		}
		p = int(body[i])
	}
}

func TestPatchForm(t *testing.T) {
	data, err := os.ReadFile(filepath.Join("..", "..", "..", "tests", "bicatpatch", "bad_patches.json"))
	if err != nil {
		t.Fatal(err)
	}
	var f struct {
		Cases []struct {
			Name   string `json:"name"`
			Text   string `json:"text"`
			Parses bool   `json:"parses"`
		} `json:"cases"`
	}
	if err := json.Unmarshal(data, &f); err != nil {
		t.Fatal(err)
	}
	for _, c := range f.Cases {
		_, err := ParsePatch([]byte(c.Text))
		if c.Parses && err != nil {
			t.Errorf("%s: refused: %v", c.Name, err)
		}
		if !c.Parses {
			if r := AsRefusal(err); r == nil || r.Class != BadPatch {
				t.Errorf("%s: want BAD_PATCH, got %v", c.Name, err)
			}
		}
	}
	if r := AsRefusal(func() error { _, e := ParsePatch([]byte("{\"name\": \"\xff\"}")); return e }()); r == nil || r.Class != BadPatch {
		t.Error("invalid UTF-8 accepted")
	}
}

func TestApplyOps(t *testing.T) {
	s := &Section{LoadAddress: 0x100, Ops: []Op{{At: 0x100, Data: []byte{1, 2}, Len: 2}, {At: 0x101, IsCopy: true, CopyFrom: 0x100, Len: 3}, {At: 0x108, Data: []byte{}}}}
	w, err := ApplyOps([]byte("ABCD"), s, 8, "image")
	if err != nil || !bytes.Equal(w, []byte{1, 'A', 'B', 'C', 0, 0, 0, 0}) {
		t.Fatalf("apply: %v %x", err, w)
	}
	for _, op := range []Op{{At: 0x107, Data: []byte{0, 0}, Len: 2}, {At: 0xff, Data: []byte{0}, Len: 1}, {At: 0x109, Data: []byte{}}, {At: 0x100, IsCopy: true, CopyFrom: 0x102, Len: 3}} {
		s.Ops = []Op{op}
		if r := AsRefusal(func() error { _, e := ApplyOps([]byte("ABCD"), s, 8, "image"); return e }()); r == nil || r.Class != OpRange {
			t.Errorf("op %+v: want OP_RANGE", op)
		}
	}
}

func TestNoOutputOnRefusal(t *testing.T) {
	d := t.TempDir()
	os.WriteFile(filepath.Join(d, "p.json"), []byte("{}"), 0o644)
	os.WriteFile(filepath.Join(d, "in.dat"), []byte("x"), 0o644)
	if _, err := ApplyFile(filepath.Join(d, "in.dat"), filepath.Join(d, "p.json"), filepath.Join(d, "out.dat"), nil); AsRefusal(err) == nil {
		t.Fatal("want a refusal")
	}
	if ents, _ := os.ReadDir(d); len(ents) != 2 {
		t.Fatal("output or temp file left behind")
	}
}

func TestPyString(t *testing.T) {
	got := pyString("a\"\\\n\x01é\U0001F600~\x7f")
	want := strings.ReplaceAll(`"a\"\\\nU0001U00e9Ud83dUde00~U007f"`, "U", "\\"+"u")
	if got != want {
		t.Fatalf("%s != %s", got, want)
	}
}

func TestScrambleInitFor(t *testing.T) {
	for _, c := range []struct {
		h string
		v byte
	}{{"D\x00wU4.52-E001.00", 0x9B}, {"D\x00wU4.52-J001.00", 0xA0}, {"D\x00wU3.01-E001.00", 0x94}} {
		if got := ScrambleInitFor([]byte(c.h)); got != c.v {
			t.Fatalf("%q: V %#x, want %#x", c.h, got, c.v)
		}
	}
}

// With the official 705J140.dat: V 0xA0, the scrambler reproduces the official domain, the image decodes.
func TestJapanFile(t *testing.T) {
	datPath := os.Getenv("BICATPATCH_DAT_J")
	if datPath == "" {
		t.Skip("set BICATPATCH_DAT_J to the official 705J140.dat")
	}
	dat, err := os.ReadFile(datPath)
	if err != nil {
		t.Fatal(err)
	}
	c, err := OpenContainer(dat)
	if err != nil {
		t.Fatal(err)
	}
	if c.Init != 0xA0 || !bytes.Equal(ScrambleV(c.Body, c.Init), c.Domain()) {
		t.Fatalf("V %#x / domain mismatch", c.Init)
	}
	img, err := c.DecodeMain()
	if err != nil {
		t.Fatal(err)
	}
	if sum := md5.Sum(img); hex.EncodeToString(sum[:]) != "c8202dfae07bca21b2d28f6015346863" {
		t.Fatal("J140 main image MD5")
	}
}

// With the official file: MakePatch reproduces every release patch JSON byte for byte.
func TestMakePatchReleases(t *testing.T) {
	datPath := os.Getenv("BICATPATCH_DAT")
	if datPath == "" {
		t.Skip("set BICATPATCH_DAT to the official 705E140.dat")
	}
	dat, err := os.ReadFile(datPath)
	if err != nil {
		t.Fatal(err)
	}
	c, err := OpenContainer(dat)
	if err != nil {
		t.Fatal(err)
	}
	official, err := c.DecodeMain()
	if err != nil {
		t.Fatal(err)
	}
	paths, _ := filepath.Glob(filepath.Join("..", "..", "..", "release", "patches", "705E140_bicat_*.json"))
	if len(paths) == 0 {
		t.Fatal("no release patches")
	}
	for _, path := range paths {
		want, _ := os.ReadFile(path)
		p, err := ParsePatch(want)
		if err != nil {
			t.Fatal(err)
		}
		img, err := ApplyOps(official, &p.Main, p.Main.ImageSize, "image")
		if err != nil {
			t.Fatal(err)
		}
		mp, err := MakePatch(dat, img, MakeOptions{Name: p.Name, Description: p.Description})
		if err != nil {
			t.Fatal(err)
		}
		sum := md5.Sum(mp.JSON())
		t.Logf("%s: byte-identical=%v output.md5=%s", filepath.Base(path), bytes.Equal(mp.JSON(), want), mp.OutputMD5)
		if !bytes.Equal(mp.JSON(), want) {
			t.Errorf("%s: made JSON differs (MD5 %s)", path, hex.EncodeToString(sum[:]))
		}
	}
}

// The bootstrap section (SPEC 8.4) is written as Python's json.dumps(indent=1) writes it (expected text made with
// Python), after the main ops, also when there are no main ops.
func TestMadePatchJSONBootstrap(t *testing.T) {
	r := func(c byte) string { return strings.Repeat(string(c), 32) }
	m := &MadePatch{LoadAddress: 536891392, ImageSize: 4, InputFile: "705E140.dat", InputMD5: r('a'), InputMainMD5: r('b'),
		OutputMD5: r('c'), OutputMainMD5: r('d'),
		Bootstrap: &MadeBootstrap{InputMD5: r('e'), OutputMD5: r('f'), Ops: []ByteOp{{"0x4604", "ecf19fe5"}, {"0x8000", "00"}}}}
	want := "{\n \"load_address\": 536891392,\n \"image_size\": 4,\n \"input\": {\n  \"file\": \"705E140.dat\",\n  \"md5\": \"" + r('a') +
		"\",\n  \"main_md5\": \"" + r('b') + "\"\n },\n \"output\": {\n  \"md5\": \"" + r('c') + "\",\n  \"main_md5\": \"" + r('d') +
		"\"\n },\n \"ops\": [],\n \"bootstrap\": {\n  \"input_md5\": \"" + r('e') + "\",\n  \"output_md5\": \"" + r('f') +
		"\",\n  \"ops\": [\n   {\n    \"at\": \"0x4604\",\n    \"hex\": \"ecf19fe5\"\n   },\n   {\n    \"at\": \"0x8000\",\n    \"hex\": \"00\"\n   }\n  ]\n }\n}"
	if got := string(m.JSON()); got != want {
		t.Fatalf("bootstrap JSON differs:\n%s\nwant\n%s", got, want)
	}
	if _, err := ParsePatch(m.JSON()); err != nil {
		t.Fatal(err)
	}
}

// BootkeyBootstrap refuses anything but the stock block (no firmware needed for the refusals).
func TestBootkeyRefuses(t *testing.T) {
	for _, b := range [][]byte{make([]byte, BootLen-1), make([]byte, BootLen)} {
		if _, err := BootkeyBootstrap(b); AsRefusal(err) == nil || AsRefusal(err).Class != BootstrapInvalid {
			t.Fatalf("len %d: want BOOTSTRAP_INVALID, got %v", len(b), err)
		}
	}
}
