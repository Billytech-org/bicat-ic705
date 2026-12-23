// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: docs/rewrite/patcher/SPEC.md section 6 (6.1 format, 6.2 decoding, 6.3 normative encoder rules);
// stream layout as published by H. Okumura, LZSS.C (1989, public domain), with a 0x00-filled window (SPEC 6.2).

package bicatpatch

import "fmt"

const (
	lzWindow   = 4096
	lzStart    = 0xFEE
	lzMinMatch = 3
	lzMaxMatch = 18
	lzMaxDist  = 4095
	lzMaxCand  = 256
)

// Decode produces n image bytes from stream (SPEC 6.2). It returns the image and the stream bytes used.
// A window byte at position q, read after k image bytes, is image[k-d], d = (0xFEE + k - q) mod 4096 in 1..4096;
// a negative index is a never-written window byte, 0x00.
func Decode(stream []byte, n int) ([]byte, int, error) {
	out := make([]byte, 0, n)
	pos, k := 0, 0
	for k < n {
		if pos >= len(stream) {
			return nil, pos, fmt.Errorf("stream ends after %d bytes, %d of %d image bytes produced", pos, k, n)
		}
		ctrl := stream[pos]
		pos++
		for bit := 0; bit < 8 && k < n; bit++ {
			if ctrl>>bit&1 == 1 {
				if pos >= len(stream) {
					return nil, pos, fmt.Errorf("stream ends inside a literal at %d", pos)
				}
				out = append(out, stream[pos])
				pos++
				k++
				continue
			}
			if pos+2 > len(stream) {
				return nil, pos, fmt.Errorf("stream ends inside a reference at %d", pos)
			}
			x, y := int(stream[pos]), int(stream[pos+1])
			pos += 2
			q := x | (y&0xF0)<<4
			l := y&0x0F + lzMinMatch
			if l > n-k {
				l = n - k
			}
			d := (lzStart + k - q) & 0xFFF
			if d == 0 {
				d = lzWindow
			}
			m := k - d
			for t := 0; t < l; t++ {
				if s := m + t; s >= 0 {
					out = append(out, out[s])
				} else {
					out = append(out, 0)
				}
			}
			k += l
		}
	}
	return out, pos, nil
}

// Encode compresses x with the parse of SPEC 6.3. It returns nil as soon as the stream exceeds limit bytes
// (limit < 0: no limit).
//
// Candidates: head[key] is the newest position holding the 3-byte key (+1, 0 = none), link[j] the previous one.
// Positions are linked as the parse passes them, so walking a chain gives j < r in decreasing order; the walk stops
// after 256 same-key entries or when i - j > 4095. A farther candidate replaces the best only if strictly longer.
func Encode(x []byte, limit int) []byte {
	n := len(x)
	head := make([]int32, 1<<24)
	link := make([]int32, n)
	lastKey := n - lzMinMatch
	inserted := 0
	key := func(p int) int { return int(x[p])<<16 | int(x[p+1])<<8 | int(x[p+2]) }

	best := func(i int) (int, int) {
		if i > lastKey {
			return 0, 0
		}
		maxlen := n - i
		if maxlen > lzMaxMatch {
			maxlen = lzMaxMatch
		}
		bl, bj := 0, -1
		j := int(head[key(i)]) - 1
		for c := 0; j >= 0 && c < lzMaxCand; c++ {
			if i-j > lzMaxDist {
				break
			}
			l := 0
			for l < maxlen && x[j+l] == x[i+l] {
				l++
			}
			if l > bl {
				bl, bj = l, j
				if l == maxlen {
					break
				}
			}
			j = int(link[j]) - 1
		}
		if bl == 0 {
			return 0, 0
		}
		return bl, i - bj
	}
	insertUpTo := func(r int) {
		stop := r
		if stop > lastKey+1 {
			stop = lastKey + 1
		}
		for p := inserted; p < stop; p++ {
			h := key(p)
			link[p] = head[h]
			head[h] = int32(p + 1)
		}
		if r > inserted {
			inserted = r
		}
	}

	out := make([]byte, 0, n/2+16)
	ctrlAt, nitems, produced := -1, 8, 0
	for i := 0; i < n; {
		l, d := best(i)
		literal := true
		if l >= lzMinMatch {
			literal = false
			if i+1 < n {
				if l2, _ := best(i + 1); l2 > l {
					literal = true
				}
			}
		}
		if nitems == 8 {
			ctrlAt = len(out)
			out = append(out, 0)
			nitems = 0
		}
		step := 1
		if literal {
			out[ctrlAt] |= 1 << nitems
			out = append(out, x[i])
		} else {
			q := (lzStart + produced - d) & 0xFFF
			out = append(out, byte(q), byte(q>>8<<4|(l-lzMinMatch)))
			step = l
		}
		nitems++
		produced += step
		i += step
		insertUpTo(i)
		if limit >= 0 && len(out) > limit {
			return nil
		}
	}
	return out
}
