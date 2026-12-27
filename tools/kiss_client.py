#!/usr/bin/env python3
"""kiss_client.py - a small KISS-over-TCP client: the PC side of MAIL.APP's KISS TNC (gap G53), for tests and checks.

  kiss_client.py HOST[:PORT] [--listen S] [--send "N0ABC>APZBST,WIDE2-1:text"] [--count N] [--txdelay MS] [--json]

Connects (port 8001 by default), optionally sets TXDELAY, sends the given UI frames as KISS data frames, then prints
every frame the TNC passes up for S seconds (or until N frames): source>dest,path:info as APRS programs show it.
Exit 0 when at least --count frames came in (default 0). Use N0 / test calls only; a frame sent goes on the air if
MAIL has kisstx=1 and B-ICAT's gates are open.
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
Written from the KISS paper (K3MC / KA9Q, 1987) and the AX.25 2.2 address format; no other implementation consulted.
"""
import argparse, json, socket, sys, time

FEND, FESC, TFEND, TFESC = 0xC0, 0xDB, 0xDC, 0xDD


def kiss_frame(data, cmd=0):
    out = bytearray([FEND, cmd])
    for b in data:
        out += bytes([FESC, TFEND]) if b == FEND else bytes([FESC, TFESC]) if b == FESC else bytes([b])
    out.append(FEND)
    return bytes(out)


def addr(call, last):
    c, _, s = call.upper().partition('-')
    b = bytearray((ord(ch) << 1) for ch in c.ljust(6)[:6])
    b.append(0x60 | (int(s or 0) & 15) << 1 | (1 if last else 0))
    return bytes(b)


def ui_frame(text):
    """'SRC>DST,DIGI1,DIGI2:info' -> AX.25 UI frame without FCS"""
    head, _, info = text.partition(':')
    src, _, rest = head.partition('>')
    path = rest.split(',')
    calls = [path[0], src] + path[1:]
    out = b''.join(addr(c, i == len(calls) - 1) for i, c in enumerate(calls))
    return out + bytes([0x03, 0xF0]) + info.encode('latin-1')


def show(f):
    """AX.25 frame -> 'SRC>DST,PATH:info' (None if not a plausible frame)"""
    calls, i = [], 0
    while i + 7 <= len(f):
        a = f[i:i + 7]
        name = ''.join(chr(b >> 1) for b in a[:6]).strip()
        ssid = (a[6] >> 1) & 15
        calls.append(name + (f'-{ssid}' if ssid else '') + ('*' if a[6] & 0x80 and len(calls) >= 2 else ''))
        i += 7
        if a[6] & 1: break
    if len(calls) < 2 or i + 1 > len(f): return None
    ctl = f[i]; info = f[i + 2:] if ctl == 0x03 and i + 1 < len(f) else f[i + 1:]
    return f'{calls[1]}>{calls[0]}' + ''.join(',' + c for c in calls[2:]) + ':' + info.decode('latin-1', 'replace')


class Dec:
    def __init__(self): self.buf, self.esc, self.inf = bytearray(), False, False
    def feed(self, data):
        out = []
        for b in data:
            if b == FEND:
                if self.inf and self.buf: out.append(bytes(self.buf))
                self.buf, self.esc, self.inf = bytearray(), False, True
            elif not self.inf: continue
            elif self.esc:
                self.buf.append(FEND if b == TFEND else FESC if b == TFESC else b); self.esc = False
            elif b == FESC: self.esc = True
            else: self.buf.append(b)
        return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('target'); ap.add_argument('--listen', type=float, default=10.0)
    ap.add_argument('--send', action='append', default=[]); ap.add_argument('--count', type=int, default=0)
    ap.add_argument('--txdelay', type=int); ap.add_argument('--json', action='store_true')
    a = ap.parse_args()
    host, _, port = a.target.partition(':')
    s = socket.create_connection((host, int(port or 8001)), timeout=30)
    if a.txdelay is not None: s.sendall(kiss_frame(bytes([min(255, a.txdelay // 10)]), 1))
    for t in a.send:
        s.sendall(kiss_frame(ui_frame(t))); print('sent:', t, flush=True)
    d, got, t0 = Dec(), 0, time.time()
    s.settimeout(0.5)
    while time.time() - t0 < a.listen and (not a.count or got < a.count):
        try: data = s.recv(4096)
        except socket.timeout: continue
        if not data: print('closed by the TNC'); break
        for fr in d.feed(data):
            if fr[0] & 0x0F: continue
            txt = show(fr[1:]); got += 1
            print(json.dumps({'frame': txt, 'len': len(fr) - 1}) if a.json else f'heard: {txt}', flush=True)
    s.close()
    print(f'{got} frames'); sys.exit(0 if got >= a.count else 1)


if __name__ == '__main__':
    main()
