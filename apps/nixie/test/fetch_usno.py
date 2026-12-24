import json, urllib.request, time
P = [('Greenwich', 51.48, 0.0), ('Quito', -0.18, -78.47), ('Sydney', -33.87, 151.21), ('Anchorage', 61.22, -149.90),
     ('Tokyo', 35.68, 139.69), ('Birmingham AL', 33.52, -86.80)]
D = ['2026-02-14', '2026-03-20', '2026-06-21', '2026-09-23', '2026-11-05', '2026-12-21']
out = []  # writes usno.json; usno_2026.txt is made from it (see the test README in run.sh)
for d in D:
    for n, la, lo in P:
        u = f'https://aa.usno.navy.mil/api/rstt/oneday?date={d}&coords={la},{lo}&tz=0'
        j = json.load(urllib.request.urlopen(u, timeout=30))
        s = {x['phen']: x['time'] for x in j['properties']['data']['sundata']}
        out.append(dict(kind='rs', date=d, place=n, lat=la, lon=lo, **{k.replace(' ', '_'): v for k, v in s.items()}))
        time.sleep(0.3)
    u = f'https://aa.usno.navy.mil/api/celnav?date={d}&time=12:00:00&coords=0,0'
    j = json.load(urllib.request.urlopen(u, timeout=30))
    sun = [b for b in j['properties']['data'] if b['object'] == 'Sun'][0]
    out.append(dict(kind='celnav', date=d, time='12:00:00', **sun['almanac_data']))
    time.sleep(0.3)
json.dump(out, open('usno.json', 'w'), indent=1)
print(len(out))
