#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""A fake Winlink CMS for MAIL.APP's tests: the answering side of a B2F session over telnet, written from the published
texts only (Open B2F 2018, the WDT data-flow document 2017, the F6FBB forwarding protocol pages, the AirMail telnet note:
port 8772, passcode CMSTELNET). No Winlink program's code was read. It listens on 127.0.0.1 only; nothing here talks to
a real Winlink server.

    fake_cms.py --port 18772 --out DIR [--mail N] [--pq] [--testpass P] [--have MID] [--big] [--nocr] [--once]

  --mail N     N messages wait for the caller (made here, compressed with test/lzh_tool c)
  --pq         send ;PQ and check the ;PR with the TEST-ONLY stand-in below (Winlink's construction is not published:
               this only exercises the plumbing); a wrong answer gets "*** Secure login failed"
  --have MID   answer '-' to the caller's proposal of MID (already delivered)
  --big        one more proposal of 60,000 bytes (MAIL must leave it on the server with '=')
  --nocr       the "CMS>" prompt without CR
Received messages go to DIR/<MID>.b2f; a line per event to stdout and DIR/fake_cms.log."""
import argparse, hashlib, os, random, socket, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--port', type=int, default=18772); ap.add_argument('--bind', default='127.0.0.1')
ap.add_argument('--out', required=True); ap.add_argument('--mail', type=int, default=2)
ap.add_argument('--pq', action='store_true'); ap.add_argument('--testpass', default='testpass')
ap.add_argument('--have', default=''); ap.add_argument('--big', action='store_true')
ap.add_argument('--nocr', action='store_true'); ap.add_argument('--once', action='store_true')
ap.add_argument('--tool', default=os.environ.get('LZH_TOOL', os.path.join(HERE, 'build', 'lzh_tool')))
a = ap.parse_args()
if a.bind not in ('127.0.0.1', 'localhost'): sys.exit('fake_cms.py listens on 127.0.0.1 only')
os.makedirs(a.out, exist_ok=True)
LOG = open(os.path.join(a.out, 'fake_cms.log'), 'a')


def say(*x):
    t = ' '.join(str(v) for v in x); print('CMS', t, flush=True); LOG.write(t + '\n'); LOG.flush()


def test_pr(chal, pw):
    """TEST ONLY: a stand-in answer, NOT Winlink's secure-login construction (unpublished; owner decision D13)"""
    d = hashlib.md5((chal + pw).encode()).digest()
    v = d[0] | d[1] << 8 | d[2] << 16 | (d[3] & 0x3f) << 24
    return '%08d' % (v % 100000000)


def lzh(mode, data):
    r = subprocess.run([a.tool, mode], input=data, capture_output=True)
    if r.returncode not in (0, 3): raise RuntimeError('lzh_tool %s failed' % mode)
    return r.stdout, r.returncode == 0


def checksum_hex(lines):
    """F> HH: the two's complement of the byte sum of the FC lines, each with its CR"""
    return '%02X' % (-sum(sum(l.encode()) + 13 for l in lines) & 0xff)


class Conn:
    def __init__(self, s): self.s, self.buf = s, b''

    def send(self, b): self.s.sendall(b if isinstance(b, bytes) else b.encode())

    def fill(self):
        d = self.s.recv(4096)
        if not d: raise EOFError('caller closed')
        self.buf += d

    def line(self):
        while True:
            for i, c in enumerate(self.buf):
                if c in (13, 10):
                    l, self.buf = self.buf[:i], self.buf[i + 1:]
                    if l: return l.decode('latin-1')
                    break
            else:
                self.fill(); continue
            if not self.buf: self.fill()

    def take(self, n):
        while len(self.buf) < n: self.fill()
        b, self.buf = self.buf[:n], self.buf[n:]
        return b


def make_mail(n):
    out = []
    for i in range(n):
        mid = 'FAKE%08d' % random.randrange(10 ** 8)
        body = ('Hello N0TEST, this is test message %d from the fake CMS.\r\n' % (i + 1)) * (3 + 20 * i) + '73\r\n'
        m = ('Mid: %s\r\nDate: 2026/12/24 16:%02d\r\nType: Private\r\nFrom: SMTP:friend%d@example.com\r\nTo: N0TEST\r\n'
             'Subject: Test mail %d from the fake CMS\r\nMbo: SMTP\r\nBody: %d\r\n\r\n%s\r\n' % (mid, i, i, i + 1, len(body), body))
        img, _ = lzh('c', m.encode())
        out.append((mid, m.encode(), img, 'Test mail %d from the fake CMS' % (i + 1)))
    return out


def blocks(title, img, off=0):
    o = b'%s\x00%d\x00' % (title.encode()[:80], off)
    b = bytes([1, len(o)]) + o; s = 0
    if off: b += bytes([2, 6]) + img[:6]; s += sum(img[:6])
    for i in range(off, len(img), 250):
        c = img[i:i + 250]; b += bytes([2, len(c)]) + c; s += sum(c)
    return b + bytes([4, -s & 0xff])


def receive_message(c, cs):
    if c.take(1) != b'\x01': raise ValueError('no SOH')
    hl = c.take(1)[0]; h = c.take(hl); title, off = h.split(b'\x00')[0], h.split(b'\x00')[1]
    img, s = b'', 0
    while True:
        k = c.take(1)[0]
        if k == 2:
            n = c.take(1)[0] or 256; d = c.take(n); img += d; s += sum(d)
        elif k == 4:
            if (s + c.take(1)[0]) & 0xff: raise ValueError('checksum error')
            break
        else: raise ValueError('bad block %d' % k)
    if int(off) != 0 or len(img) != cs: raise ValueError('size %d, proposed %d' % (len(img), cs))
    plain, crc_ok = lzh('d', img)
    return title.decode('latin-1'), plain, crc_ok


def session(c):
    c.send('Callsign :'); call = c.line().strip(); say('call', call)
    c.send('\r\nPassword :'); pw = c.line().strip()
    if pw.upper() != 'CMSTELNET': c.send('*** Bad telnet passcode\r'); say('bad passcode'); return
    c.send('\r\n[WL2K-5.0-B2FWIHJM$]\r\nWelcome to the FAKE test CMS (127.0.0.1) - not Winlink\r\n')
    chal = '%08d' % random.randrange(10 ** 8)
    if a.pq: c.send(';PQ: %s\r\n' % chal)
    c.send('CMS>' if a.nocr else 'CMS>\r\n')
    sid = c.line(); say('caller SID', sid)
    if not (sid.startswith('[') and 'B2F' in sid): c.send('*** no B2F\r'); return
    mail, proposed = make_mail(a.mail), 0
    if a.big: mail.append(('BIGMSG000001', None, b'x' * 30000, 'big'))
    first = True
    while True:
        # the caller's turn: proposals, FF or FQ
        props, fsum = [], []
        while True:
            l = c.line()
            if l.startswith(';PR:'):
                want = test_pr(chal, a.testpass)
                if not a.pq or l[4:].strip() != want: c.send('*** Secure login failed - account password does not match\r'); say('PR wrong'); return
                say('PR ok'); first = False; continue
            if l.startswith(';'): continue
            if a.pq and first and l.startswith(('FC', 'FF')):
                c.send('*** Secure login required\r'); say('no PR'); return
            if l.startswith('FC '): props.append(l.split()); fsum.append(l); continue
            if l.startswith('F>'):
                if l[2:].strip() != checksum_hex(fsum): c.send('*** Proposal checksum error\r'); say('F> bad', l); return
                break
            if l == 'FF': break
            if l == 'FQ': say('caller FQ: done'); return
            say('ignored', l)
        first = False
        if props:
            ans = ''.join('-' if p[2] == a.have else '+' for p in props)
            c.send('FS %s\r' % ans); say('FS', ans)
            for p, x in zip(props, ans):
                if x != '+': continue
                title, plain, crc_ok = receive_message(c, int(p[4]))
                open(os.path.join(a.out, p[2] + '.b2f'), 'wb').write(plain)
                say('got', p[2], 'title', repr(title), 'bytes', len(plain), 'crc', 'ok' if crc_ok else 'DIFFERS',
                    'size', 'ok' if len(plain) == int(p[3]) else 'WRONG')
        caller_ff = not props
        # our turn
        if proposed < len(mail):
            batch = mail[proposed:proposed + 5]; proposed += len(batch)
            lines = ['FC EM %s %d %d' % (m[0], 60000 if m[1] is None else len(m[1]), len(m[2])) for m in batch]
            c.send(''.join(l + '\r' for l in lines) + 'F> %s\r' % checksum_hex(lines)); say('proposed', len(lines))
            fs = c.line(); say('caller', fs)
            if not fs.startswith('FS ') or len(fs) - 3 != len(batch): c.send('*** bad FS\r'); return
            for m, x in zip(batch, fs[3:]):
                if x in '+Y': c.send(blocks(m[3], m[2])); say('sent', m[0])
        elif caller_ff:
            c.send('FQ\r'); say('FQ: done'); return
        else:
            c.send('FF\r'); say('FF')


srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); srv.bind((a.bind, a.port)); srv.listen(1)
say('listening on %s:%d' % (a.bind, a.port))
while True:
    s, peer = srv.accept(); say('connection from', peer)
    try: session(Conn(s))
    except (EOFError, ValueError, ConnectionError, RuntimeError) as e: say('session ended:', e)
    s.close()
    if a.once: break
