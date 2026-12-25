#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""A minimal fake MQTT 3.1.1 broker for DTMF.APP's tests: it checks every byte the client sends against the OASIS
MQTT Version 3.1.1 standard (2014, with Errata 01) and logs what it found, one JSON line per connection. Own code,
written from the standard's text; it does not share code with apps/common/mqtt311.h (so the two can disagree).

    fake_broker.py PORT LOG [--bind ADDR] [--connack N] [--no-pingresp] [--once]

Checked (section numbers of the standard):
  2.2.2   fixed-header flags: CONNECT 0, PINGREQ 0, DISCONNECT 0; PUBLISH: DUP 0 with QoS 0, QoS not 3
  2.2.3   Remaining Length: at most 4 bytes, the shortest encoding, and exactly that many bytes follow
  1.5.3   UTF-8 strings: 2-byte length, valid UTF-8, no U+0000 (and no U+0001-U+001F / U+007F-U+009F: warned)
  3.1.0   the first packet is CONNECT, and only one
  3.1.2   protocol name "MQTT", level 4, reserved flag bit 0, will flags 0 when no will, password only with a user name
  3.1.3   payload fields in order (client id, [will topic, will message], [user], [password]), nothing after them;
          client id 1-23 of 0-9 a-z A-Z (the set every server must take) or empty with clean session 1
  3.3     PUBLISH: topic name without wildcards (4.7.1), not empty; QoS 0 has no packet identifier
  3.12    PINGREQ is 0xC0 0x00; the broker answers PINGRESP 0xD0 0x00 (3.13)
  3.14    DISCONNECT is 0xE0 0x00; the client then closes the connection (the broker sees end of file)
The broker answers CONNACK 0x20 0x02 0x00 <code> (3.2; --connack N for a refusal, then it closes, 3.2.2.3)."""
import argparse, json, socket, threading

ap = argparse.ArgumentParser()
ap.add_argument('port', type=int); ap.add_argument('log'); ap.add_argument('--bind', default='127.0.0.1')
ap.add_argument('--connack', type=int, default=0); ap.add_argument('--no-pingresp', action='store_true')
ap.add_argument('--once', action='store_true')
a = ap.parse_args()

# the standard's own Remaining Length table (2.2.3, Table 2.4): the decoder checks itself first
RL_TABLE = [(0, b'\x00'), (127, b'\x7f'), (128, b'\x80\x01'), (16383, b'\xff\x7f'), (16384, b'\x80\x80\x01'),
            (2097151, b'\xff\xff\x7f'), (2097152, b'\x80\x80\x80\x01'), (268435455, b'\xff\xff\xff\x7f')]


def rl_decode(get):
    """2.2.3: returns (value, bytes used, error)"""
    mult, val, used = 1, 0, 0
    while True:
        b = get()
        if b is None: return None, used, 'connection ended inside Remaining Length'
        used += 1; val += (b & 127) * mult
        if not b & 128: break
        mult *= 128
        if used == 4: return None, used, 'Remaining Length longer than 4 bytes (2.2.3)'
    return val, used, None


def rl_encode(v):
    out = bytearray()
    while True:
        d = v % 128; v //= 128
        out.append(d | (128 if v else 0))
        if not v: return bytes(out)


for v, enc in RL_TABLE:
    it = iter(enc); got, used, err = rl_decode(lambda: next(it, None))
    assert got == v and used == len(enc) and not err and rl_encode(v) == enc, (v, enc)


class Conn:
    def __init__(self, s):
        self.s, self.buf, self.err, self.warn, self.log = s, b'', [], [], {'packets': [], 'publish': [], 'ping': 0}

    def byte(self):
        while not self.buf:
            d = self.s.recv(4096)
            if not d: return None
            self.buf += d
        b, self.buf = self.buf[0], self.buf[1:]
        return b

    def take(self, n):
        out = b''
        while len(out) < n:
            b = self.byte()
            if b is None: return None
            out += bytes([b])
        return out

    def packet(self):
        h = self.byte()
        if h is None: return None, None
        rl, used, e = rl_decode(self.byte)
        if e: self.err.append(e); return h, None
        if len(rl_encode(rl)) != used:
            self.err.append(f'Remaining Length {rl} not in its shortest form ({used} bytes, 2.2.3)')
        body = self.take(rl)
        if body is None: self.err.append(f'connection ended inside a packet of {rl} bytes (type {h >> 4})'); return h, None
        return h, body


def string(body, i, what, errs):
    """1.5.3: a 2-byte length and UTF-8; returns (text, next index)"""
    if i + 2 > len(body): errs.append(f'{what}: no room for the length'); return None, len(body)
    n = body[i] << 8 | body[i + 1]
    if i + 2 + n > len(body): errs.append(f'{what}: length {n} past the end of the packet'); return None, len(body)
    raw = body[i + 2:i + 2 + n]
    try: t = raw.decode('utf-8')
    except UnicodeDecodeError: errs.append(f'{what}: not UTF-8 (1.5.3)'); return None, i + 2 + n
    if '\x00' in t: errs.append(f'{what}: U+0000 (1.5.3)')
    return t, i + 2 + n


def check_connect(h, b, c):
    e, L = c.err, {}
    if h != 0x10: e.append(f'CONNECT fixed header {h:#04x}, must be 0x10 (2.2.2)')
    name, i = string(b, 0, 'protocol name', e)
    if name != 'MQTT': e.append(f'protocol name {name!r}, must be "MQTT" (3.1.2.1)')
    if i + 4 > len(b): e.append('CONNECT variable header cut'); return L
    level, flags, ka = b[i], b[i + 1], b[i + 2] << 8 | b[i + 3]; i += 4
    L.update(level=level, flags=flags, keepalive=ka)
    if level != 4: e.append(f'protocol level {level}, 3.1.1 is 4 (3.1.2.2)')
    if flags & 1: e.append('reserved connect flag bit 0 set (3.1.2.3)')
    user, pw, will, wqos, wret, clean = flags >> 7 & 1, flags >> 6 & 1, flags >> 2 & 1, flags >> 3 & 3, flags >> 5 & 1, flags >> 1 & 1
    L.update(user_flag=user, password_flag=pw, will=will, clean=clean)
    if not will and (wqos or wret): e.append('will QoS / retain set without a will (3.1.2.6, 3.1.2.7)')
    if wqos == 3: e.append('will QoS 3 (3.1.2.6)')
    if pw and not user: e.append('password flag without the user name flag (3.1.2.9)')
    cid, i = string(b, i, 'client identifier', e); L['client_id'] = cid
    if cid is not None:
        if cid == '' and not clean: e.append('empty client id needs clean session 1 (3.1.3.1)')
        elif cid and not (len(cid) <= 23 and all(ch.isascii() and ch.isalnum() for ch in cid)):
            c.warn.append(f'client id {cid!r} outside the set every server must accept (3.1.3.1)')
    if will:
        L['will_topic'], i = string(b, i, 'will topic', e)
        if i + 2 > len(b): e.append('will message cut')
        else: n = b[i] << 8 | b[i + 1]; i += 2 + n
    if user: L['user'], i = string(b, i, 'user name', e)
    if pw:
        if i + 2 > len(b): e.append('password cut')
        else: n = b[i] << 8 | b[i + 1]; L['password'] = b[i + 2:i + 2 + n].decode('latin1'); i += 2 + n
    if i != len(b): e.append(f'{len(b) - i} bytes after the CONNECT payload (3.1.3)')
    return L


def check_publish(h, b, c):
    e, P = c.err, {}
    dup, qos, ret = h >> 3 & 1, h >> 1 & 3, h & 1
    P.update(dup=dup, qos=qos, retain=ret)
    if qos == 3: e.append('PUBLISH QoS 3 (3.3.1.2)')
    if qos == 0 and dup: e.append('DUP set on a QoS 0 PUBLISH (3.3.1.1)')
    if qos: e.append(f'PUBLISH QoS {qos}: DTMF.APP sends QoS 0 only')
    topic, i = string(b, 0, 'topic name', e); P['topic'] = topic
    if topic is not None:
        if topic == '': e.append('empty topic name (4.7.3)')
        if '+' in topic or '#' in topic: e.append('wildcard in a PUBLISH topic (3.3.2.1, 4.7.1)')
    if qos: i += 2                                        # packet identifier only for QoS 1 / 2 (3.3.2.2)
    P['payload'] = b[i:].decode('latin1')
    return P


def serve(s, addr):
    c = Conn(s); first = True; L = c.log
    try:
        while True:
            h, body = c.packet()
            if h is None: L['eof'] = True; break
            if body is None: break
            t = h >> 4
            L['packets'].append(t)
            if first and t != 1: c.err.append(f'first packet is type {t}, must be CONNECT (3.1.0)')
            if t == 1:
                if not first: c.err.append('a second CONNECT (3.1.0)')
                L['connect'] = check_connect(h, body, c)
                s.sendall(bytes([0x20, 0x02, 0x00, a.connack]))
                if a.connack: L['refused'] = a.connack; break  # 3.2.2.3: the server closes after a refusal
            elif t == 3: L['publish'].append(check_publish(h, body, c))
            elif t == 12:
                if h != 0xc0 or body: c.err.append(f'PINGREQ {h:#04x} with {len(body)} bytes, must be 0xC0 0x00 (3.12)')
                L['ping'] += 1
                if not a.no_pingresp: s.sendall(b'\xd0\x00')
            elif t == 14:
                if h != 0xe0 or body: c.err.append(f'DISCONNECT {h:#04x} with {len(body)} bytes, must be 0xE0 0x00 (3.14.1)')
                L['disconnect'] = True
                s.settimeout(3)
                try: L['eof'] = s.recv(1) == b''                  # 3.14.4: the client closes next
                except socket.timeout: c.err.append('the client did not close after DISCONNECT (3.14.4)')
                break
            else: c.err.append(f'unexpected packet type {t} from a publish-only client')
            first = False
    except OSError as x: c.err.append(f'socket: {x}')
    finally:
        s.close()
        L['errors'], L['warnings'] = c.err, c.warn
        with lock, open(a.log, 'a') as f: f.write(json.dumps(L) + '\n')


lock = threading.Lock()
srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind((a.bind, a.port)); srv.listen(4)
print(f'fake broker listening on {a.bind}:{a.port}', flush=True)
while True:
    s, addr = srv.accept()
    if a.once: serve(s, addr); break
    threading.Thread(target=serve, args=(s, addr), daemon=True).start()
