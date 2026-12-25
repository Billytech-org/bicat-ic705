# SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project
# C lines for t_tz.c: each city of tz_cities.txt at four instants (12:00 UTC on the 15th of Apr, Jul, Oct 2027 and Jan 2028: after
# Cuba's 2026-27 winter of summer time), the offset and summer-time flag from Python's zoneinfo (the IANA database installed on this PC).
import datetime, sys, zoneinfo
for l in open(sys.argv[1], encoding='utf-8'):
    if l.startswith('#') or not l.strip(): continue
    lim = l.startswith('!'); la, lo, z = l.lstrip('!').split()
    for y, m in ((2027, 4), (2027, 7), (2027, 10), (2028, 1)):
        u = datetime.datetime(y, m, 15, 12, tzinfo=datetime.timezone.utc); d = u.astimezone(zoneinfo.ZoneInfo(z))
        print(f"{'!' if lim else ''}{la} {lo} {int(u.timestamp()) // 60} {int(d.utcoffset().total_seconds()) // 60} {1 if d.dst() else 0} {z}")
