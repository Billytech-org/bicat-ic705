#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""A fake M17 reflector for HOTSPOT.APP's tests (host tests, and the emulator through tools/emu_netsim.py).
Own code from the published M17 specification only (Part II Internet Interface, M17_inet commit 133299a; Part I
2.2.0 for the CRC, the LSD / TYPE and the address encoding); no reflector code read.

  m17_fakerefl.py [--port 17000] [--name M17-TST] [--modules ABC] [--c2 FILE] [--src N0TEST] [--first S] [--every S]
                  [--count N] [--loss PCT] [--jitter MS] [--dup PCT] [--spoof] [--nack] [--ignore N]
                  [--silent-after S] [--disc-after S] [--stall AT,MS] [--pace F] [--frames N] [--dump FILE] [--log FILE] [--seed N] [--for S]

UDP on 127.0.0.1:PORT. A client's 11-byte CONN / LSTN gets ACKN when its module is one of --modules (else NACK;
--nack: always NACK; --ignore N: the first N connects get no answer). PING (10 bytes, our designation) every 3 s
to each client; a client silent 30 s is dropped. PONG keeps a client. A 10-byte DISC is answered with the 4-byte
DISC and the client removed. --c2 FILE (8 bytes per Codec 2 3200 frame, apps/hotspot/test/c2tool enc) is sent as an
M17 stream (SRC --src, DST "<name> <module>", voice, a new random SID each time) to every linked client of that
module, --first S after the client linked, then every --every S (0 = once), --count N times at most. Faults:
--loss / --dup PCT per packet, --jitter MS random extra delay (so packets reorder), --spoof sends each stream packet
once more from another port (the runtime must drop it), --silent-after S stops all sending (the client's link must
time out), --stall AT,MS holds the rest of each stream MS ms after AT s (the client must keep it one stream),
--pace F sends a frame every 40 x F ms (the emulator's guest runs slower than the wall: match its speed), --frames N
sends only the first N frames, --disc-after S sends a 10-byte DISC to every client. --dump FILE writes each stream packet as hex, one per
line (the C parser test reads it). --log FILE: one JSON object per event (the tests read it). --for S: exit after S."""
import argparse, json, os, random, socket, sys, time

ALPHA = ' ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/.'


def crc16(b):
    """M17 CRC (Part I 2.6): polynomial 0x5935, initial value 0xFFFF, not reflected"""
    c = 0xFFFF
    for x in b:
        c ^= x << 8
        for _ in range(8): c = ((c << 1) ^ 0x5935) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def addr(text):
    """Part I appendix A: base 40, the first character least significant, 6 bytes big endian; @ALL = broadcast"""
    if text.upper() == '@ALL': return b'\xff' * 6
    v = 0
    for ch in reversed(text.upper()): v = v * 40 + ALPHA.index(ch)
    if not v or len(text) > 9: raise ValueError(text)
    return v.to_bytes(6, 'big')


def addr_text(a6):
    v = int.from_bytes(a6, 'big')
    if v == 0xFFFFFFFFFFFF: return '@ALL'
    s = ''
    while v: s += ALPHA[v % 40]; v //= 40
    return s.rstrip()


def stream_pkt(sid, dst, src, fn, last, pay, can=0, dt=2):
    """the 54-byte stream packet (Part II): "M17 ", SID, LSD (DST, SRC, TYPE, META), FN (bit 15 = last), 16 bytes, CRC"""
    ty = 1 | (dt << 1) | (can << 7)                              # stream, voice (3200), no encryption, META text (empty)
    lsd = addr(dst) + addr(src) + ty.to_bytes(2, 'big') + b'\0' * 14
    b = b'M17 ' + sid.to_bytes(2, 'big') + lsd + ((fn & 0x7FFF) | (0x8000 if last else 0)).to_bytes(2, 'big') + pay
    return b + crc16(b).to_bytes(2, 'big')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', type=int, default=17000); ap.add_argument('--host', default='127.0.0.1')
    ap.add_argument('--name', default='M17-TST'); ap.add_argument('--modules', default='ABC')
    ap.add_argument('--c2'); ap.add_argument('--src', default='N0TEST')
    ap.add_argument('--first', type=float, default=2.0); ap.add_argument('--every', type=float, default=0)
    ap.add_argument('--count', type=int, default=1)
    ap.add_argument('--loss', type=float, default=0); ap.add_argument('--dup', type=float, default=0)
    ap.add_argument('--jitter', type=float, default=0); ap.add_argument('--spoof', action='store_true')
    ap.add_argument('--nack', action='store_true'); ap.add_argument('--ignore', type=int, default=0)
    ap.add_argument('--silent-after', type=float, default=0); ap.add_argument('--disc-after', type=float, default=0)
    ap.add_argument('--pace', type=float, default=1.0, help='stretch the 40 ms frame interval by this factor (a slow emulator guest)')
    ap.add_argument('--frames', type=int, default=0, help='send only the first N frames of the file (0 = all)')
    ap.add_argument('--stall', default='', help='AT,MS: hold the stream MS ms after AT s of it (a network stall)')
    ap.add_argument('--dump'); ap.add_argument('--log'); ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--for', dest='dur', type=float, default=0)
    a = ap.parse_args()
    rnd = random.Random(a.seed)
    logf = open(a.log, 'a', buffering=1) if a.log else None
    dump = open(a.dump, 'w', buffering=1) if a.dump else None
    t_start = time.monotonic()

    def ev(_e, **kw):
        kw = dict(t=round(time.monotonic() - t_start, 3), ev=_e, **kw)
        print(json.dumps(kw), flush=True)
        if logf: logf.write(json.dumps(kw) + '\n')

    frames = b''
    if a.c2:
        frames = open(a.c2, 'rb').read(); frames = frames[:len(frames) // 16 * 16]   # whole M17 frames (2 x 8 bytes)
        if a.frames: frames = frames[:16 * a.frames]
    me = addr(a.name)
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind((a.host, a.port)); u.setblocking(False)
    spoof = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); spoof.bind((a.host, 0))
    ev('up', port=a.port, name=a.name, modules=a.modules, frames=len(frames) // 16, spoof_port=spoof.getsockname()[1])
    clients = {}           # addr -> dict(call, module, listen, heard, linked, next_stream, sent)
    outq = []              # (due, data, addr, from_spoof)
    connects = 0; t_ping = time.monotonic(); disc_sent = False; silent = False

    def send(data, peer, delay=0.0, via_spoof=False):
        if silent: return
        outq.append((time.monotonic() + delay, data, peer, via_spoof))

    def start_stream(peer, c):
        sid = rnd.randrange(1, 0x10000); n = len(frames) // 16; t0 = time.monotonic() + 0.05
        dst = f'{a.name} {c["module"]}'
        lost = dups = 0
        for k in range(n):
            pkt = stream_pkt(sid, dst, a.src, k, k == n - 1, frames[16 * k:16 * k + 16])
            if dump: dump.write(pkt.hex() + '\n')
            if a.loss and rnd.random() * 100 < a.loss: lost += 1; continue
            d = t0 + 0.04 * a.pace * k - time.monotonic() + (rnd.random() * a.jitter / 1000 if a.jitter else 0)
            if a.stall and k * 0.04 >= float(a.stall.split(',')[0]): d += float(a.stall.split(',')[1]) / 1000
            send(pkt, peer, d)
            if a.dup and rnd.random() * 100 < a.dup: dups += 1; send(pkt, peer, d + 0.01)
            if a.spoof: send(stream_pkt(sid ^ 0x5A5A, dst, 'N0SPOOF', k, k == n - 1, frames[16 * k:16 * k + 16]), peer, d, True)
        c['sent'] += 1
        ev('stream', to=f'{peer[0]}:{peer[1]}', sid=sid, frames=n, lost=lost, dup=dups, src=a.src, dst=dst, seconds=round(n * 0.04, 2))

    while True:
        now = time.monotonic(); el = now - t_start
        if a.dur and el > a.dur: ev('exit'); break
        if a.silent_after and el > a.silent_after and not silent: silent = True; outq.clear(); ev('silent')
        if a.disc_after and el > a.disc_after and not disc_sent:
            disc_sent = True
            for peer in list(clients): u.sendto(b'DISC' + me, peer); ev('disc_sent', to=f'{peer[0]}:{peer[1]}')
            clients.clear()
        try:
            while True:
                b, peer = u.recvfrom(2048)
                p = f'{peer[0]}:{peer[1]}'; c = clients.get(peer)
                if c: c['heard'] = now
                if len(b) == 11 and b[:4] in (b'CONN', b'LSTN'):
                    connects += 1; call = addr_text(b[4:10]); mod = chr(b[10])
                    if connects <= a.ignore: ev('ignored', frm=p, call=call); continue
                    if a.nack or mod not in a.modules or not ('A' <= mod <= 'Z'):
                        u.sendto(b'NACK', peer); ev('nack', frm=p, call=call, module=mod); continue
                    if not silent: u.sendto(b'ACKN', peer)
                    clients[peer] = dict(call=call, module=mod, listen=b[:4] == b'LSTN', heard=now, linked=now,
                                         next_stream=now + a.first, sent=0)
                    ev('linked', frm=p, call=call, module=mod, kind=b[:4].decode())
                elif len(b) == 10 and b[:4] == b'PONG':
                    ev('pong', frm=p, call=addr_text(b[4:10]), known=bool(c))
                elif len(b) == 10 and b[:4] == b'DISC':
                    if not silent: u.sendto(b'DISC', peer)
                    clients.pop(peer, None); ev('disc', frm=p, call=addr_text(b[4:10]))
                elif len(b) == 54 and b[:4] == b'M17 ':
                    ev('client_stream', frm=p, crc_ok=crc16(b) == 0)        # HOTSPOT v1 must never send one
                else:
                    ev('unknown', frm=p, n=len(b), head=b[:4].hex())
        except BlockingIOError:
            pass
        if now - t_ping >= 3.0:
            t_ping = now
            for peer in list(clients):
                if now - clients[peer]['heard'] > 30: ev('dropped', frm=f'{peer[0]}:{peer[1]}'); clients.pop(peer); continue
                if not silent: u.sendto(b'PING' + me, peer)
        for peer, c in list(clients.items()):
            if frames and c['next_stream'] and now >= c['next_stream'] and c['sent'] < a.count:
                start_stream(peer, c)
                c['next_stream'] = now + max(a.every, len(frames) / 16 * 0.04 * a.pace + 1) if a.every else 0
        outq.sort(key=lambda x: x[0])
        while outq and outq[0][0] <= time.monotonic():
            _, data, peer, sp = outq.pop(0)
            (spoof if sp else u).sendto(data, peer)
        time.sleep(0.005)


if __name__ == '__main__':
    main()
