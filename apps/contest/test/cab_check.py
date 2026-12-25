#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""The second reader of CONTEST.APP's export (own, Python; nothing of apps/common/cabrillo.h or apps/contest/ctlog.h).

    cab_check.py DIR        DIR = a LOGS folder (card or t_contest output): every <KK>nnnn.LOG with its .ADI

Cabrillo 3.0 (WWROF): the first line START-OF-LOG: 3.0, the last END-OF-LOG:, every line TAG: value with a known tag,
CALLSIGN and CONTEST present, CATEGORY-* values from the published lists. Every QSO: line: freq (kHz inside an amateur
band, or a band designator from 50 MHz), mo (CW PH FM RY DG), a real date yyyy-mm-dd, time hhmm, our call, our
exchange, their call, their exchange in the form of the kind (the file's first two letters). The claimed score is
scored again here: dupes (call, band, mode group) score nothing; FD / WF points CW and data 2, phone 1, times 1, 2 or
5; ST x states (DX none); CQ / IT / GR x zones or squares per band; SN the points. The ADIF file (parsed by the POTA
checker's own reader) has a record for every QSO: line, with the same call, date, time and CONTEST_ID.
Exit 0 = every file passes."""
import datetime, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'pota', 'test'))
import adif_check                                         # noqa: E402  (parse(): an ADIF reader of its own)

TAGS = {'START-OF-LOG', 'END-OF-LOG', 'CALLSIGN', 'CONTEST', 'CATEGORY-ASSISTED', 'CATEGORY-BAND', 'CATEGORY-MODE',
        'CATEGORY-OPERATOR', 'CATEGORY-POWER', 'CATEGORY-STATION', 'CATEGORY-TIME', 'CATEGORY-TRANSMITTER',
        'CATEGORY-OVERLAY', 'CERTIFICATE', 'CLAIMED-SCORE', 'CLUB', 'CREATED-BY', 'EMAIL', 'GRID-LOCATOR', 'LOCATION',
        'NAME', 'ADDRESS', 'ADDRESS-CITY', 'ADDRESS-STATE-PROVINCE', 'ADDRESS-POSTALCODE', 'ADDRESS-COUNTRY',
        'OPERATORS', 'OFFTIME', 'SOAPBOX', 'QSO', 'X-QSO'}
CATS = {'CATEGORY-OPERATOR': {'SINGLE-OP', 'MULTI-OP', 'CHECKLOG'}, 'CATEGORY-ASSISTED': {'ASSISTED', 'NON-ASSISTED'},
        'CATEGORY-POWER': {'HIGH', 'LOW', 'QRP'}, 'CATEGORY-MODE': {'CW', 'DIGI', 'FM', 'RTTY', 'SSB', 'MIXED'},
        'CATEGORY-TRANSMITTER': {'ONE', 'TWO', 'LIMITED', 'UNLIMITED', 'SWL'},
        'CATEGORY-STATION': {'DISTRIBUTED', 'FIXED', 'MOBILE', 'PORTABLE', 'ROVER', 'ROVER-LIMITED', 'ROVER-UNLIMITED',
                             'EXPEDITION', 'HQ', 'SCHOOL', 'EXPLORER'},
        'CATEGORY-BAND': {'ALL', '160M', '80M', '40M', '20M', '15M', '10M', '6M', '4M', '2M', '222', '432', '902', '1.2G',
                          'LIGHT', 'VHF-3-BAND', 'VHF-FM-ONLY'}}
HF = [(1800, 2000, '160'), (3500, 4000, '80'), (5330, 5410, '60'), (7000, 7300, '40'), (10100, 10150, '30'), (14000, 14350, '20'),
      (18068, 18168, '17'), (21000, 21450, '15'), (24890, 24990, '12'), (28000, 29700, '10')]
VHF = {'50', '70', '144', '222', '432', '902', '1.2G'}
SECT = set(('CT EMA ME NH RI VT WMA ENY NLI NNJ NNY SNJ WNY DE EPA MDC WPA AL GA KY NC NFL SC SFL WCF TN VA PR VI AK AZ '
            'EWA ID MT NV OR UT WWA WY EB LAX ORG SB SCV SDG SF SJV SV PAC AR LA MS NM NTX OK STX WTX MI OH WV IL IN WI '
            'CO IA KS MN MO NE ND SD AB BC GH MB NB NL NS ONE ONN ONS PE QC SK TER DX').split())
STATES = set(('AL AK AZ AR CA CO CT DE FL GA HI ID IL IN IA KS KY LA ME MD MA MI MN MS MO MT NE NV NH NJ NM NY NC ND OH '
              'OK OR PA RI SC SD TN TX UT VT VA WA WV WI WY DC AB BC MB NB NL NS NT NU ON PE QC SK YT DX').split())
RST = re.compile(r'^[1-5][1-9][1-9]?$')
CALL = re.compile(r'^[A-Z0-9/]{3,13}$')


def exch_ok(kind, toks):
    """the exchange tokens of the kind (ours or theirs)"""
    if kind in ('FD', 'WF'):
        letters = 'ABCDEF' if kind == 'FD' else 'HIOM'
        return len(toks) == 2 and re.fullmatch(r'[1-9]\d?[%s]' % letters, toks[0]) is not None and toks[1] in SECT
    if kind == 'GR': return len(toks) == 1 and re.fullmatch(r'[A-R]{2}\d{2}', toks[0]) is not None
    if len(toks) != 2 or not RST.match(toks[0]): return False
    v = toks[1]
    if kind == 'SN': return v.isdigit() and 1 <= int(v) <= 99999
    if kind == 'ST': return v in STATES
    if kind == 'CQ': return v.isdigit() and 1 <= int(v) <= 40
    if kind == 'IT': return v.isdigit() and 1 <= int(v) <= 90
    return False


def band_of(f):
    if f in VHF: return f
    if not f.isdigit(): return None
    k = int(f)
    return next((b for lo, hi, b in HF if lo <= k <= hi), None)


def check(path):
    bad, kind = [], os.path.basename(path)[:2]
    lines = open(path, 'rb').read().decode('ascii').split('\r\n')
    if lines[-1] != '': bad.append('no CR LF after the last line')
    lines = lines[:-1]
    if lines[0] != 'START-OF-LOG: 3.0': bad.append(f'first line {lines[0]!r}')
    if lines[-1] != 'END-OF-LOG:': bad.append(f'last line {lines[-1]!r}')
    hdr, qsos = {}, []
    ntag = 2 if kind != 'GR' and kind not in ('FD', 'WF') else (1 if kind == 'GR' else 2)
    for l in lines[1:-1]:
        m = re.fullmatch(r'([A-Z-]+): ?(.*)', l)
        if not m or m.group(1) not in TAGS: bad.append(f'line {l!r}'); continue
        t, v = m.groups()
        if t == 'QSO':
            f = v.split()
            if len(f) != 5 + 2 * ntag + 1: bad.append(f'QSO fields {len(f)}: {l!r}'); continue
            freq, mo, date, tm, me = f[:5]
            sent, call, rcvd = f[5:5 + ntag], f[5 + ntag], f[6 + ntag:]
            b = band_of(freq)
            if not b: bad.append(f'freq {freq!r}')
            if mo not in ('CW', 'PH', 'FM', 'RY', 'DG'): bad.append(f'mo {mo!r}')
            try: datetime.datetime.strptime(date + tm, '%Y-%m-%d%H%M')
            except ValueError: bad.append(f'date/time {date} {tm}')
            if me != hdr.get('CALLSIGN'): bad.append(f'our call {me} != CALLSIGN')
            if not CALL.match(call): bad.append(f'call {call!r}')
            if not exch_ok(kind, sent): bad.append(f'our exchange {sent}')
            if not exch_ok(kind, rcvd): bad.append(f'their exchange {rcvd} ({call})')
            qsos.append(dict(band=b, mo=mo, date=date.replace('-', ''), time=tm, call=call, rcvd=rcvd))
        else:
            if t in hdr: bad.append(f'{t} twice')
            hdr[t] = v
            if t in CATS and v not in CATS[t]: bad.append(f'{t}: {v!r}')
    for t in ('CALLSIGN', 'CONTEST', 'CLAIMED-SCORE'):
        if t not in hdr: bad.append(f'{t} missing')
    # the score again
    grp = lambda mo: 'CW' if mo == 'CW' else 'PH' if mo in ('PH', 'FM') else 'DG'
    seen, pts, mults = set(), 0, set()
    for q in qsos:
        key = (q['call'], q['band'], grp(q['mo']))
        if key in seen: continue
        seen.add(key)
        if kind in ('FD', 'WF'): pts += 1 if grp(q['mo']) == 'PH' else 2
        else: pts += 1
        x = q['rcvd'][-1]
        if kind == 'ST' and x != 'DX': mults.add(x)
        if kind in ('CQ', 'IT', 'GR'): mults.add((q['band'], x))
    claimed = int(hdr.get('CLAIMED-SCORE', '-1'))
    if kind in ('FD', 'WF'):
        if claimed not in (pts, pts * 2, pts * 5): bad.append(f'CLAIMED-SCORE {claimed} is not {pts} x 1, 2 or 5')
    elif kind == 'SN':
        if claimed != pts: bad.append(f'CLAIMED-SCORE {claimed} != {pts}')
    elif claimed != pts * len(mults): bad.append(f'CLAIMED-SCORE {claimed} != {pts} x {len(mults)}')
    # the ADIF beside it
    adi = path[:-4] + '.ADI'
    if not os.path.exists(adi): bad.append('no .ADI')
    else:
        try:
            ah, recs = adif_check.parse(open(adi, 'rb').read())
            if ah.get('ADIF_VER') != '3.1.4': bad.append('ADIF_VER')
            have = {(r.get('CALL'), r.get('QSO_DATE'), r.get('TIME_ON', '')[:4]) for r in recs}
            for q in qsos:
                if (q['call'], q['date'], q['time']) not in have: bad.append(f'{q["call"]} {q["date"]} {q["time"]}: no ADIF record')
            for i, r in enumerate(recs):
                if r.get('CONTEST_ID') != hdr.get('CONTEST'): bad.append(f'ADIF record {i + 1}: CONTEST_ID {r.get("CONTEST_ID")}')
                if any(k.startswith('APP_BICAT_') and k not in ('APP_BICAT_DUPE', 'APP_BICAT_BAD', 'APP_BICAT_SRC') for k in r):
                    bad.append(f'ADIF record {i + 1}: working-log fields in the export')
                for b in adif_check.check_record(r): bad.append(f"ADIF record {i + 1}: {b}")
            if len(recs) < len(qsos): bad.append(f'{len(recs)} ADIF records < {len(qsos)} QSO lines')
        except ValueError as e: bad.append(f'ADIF: {e}')
    return bad, len(qsos), claimed


def main(d):
    files = sorted(f for f in os.listdir(d) if re.fullmatch(r'(FD|WF|SN|ST|CQ|IT|GR)\d{4}\.LOG', f))
    ok = bool(files)
    if not files: print('FAIL  no Cabrillo files')
    for f in files:
        bad, n, sc = check(os.path.join(d, f))
        for b in bad: print(f'FAIL  {f}: {b}')
        ok &= not bad
        if not bad: print(f'ok    {f}  {n} QSO lines, claimed {sc}')
    print(f'cab_check: {len(files)} Cabrillo files, ' + ('ALL PASS' if ok else 'FAILED'))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]) if len(sys.argv) == 2 else __doc__)
