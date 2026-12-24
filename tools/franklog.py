#!/usr/bin/env python3
"""franklog.py - FRANKEN's heard list (LOG.CSV, \\IC-705\\Apps\\) as an ADIF file a logging program imports.

    python3 tools/franklog.py LOG.CSV -o heard.adi [--contacts user.csv] [--nxdn nxdn.csv] [--station N0CALL]

LOG.CSV columns (FRANKEN 2.3; older files stop earlier, the missing fields are left out):
    date,time,mode,from,to,name,seconds,frames,fer_percent,mhz,route,enc,cc
DMR, P25 and NXDN calls carry a number, not a call sign: --contacts (RadioID's user.csv, the file tools/mkdmrid.py
reads) turns a DMR / P25 ID into its call sign, --nxdn (RadioID's nxdn.csv) an NXDN unit ID. NXDN IDs are a separate
registry: an NXDN number is never looked up in the DMR list. A call with no call sign is written without CALL (and
the ID in the comment), which a logger flags rather than files wrongly.

Every record is a reception, not a contact: SWL = Y. Digital voice is MODE DIGITALVOICE with a SUBMODE: DMR, C4FM (the
ADIF name for YSF), M17, and P25 / NXDN (not in every ADIF version's list; a logger that refuses the submode still
files digital voice). The talkgroup, route, frames, frame error rate and the encryption flag go in COMMENT; the
radio ID, route and country (ISO 3166-1 alpha-2, FRANKEN's FRNKCC.BIN) also go in APP_FRANKEN_* fields.

Ported 2026-12-24 from the TH-D74 FrankenVerter's tools/fvlog.py (own code, same owner), which writes ADIF out of the
TH-D74's contact log over CAT.
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""
import argparse, csv, sys

COLS = ['date', 'time', 'mode', 'src', 'to', 'name', 'seconds', 'frames', 'fer', 'mhz', 'route', 'enc', 'cc']
SUBMODE = {'DMR': 'DMR', 'P25': 'P25', 'NXDN': 'NXDN', 'YSF': 'C4FM', 'M17': 'M17'}
BANDS = ((1.8, 2.0, '160m'), (3.5, 4.0, '80m'), (5.06, 5.45, '60m'), (7.0, 7.3, '40m'), (10.1, 10.15, '30m'),
         (14.0, 14.35, '20m'), (18.068, 18.168, '17m'), (21.0, 21.45, '15m'), (24.89, 24.99, '12m'),
         (28.0, 29.7, '10m'), (50.0, 54.0, '6m'), (144.0, 148.0, '2m'), (222.0, 225.0, '1.25m'),
         (420.0, 450.0, '70cm'))                          # the IC-705 transmits up to 70 cm


def band_of(mhz):
    return next((b for lo, hi, b in BANDS if lo <= mhz <= hi), None)


def read_log(path):
    out = []
    for f in csv.reader(open(path, newline='', errors='replace')):
        if len(f) < 4 or not f[2].strip():
            continue
        out.append({c: (f[i].strip() if i < len(f) else '') for i, c in enumerate(COLS)})
    return out


def contacts(path):
    """RadioID CSV (RADIO_ID,CALLSIGN,FIRST_NAME,...) or id,call -> {id: call}"""
    if not path:
        return {}
    rows = list(csv.reader(open(path, newline='', encoding='utf-8', errors='replace')))
    if not rows:
        return {}
    h = [c.strip().upper() for c in rows[0]]
    i_id, i_call = (h.index('RADIO_ID'), h.index('CALLSIGN')) if 'RADIO_ID' in h else (0, 1)
    out = {}
    for r in rows[1:] if not rows[0][0].strip().isdigit() else rows:
        try:
            out[int(r[i_id])] = r[i_call].strip().upper()
        except (ValueError, IndexError):
            pass
    return out


def field(name, value):
    value = str(value)
    return f'<{name}:{len(value)}>{value}'


def to_adif(log, dmr_calls, nxdn_calls, station=None):
    out = ['FRANKEN-Verter heard list, written by tools/franklog.py', field('ADIF_VER', '3.1.4'),
           field('PROGRAMID', 'FRANKEN-Verter'), '<EOH>', '']
    n = 0
    for r in log:
        f, notes = [], []
        mode = r['mode'].upper()
        if len(r['date']) == 10:
            f.append(field('QSO_DATE', r['date'].replace('-', '')))
        if len(r['time']) == 8:
            f.append(field('TIME_ON', r['time'].replace(':', '')))
        call = ''
        if r['src'].isdigit():
            rid = int(r['src'])
            call = (nxdn_calls if mode == 'NXDN' else dmr_calls if mode in ('DMR', 'P25') else {}).get(rid, '')
            notes.append(f'ID {rid}')
        else:
            call = r['src'].upper()
        if call:
            f.append(field('CALL', call))
        f.append(field('SWL', 'Y'))
        if mode in SUBMODE:
            f += [field('MODE', 'DIGITALVOICE'), field('SUBMODE', SUBMODE[mode])]
        try:
            mhz = float(r['mhz'])
        except ValueError:
            mhz = 0
        if mhz:
            f.append(field('FREQ', f'{mhz:.6f}'))
            if band_of(mhz):
                f.append(field('BAND', band_of(mhz)))
        if station:
            f.append(field('STATION_CALLSIGN', station.upper()))
        for k, what in (('to', 'to {}'), ('route', 'route {}'), ('name', 'name {}'), ('seconds', '{} s'),
                        ('frames', '{} frames'), ('fer', 'FER {} %')):
            if r[k]:
                notes.append(what.format(r[k]))
        if r['enc']:
            notes.append('encrypted (voice muted)')
        f.append(field('COMMENT', '; '.join(notes)))
        if r['src'].isdigit():
            f.append(field('APP_FRANKEN_SRC_ID', r['src']))
        if r['route']:
            f.append(field('APP_FRANKEN_ROUTE', r['route']))
        if r['cc']:
            f.append(field('APP_FRANKEN_CC', r['cc']))
        out.append(''.join(f) + '<EOR>')
        n += 1
    out.append('')
    return '\n'.join(out), n


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('log', help='LOG.CSV from the card')
    ap.add_argument('-o', '--out', required=True, help='the ADIF file to write')
    ap.add_argument('--contacts', help="RadioID's user.csv: DMR / P25 IDs -> call signs")
    ap.add_argument('--nxdn', help="RadioID's nxdn.csv: NXDN unit IDs -> call signs")
    ap.add_argument('--station', help='your call sign (STATION_CALLSIGN)')
    a = ap.parse_args()
    text, n = to_adif(read_log(a.log), contacts(a.contacts), contacts(a.nxdn), a.station)
    with open(a.out, 'w', newline='\r\n') as fh:
        fh.write(text)
    print(f'{a.out}: {n} records', file=sys.stderr)


if __name__ == '__main__':
    main()
