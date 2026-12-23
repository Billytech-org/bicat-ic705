#!/usr/bin/env python3
"""CW lab benchmark: generate CW test signals, run every engine (host build, same C code as the IC-705 apps), score.

  cwlab_bench.py SUITE [--set dev|test] [--engines MF,FIT,SKIM,BAYES,NN] [--jobs 16] [--out DIR]

Suites (conditions x SNR sweep; every case is ~45 s of one station, reference text from stimgen's corpus):
  quick    machine 20 WPM AWGN, -15..+3 dB, 3 seeds (tuning)
  full     the published matrix (docs/CW_BENCHMARK.md): channel conditions x speeds x fists x receiver filters
Sets: dev (seeds 1000+, used while tuning engines) and test (seeds 1..; reported numbers; never used for tuning).

Scoring: CER = Levenshtein(hyp, ref) / len(ref) on letters and digits with spaces removed (word spacing is
cosmetic); WER-style space-aware CER is stored too. SNR10 = SNR at which the CER curve crosses 10 % (linear
interpolation; '<min' or '>max' when it never crosses inside the sweep). False characters per minute on pure noise.
SNR convention: key-down signal / noise in 2500 Hz, dB(kd,2500), before the receiver filter (stimgen.py).
Output: DIR/results.jsonl (one line per case and engine), DIR/summary.json, printed tables."""
import argparse, json, math, os, subprocess, sys, time
from concurrent.futures import ProcessPoolExecutor
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
LAB = os.path.dirname(HERE)
CWBENCH = os.path.join(LAB, "host", "cwbench")
sys.path.insert(0, os.path.join(LAB, "..", "..", "emulator", "bench"))
import stimgen  # noqa: E402

ENGINES = ["MF", "FIT", "SKIM", "BAYES", "NN", "CWDX"]

# ------------------------------------------------------------------ conditions
BASE = dict(wpm=20.0, tone=700.0, fist="machine", noise="awgn", fade="watterson-moderate", filter="none",
            corpus="qso", seconds=45.0, jitter=0.15, dahratio=3.0, farnsworth=None, speedramp=None,
            qrn_rate=2.0, qrn_level=18.0, qrm=None, drift=40.0, chirp=30.0, hum=20.0, birdie="-60:0",
            agc_depth=10.0, edge=5.0, lead=1.0, tail=1.5, rate=8000, text="")

SNRS_FULL = [-18, -15, -13, -11, -9, -7, -5, -3, 0, 3, 6, 10, 20]
SNRS_QUICK = [-15, -12, -9, -6, -3, 0, 3]


def suite(name):
    """list of (condition_id, label, overrides, snrs, seeds)"""
    if name == "quick":
        return [("awgn20", "AWGN, machine, 20 WPM", {}, SNRS_QUICK, 3)]
    if name == "full":
        C = []
        C.append(("awgn20", "AWGN, machine, 20 WPM", {}, SNRS_FULL, 4))
        for w in (12, 28, 36):
            C.append((f"awgn{w}", f"AWGN, machine, {w} WPM", {"wpm": w}, SNRS_FULL, 3))
        C.append(("groups20", "AWGN, random 5-letter groups (no language help)", {"corpus": "groups"}, SNRS_FULL, 4))
        C.append(("keyer20", "AWGN, keyer fist (jittered spaces)", {"fist": "keyer"}, SNRS_FULL, 3))
        C.append(("bug20", "AWGN, bug fist", {"fist": "bug"}, SNRS_FULL, 3))
        C.append(("straight20", "AWGN, straight key, 15 % jitter", {"fist": "straight"}, SNRS_FULL, 4))
        C.append(("straight30", "AWGN, sloppy straight key, 30 % jitter", {"fist": "straight", "jitter": 0.30}, SNRS_FULL, 3))
        C.append(("farns", "AWGN, Farnsworth 18/10", {"wpm": 18, "farnsworth": 10.0}, SNRS_FULL, 3))
        C.append(("ramp", "AWGN, speed changes 15 -> 30 WPM", {"speedramp": "15:30"}, SNRS_FULL, 3))
        C.append(("qsb_mod", "QSB: Watterson moderate (0.5 Hz)", {"noise": "awgn,qsb"}, SNRS_FULL, 4))
        C.append(("qsb_dist", "QSB: Watterson disturbed (1 Hz)", {"noise": "awgn,qsb", "fade": "watterson-disturbed"}, SNRS_FULL, 3))
        C.append(("qsb_slow", "QSB: slow 15 dB / 8 s", {"noise": "awgn,qsb", "fade": "sine:15:8"}, SNRS_FULL, 3))
        C.append(("qrn", "QRN static crashes, 2/s, +18 dB", {"noise": "awgn,qrn"}, SNRS_FULL, 4))
        C.append(("qrn_heavy", "QRN heavy, 6/s, +24 dB", {"noise": "awgn,qrn", "qrn_rate": 6.0, "qrn_level": 24.0}, SNRS_FULL, 3))
        C.append(("qrm", "QRM: stations at +150 Hz (0 dB) and -320 Hz (-6 dB)", {"noise": "awgn,qrm"}, SNRS_FULL, 4))
        C.append(("qrm_close", "QRM: equal station 80 Hz away", {"noise": "awgn,qrm", "qrm": ["80:0:22"]}, SNRS_FULL, 3))
        C.append(("drift", "Drift 40 Hz + chirp 30 Hz", {"noise": "awgn,drift,chirp"}, SNRS_FULL, 3))
        C.append(("agc", "Fast AGC pumping 10 dB", {"noise": "awgn,agc"}, SNRS_FULL, 3))
        C.append(("hum", "Hum (60 Hz + harmonics) + birdie 60 Hz off", {"noise": "awgn,hum,birdie"}, SNRS_FULL, 3))
        C.append(("band", "Busy band: QSB + QRN + QRM + straight key", {"noise": "awgn,qsb,qrn,qrm", "fist": "straight"}, SNRS_FULL, 4))
        for flt in ("500", "250"):
            C.append((f"band_f{flt}", f"Busy band, radio filter {flt} Hz", {"noise": "awgn,qsb,qrn,qrm", "fist": "straight", "filter": flt}, SNRS_FULL, 4))
            C.append((f"qrm_f{flt}", f"QRM, radio filter {flt} Hz", {"noise": "awgn,qrm", "filter": flt}, SNRS_FULL, 3))
            C.append((f"awgn_f{flt}", f"AWGN, radio filter {flt} Hz", {"filter": flt}, SNRS_FULL, 3))
        return C
    sys.exit(f"unknown suite {name}")


# ------------------------------------------------------------------ scoring
def lev(a, b):
    if len(a) < len(b):
        a, b = b, a
    prev = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        cur = [i]
        for j, cb in enumerate(b, 1):
            cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb)))
        prev = cur
    return prev[-1]


def norm(s, spaces):
    s = "".join(c for c in s.upper() if c.isalnum() or c in "/?.,=+-* ")
    s = " ".join(s.split())
    return s if spaces else s.replace(" ", "")


def cer(hyp, ref, spaces=False):
    r = norm(ref, spaces)
    return lev(norm(hyp, spaces), r) / max(1, len(r))


def snr10(points):
    """points: [(snr, cer)] sorted by snr; SNR where CER first stays below 10 % going up."""
    pts = sorted(points)
    for (s0, c0), (s1, c1) in zip(pts, pts[1:]):
        if c0 > 0.10 >= c1:
            return s0 + (s1 - s0) * (c0 - 0.10) / (c0 - c1)
    if pts and pts[0][1] <= 0.10:
        return f"<{pts[0][0]}"
    return f">{pts[-1][0]}" if pts else None


# ------------------------------------------------------------------ generation and runs
def make_case(job):
    path, ov, snr, seed = job
    if os.path.exists(path) and os.path.exists(path[:-4] + ".json"):
        return json.load(open(path[:-4] + ".json"))
    a = SimpleNamespace(**dict(BASE, **ov))
    a.snr = str(snr); a.seed = seed; a.kind = "cw"
    x, fs, meta = stimgen.gen_cw(a)
    stimgen.write_wav(path, x, fs)
    meta["file"] = path
    json.dump(meta, open(path[:-4] + ".json", "w"))
    return meta


def run_engine(job):
    eng, files, extra = job
    out = subprocess.run([CWBENCH, eng, *files, "--json", *extra], capture_output=True, text=True, timeout=3600).stdout
    return [json.loads(l) for l in out.splitlines() if l.startswith("{")]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("suite")
    ap.add_argument("--set", default="dev", choices=["dev", "test"])
    ap.add_argument("--engines", default=",".join(ENGINES))
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 8)
    ap.add_argument("--out", default=None)
    ap.add_argument("--auto-tone", action="store_true", help="engines search the tone (default: tone given)")
    ap.add_argument("--wide", action="store_true", help="engines' speed-matched filter off")
    ap.add_argument("--lm", type=float, default=None)
    ap.add_argument("--only", default=None, help="comma list of condition ids")
    a = ap.parse_args()
    out = a.out or os.path.join(LAB, "bench", "runs", f"{a.suite}_{a.set}" + ("_auto" if a.auto_tone else "") + ("_wide" if a.wide else ""))
    wavdir = os.path.join(LAB, "bench", "wav", f"{a.suite}_{a.set}")
    os.makedirs(out, exist_ok=True); os.makedirs(wavdir, exist_ok=True)
    base_seed = 1000 if a.set == "dev" else 1
    conds = suite(a.suite)
    if a.only:
        keep = set(a.only.split(","))
        conds = [c for c in conds if c[0] in keep]
    jobs, cases = [], []
    for cid, label, ov, snrs, nseed in conds:
        for snr in snrs:
            for k in range(nseed):
                seed = base_seed + k * 7919 + (hash(cid) % 1000)
                p = os.path.join(wavdir, f"{cid}_{snr:+d}_{k}.wav")
                jobs.append((p, ov, snr, seed)); cases.append((cid, label, snr, k, p))
    # noise-only files for the false-character rate
    for k in range(3):
        p = os.path.join(wavdir, f"noiseonly_{k}.wav")
        jobs.append((p, {"text": "E", "seconds": 0, "lead": 60.0, "tail": 0.0}, -60, base_seed + 500 + k))
        cases.append(("noise", "Band noise only (60 s)", None, k, p))
    t0 = time.time()
    with ProcessPoolExecutor(a.jobs) as ex:
        metas = list(ex.map(make_case, jobs, chunksize=4))
    print(f"{len(jobs)} signals ready in {time.time() - t0:.0f} s", file=sys.stderr)
    ref = {m["file"]: m["text"] for m in metas}
    extra = []
    if a.auto_tone:
        extra += ["--tone", "0"]
    if a.wide:
        extra += ["--wide"]
    if a.lm is not None:
        extra += ["--lm", str(a.lm)]
    engines = a.engines.split(",")
    files = [c[4] for c in cases]
    chunks = [files[i:i + 24] for i in range(0, len(files), 24)]
    t0 = time.time()
    res = []
    with ProcessPoolExecutor(a.jobs) as ex:
        for r in ex.map(run_engine, [(e, ch, extra) for e in engines for ch in chunks]):
            res.extend(r)
    print(f"{len(res)} decodes in {time.time() - t0:.0f} s", file=sys.stderr)
    byfile = {c[4]: c for c in cases}
    rows = []
    with open(os.path.join(out, "results.jsonl"), "w") as f:
        for r in res:
            cid, label, snr, k, p = byfile[r["file"]]
            row = {"cond": cid, "label": label, "snr": snr, "seed": k, "engine": r["engine"], "text": r["text"],
                   "ref": ref[p], "us_per_s": r["us_per_s"], "state_bytes": r["state_bytes"]}
            if cid == "noise":
                row["false_cpm"] = len(norm(r["text"], False)) / 1.0
            else:
                row["cer"] = cer(r["text"], ref[p]); row["cer_sp"] = cer(r["text"], ref[p], True)
            rows.append(row); f.write(json.dumps(row) + "\n")
    # summary
    summ = {"suite": a.suite, "set": a.set, "auto_tone": a.auto_tone, "wide": a.wide, "lm": a.lm, "conditions": {}}
    for cid, label, ov, snrs, nseed in conds:
        d = {"label": label, "engines": {}}
        for e in engines:
            curve = []
            for snr in snrs:
                v = [r["cer"] for r in rows if r["cond"] == cid and r["engine"] == e and r["snr"] == snr]
                if v:
                    curve.append((snr, sum(v) / len(v)))
            d["engines"][e] = {"curve": curve, "snr10": snr10(curve)}
        summ["conditions"][cid] = d
    summ["noise_false_cpm"] = {e: sum(r["false_cpm"] for r in rows if r["cond"] == "noise" and r["engine"] == e) / 3 for e in engines}
    summ["cost"] = {e: {"us_per_s": round(sum(r["us_per_s"] for r in rows if r["engine"] == e) / max(1, sum(1 for r in rows if r["engine"] == e)), 1),
                        "state_bytes": next((r["state_bytes"] for r in rows if r["engine"] == e), None)} for e in engines}
    json.dump(summ, open(os.path.join(out, "summary.json"), "w"), indent=1)
    # table
    def fmt(v):
        return f"{v:6.1f}" if isinstance(v, (int, float)) else f"{str(v):>6}"
    print(f"\nSNR10 dB(kd,2500) (lower is better)   suite={a.suite} set={a.set}" + (" auto-tone" if a.auto_tone else "") + (" wide" if a.wide else ""))
    print(f"{'condition':44}" + "".join(f"{e:>8}" for e in engines))
    for cid, d in summ["conditions"].items():
        print(f"{d['label'][:44]:44}" + "".join(f"{fmt(d['engines'][e]['snr10']):>8}" for e in engines))
    print(f"{'false chars / min on noise':44}" + "".join(f"{summ['noise_false_cpm'][e]:8.1f}" for e in engines))
    print(f"{'host us per audio second':44}" + "".join(f"{summ['cost'][e]['us_per_s']:8.0f}" for e in engines))
    print(f"\n-> {out}")


if __name__ == "__main__":
    main()
