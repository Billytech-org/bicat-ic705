#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""The second ADIF reader (own, Python; nothing of apps/common/adifrd.h): checks POTA.APP's export folder.

    adif_check.py DIR        DIR = the LOGS folder (card or t_pota output): POTAEXP.TXT, P*.ADI, S*.ADI, POTALOG.ADI

Every file: a header ending in <EOH> with ADIF_VER 3.1.4; every data specifier <F:L[:T]> followed by exactly L bytes;
records end with <EOR>. Every export record (ADIF 3.1.4 field definitions): STATION_CALLSIGN, CALL, QSO_DATE (a real
date, YYYYMMDD), TIME_ON (HHMMSS), BAND (the Band enumeration, and FREQ inside that band), MODE (Mode enumeration,
SUBMODE that belongs to it), MY_SIG = POTA, MY_SIG_INFO = MY_POTA_REF = the file's one park, SIG / SIG_INFO / POTA_REF
together. SOTA (S files): MY_SOTA_REF = the file's one summit (W4C/CM-001 form), no POTA fields of ours, SOTA_REF
in the summit form; the count is different stations (portable suffixes dropped), "4 or more" from 4.
Per file: one park or summit and one UTC day, the name in POTAEXP.TXT matching both, the counts there.
Exit 0 = all files pass."""
import datetime, os, re, sys

BANDS = {'2190m': (0.1357, 0.1378), '630m': (0.472, 0.479), '560m': (0.501, 0.504), '160m': (1.8, 2.0), '80m': (3.5, 4.0),
         '60m': (5.06, 5.45), '40m': (7.0, 7.3), '30m': (10.1, 10.15), '20m': (14.0, 14.35), '17m': (18.068, 18.168),
         '15m': (21.0, 21.45), '12m': (24.89, 24.99), '10m': (28.0, 29.7), '8m': (40, 45), '6m': (50, 54), '5m': (54.000001, 69.9),
         '4m': (70, 71), '2m': (144, 148), '1.25m': (222, 225), '70cm': (420, 450)}
MODES = {'SSB': {'USB', 'LSB'}, 'CW': {'PCW'}, 'FM': set(), 'AM': set(), 'RTTY': {'ASCI'}, 'FT8': set(), 'JT4': set(),
         'MFSK': {'FT4', 'JS8', 'Q65', 'FST4', 'FST4W'}, 'PSK': {'PSK31', 'PSK63', 'QPSK31'}, 'DIGITALVOICE': {'DSTAR', 'C4FM', 'DMR', 'FREEDV', 'M17'},
         'OLIVIA': set(), 'CONTESTI': set(), 'DOMINO': set(), 'HELL': {'FMHELL'}, 'SSTV': set()}
REF = re.compile(r'^[A-Z0-9]{1,4}-\d{4,5}$')
SUMMIT = re.compile(r'^(?=[A-Z0-9]*[A-Z])[A-Z0-9]{1,4}/[A-Z0-9]{2}-\d{3}$')


def station(call):
    """the call without a portable suffix (/P /M /MM /AM /QRP /A or one digit)"""
    head, _, tail = call.upper().rpartition('/')
    return head if head and (tail in ('P', 'M', 'MM', 'AM', 'QRP', 'A') or re.fullmatch(r'\d', tail)) else call.upper()


def parse(data):
    """(header fields, [records]) of an ADI file; raises ValueError on a malformed specifier"""
    pos, hdr, recs, cur, in_hdr = 0, {}, [], {}, not data.startswith(b'<')
    while True:
        i = data.find(b'<', pos)
        if i < 0: break
        j = data.find(b'>', i)
        if j < 0: raise ValueError(f'unterminated tag at {i}')
        spec = data[i + 1:j].decode('ascii')
        parts = spec.split(':')
        name = parts[0].upper()
        if len(parts) == 1:
            if name == 'EOH': hdr, cur, in_hdr = cur, {}, False
            elif name == 'EOR':
                if in_hdr: raise ValueError('<EOR> inside the header')
                recs.append(cur); cur = {}
            else: raise ValueError(f'tag without a length: <{spec}>')
            pos = j + 1; continue
        if not parts[1].isdigit(): raise ValueError(f'bad length in <{spec}>')
        n = int(parts[1]); val = data[j + 1:j + 1 + n]
        if len(val) != n: raise ValueError(f'<{spec}>: file ends inside the value')
        nxt = data[j + 1 + n:j + 2 + n]
        if nxt not in (b' ', b'<', b'\r', b'\n', b''): raise ValueError(f'<{spec}>: {n} bytes, then {nxt!r} (length wrong?)')
        if name in cur: raise ValueError(f'{name} twice in one record')
        cur[name] = val.decode('ascii'); pos = j + 1 + n
    if cur: raise ValueError('fields after the last <EOR>')
    return hdr, recs


def check_record(r, park=None, summit=None):
    bad = []
    for f in ('STATION_CALLSIGN', 'CALL', 'QSO_DATE', 'TIME_ON', 'BAND', 'MODE'):
        if not r.get(f): bad.append(f'{f} missing')
    try: datetime.datetime.strptime(r.get('QSO_DATE', ''), '%Y%m%d')
    except ValueError: bad.append(f'QSO_DATE {r.get("QSO_DATE")!r}')
    t = r.get('TIME_ON', '')
    if not (re.fullmatch(r'\d{6}', t) and int(t[:2]) < 24 and int(t[2:4]) < 60 and int(t[4:]) < 60): bad.append(f'TIME_ON {t!r}')
    b = r.get('BAND', '')
    if b not in BANDS: bad.append(f'BAND {b!r}')
    elif 'FREQ' in r and not BANDS[b][0] <= float(r['FREQ']) <= BANDS[b][1]: bad.append(f'FREQ {r["FREQ"]} not in {b}')
    m, s = r.get('MODE', ''), r.get('SUBMODE')
    if m not in MODES: bad.append(f'MODE {m!r}')
    elif s and s not in MODES[m]: bad.append(f'SUBMODE {s!r} of {m}')
    if 'MY_SOTA_REF' in r or summit:
        if not SUMMIT.match(r.get('MY_SOTA_REF', '')): bad.append(f'MY_SOTA_REF {r.get("MY_SOTA_REF")!r}')
        if summit and r.get('MY_SOTA_REF') != summit: bad.append(f'MY_SOTA_REF {r.get("MY_SOTA_REF")} in the file of {summit}')
        if summit and any(k in r for k in ('MY_SIG', 'MY_SIG_INFO', 'MY_POTA_REF')): bad.append('POTA fields of ours in a summit file')
    if 'SOTA_REF' in r and not SUMMIT.match(r['SOTA_REF']): bad.append(f'SOTA_REF {r["SOTA_REF"]!r}')
    if (r.get('APP_BICAT_POTA') == 'ACT' and not summit and ('MY_SOTA_REF' not in r or 'MY_SIG' in r)) or park:
        if r.get('MY_SIG') != 'POTA': bad.append('MY_SIG not POTA')
        refs = r.get('MY_SIG_INFO', '').split(',')
        if not all(REF.match(x) for x in refs): bad.append(f'MY_SIG_INFO {r.get("MY_SIG_INFO")!r}')
        if r.get('MY_POTA_REF') != r.get('MY_SIG_INFO'): bad.append('MY_POTA_REF != MY_SIG_INFO')
        if park and r.get('MY_SIG_INFO') != park: bad.append(f'MY_SIG_INFO {r.get("MY_SIG_INFO")} in the file of {park}')
    if any(k in r for k in ('SIG', 'SIG_INFO', 'POTA_REF')):
        if not (r.get('SIG') == 'POTA' and REF.match(r.get('SIG_INFO', '')) and r.get('POTA_REF') == r.get('SIG_INFO')): bad.append('SIG / SIG_INFO / POTA_REF')
    return bad


def main(d):
    ok, nrec = True, 0
    def fail(msg):
        nonlocal ok; ok = False; print('FAIL ', msg)
    idx = {}
    ip = os.path.join(d, 'POTAEXP.TXT')
    if not os.path.exists(ip): fail('POTAEXP.TXT missing'); return 1
    for l in open(ip, encoding='ascii', newline='').read().split('\r\n')[1:]:
        if not l: continue
        m = (re.fullmatch(r'(P\d{6}[A-Z]\.ADI)  (\S+)  (\d+) QSOs, (\d+) count: (valid|fewer than 10)', l) or
             re.fullmatch(r'(S\d{6}[A-Z]\.ADI)  (\S+)  (\d+) QSOs, (\d+) stations: (4 or more \(SOTA points\)|fewer than 4 \(SOTA\))', l))
        if not m: fail(f'POTAEXP.TXT line {l!r}'); continue
        idx[m.group(1)] = (m.group(2), int(m.group(3)), int(m.group(4)), m.group(5))
    files = sorted(f for f in os.listdir(d) if re.fullmatch(r'[PS]\d{6}[A-Z]\.ADI', f))
    if sorted(idx) != files: fail(f'POTAEXP.TXT lists {sorted(idx)}, the folder has {files}')
    for f in files:
        data = open(os.path.join(d, f), 'rb').read()
        try: hdr, recs = parse(data)
        except ValueError as e: fail(f'{f}: {e}'); continue
        if hdr.get('ADIF_VER') != '3.1.4': fail(f'{f}: ADIF_VER {hdr.get("ADIF_VER")}')
        name, n, valid, word = idx.get(f, ('', -1, -1, ''))
        sota = f[0] == 'S'
        m = re.fullmatch(r'([A-Z0-9-]+)@([A-Z0-9]{1,4}-[A-Z0-9]{2}-\d{3})-(\d{8})\.adi' if sota else
                         r'([A-Z0-9-]+)@([A-Z0-9]{1,4}-\d{4,5})-(\d{8})\.adi', name)
        if not m: fail(f'{f}: uploader name {name!r}'); continue
        park, day = m.group(2), m.group(3)
        summit = None
        if sota:
            a, rg, num = park.rsplit('-', 2); summit = f'{a}/{rg}-{num}'; park = None
        if f[1:7] != day[2:]: fail(f'{f}: name date {f[1:7]} vs {day}')
        if len(recs) != n: fail(f'{f}: {len(recs)} records, POTAEXP.TXT says {n}')
        if sota:
            k = len({station(r.get('CALL', '')) for r in recs if r.get('APP_BICAT_DUPE') != 'Y'})
            if min(k, 4) != valid: fail(f'{f}: {valid} stations listed, the records have {k}')
            if word.startswith('4 or more') != (k >= 4): fail(f'{f}: "{word}" with {k} stations')
        else:
            if sum(r.get('APP_BICAT_DUPE') != 'Y' for r in recs) != valid: fail(f'{f}: counted {valid} vs the records')
            if (word == 'valid') != (valid >= 10): fail(f'{f}: "{word}" with {valid}')
        for i, r in enumerate(recs):
            nrec += 1
            for b in check_record(r, park, summit): fail(f'{f} record {i + 1} ({r.get("CALL")}): {b}')
            if r.get('QSO_DATE') != day: fail(f'{f} record {i + 1}: date {r.get("QSO_DATE")} in the file of {day}')
            if r.get('STATION_CALLSIGN', '').replace('/', '-') != m.group(1): fail(f'{f} record {i + 1}: STATION_CALLSIGN')
        print(f'ok    {f}  {name}  {len(recs)} records')
    lp = os.path.join(d, 'POTALOG.ADI')
    if os.path.exists(lp):
        try:
            hdr, recs = parse(open(lp, 'rb').read())
            for i, r in enumerate(recs):
                for b in check_record(r): fail(f'POTALOG.ADI record {i + 1} ({r.get("CALL")}): {b}')
            print(f'ok    POTALOG.ADI  {len(recs)} records')
        except ValueError as e: fail(f'POTALOG.ADI: {e}')
    print(f'adif_check: {len(files)} export files, {nrec} records, ' + ('ALL PASS' if ok else 'FAILED'))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]) if len(sys.argv) == 2 else __doc__)
