#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""EiBi shortwave schedule (CSV) -> SWLIST.BIN, the card file of SWLIST.APP ("on air now", G56).

    python3 tools/mkswlist.py sked-b26.csv SWLIST.BIN [--utility] [--season B26]

Input: the semicolon-separated database EiBi publishes each season (http://www.eibispace.de/dx/sked-<season>.csv),
whose layout EiBi's README.TXT section C gives: kHz; HHMM-HHMM; days; ITU; station; language; target; transmitter
site; persistence; start date; stop date. EiBi's conditions of use (README.TXT section A): "free of cost, and any
person is absolutely free to download, use, copy, or distribute these files or to use them within third-party
software". The card file keeps the schedule's facts only and names EiBi in its header.

Kept: broadcasts (persistence 0-6; 8 = inactive and 90+ = utility stations are left out unless --utility), day
codes as a Monday..Sunday mask ("", Mo-Fr, Mo,We, 1245, Sa ...), dated entries (persistence 6 or a "15Sep" day
code) with their MMDD range, irregular ones (irr, tent, test, 1.Sa, Last7, alt..) marked. Left out: "alt" (not
usually on), "harm" and "imod" (not real transmissions).

SWLIST.BIN (little-endian): a 16-byte header b"SWL1", uint32 count, 4-byte season ("B26\\0"), uint32 0; then
count 48-byte records sorted by frequency:
  uint32 f10 (frequency in 10 Hz), uint16 start HHMM, uint16 end HHMM (2400 = midnight), uint8 days (bit 0 Monday ..
  bit 6 Sunday), uint8 flags (1 irregular, 2 LSB, 4 USB, 8 dated), uint16 from MMDD, uint16 to MMDD (dated only),
  char itu[3], char lang[3], char target[3], char station[24] (NUL-padded ASCII), 1 byte 0."""
import argparse, re, struct, sys

DAYS = ['Mo', 'Tu', 'We', 'Th', 'Fr', 'Sa', 'Su']
MON = {m: i + 1 for i, m in enumerate(['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'])}
F_IRR, F_LSB, F_USB, F_DATED = 1, 2, 4, 8
REC = struct.Struct('<IHHBBHH3s3s3s24sx')
assert REC.size == 48


def days_code(d):
    """EiBi's day field -> (mask, flags, from MMDD, to MMDD) or None (leave the entry out)"""
    d = d.strip()
    if d == '': return 0x7f, 0, 0, 0
    if d in ('alt', 'harm', 'imod'): return None
    if d == 'LSB': return 0x7f, F_LSB, 0, 0
    if d == 'USB': return 0x7f, F_USB, 0, 0
    if d in ('irr', 'tent', 'test', 'Ram', 'Haj'): return 0x7f, F_IRR, 0, 0
    m = re.fullmatch(r'(\d{1,2})(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)', d)
    if m: md = MON[m.group(2)] * 100 + int(m.group(1)); return 0x7f, F_DATED, md, md
    if re.fullmatch(r'[1-7]+', d): return sum(1 << (int(c) - 1) for c in d), 0, 0, 0
    m = re.fullmatch(r'(Mo|Tu|We|Th|Fr|Sa|Su)-(Mo|Tu|We|Th|Fr|Sa|Su)', d)
    if m:
        a, b = DAYS.index(m.group(1)), DAYS.index(m.group(2)); mask = 0; i = a
        while True:
            mask |= 1 << i
            if i == b: break
            i = (i + 1) % 7
        return mask, 0, 0, 0
    if re.fullmatch(r'(Mo|Tu|We|Th|Fr|Sa|Su)(,?(Mo|Tu|We|Th|Fr|Sa|Su))*', d):
        return sum(1 << DAYS.index(x) for x in re.findall(r'Mo|Tu|We|Th|Fr|Sa|Su', d)), 0, 0, 0
    # 1.Sa, Last7, altFr, 1WeFr, MF-15 ...: the weekdays named, marked irregular; else every day, irregular
    found = re.findall(r'Mo|Tu|We|Th|Fr|Sa|Su', d)
    return (sum(1 << DAYS.index(x) for x in found) if found else 0x7f), F_IRR, 0, 0


def mmdd(s):
    """EiBi's start / stop date DDMM (e.g. 0401 = 4 January) -> MMDD, 0 when none"""
    s = re.sub(r'\[.*?\]', '', s).strip()
    if not re.fullmatch(r'\d{4}', s): return 0
    dd, mm = int(s[:2]), int(s[2:])
    return mm * 100 + dd if 1 <= mm <= 12 and 1 <= dd <= 31 else 0


def asc(s, n):
    return s.encode('ascii', 'replace')[:n]


def convert(lines, utility=False):
    """CSV text lines -> sorted record tuples; (records, counts)"""
    recs, skipped = [], {'header': 0, 'inactive': 0, 'utility': 0, 'days': 0, 'bad': 0}
    for ln in lines:
        f = ln.rstrip('\r\n').split(';')
        if len(f) < 11 or not re.match(r'^\d', f[0]): skipped['header' if ln.startswith('kHz') else 'bad'] += 1; continue
        try:
            khz = float(f[0]); t = re.fullmatch(r'(\d{4})-(\d{4})', f[1].strip())
            if not t or not 10 <= khz <= 30000: raise ValueError
            st, en = int(t.group(1)), int(t.group(2))
            pers = int(f[8]) if f[8].strip() else 0
        except ValueError:
            skipped['bad'] += 1; continue
        if pers % 90 == 8 or pers == 98: skipped['inactive'] += 1; continue
        if pers >= 90 and not utility: skipped['utility'] += 1; continue
        dc = days_code(f[2])
        if dc is None: skipped['days'] += 1; continue
        mask, flags, d0, d1 = dc
        if pers % 90 == 6:
            a, b = mmdd(f[9]), mmdd(f[10])
            if a and b and not flags & F_DATED: flags |= F_DATED; d0, d1 = a, b   # a dated day code ("24Dec") stays
        recs.append((round(khz * 100), st % 2401, en % 2401, mask, flags, d0, d1,
                     asc(f[3], 3), asc(f[5], 3), asc(f[6], 3), asc(f[4].strip(), 24)))
    recs.sort(key=lambda r: (r[0], r[1], r[10]))
    return recs, skipped


def write(path, recs, season):
    with open(path, 'wb') as o:
        o.write(b'SWL1' + struct.pack('<I', len(recs)) + season.encode('ascii')[:3].ljust(4, b'\0') + struct.pack('<I', 0))
        for r in recs: o.write(REC.pack(*r))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('csv'); ap.add_argument('out'); ap.add_argument('--utility', action='store_true')
    ap.add_argument('--season', help='e.g. B26 (default: from the file name sked-B26.csv)')
    a = ap.parse_args()
    season = a.season or (re.search(r'sked-([abAB]\d\d)', a.csv) or re.search('()', '')).group(1).upper() or 'XXX'
    with open(a.csv, encoding='latin-1') as f: recs, sk = convert(f)
    write(a.out, recs, season)
    print(f'{a.out}: {len(recs)} entries, season {season}, {16 + 48 * len(recs)} bytes; left out: ' +
          ', '.join(f'{k} {v}' for k, v in sk.items() if v) + '. Source: EiBi (eibispace.de), free to copy and distribute.')


if __name__ == '__main__':
    main()
