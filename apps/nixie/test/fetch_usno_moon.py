# SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project
# usno_moon_2026.txt for t_moon.c: the Moon from the US Naval Observatory's API (aa.usno.navy.mil/api; public
# domain, US Government work): moonrise, moonset (UTC) at 4 places on 8 dates and the illuminated fraction (12:00 UTC), and the
# declination and Greenwich hour angle at 00:00 and 12:00 UTC. python3 fetch_usno_moon.py > usno_moon_2026.txt
import json, time, urllib.request
P = [('Greenwich', 51.48, 0.0), ('Quito', -0.18, -78.47), ('Sydney', -33.87, 151.21), ('Birmingham AL', 33.52, -86.80)]
D = ['2026-01-10', '2026-02-17', '2026-03-03', '2026-05-25', '2026-08-12', '2026-08-28', '2026-10-20', '2026-12-24']
def get(u):
    for k in range(3):
        try: return json.load(urllib.request.urlopen(u, timeout=30))
        except Exception: time.sleep(2)
    raise SystemExit('USNO API: ' + u)
print('# US Naval Observatory Astronomical Applications API (aa.usno.navy.mil/api, fetched by fetch_usno_moon.py). Public')
print('# domain (US Government work). UTC. mrs DATE LAT LON RISE SET ILLUM% ("-" = none that day); mcel DATE TIME DEC GHA')
for d in D:
    for n, la, lo in P:
        j = get(f'https://aa.usno.navy.mil/api/rstt/oneday?date={d}&coords={la},{lo}&tz=0')['properties']['data']
        m = {x['phen']: x['time'] for x in j['moondata']}
        print(f"mrs {d} {la} {lo} {m.get('Rise', '-')} {m.get('Set', '-')} {j.get('fracillum', '-').rstrip('%')}  # {n}")
        time.sleep(0.3)
    for t in ('00:00:00', '12:00:00'):
        for lo in (0, 90, 180, -90):          # the API lists only what is above the observer's horizon
            j = get(f'https://aa.usno.navy.mil/api/celnav?date={d}&time={t}&coords=0,{lo}')['properties']['data']
            a = [b for b in j if b['object'] == 'Moon']
            if a: a = a[0]['almanac_data']; break
        print(f"mcel {d} {t} {a['dec']} {a['gha']}")
        time.sleep(0.3)
