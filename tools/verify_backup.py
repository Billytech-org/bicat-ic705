#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Check a BACKUP.APP backup (\\IC-705\\BACKUP\\<date>_<unit>\\ from the SD card) on a PC.

Usage:
  python3 verify_backup.py FOLDER [--dat 705E140.dat | --dats DIR] [--gate-out DIR] [--split DIR]

FOLDER holds FLASH.BIN (IC704, 16 MiB), EEPROM.BIN (settings EEPROM, 256 KiB, Icom's logical layout), MANIFEST.TXT
and SHA256.TXT, as BACKUP.APP writes them (docs/rewrite/backup/DESIGN.md). Checks, each printed PASS / FAIL (WARN and
INFO lines do not change the result):
  1. the manifest says result=GOOD (or FLASH_ONLY), flash "identical" in pass 2, format 1
  2. FLASH.BIN is 16 MiB; its SHA-256 equals the manifest (pass 1 and pass 2) and SHA256.TXT
  3. flash not blank / stuck; bootstrap reset vectors at 0
  4. slot marker sector 0xBF0000 = the tag + 0xFF (slot B) or all 0xFF (slot A), as the manifest says
  5. each slot's main header is sane and its LZSS stream decodes to the stated length; version strings; which slot
     holds a B-ICAT runtime (BACKUP.APP runs on B-ICAT, so the running slot must)
  6. with --dat / --dats: flash[0:0x600000] (bootstrap + slot A) equals the decoded official body
     ("code region matches 705E140.dat"), the resources (0xC00000) equal it too; which slot holds the official main
  7. EEPROM, its own result line: manifest GOOD, pass 2 identical, 256 KiB, SHA-256 as the manifest / SHA256.TXT, not
     one repeated byte; Icom's two SUM8 records at logical 0x3FB47 / 0x3FB51 (705E140 FUN_2005e518) are INFO / WARN
RESULT: GOOD DUMP only if every flash check passed AND the code region matched an official .dat (the EEPROM has its
own "EEPROM RESULT" line and does not change it: restore_slot_a.py's gate is about the flash).

--gate-out DIR   for a GOOD DUMP, write DIR/<yyyymmdd_hhmmss>_sdbackup/ with ic704_read1.bin, ic704_read2.bin and
                 report.txt in the layout grab_ic704.py uses, so tools/restore_slot_a.py --out DIR accepts it as its
                 GOOD DUMP backup (see DESIGN.md "Hand-off to restore_slot_a.py"). read1 and read2 are both FLASH.BIN:
                 the second independent read was made on the radio (pass 2, compared byte for byte); the report says so.
--split DIR      write EE_CHIP0.BIN / EE_CHIP1.BIN, the two physical GT24C1024 images (I2C 0x50/0x51 and 0x52/0x53),
                 from Icom's 64-byte stripe mapping (705E140 FUN_2005c32c), e.g. for a clip programmer.
Read-only on FOLDER. Exit code 0: GOOD DUMP (or GOOD BACKUP without --dat) and EEPROM GOOD; 3: the same but the
EEPROM not usable; 1: not trustworthy."""
import argparse
import datetime as dt
import hashlib
import re
import shutil
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import bicatpatch as bp                     # noqa: E402  (own container + LZSS code, docs/rewrite/patcher/SPEC.md)
from bicatpatch import lzss                 # noqa: E402

FLASH_SIZE = 0x1000000
EE_SIZE = 0x40000
CODE_SPAN = 0x600000                        # bootstrap + slot A: what grab_ic704 / restore_slot_a compare
SLOT_A, SLOT_B, SLOT_LEN = 0x010000, 0x600000, 0x5F0000
MARK_AT, MARKER = 0xBF0000, b"SX4075 V0.10-000"
RES_AT, RES_LEN = 0xC00000, 0x3C0000       # body 0x600000..0x9C0000 -> flash 0xC00000 (SPEC 5.4)
RESET_VECTORS = bytes.fromhex("18f09fe518f09fe5")
IMG_BASE, BICAT_ENTRY = 0x20005000, 0x2036a000

results, ee_results, lines = [], [], []
GROUP = [results]                            # checks go to the flash list unless an EEPROM check runs


def say(s=""):
    lines.append(s)
    print(s)


def check(name, ok, detail=""):
    GROUP[0].append(bool(ok))
    say(f"[{'PASS' if ok else 'FAIL'}] {name}" + (f" - {detail}" if detail else ""))
    return ok


def note(kind, name, detail=""):
    say(f"[{kind}] {name}" + (f" - {detail}" if detail else ""))


def manifest(folder):
    m = {}
    p = folder / "MANIFEST.TXT"
    if not p.is_file():
        return None
    for ln in p.read_text(encoding="latin-1").splitlines():
        if "=" in ln and not ln.startswith("#"):
            k, v = ln.split("=", 1)
            m[k.strip()] = v.strip()
    return m


def ee_physical(logical):
    """Icom's mapping (705E140 FUN_2005c32c): phys = (L & 0x3f) + ((L >> 6) & 1) * 0x20000 + (L >> 7) * 0x40."""
    phys = bytearray(EE_SIZE)
    for L in range(0, EE_SIZE, 64):
        p = ((L >> 6) & 1) * 0x20000 + (L >> 7) * 0x40
        phys[p:p + 64] = logical[L:L + 64]
    return bytes(phys[:0x20000]), bytes(phys[0x20000:])


def slot_info(flash, at, name):
    psz, usz = struct.unpack_from("<II", flash, at)
    if not (0 < psz <= SLOT_LEN - 8 and 0 < usz <= 0x400000):
        note("INFO", f"slot {name} @ {at:#08x}", "no main image header (empty or erased)")
        return None
    try:
        img, _used = lzss.decode(flash[at + 8:at + 8 + psz], usz)
    except Exception as e:      # noqa: BLE001  corrupt stream
        check(f"slot {name}: LZSS stream decodes", False, str(e))
        return None
    if not check(f"slot {name}: main header sane, LZSS decodes to the stated length", len(img) == usz,
                 f"packed {psz:#x}, image {usz:#x}"):
        return None
    vers = sorted(set(m.decode() for m in re.findall(rb"AVSX\d{4} V\d\.\d\d-[A-Z]\d\d", img)))
    bicat = any(len(img) > e - IMG_BASE + 16 and img[e - IMG_BASE + 8:e - IMG_BASE + 12] == b"BCAT"
                for e in (BICAT_ENTRY, BICAT_ENTRY + 0x200))       # E141's entry is 0x2036a200 (docs/F141.md)
    note("INFO", f"slot {name}", f"{', '.join(vers) or 'no version string'}; "
         + ("B-ICAT runtime present" if bicat else "no B-ICAT runtime (stock main image)")
         + f"; image md5 {hashlib.md5(img).hexdigest()}")
    return {"img": img, "bicat": bicat, "vers": vers}


def official_body(dat):
    c = bp.open_container(dat.read_bytes())
    return bytes(c.body)


def with_bootkey(body):
    """the official body with the frozen B-ICAT boot-key boot block (default in every B-ICAT release since
    2026-12-08, bicat/bootkey), or None"""
    try:
        sys.path.insert(0, str(HERE.parent / "bicat" / "bootkey"))
        import bootkey
        return bootkey.patch_bootstrap(body[:0x10000]) + body[0x10000:]
    except Exception:  # noqa: BLE001
        return None


def code_equal(flash, body):
    """(equal, which boot block): flash[0:CODE_SPAN] against the official body with Icom's or the boot-key block"""
    if flash[:CODE_SPAN] == body[:CODE_SPAN]:
        return True, "Icom's boot block"
    bk = with_bootkey(body)
    if bk is not None and flash[:CODE_SPAN] == bk[:CODE_SPAN]:
        return True, "B-ICAT boot-key boot block (frozen, MD5 6057284e...)"
    return False, None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder", type=Path)
    ap.add_argument("--dat", type=Path, help="official Icom .dat of the installed base version (705E140.dat)")
    ap.add_argument("--dats", type=Path, help="folder of official 705*.dat files: use the one that matches")
    ap.add_argument("--gate-out", type=Path, help="export a GOOD DUMP for restore_slot_a.py (its --out folder)")
    ap.add_argument("--split", type=Path, help="write the two physical EEPROM chip images here")
    a = ap.parse_args()
    f = a.folder
    say(f"B-ICAT backup check: {f}")

    m = manifest(f)
    if not check("MANIFEST.TXT present", m is not None):
        return finish(a, False, None)
    check("manifest format 1", m.get("format") == "1", m.get("format", "missing"))
    res = m.get("result", "missing")
    check("manifest result GOOD (or FLASH_ONLY) for the flash", res == "GOOD" or res.startswith("FLASH_ONLY"), res)
    note("INFO", "made", f"{m.get('date', '?')} by {m.get('tool', '?')}, runtime API {m.get('runtime_api', '?')}, "
         f"unit {m.get('unit', '?').split()[0]}, power {m.get('power', '?')}")
    check("flash: pass 2 identical on the radio", m.get("flash.pass2", "").startswith("identical"),
          m.get("flash.pass2", "missing").split(" (")[0])

    fl_p, ee_p = f / "FLASH.BIN", f / "EEPROM.BIN"
    flash = fl_p.read_bytes() if fl_p.is_file() else b""
    ee = ee_p.read_bytes() if ee_p.is_file() else b""
    check("FLASH.BIN is 16 MiB", len(flash) == FLASH_SIZE, f"{len(flash)} bytes")
    hf, he = hashlib.sha256(flash).hexdigest(), hashlib.sha256(ee).hexdigest()
    say(f"FLASH.BIN  sha256 {hf}")
    say(f"EEPROM.BIN sha256 {he}")
    check("FLASH.BIN SHA-256 = manifest (pass 1 and pass 2)",
          hf == m.get("flash.sha256") == m.get("flash.pass2_sha256"))
    sums = f / "SHA256.TXT"
    want = {}
    if sums.is_file():
        want = dict((ln.split()[1], ln.split()[0]) for ln in sums.read_text().splitlines() if len(ln.split()) == 2)
        check("SHA256.TXT agrees (FLASH.BIN)", want.get("FLASH.BIN") == hf)
    if len(flash) != FLASH_SIZE:
        return finish(a, False, None)

    blank = flash.count(0xFF) == len(flash) or flash.count(0) == len(flash)
    check("flash not blank / not stuck", not blank and len(set(flash[:4096])) > 8)
    check("bootstrap reset vectors at 0x0", flash[:8] == RESET_VECTORS, flash[:8].hex())

    sec = flash[MARK_AT:MARK_AT + 0x1000]
    if sec == MARKER + b"\xff" * (0x1000 - 16):
        mark, running = "set (SX4075 V0.10-000 + 0xFF)", "B"
    elif sec == b"\xff" * 0x1000:
        mark, running = "erased", "A"
    else:
        mark, running = "UNEXPECTED content", "?"
    check("slot marker sector 0xBF0000 is the tag + 0xFF or erased", running != "?", mark)
    check("manifest running slot agrees with the marker", m.get("running_slot", "")[:1] == running,
          f"marker -> slot {running}, manifest says {m.get('running_slot', '?')[:1]}")

    sa = slot_info(flash, SLOT_A, "A (0x010000)")
    sb = slot_info(flash, SLOT_B, "B (0x600000)")
    run = sa if running == "A" else sb if running == "B" else None
    check(f"running slot {running} holds a B-ICAT runtime (BACKUP.APP runs on B-ICAT)", bool(run and run["bicat"]))

    dat = a.dat
    if not dat and a.dats and a.dats.is_dir():
        for cand in sorted(a.dats.glob("705*.dat")):
            try:
                if code_equal(flash, official_body(cand))[0]:
                    dat = cand
                    break
            except Exception as e:      # noqa: BLE001  not an IC-705 .dat
                note("INFO", f"skip {cand.name}", str(e))
    code_match = False
    if dat:
        body = official_body(dat)
        bk = with_bootkey(body)
        boot_ok = flash[:0x10000] == body[:0x10000] or (bk is not None and flash[:0x10000] == bk[:0x10000])
        check(f"bootstrap equals {dat.name} (Icom's, or with the B-ICAT boot key)", boot_ok,
              "Icom's" if flash[:0x10000] == body[:0x10000] else "boot key" if boot_ok else "")
        code_match, which = code_equal(flash, body)
        if code_match:
            check(f"code region matches {dat.name}", True, f"flash[0:{CODE_SPAN:#x}] = decoded body ({which}): slot A is the official main")
        else:
            n = sum(x != y for x, y in zip(flash[:CODE_SPAN], body[:CODE_SPAN]))
            b_off = flash[SLOT_B:SLOT_B + SLOT_LEN] == body[0x10000:CODE_SPAN]
            check(f"code region matches {dat.name}", False, f"{n} bytes differ in 0..{CODE_SPAN:#x}"
                  + ("; slot B holds the official main instead (A/B swapped by a later update)" if b_off else ""))
        check(f"resources (0xC00000) equal {dat.name}", flash[RES_AT:RES_AT + RES_LEN] == body[CODE_SPAN:CODE_SPAN + RES_LEN])
    else:
        note("WARN", "no official .dat given: the code region was not compared (no GOOD DUMP for restore_slot_a.py)")

    GROUP[0] = ee_results                                    # EEPROM checks: their own result line
    check("EEPROM: manifest result GOOD", m.get("result") == "GOOD", m.get("result", "missing"))
    check("EEPROM: pass 2 identical on the radio", m.get("eeprom.pass2", "").startswith("identical"),
          m.get("eeprom.pass2", "missing").split(" (")[0])
    check("EEPROM.BIN is 256 KiB", len(ee) == EE_SIZE, f"{len(ee)} bytes")
    check("EEPROM.BIN SHA-256 = manifest (pass 1 and pass 2)", he == m.get("eeprom.sha256") == m.get("eeprom.pass2_sha256"))
    if sums.is_file():
        check("SHA256.TXT agrees (EEPROM.BIN)", want.get("EEPROM.BIN") == he)
    if len(ee) == EE_SIZE:
        check("EEPROM not blank (all one value = the read path returned nothing)", len(set(ee)) > 1)
        for at, n in ((0x3FB47, 9), (0x3FB51, 10)) if len(set(ee)) > 1 else ():   # Icom's own check (FUN_2005e518)
            ok = sum(ee[at:at + n]) & 0xFF == ee[at + n]
            note("INFO" if ok else "WARN", f"EEPROM SUM8 record at {at:#x}", "ok" if ok else
                 "sum differs (Icom then resets that record; normal on a radio that never stored it)")
        if a.split:
            a.split.mkdir(parents=True, exist_ok=True)
            c0, c1 = ee_physical(ee)
            (a.split / "EE_CHIP0.BIN").write_bytes(c0)
            (a.split / "EE_CHIP1.BIN").write_bytes(c1)
            note("INFO", "EEPROM split", f"{a.split}/EE_CHIP0.BIN (I2C 0x50/0x51, even 64-byte stripes), EE_CHIP1.BIN (0x52/0x53)")
    return finish(a, code_match, dat)


def finish(a, code_match, dat):
    ok = all(results)
    ee_ok = bool(ee_results) and all(ee_results)
    say("EEPROM RESULT: " + ("GOOD" if ee_ok else "NOT USABLE - the flash result below does not depend on it"))
    if ok and code_match:
        say("RESULT: GOOD DUMP - keep it")
    elif ok and not dat:
        say("RESULT: GOOD BACKUP (not compared with an official .dat; give --dat for the GOOD DUMP check)")
    else:
        say("RESULT: NOT TRUSTWORTHY - do not rely on this backup")
    if a.gate_out:
        if ok and code_match:
            out = a.gate_out / (dt.datetime.now().strftime("%Y%m%d_%H%M%S") + "_sdbackup")
            out.mkdir(parents=True, exist_ok=False)
            for n in (1, 2):
                shutil.copyfile(a.folder / "FLASH.BIN", out / f"ic704_read{n}.bin")
            rep = [f"IC-705 flash backup from the SD card (BACKUP.APP), exported by verify_backup.py",
                   f"source: {a.folder.resolve()}",
                   "ic704_read1.bin and ic704_read2.bin are both FLASH.BIN. The second independent read of the chip",
                   "was made on the radio: pass 2 read IC704 again and compared it byte for byte with the file read",
                   "back from the card (MANIFEST.TXT flash.pass2 = identical).",
                   f"code region matches {dat.name}", ""] + lines
            (out / "report.txt").write_text("\n".join(rep) + "\n", encoding="utf-8")
            say(f"gate export: {out} (restore_slot_a.py --out {a.gate_out})")
        else:
            say("gate export: refused (only a GOOD DUMP that matches an official .dat is exported)")
    return (0 if ee_ok else 3) if ok and (code_match or not dat) else 1


if __name__ == "__main__":
    sys.exit(main())
