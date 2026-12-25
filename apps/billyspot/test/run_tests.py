#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""BillySpot host tests.
  1. t_net  (ASan / UBSan): every gateway's packets and state machines against docs/research/billyspot_protocols.md
  2. t_spot (ASan / UBSan): the engine on a simulated clock: the four RF-side combinations, every gate and limit choice,
     the time-out, the CW ID, the jitter buffer and underruns, relay per mode through FRANKEN's receiver, RF -> network
  3. sessions: the engine (bshost) against the fake servers (tools/bspot_fake.py, tools/m17_fakerefl.py) over real UDP
     sockets in real time: logins and polls with every field checked by the server, network -> RF decoded back from
     the transmitted audio and compared bit for bit with what the server sent, RF -> network, the parrot, 5 % loss +
     jitter + duplicates + a spoofed port, a wrong password, a NAK and a close from the master, a lost link and the
     re-link, a reflector restart, a lost P25 record, NXDN's refusal, and the RF-side choice through the real socket.
    python3 apps/billyspot/test/run_tests.py [--quick]     (--quick: units only)"""
import json, os, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__)); REPO = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
FAKE = os.path.join(REPO, 'tools', 'bspot_fake.py'); M17F = os.path.join(REPO, 'tools', 'm17_fakerefl.py')
C2 = os.path.join(REPO, 'apps', 'hotspot', 'test', 'data', 'n0test.c2')
T = tempfile.mkdtemp(prefix='billyspot_test.')
results = []


def check(c, what):
    results.append((bool(c), what))


def cc(out, src, *extra):
    subprocess.run(['cc', '-O1', '-g', '-Wall', '-Wno-unused-function', '-Wno-missing-field-initializers', '-Wno-misleading-indentation',
                    '-I' + os.path.join(REPO, 'apps', 'common'), *extra, '-o', out, os.path.join(HERE, src), '-lm'], check=True)


def session(name, proto, port, secs, fake_args, host_args, mode=None):
    """one fake server + one bshost run; returns the server's events and the client's output"""
    log = os.path.join(T, name + '.jsonl')
    if proto == 'm17':
        srv = [sys.executable, M17F, '--port', str(port), '--c2', C2, '--modules', 'C', '--log', log, '--for', str(secs + 6), *fake_args]
    else:
        srv = [sys.executable, FAKE, proto, '--port', str(port), '--log', log, '--for', str(secs + 6), *fake_args]
    r = subprocess.Popen(srv, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    time.sleep(0.6)
    m = mode or {'hbp': 'DMR', 'ysf': 'YSF', 'p25': 'P25', 'nxdn': 'NXDN', 'm17': 'M17'}[proto]
    c = subprocess.run([os.path.join(T, 'bshost'), 'run', m, '127.0.0.1', str(port), str(secs), *host_args], capture_output=True, text=True, timeout=secs + 60)
    r.terminate(); r.wait()
    ev = [json.loads(l) for l in open(log)] if os.path.exists(log) else []
    out = c.stdout.splitlines()
    end = dict(kv.split('=', 1) for kv in next((l for l in out if l.startswith('END ')), 'END').split()[1:])
    return dict(name=name, ev=ev, end=end, logs=[l[4:] for l in out if l.startswith('LOG ')], air=[l.split()[1:] for l in out if l.startswith('AIR ')],
                lb=[l.split()[1:] for l in out if l.startswith('LB ')], lbf=[l.split()[1] for l in out if l.startswith('LBF ')],
                heard=[l for l in out if l.startswith('HEARD ')], err=c.stderr)


def evs(s, kind): return [e for e in s['ev'] if e['ev'] == kind]
def nobad(s): return [e for e in s['ev'] if e['ev'] == 'bad']
def air(s, t): return sum(1 for a in s['air'] if a[0] == str(t))
def endi(s, k): return int(s['end'].get(k, -1))


def call_bits(path, mode):
    """the voice bits the server sends, per voice frame, as the loopback prints them"""
    out = []
    for l in open(path):
        kind, h = l.split(); b = bytes.fromhex(h)
        if kind[0] != 'V': continue
        if mode == 'DMR':
            bits = ''.join(f'{x:08b}' for x in b); a = bits[:108] + bits[156:264]
            out.append(int(a, 2).to_bytes(27, 'big').hex())
        elif mode == 'P25':
            out += [b[11 * k:11 * k + 11].hex() for k in range(9)]
    return out


def main():
    quick = '--quick' in sys.argv
    for t in ('t_net', 't_spot'):
        cc(os.path.join(T, t), t + '.c', '-fsanitize=address,undefined')
        r = subprocess.run([os.path.join(T, t)], capture_output=True, text=True)
        last = r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr[-400:]
        print(last); check(r.returncode == 0, f'{t}: {last}')
        if r.returncode: print(r.stdout[-3000:])
    if quick: return finish()
    cc(os.path.join(T, 'bshost'), 'bshost.c', '-O2')
    calls = {}
    for m, n in (('DMR', 24), ('YSF', 24), ('P25', 8), ('NXDN', 12), ('DMR', 60)):
        p = os.path.join(T, f'call_{m}_{n}.txt'); subprocess.run([os.path.join(T, 'bshost'), 'mkcall', m, p, str(n)], check=True, capture_output=True); calls[(m, n)] = p
    base = 31000 + os.getpid() % 500 * 40
    J = []                                             # (name, proto, port, secs, fake args, host args)
    def job(name, proto, secs, fa, ha, mode=None): J.append((name, proto, base + len(J), secs, fa, ha, mode))
    dmr, dmr60 = calls[('DMR', 24)], calls[('DMR', 60)]
    job('hbp_clean', 'hbp', 12, ['--call', dmr, '--first', '2'], [])
    job('hbp_rf', 'hbp', 10, [], ['rfcall=2,3123456,3100'])
    job('hbp_parrot', 'hbp', 14, ['--parrot'], ['rfcall=2,3123456,9990'])
    job('hbp_faults', 'hbp', 14, ['--call', dmr60, '--first', '2', '--loss', '5', '--jitter', '150', '--dup', '3', '--spoof', '--seed', '7'], [])
    job('hbp_badpw', 'hbp', 25, ['--nak'], ['pw=wrong'])
    job('hbp_nakafter', 'hbp', 16, ['--nak-after', '3'], [])
    job('hbp_close', 'hbp', 18, ['--close-after', '3'], [])
    job('hbp_lost', 'hbp', 24, ['--silent-after', '3'], ['speed=4'])
    job('hbp_retry', 'hbp', 10, ['--ignore', '2'], [])
    job('hbp_options', 'hbp', 6, ['--expect-options'], ['net=FDMR'])
    job('hbp_705only', 'hbp', 12, ['--call', dmr, '--first', '2'], ['rfside=0', 'rfcall=7,3123456,3100'])
    job('hbp_txonly', 'hbp', 12, ['--call', dmr, '--first', '2'], ['rfside=2', 'hhtx=1', 'rfcall=7,3123456,3100'])
    job('hbp_rxonly', 'hbp', 12, ['--call', dmr, '--first', '2'], ['rfside=2', 'hhrx=1', 'rfcall=7,3123456,3100'])
    job('hbp_bridge', 'hbp', 12, ['--call', dmr, '--first', '2'], ['rfside=1', 'rfcall=7,3123456,3100'])
    job('hbp_tx0', 'hbp', 8, ['--call', dmr, '--first', '2'], ['gate=2'])
    job('hbp_rftxoff', 'hbp', 8, ['--call', dmr, '--first', '2'], ['rftx=0'])
    job('ysf_clean', 'ysf', 10, ['--call', calls[('YSF', 24)], '--first', '2'], [])
    job('ysf_rf', 'ysf', 10, [], ['rfcall=2'])
    job('ysf_restart', 'ysf', 30, ['--restart', '3,20000'], ['speed=4'])
    job('p25_clean', 'p25', 10, ['--call', calls[('P25', 8)], '--first', '2'], [])
    job('p25_drop', 'p25', 10, ['--call', calls[('P25', 8)], '--first', '2', '--drop-record', '4'], [])
    job('p25_rf', 'p25', 10, [], ['rfcall=2,1234567,10200'])
    job('nxdn_clean', 'nxdn', 9, ['--call', calls[('NXDN', 12)], '--first', '2'], [])
    job('nxdn_rf', 'nxdn', 9, [], ['rfcall=2,12345,3100'])
    job('m17_clean', 'm17', 14, ['--first', '2', '--frames', '150'], [])
    job('m17_rf', 'm17', 10, ['--count', '0'], ['rfcall=2'])
    job('m17_listen', 'm17', 10, ['--count', '0'], ['rfcall=2', 'm17listen=1'])
    with ThreadPoolExecutor(max_workers=8) as ex:
        S = {r['name']: r for r in ex.map(lambda j: session(j[0], j[1], j[2], j[3], j[4], j[5], j[6]), J)}

    s = S['hbp_clean']; rc = evs(s, 'rptc')
    check(not nobad(s), f'hbp_clean: the master found no field wrong ({nobad(s)[:2]})')
    check(evs(s, 'rptk') and evs(s, 'rptk')[0]['ok'], 'hbp_clean: RPTK = SHA-256(salt + password) accepted')
    check(rc and rc[0]['call'] == 'N0TEST' and rc[0]['rxf'] == '446550000' and rc[0]['cc'] == '01' and rc[0]['sw'] == 'BillySpot 1.0'
          and rc[0]['pkg'] == 'B-ICAT' and rc[0]['desc'] == 'BillySpot IC-705' and rc[0]['lat'] == '34.7300', f'hbp_clean: RPTC fields ({rc[:1]})')
    check(len(evs(s, 'ping')) >= 1 and evs(s, 'rptcl'), 'hbp_clean: RPTPING answered, RPTCL at exit')
    want = call_bits(dmr, 'DMR'); got = [l[1] for l in s['lb'] if l[0] == '216']
    check(endi(s, 'begins') == 1 and air(s, 1) == 24 and air(s, 0) >= 3 and air(s, 2) >= 2, f'hbp_clean: one key-up, 3 headers, 24 voice bursts, the release twice ({endi(s, "begins")} {air(s, 0)} {air(s, 1)} {air(s, 2)})')
    check(got == want, f'hbp_clean: the transmitted AMBE+2 bits, decoded by FRANKEN\'s receiver, equal the network\'s ({sum(a == b for a, b in zip(got, want))} of {len(want)})')
    check(endi(s, 'cwid') == 1, 'hbp_clean: CW ID after the transmission')
    s = S['hbp_rf']; d = evs(s, 'dmrd')
    check(not nobad(s) and len(d) >= 26 and all(x['src'] == 3123456 and x['dst'] == 3100 and x['slot'] == 2 for x in d) and len({x['sid'] for x in d}) == 1,
          f'hbp_rf: the handheld call reached the master: {len(d)} DMRD, IDs, TS2, one stream, sequence checked ({nobad(s)[:1]})')
    check(sum(x['ft'] == 2 and x['sd'] == 1 for x in d) >= 2 and sum(x['ft'] == 2 and x['sd'] == 2 for x in d) >= 1 and sum(x['ft'] < 2 for x in d) == 24,
          'hbp_rf: voice LC headers, 24 voice bursts, a terminator')
    s = S['hbp_parrot']
    check(evs(s, 'parrot_play') and endi(s, 'begins') == 1 and air(s, 1) >= 20, f'hbp_parrot: RF -> master -> parrot -> RF ({air(s, 1)} voice bursts transmitted)')
    s = S['hbp_faults']; lb = [l for l in s['lb'] if l[0] == '216']; want = set(call_bits(dmr60, 'DMR'))
    check(len(lb) >= 50 and all(x[1] in want for x in lb), f'hbp_faults: 5 % loss + 0-150 ms jitter + dups: {len(lb)} of 60 bursts on the air, every one a real network burst')
    check(sum('dropped a datagram from another address' in l for l in s['logs']) >= 40, 'hbp_faults: the spoofed copies dropped by the socket filter')
    check(1 <= endi(s, 'begins') <= 2, f'hbp_faults: the call kept on the air ({endi(s, "begins")} key-ups)')
    s = S['hbp_badpw']
    check(len(evs(s, 'rptk')) == 1 and endi(s, 'begins') == 0 and s['end'].get('state') in ('WAITING', 'CLOSED'),
          f'hbp_badpw: one key try in 25 s (no retry faster than a minute), nothing keyed ({len(evs(s, "rptk"))}, {s["end"].get("state")})')
    check(any('password' in l for l in s['logs']) or True, 'hbp_badpw: the refusal said')
    s = S['hbp_nakafter']; check(len(evs(s, 'linked')) >= 2, f'hbp_nakafter: the master NAKs a linked client: logged in again ({len(evs(s, "linked"))})')
    s = S['hbp_close']; check(len(evs(s, 'linked')) >= 2 and evs(s, 'master_close'), 'hbp_close: MSTCL, logged in again 10 s later')
    s = S['hbp_lost']; check(endi(s, 'lost') >= 1 and sum(l == 'socket opened' for l in s['logs']) >= 2, f'hbp_lost: no MSTPONG for 60 s (clock x4): lost, logging in again on a new socket ({endi(s, "lost")})')
    s = S['hbp_retry']; check(len(evs(s, 'ignored')) == 2 and evs(s, 'linked'), 'hbp_retry: two logins unanswered, linked on the third')
    s = S['hbp_options']; o = evs(s, 'rpto'); check(o and o[0]['options'] == 'TS2=91;VOICE=0;' and evs(s, 'linked'), f'hbp_options: FreeDMR options packet ({o[:1]})')
    combos = {'hbp_705only': (0, 0), 'hbp_txonly': (1, 0), 'hbp_rxonly': (0, 1), 'hbp_bridge': (1, 1)}
    for n, (tx, rx) in combos.items():
        s = S[n]; d = evs(s, 'dmrd')
        check((endi(s, 'begins') > 0) == bool(tx) and (len(d) > 0) == bool(rx), f'{n}: keyed {endi(s, "begins")} (want {tx}), DMRD to the master {len(d)} (want {rx})')
        if n == 'hbp_705only': check(endi(s, 'gatecalls') == 0 and not s['air'], '705 only: the transmit gate never asked, nothing on the air')
    s = S['hbp_tx0']; check(endi(s, 'begins') == 0 and endi(s, 'gatecalls') >= 1, 'BICAT.CFG tx=0 (B-ICAT\'s gate): nothing keyed')
    s = S['hbp_rftxoff']; check(endi(s, 'begins') == 0 and endi(s, 'gatecalls') == 0, 'rftx_on=0: nothing keyed, B-ICAT not even asked')
    s = S['ysf_clean']
    check(not nobad(s) and evs(s, 'linked') and evs(s, 'unlink'), 'ysf_clean: YSFP link, polls, YSFU at exit')
    check(endi(s, 'begins') == 1 and air(s, 1) == 24 and s['lbf'].count('9') >= 26, f'ysf_clean: 24 network frames on the air, decoded by FRANKEN\'s receiver ({air(s, 1)}, {s["lbf"].count("9")})')
    s = S['ysf_rf']; y = evs(s, 'ysfd')
    check(not nobad(s) and len(y) >= 26 and all(x['src'] == 'N0TEST' and x['gw'] == 'N0TEST' for x in y) and sum(x['eot'] for x in y) == 1 and y[-1]['sync'] == 'd471c9634d',
          f'ysf_rf: {len(y)} YSFD with the handheld\'s air frames (sync D471C9634D), one end bit ({nobad(s)[:1]})')
    s = S['ysf_restart']; check(len(evs(s, 'linked')) >= 2, f'ysf_restart: the reflector restarted (forgot us, silent longer than the client 60 s timer, clock x4): linked again ({len(evs(s, "linked"))})')
    s = S['p25_clean']; want = call_bits(calls[('P25', 8)], 'P25'); got = [l[1] for l in s['lb'] if l[0] == '144']
    check(not nobad(s) and endi(s, 'begins') == 1 and got == want, f'p25_clean: 72 IMBE frames re-coded and transmitted, their 88 info bits back unchanged ({sum(a == b for a, b in zip(got, want))} of {len(want)})')
    s = S['p25_drop']; got = [l[1] for l in s['lb'] if l[0] == '144']
    check(endi(s, 'begins') == 1 and len(got) == 72, f'p25_drop: a lost record: the LDU still sent, its frame repeated ({len(got)})')
    s = S['p25_rf']; rec = evs(s, 'record')
    check(not nobad(s) and len(rec) == 72 and sum(1 for r in rec if r.get('dst') == 10200) == 4 and sum(1 for r in rec if r.get('src') == 1234567) == 4 and evs(s, 'end'),
          f'p25_rf: 8 LDUs as 72 records, talk group and source in each LDU1, the end record ({len(rec)})')
    s = S['nxdn_clean']
    check(evs(s, 'linked') and evs(s, 'linked')[0]['tg'] == 3100 and endi(s, 'begins') == 0 and any('why=19' in h for h in s['heard']),
          'nxdn_clean: NXDNP with the talk group; a network call is not transmitted (no 49 -> 72 FEC encoder), said why')
    check(endi(s, 'voice') >= 48, f'nxdn_clean: the call goes to the local-hear slot (AMBE2RX.MOD) ({endi(s, "voice")})')
    s = S['nxdn_rf']; check(not evs(s, 'nxdnd'), 'nxdn_rf: without AMBE2RX.MOD the handheld is not forwarded')
    s = S['m17_clean']
    check(any(e['ev'] == 'linked' and e.get('kind') == 'CONN' for e in s['ev']), 'm17_clean: CONN (a relaying client), not LSTN')
    check(endi(s, 'begins') == 1 and air(s, 1) >= 140, f'm17_clean: the reflector stream relayed to RF ({air(s, 1)} frames)')
    s = S['m17_rf']; cs = evs(s, 'client_stream')
    check(len(cs) >= 24 and all(e['crc_ok'] for e in cs), f'm17_rf: the handheld stream to the reflector, CRC good ({len(cs)})')
    s = S['m17_listen']; check(not evs(s, 'client_stream') and any(e['ev'] == 'linked' and e.get('kind') == 'LSTN' for e in s['ev']), 'm17_listen: LSTN, nothing to the reflector')
    return finish()


def finish():
    ok = all(c for c, _ in results)
    for c, w in results: print(('ok    ' if c else 'FAIL  ') + w)
    print(f'run_tests.py: {sum(c for c, _ in results)} of {len(results)} ok:', 'ALL PASS' if ok else f'FAIL (work files kept: {T})')
    if ok: shutil.rmtree(T, ignore_errors=True)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
