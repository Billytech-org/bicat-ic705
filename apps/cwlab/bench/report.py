#!/usr/bin/env python3
"""Make the CW decoder benchmark report from cwlab_bench.py runs: docs/CW_BENCHMARK.md + figures + PDF.

  report.py [--main runs/full_test] [--auto runs/full_test_auto] [--wide runs/full_test_wide]
            [--lm0 runs/full_test_lm0] [--emu EMU_JSON] [--pdf]
Figures: categorical palette validated with the dataviz validator (5 slots pass CVD and normal-vision checks; three
sit below 3:1 on white, so every figure has direct labels or markers and a table with the same numbers)."""
import argparse, json, math, os, statistics, subprocess
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = os.path.dirname(os.path.abspath(__file__))
LAB = os.path.dirname(HERE)
REPO = os.path.dirname(os.path.dirname(LAB))
DOC = os.path.join(REPO, "docs", "CW_BENCHMARK.md")
FIG = os.path.join(REPO, "docs", "cw_benchmark")
ENG = ["MF", "FIT", "SKIM", "BAYES", "NN", "CWDX"]
NAME = {"MF": "1 MF matched filter", "FIT": "2 FIT window fit", "SKIM": "3 SKIM (EA5JLJ)", "BAYES": "4 BAYES duration HMM",
        "NN": "5 NN conv+GRU", "CWDX": "6 CWDX core"}
COL = {"MF": "#2a78d6", "FIT": "#eb6834", "SKIM": "#1baf7a", "BAYES": "#eda100", "NN": "#e87ba4", "CWDX": "#008300"}
MK = {"MF": "o", "FIT": "s", "SKIM": "D", "BAYES": "^", "NN": "v", "CWDX": "P"}
INK, INK2, GRID, SURF = "#0b0b0b", "#52514e", "#e4e3df", "#fcfcfb"
A9_SLOW = (20, 40)     # host -> 400 MHz Cortex-A9, estimated slowdown range (documented in the report)


def load(d):
    if not d or not os.path.exists(os.path.join(d, "summary.json")):
        return None, []
    s = json.load(open(os.path.join(d, "summary.json")))
    rows = [json.loads(l) for l in open(os.path.join(d, "results.jsonl"))]
    return s, rows


def num(v):
    return v if isinstance(v, (int, float)) else None


def fmt(v):
    if isinstance(v, (int, float)):
        return f"{v:.1f}"
    if v is None:
        return "-"
    return "n.r." if str(v).startswith(">") else str(v).replace("<", "below ")


def style(ax):
    ax.set_facecolor(SURF)
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    for s in ("left", "bottom"):
        ax.spines[s].set_color(GRID)
    ax.tick_params(colors=INK2, labelsize=8)
    ax.grid(True, color=GRID, linewidth=0.6)
    ax.set_axisbelow(True)


def fig_snr10(summ, path, engines):
    conds = list(summ["conditions"].items())
    fig, ax = plt.subplots(figsize=(8.6, 0.32 * len(conds) + 1.2), dpi=150)
    fig.patch.set_facecolor(SURF); style(ax)
    lo, hi = -18, 20
    for i, (cid, d) in enumerate(conds):
        y = len(conds) - 1 - i
        for k, e in enumerate(engines):
            v = d["engines"].get(e, {}).get("snr10")
            yy = y + (k - (len(engines) - 1) / 2) * 0.11
            if isinstance(v, (int, float)):
                ax.plot(v, yy, MK[e], color=COL[e], ms=5.5, mec="white", mew=0.8, zorder=3)
            elif isinstance(v, str) and v.startswith(">"):
                ax.plot(hi + 0.9, yy, MK[e], mfc="none", color=COL[e], ms=5, mew=1.2, zorder=3)
            elif isinstance(v, str) and v.startswith("<"):
                ax.plot(lo - 0.9, yy, MK[e], color=COL[e], ms=5.5, zorder=3)
    ax.set_yticks(range(len(conds)))
    ax.set_yticklabels([d["label"] for _, d in conds][::-1], fontsize=7.5, color=INK)
    ax.set_xlim(lo - 1.8, hi + 1.8)
    ax.axvline(hi + 0.45, color=GRID, lw=1)
    ax.text(hi + 0.9, len(conds) - 0.2, "not\nreached", fontsize=6.5, color=INK2, ha="center", va="bottom")
    ax.set_xlabel("SNR for 10 % character errors, dB (key-down signal vs noise in 2500 Hz) - further left is better",
                  fontsize=8, color=INK2)
    hs = [plt.Line2D([], [], marker=MK[e], color=COL[e], ls="", ms=6, label=NAME[e]) for e in engines]
    ax.legend(handles=hs, loc="upper center", bbox_to_anchor=(0.5, 1.0 + 1.1 / (0.32 * len(conds) + 1.2)), ncol=3,
              fontsize=7, frameon=False)
    fig.tight_layout(); fig.savefig(path, facecolor=SURF); plt.close(fig)


def fig_curves(summ, path, engines, cids):
    n = len(cids); cols = 3; rws = math.ceil(n / cols)
    fig, axs = plt.subplots(rws, cols, figsize=(8.6, 2.15 * rws + 0.5), dpi=150, sharex=True, sharey=True)
    fig.patch.set_facecolor(SURF)
    for ax in axs.flat:
        ax.set_visible(False)
    for i, cid in enumerate(cids):
        ax = axs.flat[i]; ax.set_visible(True); style(ax)
        d = summ["conditions"][cid]
        for e in engines:
            c = d["engines"].get(e, {}).get("curve", [])
            if c:
                ax.plot([s for s, _ in c], [min(100, 100 * v) for _, v in c], "-", marker=MK[e], color=COL[e], lw=1.6,
                        ms=3.5, mec="white", mew=0.5)
        ax.axhline(10, color=INK2, lw=0.8, ls=":")
        import textwrap
        ax.set_title("\n".join(textwrap.wrap(d["label"], 42)), fontsize=7.5, color=INK, loc="left")
        ax.set_ylim(0, 100)
    for ax in axs[-1]:
        ax.set_xlabel("SNR dB(kd,2500)", fontsize=7.5, color=INK2)
    for ax in axs[:, 0]:
        ax.set_ylabel("character errors %", fontsize=7.5, color=INK2)
    hs = [plt.Line2D([], [], marker=MK[e], color=COL[e], lw=1.6, ms=5, label=NAME[e]) for e in engines]
    fig.legend(handles=hs, loc="upper center", ncol=3, fontsize=7, frameon=False)
    fig.tight_layout(rect=(0, 0, 1, 0.95)); fig.savefig(path, facecolor=SURF); plt.close(fig)


def cer_at(rows, cid, e, snr):
    v = [r["cer"] for r in rows if r["cond"] == cid and r["engine"] == e and r["snr"] == snr and "cer" in r]
    return 100 * sum(v) / len(v) if v else None


def main():
    ap = argparse.ArgumentParser()
    R = lambda n: os.path.join(LAB, "bench", "runs", n)
    ap.add_argument("--main", default=R("full_test"))
    ap.add_argument("--auto", default=R("full_test_auto"))
    ap.add_argument("--wide", default=R("full_test_wide"))
    ap.add_argument("--lm0", default=R("full_test_lm0"))
    ap.add_argument("--emu", default=os.path.join(LAB, "bench", "runs", "emulator.json"))
    ap.add_argument("--pdf", action="store_true")
    ap.add_argument("--note", default="", help="banner under the title (e.g. preliminary)")
    a = ap.parse_args()
    os.makedirs(FIG, exist_ok=True)
    S, rows = load(a.main)
    SA, rows_a = load(a.auto)
    SW, rows_w = load(a.wide)
    SL, rows_l = load(a.lm0)
    engines = [e for e in ENG if any(r["engine"] == e for r in rows)]
    conds = S["conditions"]
    # ---------- figures
    fig_snr10(S, os.path.join(FIG, "snr10.png"), engines)
    curve_ids = [c for c in ["awgn20", "awgn12", "awgn36", "straight20", "bug20", "qsb_mod", "qrn", "qrm", "band",
                             "band_f500", "drift", "agc"] if c in conds]
    fig_curves(S, os.path.join(FIG, "curves.png"), engines, curve_ids)
    # ---------- numbers
    def s10(cid, e, src=S):
        return src["conditions"].get(cid, {}).get("engines", {}).get(e, {}).get("snr10") if src else None
    wins = {e: 0 for e in engines}
    for cid, d in conds.items():
        vals = {e: num(d["engines"][e]["snr10"]) for e in engines}
        best = min((v for v in vals.values() if v is not None), default=None)
        if best is not None:
            for e, v in vals.items():
                if v is not None and v <= best + 0.3:
                    wins[e] += 1
    med = {}
    for e in engines:
        v = [num(d["engines"][e]["snr10"]) for d in conds.values()]
        v = [x for x in v if x is not None]
        med[e] = statistics.median(v) if v else None
    reached = {e: sum(1 for d in conds.values() if num(d["engines"][e]["snr10"]) is not None) for e in engines}
    cost = S["cost"]
    L = []
    P = L.append
    P("# CW decoder benchmark: six decoders for the IC-705\n")
    if a.note:
        P(f"> **{a.note}**\n")
    P(f"Hellbilly CW lab, {S['set']} set, generated by `apps/cwlab/bench/report.py`. Signals, engines and scoring are all in "
      "`apps/cwlab/`; every number here can be regenerated with `cwlab_bench.py full --set test` and this script.\n")
    P("## Headline\n")
    P("| Decoder | SNR for 10 % errors, plain noise 20 WPM | Median over all conditions | Conditions reached | Best or within 0.3 dB of best | Invented characters on pure noise (per min) | PC time per audio second | State |")
    P("|---|---|---|---|---|---|---|---|")
    for e in engines:
        P(f"| {NAME[e]} | {fmt(s10('awgn20', e))} dB | {fmt(med[e])} dB | {reached[e]} of {len(conds)} | {wins[e]} | "
          f"{S['noise_false_cpm'][e]:.1f} | {cost[e]['us_per_s']:.0f} µs | {cost[e]['state_bytes'] / 1024:.1f} KB |")
    P("\nSNR is the key-down signal against noise in 2500 Hz, dB(kd,2500) (research report \"Weak signal CW decoding "
      "methods\"). Lower is better. \"Not reached\" means the decoder never got below 10 % character errors anywhere in "
      "the sweep (up to +20 dB); the floor table below shows how far off it stayed.\n")
    P("**n.r.** = not reached: the decoder never got below 10 % errors in the sweep (up to +20 dB).\n")
    fnd = os.path.join(FIG, "findings.md")
    if os.path.exists(fnd):
        P(open(fnd).read().strip() + "\n")
    P("![SNR10 by condition](cw_benchmark/snr10.png)\n")
    P("## How it was measured\n")
    P("- **Signals:** `emulator/bench/stimgen.py`, 8 kHz audio as an IC-705 app receives it. QSO phrases and call signs "
      "(\"qso\" corpus) unless noted; random 5-letter groups where a language model must not help. About 45 s per case.")
    P("- **SNR sweep:** " + ", ".join(f"{s:+d}" for s in sorted({r['snr'] for r in rows if r['snr'] is not None})) +
      " dB(kd,2500); 3 or 4 independent signals per point; the receiver filter, when used, is applied after the noise "
      "(as in the radio), so the SNR is always the on-air value.")
    P("- **Seeds:** engines were tuned only on the *dev* set (seeds 1000+). This report uses the separate *test* set "
      "(seeds 1+). The neural network was trained on its own synthetic data (seeds 10^6+) from the same channel models, "
      "which favours it on these synthetic tests compared with real off-air audio.")
    P("- **Score:** character error rate (CER) = edit distance / reference length on letters and digits, spaces ignored. "
      "SNR10 = the SNR at which the CER curve drops below 10 %, interpolated. Invented characters: 3 x 60 s of noise only.")
    P("- **Tone:** given to the decoders (the operator has tuned the station to the 700 Hz sidetone) unless noted; the "
      "tone-search results are a separate section.")
    P(f"- **Engines:** identical C source to the radio apps (`CW*.APP`), compiled for the PC (`host/cwbench`).\n")
    P("## Results by condition\n")
    P("| Condition | " + " | ".join(NAME[e] for e in engines) + " |")
    P("|---" * (len(engines) + 1) + "|")
    for cid, d in conds.items():
        P(f"| {d['label']} | " + " | ".join(fmt(d['engines'][e]['snr10']) for e in engines) + " |")
    P("\nValues are SNR10 in dB(kd,2500).\n")
    P("### Error floors: character errors at strong signals\n")
    P("Where no decoder reaches 10 %, the error rate at +10 and +20 dB shows the floor the condition itself imposes "
      "(deep fades, extreme timing):\n")
    P("| Condition | SNR | " + " | ".join(NAME[e] for e in engines) + " |")
    P("|---" * (len(engines) + 2) + "|")
    for cid, d in conds.items():
        if all(num(d["engines"][e]["snr10"]) is None for e in engines) or cid.startswith(("qsb", "band", "straight30", "qrn")):
            for snr in (10, 20):
                vals = [cer_at(rows, cid, e, snr) for e in engines]
                if any(v is not None for v in vals):
                    P(f"| {d['label']} | +{snr} | " + " | ".join("-" if v is None else f"{v:.0f} %" for v in vals) + " |")
    P("\n## Error curves\n")
    P("![CER against SNR](cw_benchmark/curves.png)\n")
    P("The dotted line is 10 %. Curves are clipped at 100 % (a decoder that invents text can exceed it).\n")
    # filters
    P("## Filters\n")
    P("### The radio's filter (IF filter before the decoder)\n")
    P("| Condition | Radio filter | " + " | ".join(NAME[e] for e in engines) + " |")
    P("|---" * (len(engines) + 2) + "|")
    for base, lab in (("band", "Busy band"), ("qrm", "QRM"), ("awgn", "AWGN 20 WPM")):
        for f in ("none", "500", "250"):
            cid = base if f == "none" else f"{base}_f{f}"
            if base == "awgn" and f == "none":
                cid = "awgn20"
            if cid in conds:
                P(f"| {lab} | {'2.4 kHz (none)' if f == 'none' else f + ' Hz'} | " + " | ".join(fmt(conds[cid]['engines'][e]['snr10']) for e in engines) + " |")
    if SW:
        P("\n### The decoder's own speed-matched filter switched off (fixed 100 Hz)\n")
        P("| Condition | " + " | ".join(f"{NAME[e]} on / off" for e in engines if e not in ('SKIM',)) + " |")
        P("|---" * (len(engines)) + "|")
        for cid in SW["conditions"]:
            P(f"| {SW['conditions'][cid]['label']} | " + " | ".join(f"{fmt(s10(cid, e))} / {fmt(s10(cid, e, SW))}" for e in engines if e != "SKIM") + " |")
        P("\nSKIM has its own adaptive filter and no switch; NN always uses its fixed 20 Hz front end, so its pair shows "
          "only run-to-run variation.\n")
    if SA:
        P("## Tone given vs tone searched\n")
        P("| Condition | " + " | ".join(f"{NAME[e]} given / searched" for e in engines) + " |")
        P("|---" * (len(engines) + 1) + "|")
        for cid in SA["conditions"]:
            P(f"| {SA['conditions'][cid]['label']} | " + " | ".join(f"{fmt(s10(cid, e))} / {fmt(s10(cid, e, SA))}" for e in engines) + " |")
        P("")
    if SL:
        P("## Letter model (engine 4)\n")
        P("| Condition | BAYES with letter model | without |")
        P("|---|---|---|")
        for cid in SL["conditions"]:
            P(f"| {SL['conditions'][cid]['label']} | {fmt(s10(cid, 'BAYES'))} | {fmt(s10(cid, 'BAYES', SL))} |")
        P("")
    # cost
    P("## Cost on the radio\n")
    P(f"PC time is measured; the IC-705's 400 MHz Cortex-A9 is estimated at {A9_SLOW[0]}-{A9_SLOW[1]} x slower than this "
      "PC core for this kind of scalar float code (no NEON tuning yet). State is the engine's RAM, from the app heap.\n")
    P("| Decoder | PC µs per audio second | Estimated A9 CPU | State RAM | App file |")
    P("|---|---|---|---|---|")
    for e in engines:
        app = os.path.join(LAB, f"CW{e}.APP" if e != "CWDX" else "CWDX.APP")
        sz = f"{os.path.getsize(app) / 1024:.0f} KB" if os.path.exists(app) else "-"
        us = cost[e]["us_per_s"]
        P(f"| {NAME[e]} | {us:.0f} | {us * A9_SLOW[0] / 1e4:.1f}-{us * A9_SLOW[1] / 1e4:.1f} % | {cost[e]['state_bytes'] / 1024:.1f} KB | {sz} |")
    if os.path.exists(a.emu):
        em = json.load(open(a.emu))
        P("\n### In the emulated radio\n")
        P("The same apps running on the emulated IC-705 (B-ICAT, `CW*.APP`), fed by the test bench and scored from the app's "
          "own transcript:\n")
        P("| Decoder | Signal | CER in the radio | CER on the PC, same signal |")
        P("|---|---|---|---|")
        for r in em:
            P(f"| {NAME.get(r['engine'], r['engine'])} | {r['signal']} | {r['cer_radio']:.1%} | {r['cer_pc']:.1%} |")
    P("\n## Limits of this benchmark\n")
    P("- All signals are synthetic. Real receiver audio (AGC, phase noise, real fists, real QRN) is harder; the research "
      "report found real-audio CER 2-10 x the synthetic figure for every published decoder.")
    P("- The neural network learned from the same channel models it is tested on (different random draws). Its training "
      "used an earlier generator in which interfering stations were mistimed (each element shifted at random, so the "
      "'QRM' was keyed bursts rather than Morse); this benchmark uses the corrected generator (2026-11-27).")
    P("- Engines 1, 2, 4 and 5 were written for this lab and tuned for a few hours; SKIM is a mature decoder developed on "
      "real IC-705 audio.")
    P("- A9 CPU figures are estimates until measured on the radio with the cycle counter (benchmark item 1 in the report).")
    P("\n## Figure data\n")
    P("Every figure's numbers are in the tables above; the raw per-case results are `apps/cwlab/bench/runs/*/results.jsonl`.")
    open(DOC, "w").write("\n".join(L) + "\n")
    print("->", DOC)
    if a.pdf:
        pdf(DOC)


def pdf(md):
    import html as H, re
    txt = open(md).read()
    body, intable, out = [], False, []
    # join wrapped lines: a line continues the previous one unless it starts a block (#, |, -, digit., !, blank)
    joined = []
    for line in txt.splitlines():
        blk = (not line.strip() or line.startswith(("#", "|", "- ", "![", ">")) or re.match(r"\d+\. ", line))
        if joined and not blk and joined[-1].strip() and not joined[-1].startswith(("#", "|", "![")):
            joined[-1] += " " + line.strip()
        else:
            joined.append(line)
    for line in joined:
        if line.startswith("|"):
            cells = [c.strip() for c in line.strip("|").split("|")]
            if set("".join(cells)) <= set("-: "):
                continue
            if not intable:
                out.append("<table>"); intable = True; tag = "th"
            else:
                tag = "td"
            out.append("<tr>" + "".join(f"<{tag}>{inline(c)}</{tag}>" for c in cells) + "</tr>")
            continue
        if intable:
            out.append("</table>"); intable = False
        m = re.match(r"(#+) (.*)", line)
        if m:
            out.append(f"<h{len(m.group(1))}>{inline(m.group(2))}</h{len(m.group(1))}>")
        elif line.startswith("!["):
            src = re.search(r"\((.*?)\)", line).group(1)
            out.append(f'<img src="{src}">')
        elif line.startswith("- "):
            out.append(f"<li>{inline(line[2:])}</li>")
        elif re.match(r"\d+\. ", line):
            n = line.split(".", 1)[0]
            out.append(f"<p class=num><b>{n}.</b> {inline(line.split('. ', 1)[1])}</p>")
        elif line.startswith(">"):
            out.append(f"<p class=note>{inline(line.lstrip('> '))}</p>")
        elif line.strip():
            out.append(f"<p>{inline(line)}</p>")
    if intable:
        out.append("</table>")
    css = ("@page{size:Letter;margin:14mm}body{font-family:'DejaVu Sans',sans-serif;font-size:9.5pt;color:#0b0b0b;line-height:1.4}"
           "h1{font-size:19pt}h2,h3{break-after:avoid}h2{font-size:13pt;border-bottom:2px solid #0b0b0b;padding-bottom:2px;margin-top:18px}h3{font-size:11pt}"
           "table{border-collapse:collapse;width:100%;margin:6px 0 10px;font-size:8.2pt;break-inside:avoid}"
           "td,th{border:1px solid #d5dae0;padding:3px 5px;text-align:left}th{background:#f4f6f8}img{max-width:100%}"
           "li{margin:2px 0}p.num{margin:4px 0 6px 0}p.note{background:#fff6dc;border-left:4px solid #d9a400;padding:4px 8px}code{font-family:'DejaVu Sans Mono';font-size:8pt}")
    html = f"<!doctype html><meta charset=utf-8><title>CW Decoder Benchmark</title><style>{css}</style>" + "\n".join(out)
    hp = md[:-3] + ".html"
    open(hp, "w").write(html)
    pp = md[:-3] + ".pdf"
    subprocess.run(["chromium", "--headless", "--no-sandbox", "--disable-gpu", "--no-pdf-header-footer",
                    f"--print-to-pdf={pp}", "file://" + hp], capture_output=True, timeout=180)
    print("->", pp)


def inline(s):
    import html as H, re
    s = H.escape(s)
    s = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", s)
    s = re.sub(r"`(.+?)`", r"<code>\1</code>", s)
    s = re.sub(r"\*(.+?)\*", r"<i>\1</i>", s)
    return s


if __name__ == "__main__":
    main()
