#!/usr/bin/env python3
"""Repeater objects for BillyBEAST's map: RPT.TXT (CSV, editable) with position, ground elevation and antenna height.

  mkrpt.py --bbox S,W,N,E --out RPT.TXT --arc details_al.json [--repeaters hearham.json] [--dof DOF.CSV] [--cache DIR]

Sources:
  coordinator the state repeater council's public directory (Alabama: al.repeatercouncil.org; its web service
              ListPublicRepeaters / GetRepeaterDetailsPublic): every coordinated repeater with tones, ERP, site name,
              ground elevation (AMSL, feet) and the coordinated **antenna height (feet)**; positions rounded to 0.1 deg
  repeaters   hearham.com open list (https://hearham.com/api/repeaters/v1) or a RepeaterBook export (needs an account /
              API key); positions range from the exact site to the town centre
  structure   FAA Digital Obstacle File (DOF.CSV, aeronav.faa.gov, public): towers with AGL / AMSL heights; a repeater
              within 250 m of a tower gets that tower (its antenna is at or below the top)
  ground      AWS terrain tiles (terrarium, zoom 13, ~15 m) at the repeater's position
RPT.TXT line: freq_MHz,offset_MHz,tone,call,lat,lon,ground_m,ant_agl_m,source,place
  source: ARC+T  coordinator's antenna height, position = the FAA tower in its 0.1 deg box whose ground elevation matches
          ARC+H  coordinator's antenna height, position from hearham (no matching tower)
          ARC~   coordinator's antenna height, position only to 0.1 deg (box centre: LOS approximate)
          DOF:<ft> / EST   hearham repeaters the coordinator does not list (tower height upper bound / 30 m assumed)
Edit ant_agl_m when you know the real antenna height (club page, coordinator); BEAST reads it at every map draw. """
import argparse, csv, json, math, os, urllib.request, io

def dist(a, b, c, d):
    return math.hypot((c - a) * 111195, (d - b) * 111195 * math.cos(math.radians(a)))

def ground(la, lo, cache):
    z = 13; n = 2 ** z; x = (lo + 180) / 360 * n
    s = math.sin(math.radians(la)); y = (0.5 - math.log((1 + s) / (1 - s)) / (4 * math.pi)) * n
    tx, ty, px, py = int(x), int(y), int((x % 1) * 256), int((y % 1) * 256)
    p = os.path.join(cache, f'{z}_{tx}_{ty}.png')
    if not os.path.exists(p):
        os.makedirs(cache, exist_ok=True)
        req = urllib.request.Request(f'https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{tx}/{ty}.png', headers={'User-Agent': 'BillyBEAST-mkrpt'})
        open(p, 'wb').write(urllib.request.urlopen(req, timeout=30).read())
    from PIL import Image
    r, g, b = Image.open(p).convert('RGB').getpixel((px, py))[:3]
    return r * 256 + g + b / 256 - 32768

def arc_rows(path, S, W, N, E, tw, hh):
    """coordinator records -> RPT rows; tw = DOF towers, hh = hearham repeaters (freq, call, lat, lon)"""
    rows = []
    for d in json.load(open(path)).values():
        if not d or d.get('Type') != 1 or d.get('Status') != 3: continue          # repeaters, operational
        la, lo = d.get('Latitude'), d.get('Longitude')
        if la is None or lo is None or not (S - 0.05 <= la <= N + 0.05 and W - 0.05 <= lo <= E + 0.05): continue
        f = float(d['OutputFrequency']); off = round(float(d.get('InputFrequency') or f) - f, 4)
        gft, aft = d.get('AMSL') or 0, d.get('AntennaHeight') or 0
        tone = str(d.get('Analog_InputAccess') or '').strip(); tone = '' if tone in ('0', 'None') else tone
        call = d.get('RepeaterCallsign') or ''; place = (d.get('City') or '').replace(',', ' ')
        src, plat, plon, ground = 'ARC~', la, lo, gft * 0.3048
        # 1. the hearham entry for the same machine (freq + call) inside the box
        h = [x for x in hh if abs(x[0] - f) < 0.0005 and x[1].strip().upper() == call.upper() and abs(x[2] - la) <= 0.1 and abs(x[3] - lo) <= 0.1]
        # 2. the FAA tower in the box whose ground elevation matches the coordinator's and is tall enough
        best, bs = None, 1e9
        for t in tw:
            if abs(t[0] - la) > 0.08 or abs(t[1] - lo) > 0.08: continue
            tg = t[3] - t[2]                                                     # tower ground, ft
            if gft and abs(tg - gft) > 40: continue
            if aft and t[2] < aft - 15: continue
            sc = abs(tg - gft) + 0.05 * max(0, t[2] - aft)
            if h: sc += dist(h[0][2], h[0][3], t[0], t[1]) / 50.0            # near the hearham position: better
            if sc < bs: bs, best = sc, t
        if best and gft:
            src, plat, plon, ground = 'ARC+T', best[0], best[1], (best[3] - best[2]) * 0.3048
        elif h:
            src, plat, plon = 'ARC+H', h[0][2], h[0][3]
        rows.append((f, off, tone, call, plat, plon, ground if gft else None, round(aft * 0.3048) if aft else 30, src, place))
    return rows

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--bbox', required=True); ap.add_argument('--out', required=True)
    ap.add_argument('--repeaters'); ap.add_argument('--arc'); ap.add_argument('--dof'); ap.add_argument('--cache', default='<work>/recordings/map_tiles/terrarium13')
    a = ap.parse_args(); S, W, N, E = map(float, a.bbox.split(','))
    R = json.load(open(a.repeaters)) if a.repeaters else []
    if isinstance(R, dict): R = R.get('results', [])                       # RepeaterBook export
    reps = []
    for r in R:
        la = float(r.get('latitude') or r.get('Lat') or 0); lo = float(r.get('longitude') or r.get('Long') or 0)
        if not (S <= la <= N and W <= lo <= E) or not r.get('operational', 1): continue
        f = r.get('frequency') or r.get('Frequency'); f = float(f) / 1e6 if float(f) > 1e5 else float(f)
        off = r.get('offset'); off = float(off) / 1e6 if off is not None and abs(float(off)) > 1000 else float(r.get('Input Freq', f) or f) - f
        tone = str(r.get('encode') or r.get('PL') or '').strip()
        reps.append((f, off, tone, (r.get('callsign') or r.get('Callsign') or '').strip(), la, lo, (r.get('city') or r.get('Nearest City') or '').replace(',', ' ').strip()))
    tw = []
    if a.dof:
        for row in csv.DictReader(open(a.dof, encoding='latin-1')):
            la, lo = float(row['LATDEC']), float(row['LONDEC'])
            if S - 0.1 <= la <= N + 0.1 and W - 0.1 <= lo <= E + 0.1 and row['TYPE'].strip() in ('TOWER', 'T-L TWR', 'ANTENNA', 'POLE', 'BLDG', 'TANK'):
                tw.append((la, lo, int(row['AGL']), int(row['AMSL'])))
    out = ['# BillyBEAST repeaters: freq_MHz,offset_MHz,tone,call,lat,lon,ground_m,ant_agl_m,source,place',
           '# source ARC+T coordinator height on the matched FAA tower, ARC+H coordinator height at the hearham position,',
           '# ARC~ coordinator height, position to 0.1 deg only, DOF:<ft> tower top (upper bound), EST 30 m assumed. Edit freely.']
    nd = 0; arc = []
    if a.arc:
        arc = arc_rows(a.arc, S, W, N, E, tw, [(r[0], r[3], r[4], r[5]) for r in reps])
        for f, off, tone, call, la, lo, g, agl, src, place in sorted(arc):
            if g is None: g = ground(la, lo, a.cache)
            out.append(f'{f:.4f},{off:+.3f},{tone},{call},{la:.6f},{lo:.6f},{round(g)},{agl},{src},{place[:24]}')
        have = {(round(r[0], 3), r[3].upper()) for r in arc}
        reps = [r for r in reps if (round(r[0], 3), r[3].strip().upper()) not in have]     # hearham-only machines
    for f, off, tone, call, la, lo, place in sorted(reps):
        g = ground(la, lo, a.cache); src, agl = 'EST', 30
        if tw:
            t = min(tw, key=lambda t: dist(la, lo, t[0], t[1]))
            if dist(la, lo, t[0], t[1]) <= 250: agl = round(t[2] * 0.3048); src = f'DOF:{t[2]}'; nd += 1
        out.append(f'{f:.4f},{off:+.3f},{tone},{call},{la:.6f},{lo:.6f},{round(g)},{agl},{src},{place[:24]}')
    open(a.out, 'w', newline='\r\n').write('\n'.join(out) + '\n')
    from collections import Counter
    print(f'{a.out}: {len(arc)} from the coordinator {dict(Counter(r[8] for r in arc))}, {len(reps)} hearham-only ({nd} on an FAA-listed structure)')

if __name__ == '__main__':
    main()
