#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Stand-in servers for WX.APP's tests (the emulator check and the self-test). Forecast: answers
GET /v1/forecast?... on the loopback with a made-up forecast in the shape the Open-Meteo documentation gives
(chunked, as the real service sends it), and checks every request. It never contacts any real service.

    python3 tools/wx_fakeom.py [--port 8080] [--log FILE] [--mode ok|error|http500|slow|cut] [--ftp 2121]
    python3 tools/wx_fakeom.py --selftest

--ftp PORT also runs a passive-mode FTP stand-in on the loopback serving a made-up NOAA SWPC wwv.txt (the form of
the real product; numbers not a real day) at /pub/latest/wwv.txt, anonymous login only, PASV answers 127,0,0,1.

Checks per request (a failed one is answered 400 with the reason and logged as FAIL): latitude / longitude present
with at most 2 decimals (WX rounds before sending), current= / hourly= name the members WX reads, forecast_hours=7,
timeformat=unixtime, timezone=auto, the units WX.CFG asked for, a User-Agent "B-ICAT-WX/...", Connection: close.
The made-up values follow the position (so a test sees which one was asked) and the time is the host's hour."""
import argparse, json, socket, sys, threading, time, urllib.parse

WANT_CURRENT = {'temperature_2m', 'relative_humidity_2m', 'wind_speed_10m', 'wind_direction_10m', 'pressure_msl',
                'precipitation', 'weather_code'}
WANT_HOURLY = {'temperature_2m', 'precipitation', 'weather_code'}


def check(path, headers):
    """'' or the reason this request is wrong"""
    u = urllib.parse.urlsplit(path); q = urllib.parse.parse_qs(u.query)
    one = {k: v[0] for k, v in q.items()}
    if u.path != '/v1/forecast': return f'path {u.path}'
    for k in ('latitude', 'longitude'):
        v = one.get(k, '')
        try: float(v)
        except ValueError: return f'{k} missing or not a number: {v!r}'
        if '.' in v and len(v.split('.')[1]) > 2: return f'{k}={v}: more than 2 decimals (not rounded)'
    if set(one.get('current', '').split(',')) != WANT_CURRENT: return f'current={one.get("current")}'
    if set(one.get('hourly', '').split(',')) != WANT_HOURLY: return f'hourly={one.get("hourly")}'
    for k, v in (('forecast_hours', '7'), ('timeformat', 'unixtime'), ('timezone', 'auto')):
        if one.get(k) != v: return f'{k}={one.get(k)} (want {v})'
    if one.get('temperature_unit', 'celsius') not in ('celsius', 'fahrenheit'): return 'temperature_unit'
    if one.get('wind_speed_unit', 'kmh') not in ('kmh', 'mph', 'ms', 'kn'): return 'wind_speed_unit'
    if one.get('precipitation_unit', 'mm') not in ('mm', 'inch'): return 'precipitation_unit'
    if not headers.get('user-agent', '').startswith('B-ICAT-WX/'): return f'user-agent {headers.get("user-agent")!r}'
    if headers.get('connection', '').lower() != 'close': return 'no Connection: close'
    return ''


def answer(path, now=None):
    """the made-up forecast for this request (a dict)"""
    q = {k: v[0] for k, v in urllib.parse.parse_qs(urllib.parse.urlsplit(path).query).items()}
    lat, lon = float(q['latitude']), float(q['longitude'])
    f = q.get('temperature_unit') == 'fahrenheit'; inch = q.get('precipitation_unit') == 'inch'
    t0 = int(now if now is not None else time.time()) // 3600 * 3600
    base = round(15 - abs(lat) / 3, 1)                   # colder away from the equator: a test sees the position
    tc = [round(base + k * 0.7, 1) for k in range(7)]
    temp = [round(c * 9 / 5 + 32, 1) for c in tc] if f else tc
    rain_mm = [0.0, 0.0, 0.4, 1.2, 0.0, 0.0, 0.1]
    rain = [round(r / 25.4, 3) for r in rain_mm] if inch else rain_mm
    return {'latitude': lat, 'longitude': lon, 'generationtime_ms': 0.1, 'utc_offset_seconds': -21600,
            'timezone': 'Etc/GMT+6', 'timezone_abbreviation': 'GMT-6', 'elevation': 190.0,
            'current_units': {'time': 'unixtime', 'temperature_2m': '°F' if f else '°C'},
            'current': {'time': t0, 'interval': 900, 'temperature_2m': temp[0], 'relative_humidity_2m': 64,
                        'wind_speed_10m': 11.5, 'wind_direction_10m': 225, 'pressure_msl': 1016.4,
                        'precipitation': rain[0], 'weather_code': 2},
            'hourly_units': {'time': 'unixtime'},
            'hourly': {'time': [t0 + 3600 * k for k in range(7)], 'temperature_2m': temp, 'precipitation': rain,
                       'weather_code': [2, 3, 61, 63, 3, 1, 0]}}


def chunked(body, size=200):
    out = b''
    for i in range(0, len(body), size):
        c = body[i:i + size]; out += b'%x\r\n' % len(c) + c + b'\r\n'
    return out + b'0\r\n\r\n'


def serve_one(c, mode, log):
    c.settimeout(20)
    data = b''
    while b'\r\n\r\n' not in data:
        d = c.recv(4096)
        if not d: return
        data += d
    head = data.split(b'\r\n\r\n')[0].decode('latin-1').split('\r\n')
    method, path, _ = (head[0].split(' ') + ['', ''])[:3]
    hdr = {l.split(':', 1)[0].strip().lower(): l.split(':', 1)[1].strip() for l in head[1:] if ':' in l}
    why = check(path, hdr) if method == 'GET' else f'method {method}'
    log(('FAIL ' + why if why else 'OK') + ' ' + path)
    if why:
        body = json.dumps({'error': True, 'reason': why}).encode()
        c.sendall(b'HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n' % len(body) + body)
        return
    if mode == 'http500':
        c.sendall(b'HTTP/1.1 500 Internal Server Error\r\nContent-Length: 5\r\nConnection: close\r\n\r\noops!'); return
    if mode == 'error':
        body = json.dumps({'error': True, 'reason': 'Parameter latitude out of range (test)'}).encode()
        c.sendall(b'HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n' % len(body) + body)
        return
    body = json.dumps(answer(path), ensure_ascii=False, separators=(',', ':')).encode()
    msg = b'HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n' + chunked(body)
    if mode == 'cut': msg = msg[:len(msg) // 2]
    if mode == 'slow':
        for i in range(0, len(msg), 64): c.sendall(msg[i:i + 64]); time.sleep(0.05)
    else: c.sendall(msg)


def run(port, mode, logf=None, ready=None, once=False):
    def log(t):
        line = time.strftime('%H:%M:%S ') + t
        print(line, flush=True)
        if logf:
            with open(logf, 'a') as f: f.write(line + '\n')
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('127.0.0.1', port)); s.listen(4)
    if ready is not None: ready.append(s.getsockname()[1])
    while True:
        c, _ = s.accept()
        try: serve_one(c, mode, log)
        except OSError as e: log(f'conn error {e}')
        finally: c.close()
        if once: break


WWV = (':Product: Geophysical Alert Message wwv.txt\n:Issued: 2026 Dec 25 1805 UTC\n# Prepared by the US Dept. of '
       'Commerce, NOAA, Space Weather Prediction Center (TEST COPY: made-up numbers)\n#\n#          Geophysical Alert Message\n#\n'
       'Solar-terrestrial indices for 24 December follow.\nSolar flux 137 and estimated planetary A-index 12.\n'
       'The estimated planetary K-index at 1800 UTC on 25 December was 2.67.\n\n'
       'Space weather for the past 24 hours has been minor.\n')


def ftp_serve(port, log, ready=None, once=False):
    """RFC 959 subset: USER anonymous, PASS, TYPE, PASV, RETR /pub/latest/wwv.txt, QUIT"""
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(('127.0.0.1', port)); s.listen(4)
    if ready is not None: ready.append(s.getsockname()[1])
    while True:
        c, _ = s.accept(); c.settimeout(20); f = c.makefile('rb'); user = None; d = None
        try:
            c.sendall(b'220-B-ICAT test FTP\r\n220 ready\r\n')
            while True:
                line = f.readline().decode('latin-1').strip()
                if not line: break
                cmd, _, arg = line.partition(' '); cmd = cmd.upper()
                log(f'ftp {cmd} {arg if cmd != "PASS" else "***"}')
                if cmd == 'USER': user = arg; c.sendall(b'331 password please\r\n' if arg == 'anonymous' else b'530 anonymous only\r\n')
                elif cmd == 'PASS': c.sendall(b'230 logged in\r\n' if user == 'anonymous' else b'530 no\r\n')
                elif cmd == 'TYPE': c.sendall(b'200 type set\r\n')
                elif cmd == 'PASV':
                    d = socket.socket(); d.bind(('127.0.0.1', 0)); d.listen(1); dp = d.getsockname()[1]
                    c.sendall(b'227 Entering Passive Mode (127,0,0,1,%d,%d).\r\n' % (dp // 256, dp % 256))
                elif cmd == 'RETR':
                    if not d: c.sendall(b'425 PASV first\r\n'); continue
                    if arg != '/pub/latest/wwv.txt': c.sendall(b'550 no such file\r\n'); d.close(); d = None; continue
                    dc, _ = d.accept(); dc.sendall(WWV.encode()); dc.close(); d.close(); d = None
                    c.sendall(b'150 opening\r\n226 done\r\n'); log('ftp OK sent wwv.txt')   # both replies in one write: a client must keep the second
                elif cmd == 'QUIT': c.sendall(b'221 bye\r\n'); break
                else: c.sendall(b'502 not here\r\n')
        except OSError as e: log(f'ftp error {e}')
        finally: c.close()
        if once: break


def selftest():
    from http.client import HTTPConnection
    ok = True
    for mode in ('ok', 'cut', 'error'):
        ready = []; threading.Thread(target=run, args=(0, mode, None, ready, True), daemon=True).start()
        while not ready: time.sleep(0.01)
        c = HTTPConnection('127.0.0.1', ready[0], timeout=5)
        q = ('/v1/forecast?latitude=34.7&longitude=-86.6&current=' + ','.join(sorted(WANT_CURRENT)) + '&hourly=' +
             ','.join(sorted(WANT_HOURLY)) + '&forecast_hours=7&timezone=auto&timeformat=unixtime&temperature_unit=fahrenheit')
        c.request('GET', q, headers={'User-Agent': 'B-ICAT-WX/1.0', 'Connection': 'close'})
        try:
            r = c.getresponse(); d = r.read()
            if mode == 'ok':
                j = json.loads(d); ok &= r.status == 200 and len(j['hourly']['time']) == 7 and j['current']['temperature_2m'] > 32
            elif mode == 'error': ok &= r.status == 400 and json.loads(d)['error'] is True
        except Exception as e:
            ok &= mode == 'cut'                     # a cut answer must fail to read
    if check('/v1/forecast?latitude=34.734&longitude=-86.6', {}) == '': ok = False   # 3 decimals: refused
    import ftplib, io                                   # the FTP stand-in against Python's own client
    ready = []; threading.Thread(target=ftp_serve, args=(0, lambda t: None, ready, True), daemon=True).start()
    while not ready: time.sleep(0.01)
    fc = ftplib.FTP(); fc.connect('127.0.0.1', ready[0], timeout=5); fc.login(); b = io.BytesIO()
    fc.retrbinary('RETR /pub/latest/wwv.txt', b.write); fc.quit()
    ok &= b'Solar flux 137' in b.getvalue()
    if 'user-agent' not in check(q, {'connection': 'close'}): ok = False
    print('wx_fakeom selftest:', 'PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', type=int, default=8080); ap.add_argument('--log')
    ap.add_argument('--mode', default='ok', choices=('ok', 'error', 'http500', 'slow', 'cut'))
    ap.add_argument('--selftest', action='store_true'); ap.add_argument('--ftp', type=int)
    a = ap.parse_args()
    if a.ftp and not a.selftest:
        def flog(t):
            line = time.strftime('%H:%M:%S ') + t; print(line, flush=True)
            if a.log:
                with open(a.log, 'a') as f: f.write(line + '\n')
        threading.Thread(target=ftp_serve, args=(a.ftp, flog), daemon=True).start()
    sys.exit(selftest() if a.selftest else run(a.port, a.mode, a.log))
