#!/usr/bin/env python3
"""Live B-ICAT statistics on a PC (API 22): CPU per RTX task, app memory, audio over/underruns, SD-card writes, radio,
GPS. Reads B-ICAT's statistics block once a second over CI-V 12 2e (the developer link: read-only, always on), so it
works on every CI-V path - USB, the bt705 Bluetooth bridge, or Icom's WLAN remote through a virtual serial port (e.g.
wfview's). The radio never pushes anything, so CI-V is never flooded; slower links just poll less often.

  bicat_stats.py COM5 [--csv stats.csv] [--interval 1] [--baud 115200]
  bicat_stats.py emu2 [--csv ...]          the second emulator (tools/emu2.py), for testing
  bicat_stats.py COM5 --log 10             SYSMON.CSV on the card: a line every 10 s (B-ICAT API 23, CI-V 12 30);
  bicat_stats.py COM5 --log off            off again (BICAT.CFG sysmon= stays the default after a restart)
"""
import argparse, os, struct, sys, time

ADDR = 0x20830800
FMT = '<5I5I32HI12s5I4I8I4I2iI8s2I3H2h2BI6s6s2H5I'   # + version 3 (API 30): SD free / total / reserve MiB, full, refused
NAMES = (['magic', 'version', 'size', 'seq', 'uptime_s', 'cpu_n', 'cpu_ctx', 'idle_id', 'app_id', 'bicat_id'] +
         [f'cpu{i}' for i in range(32)] +
         ['app_state', 'app_file', 'app_stack_size', 'app_stack_used', 'module_bytes', 'heap_t2', 'bicat_stack_used',
          'rx_overruns', 'rx_overruns_s', 'tx_under_s', 'spk_under_s',
          'sd_writes_s', 'sd_bytes_s', 'sd_ms_s', 'sd_max_ms_s', 'sd_writes', 'sd_bytes', 'sd_max_ms', 'sd_errors',
          'freq_hz', 'mode', 'smeter', 'tx', 'lat_e5', 'lon_e5', 'gps_fix', 'locator', 'log_lines', 'log_dropped',
          'bw_hz', 'pb_lo_hz', 'pb_hi_hz', 'pbt_in_hz', 'pbt_out_hz', 'filter', 'data', 'utc_ok', 'utc_date', 'utc_time', 'cw_pitch_hz', 'heap_used_kb',
          'sd_free_mb', 'sd_total_mb', 'sd_reserve_mb', 'sd_full', 'sd_refused'])
MODES = {0: 'LSB', 1: 'USB', 2: 'CW', 3: 'CW-R', 4: 'RTTY', 5: 'RTTY-R', 6: 'AM', 7: 'FM', 9: 'DV'}
SIZE = struct.calcsize(FMT)


def reader(port, baud):
    here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
    if port == 'emu2':
        import emu2
        def rd():
            w = emu2.peek(ADDR, (SIZE + 3) // 4)
            return struct.pack(f'<{len(w)}I', *w)[:SIZE]
        return rd
    from bicat_dev import Link
    link = Link(port, baud)
    return lambda: link.read(ADDR, SIZE)


def set_log(port, baud, sec):
    """CI-V 12 30 hi lo: SYSMON.CSV logging interval (7-bit halves); returns the radio's value"""
    body = [0x12, 0x30, (sec >> 7) & 0x7f, sec & 0x7f]
    if port == 'emu2':
        import emu2
        emu2.send('{CIV:' + ' '.join('%02x' % b for b in body) + '}', wait=4)
        return sec
    from bicat_remote import Radio
    rep = Radio(port, baud, 0xA4, 0xE0).cmd(body)
    if not rep or rep[:2] != b'\x12\x30': raise SystemExit('no answer to 12 30 (B-ICAT older than API 23?)')
    return rep[2] << 7 | rep[3]


def decode(raw):
    v = dict(zip(NAMES, struct.unpack(FMT, raw)))
    if v['magic'] != 0x41545342: raise SystemExit('no B-ICAT statistics block (B-ICAT older than API 22?)')
    v['app_file'] = v['app_file'].split(b'\0')[0].decode(errors='replace')
    v['locator'] = v['locator'].split(b'\0')[0].decode(errors='replace')
    n = v['cpu_n'] or 1
    v['cpu'] = {i: v[f'cpu{i}'] * 100.0 / n for i in range(32) if v[f'cpu{i}']}
    v['busy_pct'] = 100.0 - v['cpu'].get(v['idle_id'], 0.0) if v['cpu_n'] else 0.0
    return v


def line(v):
    top = sorted(v['cpu'].items(), key=lambda kv: -kv[1])[:5]
    tag = lambda i: 'app' if i == v['app_id'] and i else 'bicat' if i == v['bicat_id'] else 'idle' if i == v['idle_id'] else f't{i}'
    cpu = ' '.join(f'{tag(i)}:{p:.0f}%' for i, p in top)
    mode = MODES.get(v['mode'] >> 4, hex(v['mode']))
    return (f"{v['uptime_s']:6d}s  {v['app_file'] or '-':12s} busy {v['busy_pct']:5.1f}%  [{cpu}]  "
            f"stack {v['app_stack_used']}/{v['app_stack_size']}  rx-ovr {v['rx_overruns_s']}  tx-und {v['tx_under_s']}  "
            f"sd {v['sd_writes_s']}w {v['sd_bytes_s']}B max {v['sd_max_ms_s']}ms  "
            + (f"{'FULL' if v['sd_full'] else 'free'} {v['sd_free_mb']}M  " if v['version'] >= 3 and v['sd_total_mb'] else '') +
            f"{v['freq_hz'] / 1e6:.6f} {mode} S{v['smeter']}{' TX' if v['tx'] else ''}  {v['locator'] or ''}")


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('port'); a.add_argument('--csv'); a.add_argument('--interval', type=float, default=1.0)
    a.add_argument('--baud', type=int, default=115200); a.add_argument('--count', type=int, default=0)
    a.add_argument('--log', help='SYSMON.CSV interval in seconds, or off')
    o = a.parse_args()
    if o.log is not None:
        sec = 0 if o.log.lower() in ('off', '0') else int(o.log)
        here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
        v = set_log(o.port, o.baud, sec)
        print(f'SYSMON.CSV logging: {"off" if not v else f"every {v} s"}')
        return
    rd = reader(o.port, o.baud)
    f = None
    if o.csv:
        f = open(o.csv, 'a', newline='')
        if f.tell() == 0:
            f.write('time,uptime_s,app,busy_pct,app_pct,bicat_pct,rx_overruns_s,tx_under_s,sd_writes_s,sd_bytes_s,'
                    'sd_max_ms_s,app_stack_used,app_stack_size,module_bytes,bicat_stack_used,freq_hz,mode,smeter,tx,'
                    'gps_fix,locator,cpu_ctx\n')
    seq, k = None, 0
    while True:
        v = decode(rd())
        if v['seq'] != seq:
            seq = v['seq']; print(line(v), flush=True)
            if f:
                c = v['cpu']
                f.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')},{v['uptime_s']},{v['app_file']},{v['busy_pct']:.1f},"
                        f"{(c.get(v['app_id'], 0) if v['app_id'] else 0):.1f},{c.get(v['bicat_id'], 0):.1f},{v['rx_overruns_s']},{v['tx_under_s']},"
                        f"{v['sd_writes_s']},{v['sd_bytes_s']},{v['sd_max_ms_s']},{v['app_stack_used']},"
                        f"{v['app_stack_size']},{v['module_bytes']},{v['bicat_stack_used']},{v['freq_hz']},{v['mode']},"
                        f"{v['smeter']},{v['tx']},{v['gps_fix']},{v['locator']},{v['cpu_ctx']:#x}\n"); f.flush()
            k += 1
            if o.count and k >= o.count: break
        time.sleep(o.interval)


if __name__ == '__main__':
    main()
