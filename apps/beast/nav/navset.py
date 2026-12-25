#!/usr/bin/env python3
"""BillyBEAST-NAV: build a whole dated set of road packs (the continental US) with navpack.py, under a job and memory
budget, then write the set's index.json for the map maker.

  navset.py --date YYMMDD [--set DIR] [--jobs 4] [--mem-gb 24] [--reserve-gb 10] [--only ID ...] [--voice FILE]
            [--verify 200] [--dry-run] [--plan]

  default --set <work>/publish/nav/<YYMMDD>   (served as billytech.org/nav/<YYMMDD>/, see docs/BEAST_NAV_HOSTING.md;
  a rebuild of the same OSM data goes to a later date: --date 261223 --set .../261225 --rebuild)

The set: one pack per state (the 48 contiguous states + DC), one per US Census division (Pacific without AK / HI),
SE4 (AL MS TN GA, kept from the first publish), and ENC-W / ENC-E (ENC in two halves). A division over navch's 1 GB block limit is split: add it to
SPLITS below (the split is written to plan.json and index.json). Inputs come from navpack.py fetch (one download
at a time); the builds read them from <out>/src and the TIGER folder and do not download anything.

Scheduling: the biggest packs first. A pack starts when fewer than --jobs builds run, its estimated peak memory fits
in --mem-gb next to the running ones' estimates, and the host has its estimate + --reserve-gb available (other
sessions share the host). A pack whose manifest.json already passes `navpack.py check` is not built again (resume).
A failed pack is logged and the rest go on; the run ends non-zero. SPDX-License-Identifier: MIT """
import argparse, json, os, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import navpack  # noqa: E402

BY_POSTAL = {p: s for s, (_, p) in navpack.STATES.items()}
DIVISIONS = [   # US Census Bureau divisions (Pacific: the contiguous three)
    ('NENG', 'New England', ['CT', 'ME', 'MA', 'NH', 'RI', 'VT']),
    ('MATL', 'Middle Atlantic', ['NJ', 'NY', 'PA']),
    ('ENC', 'East North Central', ['IL', 'IN', 'MI', 'OH', 'WI']),
    ('WNC', 'West North Central', ['IA', 'KS', 'MN', 'MO', 'NE', 'ND', 'SD']),
    ('SATL', 'South Atlantic', ['DE', 'DC', 'FL', 'GA', 'MD', 'NC', 'SC', 'VA', 'WV']),
    ('ESC', 'East South Central', ['AL', 'KY', 'MS', 'TN']),
    ('WSC', 'West South Central', ['AR', 'LA', 'OK', 'TX']),
    ('MTN', 'Mountain', ['AZ', 'CO', 'ID', 'MT', 'NV', 'NM', 'UT', 'WY']),
    ('PAC', 'Pacific (contiguous)', ['CA', 'OR', 'WA']),
]
# a division that does not fit one ROUTE.NAV: id -> [(id, name, states), ...] (none needed for OSM 2026-12-23)
SPLITS = {}
EXTRAS = [('SE4', 'Southeast 4 (AL MS TN GA)', ['AL', 'MS', 'TN', 'GA']),
          # ENC's route check peaked at 927 of the radio's 950 search entries (2026-12-24): its two halves as well,
          # for long trips (ENC stays in the set; the map maker takes the smaller pack that has the ticked states)
          ('ENC-W', 'East North Central west (IL IN WI)', ['IL', 'IN', 'WI']),
          ('ENC-E', 'East North Central east (MI OH)', ['MI', 'OH'])]


def packs():
    out = [(p, navpack.STATE_NAMES[s], 'state', [p]) for s, (_, p) in navpack.STATES.items() if s in navpack.CONUS]
    for pid, name, st in DIVISIONS:
        if pid in SPLITS: out += [(i, n, 'division', s) for i, n, s in SPLITS[pid]]
        else: out.append((pid, name, 'division', st))
    out += [(i, n, 'extra', s) for i, n, s in EXTRAS]
    return out


def est_mb(pbf_mb):
    """peak memory estimate of one build (MB) from its extracts' sizes (MB): the location index of the biggest
    extract (~4x its size) and the compact way lists of all of them (~2x). Measured 2026-12-24: MS 0.57 GB,
    AL+MS+TN extract 1.13 GB. Deliberately high."""
    return 400 + 4.0 * max(pbf_mb) + 2.0 * sum(pbf_mb)


def mem_available_mb():
    for l in open('/proc/meminfo'):
        if l.startswith('MemAvailable:'): return int(l.split()[1]) // 1024
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--date', required=True, help='YYMMDD: the Geofabrik extracts (navpack.py fetch conus --date)')
    ap.add_argument('--out', default=navpack.OUT_DEFAULT); ap.add_argument('--set')
    ap.add_argument('--jobs', type=int, default=4); ap.add_argument('--mem-gb', type=float, default=24)
    ap.add_argument('--reserve-gb', type=float, default=10); ap.add_argument('--only', nargs='*')
    ap.add_argument('--voice', help='VOICE.PAK for the set (default: SETDIR/VOICE.PAK must exist)')
    ap.add_argument('--verify', type=int, default=200); ap.add_argument('--tiger-year', type=int, default=2026)
    ap.add_argument('--wait-hours', type=float, default=6, help='how long a pack waits for its TIGER files')
    ap.add_argument('--no-addresses', action='store_true',
                    help='build a pack whose TIGER files are not complete without house numbers (addresses: false)')
    ap.add_argument('--rebuild', action='store_true', help='--set is dated after --date: the same extracts built again (navpack --rebuild)')
    ap.add_argument('--dry-run', action='store_true'); ap.add_argument('--plan', action='store_true', help='print the plan and stop')
    a = ap.parse_args(argv)
    out = os.path.abspath(a.out); setdir = os.path.abspath(a.set or os.path.join(out, a.date)); src = os.path.join(out, 'src')
    os.makedirs(os.path.join(setdir, '_logs'), exist_ok=True)
    pidf = os.path.join(setdir, '_logs', 'navset.pid')            # one run per set: two would rebuild the same pack folders
    if not (a.plan or a.dry_run):
        try:
            other = int(open(pidf).read().split()[0])
            os.kill(other, 0)
            if other != os.getpid():
                print(f'navset: another run (pid {other}) is building {setdir}; stop it first', file=sys.stderr); return 3
        except (OSError, ValueError, IndexError):
            pass                                                   # no file, or that run has ended
        with open(pidf, 'w') as f: f.write(f'{os.getpid()}\n')
    log = navpack.Log(os.path.join(setdir, '_logs', 'navset.log'))
    todo = []
    for pid, name, kind, st in packs():
        if a.only and pid not in a.only: continue
        slugs = [BY_POSTAL[p] for p in st]
        pbfs = [os.path.join(src, f'{s}-{a.date}.osm.pbf') for s in slugs]
        missing = [p for p in pbfs if not os.path.exists(p)]
        if missing: log(f'{pid}: missing {", ".join(map(os.path.basename, missing))} (navpack.py fetch first)'); return 2
        mb = [os.path.getsize(p) / 1e6 for p in pbfs]
        todo.append({'id': pid, 'name': name, 'kind': kind, 'postal': st, 'slugs': slugs, 'pbfs': pbfs,
                     'pbf_mb': round(sum(mb), 1), 'est_mb': round(est_mb(mb))})
    todo.sort(key=lambda t: -t['pbf_mb'])                          # longest first: the set finishes sooner
    plan = {'set': a.date, 'packs': [{k: t[k] for k in ('id', 'name', 'kind', 'postal', 'pbf_mb', 'est_mb')} for t in todo],
            'splits': [{'division': d, 'into': [{'id': i, 'name': n, 'states': s} for i, n, s in v]} for d, v in SPLITS.items()]}
    if a.plan or a.dry_run:
        for t in todo: print(f'{t["id"]:5s} {t["kind"]:8s} {t["pbf_mb"]:8.1f} MB pbf  est {t["est_mb"] / 1024:5.1f} GB  {" ".join(t["postal"])}')
        if a.plan: return 0
    with open(os.path.join(setdir, 'plan.json'), 'w') as f: json.dump(plan, f, indent=1); f.write('\n')
    voice = os.path.join(setdir, 'VOICE.PAK')
    if not os.path.exists(voice):
        if not a.voice: log(f'{voice} missing: pass --voice (one VOICE.PAK for the whole set)'); return 2
        import shutil; shutil.copyfile(a.voice, voice + '.part'); os.replace(voice + '.part', voice)
    tdir = os.path.join(src, f'tiger{a.tiger_year}')
    budget = a.mem_gb * 1024; running = {}; failed = []; done = []; t0 = time.monotonic()
    queue = []
    for t in todo:
        pd = os.path.join(setdir, t['id'])
        if os.path.exists(os.path.join(pd, 'manifest.json')) and not navpack.check(pd):
            log(f'{t["id"]}: built and checked already, skipped'); done.append(t['id']); continue
        queue.append(t)
    log(f'navset {a.date}: {len(queue)} to build, {len(done)} done, budget {a.jobs} jobs / {a.mem_gb} GB -> {setdir}')
    def ready(t):                                                      # TIGER of every state fetched completely
        return all(navpack.tiger_files(tdir, navpack.STATES[s][0], a.tiger_year) is not None for s in t['slugs'])
    waited = {}; t_wait = time.monotonic() + a.wait_hours * 3600
    while queue or running:
        for pid, (p, t, ts) in list(running.items()):
            if p.poll() is None: continue
            del running[pid]
            if p.returncode == 0: done.append(pid); log(f'{pid}: done in {time.monotonic() - ts:.0f} s')
            else:
                failed.append(pid); tail = open(os.path.join(setdir, '_logs', f'{pid}.out')).read()[-800:]
                log(f'{pid}: FAILED (exit {p.returncode}) after {time.monotonic() - ts:.0f} s\n{tail}')
        used = sum(t['est_mb'] for _, t, _ in running.values()); avail = mem_available_mb()
        started = False
        for t in list(queue):
            if len(running) >= a.jobs: break
            if not ready(t) and not a.no_addresses:
                if t['id'] not in waited: waited[t['id']] = 1; log(f'{t["id"]}: waiting for its TIGER files (navpack.py fetch)')
                if time.monotonic() > t_wait:
                    queue.remove(t); failed.append(t['id']); log(f'{t["id"]}: FAILED, TIGER files not complete after {a.wait_hours} h')
                continue
            fits = used + t['est_mb'] <= budget or not running                  # one too-big pack runs alone
            if fits and avail - t['est_mb'] >= a.reserve_gb * 1024 and os.getloadavg()[0] < (os.cpu_count() or 4) - 2:
                cmd = [sys.executable, os.path.join(HERE, 'navpack.py'), 'build', t['id'], *t['slugs'], '--out', out,
                       '--set', setdir, '--date', a.date, '--name', t['name'], '--kind', t['kind'], '--voice', voice,
                       *(['--no-addresses'] if a.no_addresses and not ready(t) else []), *(['--rebuild'] if a.rebuild else []), '--tiger-dir', tdir, '--tiger-year', str(a.tiger_year), '--verify', str(a.verify)]
                if a.dry_run: log('DRY ' + ' '.join(cmd)); queue.remove(t); continue
                fo = open(os.path.join(setdir, '_logs', f'{t["id"]}.out'), 'w')
                p = subprocess.Popen(cmd, stdout=fo, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
                running[t['id']] = (p, t, time.monotonic()); queue.remove(t); used += t['est_mb']; avail -= t['est_mb']
                log(f'{t["id"]}: started ({t["pbf_mb"]:.0f} MB pbf, est {t["est_mb"] / 1024:.1f} GB; {len(running)} running, '
                    f'{used / 1024:.1f} GB est in use, {avail / 1024:.0f} GB available)'); started = True
                break                                                          # one start per round: memory settles
        if not started: time.sleep(15)
    log(f'navset {a.date}: {len(done)} packs ok, {len(failed)} failed {failed}, {time.monotonic() - t0:.0f} s')
    if not failed and not a.dry_run:
        ix = navpack.set_index(setdir)
        log(f'index.json: {ix["totals"]["packs"]} packs, zips {ix["totals"]["zip_bytes"] / 1e9:.2f} GB, hosted {ix["totals"]["hosted_bytes"] / 1e9:.2f} GB')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
