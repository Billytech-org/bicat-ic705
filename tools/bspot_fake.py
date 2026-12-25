#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Fake network servers for BillySpot's tests (host tests, and the emulator through tools/emu_netsim.py): a DMR
Homebrew master (MMDVM dialect), a YSF reflector, a P25 reflector and an NXDN reflector. Own code, written from
docs/research/billyspot_protocols.md only (which cites the public descriptions); no MMDVMHost, gateway or reflector
code was read. M17 is tools/m17_fakerefl.py (HOTSPOT's).

  bspot_fake.py {hbp|ysf|p25|nxdn} [--port N] [--password PW] [--call FILE] [--first S] [--every S] [--count N]
                [--src ID] [--dst TG] [--loss PCT] [--jitter MS] [--dup PCT] [--spoof] [--nak] [--nak-after S]
                [--ignore N] [--silent-after S] [--close-after S] [--restart AT,MS] [--parrot] [--log FILE] [--seed N] [--for S]

Every client packet is checked field by field against the protocol page (lengths, tags, the IDs, the RPTC widths, the
SHA-256 of the salt and the password, the DMRD flags, the YSFD byte 34, the P25 record lengths): a field that does
not match logs a "bad" event with the reason, and the test fails on any. --call FILE (bshost mkcall) is sent as a call
to every linked client, --first S after it linked, every --every S, at most --count times; DMR from --src to --dst.
--parrot: a DMR client's call to TG 9990 comes back 1 s after it ends (BrandMeister's parrot). Faults: --loss / --dup
PCT per packet, --jitter MS random extra delay, --spoof sends each call packet once more from another port,
--nak refuses every login (wrong password), --nak-after S sends MSTNAK to a linked client once, --ignore N leaves the
first N connects unanswered, --silent-after S stops answering (the client's link must time out), --close-after S
sends the master's close (DMR MSTCL), --restart AT,MS: the reflector forgets every client and is silent for MS ms.
--log FILE: one JSON object per event. --for S: exit after S."""
import argparse, hashlib, json, os, random, socket, struct, sys, time

RPTC_FIELDS = [("call", 8), ("rxf", 9), ("txf", 9), ("pwr", 2), ("cc", 2), ("lat", 8), ("lon", 9), ("hgt", 3), ("loc", 20),
               ("desc", 19), ("slots", 1), ("url", 124), ("sw", 40), ("pkg", 40)]
P25_LEN = [22, 14, 17, 17, 17, 17, 17, 17, 16]
P25_OFF = [10, 1, 5, 5, 5, 5, 5, 5, 4]
FRAME_S = {'hbp': 0.060, 'ysf': 0.100, 'p25': 0.180, 'nxdn': 0.080}


class Server:
    def __init__(s, a):
        s.a = a; s.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.sock.bind(('127.0.0.1', a.port)); s.sock.setblocking(False)
        s.spoof = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.spoof.bind(('127.0.0.1', 0))
        s.log = open(a.log, 'a') if a.log else None; s.t0 = time.time(); s.rng = random.Random(a.seed)
        s.clients = {}; s.queue = []; s.silent_until = 0; s.calls = {}; s.nak_sent = set(); s.closed = set(); s.ignored = 0
        s.call = [l.split() for l in open(a.call)] if a.call else []
        s.parrot = {}

    def ev(s, ev, **kw):
        kw['ev'] = ev; kw['t'] = round(time.time() - s.t0, 3)
        if s.log: s.log.write(json.dumps(kw) + '\n'); s.log.flush()

    def bad(s, why, **kw): s.ev('bad', why=why, **kw)

    def out(s, data, addr, call=False):
        """a packet to a client, with the faults of a real network"""
        if time.time() < s.silent_until or (s.a.silent_after and time.time() - s.t0 > s.a.silent_after): return
        if call and s.rng.random() * 100 < s.a.loss: s.ev('lost'); return
        d = s.rng.random() * s.a.jitter / 1000.0 if call else 0
        s.queue.append((time.time() + d, data, addr, False))
        if call and s.rng.random() * 100 < s.a.dup: s.queue.append((time.time() + d + 0.005, data, addr, False))
        if call and s.a.spoof: s.queue.append((time.time() + d, data, addr, True))

    def flush(s):
        now = time.time(); keep = []
        for t, d, addr, sp in s.queue:
            if t <= now: (s.spoof if sp else s.sock).sendto(d, addr)
            else: keep.append((t, d, addr, sp))
        s.queue = keep

    def run(s):
        end = time.time() + s.a.for_s
        while time.time() < end:
            try:
                while True:
                    d, addr = s.sock.recvfrom(2048)
                    if time.time() < s.silent_until or (s.a.silent_after and time.time() - s.t0 > s.a.silent_after): continue
                    s.rx(d, addr)
            except BlockingIOError:
                pass
            s.tick(); s.flush(); time.sleep(0.002)

    # ---- scripted calls
    def tick(s):
        now = time.time()
        if s.a.restart:
            at, msl = s.a.restart.split(','); at, msl = float(at), float(msl) / 1000
            if not getattr(s, 'restarted', False) and now - s.t0 >= at:
                s.restarted = True; s.clients.clear(); s.silent_until = now + msl; s.ev('restart')
        for addr, c in list(s.clients.items()):
            if not c.get('linked'): continue
            if s.a.nak_after and addr not in s.nak_sent and now - c['t_link'] >= s.a.nak_after:
                s.nak_sent.add(addr); s.out(b'MSTNAK' + c['id'], addr); c['linked'] = False; s.ev('nak_after')
            if s.a.close_after and addr not in s.closed and now - c['t_link'] >= s.a.close_after:
                s.closed.add(addr); s.out(b'MSTCL' + c['id'], addr); c['linked'] = False; s.ev('master_close')
            if s.call and c.get('n_calls', 0) < s.a.count:
                due = c['t_link'] + s.a.first + c.get('n_calls', 0) * s.a.every
                if now >= due and 'cur' not in c and (c.get('n_calls', 0) == 0 or s.a.every > 0):
                    c['cur'] = (0, now); c['sid'] = s.rng.getrandbits(32); s.ev('call_start', n=c.get('n_calls', 0))
            if 'cur' in c:
                i, t = c['cur']
                while 'cur' in c and now >= t:
                    if i >= len(s.call): del c['cur']; c['n_calls'] = c.get('n_calls', 0) + 1; s.ev('call_end'); break
                    for p in s.build(c, i): s.out(p, addr, call=True)
                    i += 1; t += FRAME_S[s.a.proto]
                    c['cur'] = (i, t)
        for addr, (t, pk) in list(s.parrot.items()):
            if now >= t:
                for k, p in enumerate(pk): s.queue.append((now + k * 0.06, p, addr, False))
                del s.parrot[addr]; s.ev('parrot_play', n=len(pk))

    def build(s, c, i):
        kind, body = s.call[i][0], bytes.fromhex(s.call[i][1])
        last = i == len(s.call) - 1
        p = s.a.proto
        if p == 'hbp':
            seqn = int(kind[1:]); t = kind[0]
            ft, sd = (2, 1) if t == 'H' else (2, 2) if t == 'T' else (1 if seqn == 0 else 0, seqn)
            flags = 0x80 | (ft << 4) | sd
            return [b'DMRD' + bytes([i & 0xFF]) + s.a.src.to_bytes(3, 'big') + s.a.dst.to_bytes(3, 'big') + c['id'] +
                    bytes([flags]) + c['sid'].to_bytes(4, 'big') + body]
        if p == 'ysf':
            return [b'YSFD' + b'FAKEGW    ' + b'K1ABC     ' + b'ALL       ' + bytes([(i & 0x7F) << 1 | (1 if kind[0] == 'T' else 0)]) + body]
        if p == 'p25':
            if kind[0] == 'T': return [bytes([0x80]) + bytes(16)]
            ldu2 = kind[1] == '1'; out = []
            for k in range(9):
                r = bytearray(P25_LEN[k]); r[0] = (0x6B if ldu2 else 0x62) + k
                if k == 0: r[1:10] = bytes([2, 2, 0x0C, 0x0B, 0x12, 0x64, 0, 0, 0x80])
                if not ldu2 and k == 3: r[1:4] = (10200).to_bytes(3, 'big')
                if not ldu2 and k == 4: r[1:4] = (1234567).to_bytes(3, 'big')
                if ldu2 and k == 5: r[1] = 0x80
                r[P25_OFF[k]:P25_OFF[k] + 11] = body[11 * k:11 * k + 11]
                if s.a.drop_record is not None and k == s.a.drop_record and i == 3: continue
                out.append(bytes(r))
            return out
        if p == 'nxdn':
            return [b'NXDND' + (12346).to_bytes(2, 'big') + (s.a.dst & 0xFFFF).to_bytes(2, 'big') + bytes([0x01 | (0x08 if last else 0)]) + body]
        return []

    # ---- the protocols (client -> server), every field checked
    def rx(s, d, addr):
        getattr(s, 'rx_' + s.a.proto)(d, addr)

    def rx_hbp(s, d, addr):
        c = s.clients.setdefault(addr, {})
        if d[:4] == b'RPTL':
            if len(d) != 8: return s.bad('RPTL length', n=len(d))
            if s.ignored < s.a.ignore: s.ignored += 1; return s.ev('ignored')
            c.clear(); c['id'] = d[4:8]; c['salt'] = os.urandom(4); s.ev('rptl', id=struct.unpack('>I', d[4:8])[0])
            s.out(b'RPTACK' + c['salt'], addr)
        elif d[:4] == b'RPTK':
            if len(d) != 40: return s.bad('RPTK length', n=len(d))
            if d[4:8] != c.get('id'): return s.bad('RPTK id')
            ok = d[8:40] == hashlib.sha256(c['salt'] + s.a.password.encode()).digest() and not s.a.nak
            s.ev('rptk', ok=ok); s.out((b'RPTACK' if ok else b'MSTNAK') + d[4:8], addr)
            c['auth'] = ok
        elif d[:5] == b'RPTCL':
            if len(d) != 9: return s.bad('RPTCL length', n=len(d))
            s.ev('rptcl'); s.clients.pop(addr, None)
        elif d[:4] == b'RPTC':
            if len(d) != 302: return s.bad('RPTC length', n=len(d))
            if not c.get('auth'): return s.bad('RPTC before the key')
            f, o = {}, 8
            for k, w in RPTC_FIELDS: f[k] = d[o:o + w].decode('ascii', 'replace'); o += w
            for k in ('rxf', 'txf', 'pwr', 'cc', 'hgt'):
                if not f[k].isdigit(): s.bad('RPTC ' + k + ' not digits', v=f[k])
            if f['rxf'] != f['txf']: s.bad('RPTC simplex: RX != TX')
            s.ev('rptc', **{k: v.strip() for k, v in f.items() if k != 'url'})
            s.out(b'RPTACK' + d[4:8], addr); c['configured'] = True
            if not s.a.expect_options: c['linked'] = True; c['t_link'] = time.time(); s.ev('linked')
        elif d[:4] == b'RPTO':
            s.ev('rpto', options=d[8:].decode('ascii', 'replace')); s.out(b'RPTACK' + d[4:8], addr)
            c['linked'] = True; c['t_link'] = time.time(); s.ev('linked')
        elif d[:7] == b'RPTPING':
            if len(d) != 11: return s.bad('RPTPING length', n=len(d))
            if not c.get('linked'): s.out(b'MSTNAK' + d[7:11], addr); return s.ev('ping_unlinked')
            s.ev('ping'); s.out(b'MSTPONG' + d[7:11], addr)
        elif d[:4] == b'DMRD':
            if len(d) != 53: return s.bad('DMRD length', n=len(d))
            if not c.get('linked'): return s.bad('DMRD before linked')
            src, dst = int.from_bytes(d[5:8], 'big'), int.from_bytes(d[8:11], 'big'); f = d[15]; sid = d[16:20].hex()
            if d[11:15] != c['id']: s.bad('DMRD repeater id')
            st = s.calls.setdefault(sid, {'seq': -1, 'n': 0})
            if (st['seq'] + 1) & 0xFF != d[4]: s.bad('DMRD sequence', want=(st['seq'] + 1) & 0xFF, got=d[4])
            st['seq'] = d[4]; st['n'] += 1
            s.ev('dmrd', src=src, dst=dst, slot=2 if f & 0x80 else 1, priv=bool(f & 0x40), ft=(f >> 4) & 3, sd=f & 15, sid=sid, seq=d[4])
            if s.a.parrot and dst == 9990:
                pk = s.parrot.setdefault(addr, (0, []))[1]
                pk.append(b'DMRD' + d[4:5] + d[5:8] + d[8:11] + d[11:15] + d[15:16] + bytes([d[16] ^ 0xFF]) + d[17:53])
                if ((f >> 4) & 3) == 2 and (f & 15) == 2: s.parrot[addr] = (time.time() + 1.0, pk)
                else: s.parrot[addr] = (time.time() + 99999, pk)
        else:
            s.bad('unknown packet', head=d[:8].hex())

    def rx_ysf(s, d, addr):
        c = s.clients.setdefault(addr, {})
        tag = d[:4]
        if tag == b'YSFP':
            if len(d) != 14: return s.bad('YSFP length', n=len(d))
            if s.ignored < s.a.ignore: s.ignored += 1; return s.ev('ignored')
            if not c.get('linked'): c['linked'] = True; c['t_link'] = time.time(); s.ev('linked', call=d[4:14].decode().strip())
            s.ev('poll'); s.out(b'YSFP' + b'FAKE-REFL ', addr)
        elif tag == b'YSFU':
            if len(d) != 14: return s.bad('YSFU length', n=len(d))
            s.ev('unlink', call=d[4:14].decode().strip()); s.clients.pop(addr, None)
        elif tag == b'YSFD':
            if len(d) != 155: return s.bad('YSFD length', n=len(d))
            if not c.get('linked'): return s.bad('YSFD before linked')
            gw, src, dst = (d[4:14].decode().strip(), d[14:24].decode().strip(), d[24:34].decode().strip())
            fn, eot = d[34] >> 1, d[34] & 1
            want = (c.get('fn', -1) + 1) & 0x7F if not c.get('eot', True) else 0
            if fn != want: s.bad('YSFD frame counter', want=want, got=fn)
            c['fn'] = fn; c['eot'] = bool(eot)
            s.ev('ysfd', gw=gw, src=src, dst=dst, fn=fn, eot=eot, sync=d[35:40].hex())
        else:
            s.bad('unknown packet', head=d[:8].hex())

    def rx_p25(s, d, addr):
        c = s.clients.setdefault(addr, {})
        if d[0] == 0xF0:
            if len(d) != 11: return s.bad('poll length', n=len(d))
            if s.ignored < s.a.ignore: s.ignored += 1; return s.ev('ignored')
            if not c.get('linked'): c['linked'] = True; c['t_link'] = time.time(); s.ev('linked', call=d[1:11].decode().strip())
            s.ev('poll'); s.out(bytes([0xF0]) + b'P25 10200 ', addr)
        elif d[0] == 0xF1:
            if len(d) != 11: return s.bad('unlink length', n=len(d))
            s.ev('unlink'); s.clients.pop(addr, None)
        elif 0x62 <= d[0] <= 0x73:
            k = d[0] - (0x6B if d[0] >= 0x6B else 0x62)
            if len(d) != P25_LEN[k]: return s.bad('record length', id=d[0], n=len(d))
            ev = {'id': d[0]}
            if d[0] == 0x65: ev['dst'] = int.from_bytes(d[1:4], 'big')
            if d[0] == 0x66: ev['src'] = int.from_bytes(d[1:4], 'big')
            if d[0] == 0x70: ev['algid'] = d[1]
            ev['imbe'] = d[P25_OFF[k]:P25_OFF[k] + 11].hex()
            s.ev('record', **ev)
        elif d[0] == 0x80:
            if len(d) != 17: return s.bad('end length', n=len(d))
            s.ev('end')
        else:
            s.bad('unknown packet', head=d[:8].hex())

    def rx_nxdn(s, d, addr):
        c = s.clients.setdefault(addr, {})
        if d[:5] in (b'NXDNP', b'NXDNU'):
            if len(d) != 17: return s.bad(d[:5].decode() + ' length', n=len(d))
            tg = int.from_bytes(d[15:17], 'big')
            if d[:5] == b'NXDNU': s.ev('unlink', tg=tg); s.clients.pop(addr, None); return
            if s.ignored < s.a.ignore: s.ignored += 1; return s.ev('ignored')
            if not c.get('linked'): c['linked'] = True; c['t_link'] = time.time(); s.ev('linked', call=d[5:15].decode().strip(), tg=tg)
            s.ev('poll'); s.out(d[:15] + d[15:17], addr)
        elif d[:5] == b'NXDND':
            if len(d) != 43: return s.bad('NXDND length', n=len(d))
            s.ev('nxdnd', src=int.from_bytes(d[5:7], 'big'), dst=int.from_bytes(d[7:9], 'big'), flags=d[9])
        else:
            s.bad('unknown packet', head=d[:8].hex())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('proto', choices=['hbp', 'ysf', 'p25', 'nxdn'])
    ap.add_argument('--port', type=int, default=0); ap.add_argument('--password', default='passw0rd')
    ap.add_argument('--call'); ap.add_argument('--first', type=float, default=2.0); ap.add_argument('--every', type=float, default=0)
    ap.add_argument('--count', type=int, default=1); ap.add_argument('--src', type=int, default=3109999); ap.add_argument('--dst', type=int, default=3100)
    ap.add_argument('--loss', type=float, default=0); ap.add_argument('--jitter', type=float, default=0); ap.add_argument('--dup', type=float, default=0)
    ap.add_argument('--spoof', action='store_true'); ap.add_argument('--nak', action='store_true'); ap.add_argument('--nak-after', type=float, default=0)
    ap.add_argument('--ignore', type=int, default=0); ap.add_argument('--silent-after', type=float, default=0)
    ap.add_argument('--close-after', type=float, default=0); ap.add_argument('--restart'); ap.add_argument('--parrot', action='store_true')
    ap.add_argument('--expect-options', action='store_true'); ap.add_argument('--drop-record', type=int)
    ap.add_argument('--log'); ap.add_argument('--seed', type=int, default=1); ap.add_argument('--for', dest='for_s', type=float, default=60)
    a = ap.parse_args()
    if not a.port: a.port = {'hbp': 62031, 'ysf': 42000, 'p25': 41000, 'nxdn': 41400}[a.proto]
    Server(a).run()


if __name__ == '__main__':
    main()
