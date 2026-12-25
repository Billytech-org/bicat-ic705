#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""A fake DX cluster node for DXCLUS.APP's emulator check (N0 test calls only; own code, the DX Spider line forms of
apps/dxclus/dxspot.h). It plays test/session.txt: the banner with a telnet WILL ECHO, the login prompt (no line end),
then after the call the greeting; a SHOW/DX command gets the three SHOW/DX lines; then the live spots, one every
--gap seconds; --repeat plays the live part again with the minute moved on.

    dx_server.py --port 17373 [--gap 1.5] [--repeat N] [--log FILE]      serve (Ctrl-C ends)
    dx_server.py --selftest                                             connect to itself once, check the login and lines
"""
import argparse, os, socket, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
LINES = open(os.path.join(HERE, 'session.txt'), 'rb').read().split(b'\r\n')


def parts():
    i = LINES.index(b'login: N0TEST')
    banner = LINES[:i]
    rest = LINES[i + 1:]
    j = [k for k, l in enumerate(rest) if l.startswith(b'N0TEST de N0NODE')]
    greet, show, live = rest[:j[0] + 1], rest[j[0] + 1:j[1] + 1], rest[j[1] + 1:]
    return banner, greet, show, live


def serve_one(c, a, log):
    banner, greet, show, live = parts()
    f = c.makefile('rb')
    def send(b): c.sendall(b); log and log.write(b.decode('latin-1')); log and log.flush()
    send(b'\r\n'.join(banner) + b'\r\nlogin: ')
    call = f.readline().strip().decode('ascii', 'replace')
    while call.startswith('\xff') or not call:                     # telnet answers before the call
        call = call.lstrip('\xff\xfb\xfc\xfd\xfe\x01\x18')
        if call: break
        call = f.readline().strip().decode('ascii', 'replace')
    who = ''.join(ch for ch in call if ch.isalnum() or ch == '/')[:11] or 'N0TEST'
    send(b'\r\n'.join(l.replace(b'N0TEST', who.encode()) for l in greet) + b'\r\n')
    c.settimeout(60.0)                                             # the farm runs slower than real time
    try:
        cmd = f.readline().strip().decode('ascii', 'replace')
        if cmd.lower().startswith('sh'): send(b'\r\n'.join(show) + b'\r\n')
    except socket.timeout: pass
    c.settimeout(None)
    for rep in range(a.repeat + 1):
        for l in live:
            if not l: continue
            if rep and l.startswith(b'DX de'):                     # later rounds: other N0 calls, later minutes
                t = l.rstrip()
                l = t.replace(b'N0LV', b'N0R%d' % rep).replace(b'N0LAST', b'N0R%dZ' % rep)
            send(l + b'\r\n'); time.sleep(a.gap)
    time.sleep(3600)


def main(a):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(('127.0.0.1', a.port)); s.listen(2)
    log = open(a.log, 'a') if a.log else None
    print(f'dx_server: 127.0.0.1:{a.port}', flush=True)
    while True:
        c, peer = s.accept(); print(f'dx_server: connection from {peer}', flush=True)
        threading.Thread(target=serve_one, args=(c, a, log), daemon=True).start()


def selftest():
    a = argparse.Namespace(port=0, gap=0.0, repeat=0, log=None)
    s = socket.socket(); s.bind(('127.0.0.1', 0)); s.listen(1); a.port = s.getsockname()[1]
    threading.Thread(target=lambda: serve_one(s.accept()[0], a, None), daemon=True).start()
    c = socket.create_connection(('127.0.0.1', a.port), 2); c.settimeout(2)
    got = b''
    while not got.endswith(b'login: '): got += c.recv(512)
    assert got.startswith(b'\xff\xfb\x01'), 'telnet WILL ECHO first'
    c.sendall(b'\xff\xfe\x01N0ABC\r\n'); time.sleep(0.2); c.sendall(b'sh/dx 30\r\n')
    t0 = time.time()
    while got.count(b'DX de') < 7 and time.time() - t0 < 5: got += c.recv(4096)
    text = got.decode('latin-1')
    assert 'Hello N0ABC' in text and text.count('<N0SPT>') == 2 and text.count('DX de') == 7 and 'WWV de' in text, text
    print('dx_server selftest: login, SHOW/DX answer and 7 live spots: PASS')


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', type=int, default=17373); ap.add_argument('--gap', type=float, default=1.5)
    ap.add_argument('--repeat', type=int, default=0); ap.add_argument('--log'); ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args()
    selftest() if a.selftest else main(a)
