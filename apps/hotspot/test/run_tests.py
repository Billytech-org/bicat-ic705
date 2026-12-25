#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""HOTSPOT.APP host tests: t_m17ip (packets, link state machine, stream receiver; ASan / UBSan), then the whole
engine (hs_core.h in hshost) against tools/m17_fakerefl.py over real UDP sockets:
  clean      the N0TEST stream decoded sample for sample like c2tool's reference decode; LSTN, PING / PONG, DISC acked
  cut        exit in the middle of a stream: it is still logged
  stall      a 2.5 s stall in the middle of a stream: still one stream, one log line
  faults     5 % loss, 0-150 ms jitter (reordering), 3 % duplicates, a spoofed copy of every packet from another port
  nack       module Z is not on the reflector: REFUSED, no retries
  retry      the first 2 connects unanswered: linked on the 3rd
  lost       the reflector goes silent after 5 s: link lost at 30 s, reconnect tried
  refldisc   the reflector sends DISC: wait 30 s, linked again
  conn       listen=0 sends CONN instead of LSTN
  call       N0CALL refused before any packet
and in every run: HOTSPOT never sent a stream packet (listen only).
    python3 apps/hotspot/test/run_tests.py [--quick]      (--quick: without lost / refldisc, 40 s shorter)"""
import json, os, shutil, subprocess, sys, tempfile, time, wave
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__)); REPO = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
C2 = os.path.join(HERE, 'data', 'n0test.c2'); REFL = os.path.join(REPO, 'tools', 'm17_fakerefl.py')
T = tempfile.mkdtemp(prefix='hotspot_test.')
ok_all = True


def check(c, what):
    global ok_all
    print(('ok    ' if c else 'FAIL  ') + what, flush=True); ok_all &= bool(c)


def cc(out, src, *extra):
    subprocess.run(['cc', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-I' + os.path.join(REPO, 'apps', 'common'),
                    *extra, '-o', out, os.path.join(HERE, src), '-lm'], check=True)


def run(name, port, secs, refl_args, client_args=('C', 'N0TEST'), prebuf=12, listen=1):
    log = os.path.join(T, name + '.jsonl'); wav = os.path.join(T, name + '.wav')
    r = subprocess.Popen([sys.executable, REFL, '--port', str(port), '--c2', C2, '--log', log, '--for', str(secs + 6), *refl_args],
                         stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    time.sleep(0.6)
    c = subprocess.run([os.path.join(T, 'hshost'), '127.0.0.1', str(port), *client_args, str(secs), wav, str(prebuf), str(listen)],
                       capture_output=True, text=True, timeout=secs + 30)
    r.terminate(); r.wait()
    ev = [json.loads(l) for l in open(log)] if os.path.exists(log) else []
    out = c.stdout
    end = dict(kv.split('=') for kv in next((l for l in out.splitlines() if l.startswith('END ')), 'END').split()[1:])
    heard = [l.split() for l in out.splitlines() if l.startswith('HEARD ')]
    logs = [l[4:] for l in out.splitlines() if l.startswith('LOG ')]
    check(not any(e['ev'] == 'client_stream' for e in ev), f'{name}: HOTSPOT sent no stream packet (listen only)')
    return dict(ev=ev, end=end, heard=heard, logs=logs, wav=wav, out=out)


def samples(p):
    with wave.open(p) as w: return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16)


def main():
    quick = '--quick' in sys.argv
    t_bin = os.path.join(T, 't_m17ip')
    cc(t_bin, 't_m17ip.c', '-fsanitize=address,undefined')
    r = subprocess.run([t_bin], capture_output=True, text=True); print(r.stdout.strip().splitlines()[-1])
    check(r.returncode == 0, 't_m17ip unit tests')
    cc(os.path.join(T, 'hshost'), 'hshost.c'); cc(os.path.join(T, 'c2tool'), 'c2tool.c')
    # reference: c2tool's decode of the whole M17 frames (the reflector sends 770 of the 771 Codec 2 frames)
    n = os.path.getsize(C2) // 16 * 16
    with open(C2, 'rb') as f, open(os.path.join(T, 'ref.c2'), 'wb') as g: g.write(f.read(n))
    subprocess.run([os.path.join(T, 'c2tool'), 'dec', os.path.join(T, 'ref.c2'), os.path.join(T, 'ref.wav')], check=True, capture_output=True)
    ref = samples(os.path.join(T, 'ref.wav'))
    base = 27200 + os.getpid() % 1000 * 10

    jobs = {}
    if not quick:                                   # the two long ones in the background, on their own ports
        def bg(name, port, secs, args):
            log = os.path.join(T, name + '.jsonl'); wav = os.path.join(T, name + '.wav')
            rp = subprocess.Popen([sys.executable, REFL, '--port', str(port), '--c2', C2, '--log', log, '--for', str(secs + 6), *args],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            time.sleep(0.6)
            cp = subprocess.Popen([os.path.join(T, 'hshost'), '127.0.0.1', str(port), 'C', 'N0TEST', str(secs), wav, '12', '1'],
                                  stdout=subprocess.PIPE, text=True)
            jobs[name] = (rp, cp, log)
        bg('lost', base + 5, 44, ['--silent-after', '5', '--count', '0'])
        bg('refldisc', base + 6, 42, ['--disc-after', '4', '--count', '0'])

    a = run('clean', base, 20, ['--first', '1'])
    got = samples(a['wav'])
    check(len(got) == len(ref) and np.array_equal(got, ref), f'clean: {len(got)} samples played = the reference decode ({len(ref)}), sample for sample')
    check(a['end'].get('state') == 'CLOSED' and 'link closed (DISC acknowledged)' in a['logs'], 'clean: DISC sent and acknowledged at the end')
    check(any(e['ev'] == 'linked' and e['kind'] == 'LSTN' and e['call'] == 'N0TEST' and e['module'] == 'C' for e in a['ev']), 'clean: LSTN N0TEST module C')
    pongs = sum(e['ev'] == 'pong' for e in a['ev']); pings = int(a['end'].get('pings', 0))
    check(pings >= 5 and pongs >= pings, f'clean: {pings} PINGs answered ({pongs} PONGs)')
    check(a['heard'] and a['heard'][0][1] == 'N0TEST' and a['heard'][0][2:4] == ['M17-TST', 'C'] and 'frames=385' in a['heard'][0] and 'lost=0' in a['heard'][0],
          f'clean: heard N0TEST -> M17-TST C, 385 frames, none lost ({a["heard"][:1]})')
    check(any(l.startswith('M17 N0TEST -> M17-TST C 15.4 s') for l in a['logs']), 'clean: the log line of the stream')

    b = run('faults', base + 1, 20, ['--first', '1', '--loss', '5', '--jitter', '150', '--dup', '3', '--spoof', '--seed', '3'])
    st = next(e for e in b['ev'] if e['ev'] == 'stream')
    h = b['heard'][0] if b['heard'] else []
    fr = int(next((x.split('=')[1] for x in h if x.startswith('frames=')), -1)); lo = int(next((x.split('=')[1] for x in h if x.startswith('lost=')), -1))
    check(fr == 385 - st['lost'] and fr + lo >= 383, f'faults: {fr} frames played + {lo} lost (reflector dropped {st["lost"]}, duplicated {st["dup"]})')
    check(sum('dropped a datagram from another address' in l for l in b['logs']) >= 300, 'faults: the spoofed copies were dropped by the socket filter')
    check(int(b['end'].get('crc', 0)) == 0 and int(b['end'].get('busy', 0)) == 0, 'faults: no CRC errors, no second stream')
    g = samples(b['wav']); check(len(g) >= 0.95 * len(ref), f'faults: {len(g)} samples played (concealment fills the losses)')

    st_ = run('stall', base + 8, 22, ['--first', '1', '--stall', '6,2500'])
    check(len(st_['heard']) == 1 and 'frames=385' in st_['heard'][0] and 'lost=0' in st_['heard'][0],
          f'stall: a 2.5 s network stall mid-stream stays one stream, nothing lost ({st_["heard"]})')
    check(sum(l.startswith('M17 N0TEST') for l in st_['logs']) == 1, 'stall: one log line for the stream')

    cut = run('cut', base + 9, 7, ['--first', '1'])
    check(any(l.startswith('M17 N0TEST -> M17-TST C') for l in cut['logs']) and cut['heard'], 'cut: a stream still playing at exit is logged too')

    c = run('nack', base + 2, 8, [], client_args=('Z', 'N0TEST'))
    check(any(l.startswith('link REFUSED (NACK') for l in c['logs']), 'nack: module Z refused (NACK)')
    check(sum(e['ev'] == 'nack' for e in c['ev']) == 1, 'nack: no retry after the NACK')

    d = run('retry', base + 3, 9, ['--ignore', '2', '--count', '0'])
    check(sum(e['ev'] == 'ignored' for e in d['ev']) == 2 and any(e['ev'] == 'linked' for e in d['ev']), 'retry: linked on the 3rd LSTN (2 s apart)')
    t_ign = [e['t'] for e in d['ev'] if e['ev'] in ('ignored', 'linked')]
    check(len(t_ign) == 3 and all(1.8 < t_ign[i + 1] - t_ign[i] < 2.4 for i in range(2)), f'retry: resend interval 2 s ({t_ign})')

    e = run('conn', base + 4, 4, ['--count', '0'], listen=0)
    check(any(x['ev'] == 'linked' and x['kind'] == 'CONN' for x in e['ev']), 'conn: listen=0 sends CONN')

    f = run('call', base + 7, 2, ['--count', '0'], client_args=('C', 'N0CALL'))
    check(f['end'].get('state') == 'REFUSED_LOCAL' and not any(x['ev'] in ('linked', 'ignored') for x in f['ev']), 'call: N0CALL refused before any packet')

    for name, (rp, cp, log) in jobs.items():
        out, _ = cp.communicate(timeout=120); rp.terminate(); rp.wait()
        ev = [json.loads(l) for l in open(log)]
        logs = [l[4:] for l in out.splitlines() if l.startswith('LOG ')]
        check(not any(x['ev'] == 'client_stream' for x in ev), f'{name}: HOTSPOT sent no stream packet (listen only)')
        if name == 'lost':
            check(any('lost: 30 s silence' in l for l in logs), 'lost: link lost after 30 s without PING')
            check(sum(l == 'socket opened' for l in logs) >= 2, 'lost: a new socket for the reconnect')
        else:
            check(any('reflector disconnected' in l for l in logs), 'refldisc: the reflector DISC seen')
            check(sum(x['ev'] == 'linked' for x in ev) == 2, 'refldisc: linked again 30 s later')
    print('run_tests.py:', 'ALL PASS' if ok_all else 'FAIL', '' if ok_all else f'(work files kept: {T})')
    if ok_all: shutil.rmtree(T, ignore_errors=True)
    return 0 if ok_all else 1


if __name__ == '__main__':
    sys.exit(main())
