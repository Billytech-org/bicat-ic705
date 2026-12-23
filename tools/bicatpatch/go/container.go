// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: docs/rewrite/patcher/SPEC.md sections 3, 4, 5, 10 (container layout, domain scrambling, body layout,
// container checks and rebuild); MD5 = RFC 1321 (Go crypto/md5).

package bicatpatch

import (
	"bytes"
	"crypto/md5"
	"encoding/binary"
)

// Container layout and body constants of 705E140 / 705J140 (SPEC sections 3, 4.2, 5, 7).
const (
	HeaderLen      = 0x64     // S
	DomainLen      = 0x9C0000 // header u32 at 0x38
	DomainEnd      = HeaderLen + DomainLen
	DigestLen      = 16
	DomainLenField = 0x38
	ScrambleKey    = 0x19 // K
	ScrambleInit   = 0x9B // V of 705E140 (705J140: 0xA0); per file: ScrambleInitFor(header)
	VersionAt      = 4    // header [4, 12): version field, "4.52-E00" (E140) / "4.52-J00" (J140)
	VersionLen     = 8
	BootLen        = 0x10000
	MainAt         = 0x10000
	StreamAt       = 0x10008
	SlotEnd        = 0x262000
	SlotLen        = SlotEnd - MainAt // 0x252000
	TagAt          = 0x4F00
	LoadAddress    = 0x20005000
	MaxImage       = 16 << 20
)

var (
	// Tag is the A/B-capable bootstrap tag (SPEC 5.2, 5.4).
	Tag = []byte("SX4075 V0.10-000")
	// ARMVectors are two words 0xE59FF018, little-endian (SPEC 5.2).
	ARMVectors = []byte{0x18, 0xf0, 0x9f, 0xe5, 0x18, 0xf0, 0x9f, 0xe5}
)

// ScrambleInitFor returns V for a container header (SPEC 4.2): the sum of the version field [4, 12) mod 256
// (0x9B for 705E140, 0xA0 for 705J140).
func ScrambleInitFor(header []byte) byte {
	var v byte
	for _, b := range header[VersionAt : VersionAt+VersionLen] {
		v += b
	}
	return v
}

// Scramble returns the stored domain for a clear body with the 705E140 V.
func Scramble(body []byte) []byte { return ScrambleV(body, ScrambleInit) }

// Descramble returns the clear body for a stored domain with the 705E140 V.
func Descramble(stored []byte) []byte { return DescrambleV(stored, ScrambleInit) }

// ScrambleV returns the stored domain for a clear body (SPEC 4.1):
// c[n] = p[n] xor ((p[n-1] + n - K) mod 256), n = start + index, p[start-1] = V.
func ScrambleV(body []byte, v byte) []byte {
	out := make([]byte, len(body))
	p := v
	k := byte(HeaderLen - ScrambleKey)
	for i, b := range body {
		out[i] = b ^ (p + k)
		p = b
		k++
	}
	return out
}

// DescrambleV returns the clear body for a stored domain (SPEC 4.1).
func DescrambleV(stored []byte, v byte) []byte {
	out := make([]byte, len(stored))
	p := v
	k := byte(HeaderLen - ScrambleKey)
	for i, c := range stored {
		p = c ^ (p + k)
		out[i] = p
		k++
	}
	return out
}

// Container is a checked input container.
type Container struct {
	Data      []byte // whole file
	Body      []byte // descrambled domain
	PackedLen int    // P
	ImageLen  int    // U
	Init      byte   // V of this file
}

func (c *Container) Header() []byte    { return c.Data[:HeaderLen] }
func (c *Container) Domain() []byte    { return c.Data[HeaderLen:DomainEnd] }
func (c *Container) Digest() []byte    { return c.Data[DomainEnd : DomainEnd+DigestLen] }
func (c *Container) Trailer() []byte   { return c.Data[DomainEnd+DigestLen:] }
func (c *Container) Bootstrap() []byte { return c.Body[:BootLen] }
func (c *Container) Stream() []byte    { return c.Body[StreamAt : StreamAt+c.PackedLen] }
func (c *Container) Fixed() []byte     { return c.Body[SlotEnd:] }

// OpenContainer runs the input checks of SPEC 10.1 and descrambles the domain (process step 3).
// Errors are *Refusal with class CONTAINER.
func OpenContainer(data []byte) (*Container, error) {
	if len(data) < DomainEnd+DigestLen {
		return nil, refuse(ContainerBad, "file is %d bytes, shorter than header + domain + digest (%d)", len(data), DomainEnd+DigestLen)
	}
	if v := binary.LittleEndian.Uint32(data[DomainLenField:]); v != DomainLen {
		return nil, refuse(ContainerBad, "header domain length 0x%x, expected 0x%x", v, DomainLen)
	}
	domain := data[HeaderLen:DomainEnd]
	sum := md5.Sum(domain)
	if !bytes.Equal(sum[:], data[DomainEnd:DomainEnd+DigestLen]) {
		return nil, refuse(ContainerBad, "domain digest does not verify (found %x, computed %x)", data[DomainEnd:DomainEnd+DigestLen], sum)
	}
	init := ScrambleInitFor(data[:HeaderLen])
	body := DescrambleV(domain, init)
	if !bytes.Equal(body[:8], ARMVectors) {
		return nil, refuse(ContainerBad, "descrambled body does not start with the ARM vector pattern")
	}
	if !bytes.Equal(body[TagAt:TagAt+len(Tag)], Tag) {
		return nil, refuse(ContainerBad, "bootstrap A/B tag not found at body 0x%x", TagAt)
	}
	p := int64(binary.LittleEndian.Uint32(body[MainAt:]))
	u := int64(binary.LittleEndian.Uint32(body[MainAt+4:]))
	if !(p > 0 && 8+p <= SlotLen) {
		return nil, refuse(ContainerBad, "main header packed length %d out of range", p)
	}
	if !(u > 0 && u <= MaxImage) {
		return nil, refuse(ContainerBad, "main header image length %d out of range", u)
	}
	for _, b := range body[StreamAt+int(p) : SlotEnd] {
		if b != 0xFF {
			return nil, refuse(ContainerBad, "main slot fill after the packed stream is not all 0xFF")
		}
	}
	if body[SlotEnd] == 0xFF {
		return nil, refuse(ContainerBad, "body byte 0x%x (start of the fixed region) is 0xFF", SlotEnd)
	}
	return &Container{Data: data, Body: body, PackedLen: int(p), ImageLen: int(u), Init: init}, nil
}

// DecodeMain decodes the main image (process step 4). Errors are *Refusal with class CONTAINER.
func (c *Container) DecodeMain() ([]byte, error) {
	img, _, err := Decode(c.Stream(), c.ImageLen)
	if err != nil {
		return nil, refuse(ContainerBad, "main image does not decode: %v", err)
	}
	if !bytes.Equal(img[:8], ARMVectors) {
		return nil, refuse(ContainerBad, "decoded main image does not start with the ARM vector pattern")
	}
	return img, nil
}

// Rebuild assembles the output container (SPEC 10.2). It returns the output, the new body and the new domain.
// The caller has checked 8 + len(stream) <= SlotLen and len(bootstrap) == BootLen.
func (c *Container) Rebuild(bootstrap, stream []byte, imageLen int) (out, body, domain []byte) {
	body = make([]byte, 0, DomainLen)
	body = append(body, bootstrap...)
	sec := bytes.Repeat([]byte{0xFF}, SlotLen)
	binary.LittleEndian.PutUint32(sec[0:], uint32(len(stream)))
	binary.LittleEndian.PutUint32(sec[4:], uint32(imageLen))
	copy(sec[8:], stream)
	body = append(body, sec...)
	body = append(body, c.Fixed()...)
	domain = ScrambleV(body, c.Init)
	sum := md5.Sum(domain)
	out = make([]byte, 0, len(c.Data))
	out = append(out, c.Header()...)
	out = append(out, domain...)
	out = append(out, sum[:]...)
	out = append(out, c.Trailer()...)
	return out, body, domain
}
