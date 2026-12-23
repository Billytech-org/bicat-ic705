// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Sources: bicat/bootkey/bootkey.py (the frozen values, copied; tests/bootkey/test_bootkey.py checks that both
// files hold the same bytes) and docs/rewrite/bootkey/DESIGN.md sections 3-4 (hook sites, frozen block).

package bicatpatch

import (
	"encoding/binary"
	"encoding/hex"
	"fmt"
)

// The B-ICAT boot key: our 560 bytes of loader code and two hook words, put into the stock 705E140 bootstrap block.
// The patched block must be the same in every release (Icom's updater then writes it once and skips it after), so
// the result is checked against FrozenBootMD5. The only Icom-derived values are the two stock words that are
// checked before they are replaced, and the MD5s.
const (
	BootkeyCodeOff    = 0x8000
	BootkeyCodeEndMax = 0xF000
	StockBootMD5      = "9f97d0004c205a5d5bb247578098e153" // 705E140 bootstrap block
	FrozenBootMD5     = "6057284ea9d7959f78a21f358e1a6db5" // the frozen boot-key block
	FrozenCodeMD5     = "14fd20caa3598ca4e7f1a22c14bffec8"
	BootkeyCodeHex    = "" +
		"f04f2de9ec319fe533ff2fe10040a0e1e4119fe50000d1e5800010e35800001ad8119fe5b000d1e18008b0e15400001a" +
		"cc119fe50000d1e5000050e35000001ac0519fe502ac85e203bc85e2b8119fe5b060d1e1800086e3b000c1e1010aa0e3" +
		"010050e2fdffff1ab002dae1800010e34100001a1c7f19ee3c8f19ee2800c7e3010080e31c0f09ee0201a0e33c0f09ee" +
		"6ff07ff51d9f19eeb002dae1800010e33100001a1d0f19ee090040e05c119fe5010050e1f7ffff3a000054e350019f05" +
		"50019f15310000eb000050e348919f050300000a44919fe5000054e30140a0030040a013b802d5e1b812dbe103002de9" +
		"0810c1e3b812cbe11d2f19ee0230a0e1b802d5e1080020e2b802c5e1b002dae1800010e30900001a1d0f19ee021040e0" +
		"fcc09fe50c0051e10400002a031040e0090051e1f4ffff3a0030a0e1efffffea0300bde8080000e2b8c2d5e108c0cce3" +
		"00c08ce1b8c2c5e1081001e2b8c2dbe108c0cce301c08ce1b8c2cbe1020118e30201a0035c0f090e1c7f09ee88109fe5" +
		"b060c1e10400a0e1f04fbde894f09fe5001090e5042090e5010a51e31300003a84309fe5030051e11000008a010a52e3" +
		"0e00003a020552e30c00008a083080e2013083e0203043e2ffc0a0e32020a0e30110d3e401c00ce0012052e2fbffff1a" +
		"ff005ce30100000a0100a0e31eff2fe10000a0e31eff2fe1b44500200400fefc0818fffc204f00200030fefc2070fefc" +
		"00ca9a3b000001180000601800c2eb0b005a62020020bcbe08460020f8ff5e00"
)

// BootkeyHooks: (bootstrap offset, our word, the stock word it replaces).
var BootkeyHooks = [][3]uint32{
	{0x4604, 0xE59FF1EC, 0xEBFFFFEA}, // slot choice: "bl 0x200045b4" -> "ldr pc, [pc, #0x1ec]"
	{0x47F8, 0x18008000, 0x00000000}, // zero pad after the tag text -> bootkey entry 0x18008000
}

// BootkeyBootstrap turns the stock 705E140 bootstrap block into the frozen boot-key block (the frozen block is
// returned unchanged). Anything else is refused (BOOTSTRAP_INVALID).
func BootkeyBootstrap(stock []byte) ([]byte, error) {
	if len(stock) != BootLen {
		return nil, refuse(BootstrapInvalid, "boot key: bootstrap is %d bytes, expected 0x%x", len(stock), BootLen)
	}
	switch md5hex(stock) {
	case FrozenBootMD5:
		return append([]byte(nil), stock...), nil
	case StockBootMD5:
	default:
		return nil, refuse(BootstrapInvalid, "boot key: bootstrap MD5 %s is not the stock 705E140 block", md5hex(stock))
	}
	code, err := hex.DecodeString(BootkeyCodeHex)
	if err != nil || md5hex(code) != FrozenCodeMD5 || BootkeyCodeOff+len(code) > BootkeyCodeEndMax {
		return nil, fmt.Errorf("boot key: the frozen code does not match its MD5")
	}
	b := append([]byte(nil), stock...)
	for _, c := range b[BootkeyCodeOff : BootkeyCodeOff+len(code)] {
		if c != 0xFF {
			return nil, refuse(BootstrapInvalid, "boot key: code area 0x%x.. is not free", BootkeyCodeOff)
		}
	}
	for _, h := range BootkeyHooks {
		if cur := binary.LittleEndian.Uint32(b[h[0]:]); cur != h[2] {
			return nil, refuse(BootstrapInvalid, "boot key: 0x%x holds %#x, expected the stock %#x", h[0], cur, h[2])
		}
		binary.LittleEndian.PutUint32(b[h[0]:], h[1])
	}
	copy(b[BootkeyCodeOff:], code)
	if got := md5hex(b); got != FrozenBootMD5 {
		return nil, refuse(BootstrapInvalid, "boot key: patched bootstrap MD5 %s, frozen value %s", got, FrozenBootMD5)
	}
	return b, nil
}
