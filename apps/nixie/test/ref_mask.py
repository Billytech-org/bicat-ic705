#!/usr/bin/env python3
# SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project
"""Reference terminator mask for t_map.c, written apart from nxsun.h in plain Python (math library, NOAA solar
calculator equations after Meeus): the shading class (0 day, 1 civil, 2 nautical, 3 astronomical, 4 night) of every
pixel centre of the 480 x 240 map.   ref_mask.py YYYY-MM-DD HH:MM OUT.bin"""
import datetime, math, sys

def sun(when):
    jd = (when - datetime.datetime(2000, 1, 1, 12)).total_seconds() / 86400.0 + 2451545.0
    T = (jd - 2451545.0) / 36525.0
    L0 = (280.46646 + T * (36000.76983 + T * 0.0003032)) % 360
    M = math.radians(357.52911 + T * (35999.05029 - 0.0001537 * T))
    e = 0.016708634 - T * (0.000042037 + 0.0000001267 * T)
    C = math.sin(M) * (1.914602 - T * (0.004817 + 0.000014 * T)) + math.sin(2 * M) * (0.019993 - 0.000101 * T) + math.sin(3 * M) * 0.000289
    om = math.radians(125.04 - 1934.136 * T)
    lam = math.radians(L0 + C - 0.00569 - 0.00478 * math.sin(om))
    eps = math.radians(23 + (26 + (21.448 - T * (46.815 + T * (0.00059 - T * 0.001813))) / 60) / 60 + 0.00256 * math.cos(om))
    dec = math.asin(math.sin(eps) * math.sin(lam))
    y = math.tan(eps / 2) ** 2; L = math.radians(L0)
    eot = 4 * math.degrees(y * math.sin(2 * L) - 2 * e * math.sin(M) + 4 * e * y * math.sin(M) * math.cos(2 * L)
                           - 0.5 * y * y * math.sin(4 * L) - 1.25 * e * e * math.sin(2 * M))
    utc_min = when.hour * 60 + when.minute + when.second / 60
    return dec, -(utc_min / 4 - 180 + eot / 4)

d, t, out = sys.argv[1:4]
when = datetime.datetime.strptime(d + ' ' + t, '%Y-%m-%d %H:%M')
dec, sslon = sun(when)
b = bytearray()
for yy in range(240):
    lat = math.radians(90 - (yy + 0.5) * 0.75)
    for xx in range(480):
        lon = (xx + 0.5) * 0.75 - 180
        el = math.degrees(math.asin(math.sin(lat) * math.sin(dec) + math.cos(lat) * math.cos(dec) * math.cos(math.radians(lon - sslon))))
        b.append(sum(el < k for k in (-0.833, -6, -12, -18)))
open(out, 'wb').write(b)
