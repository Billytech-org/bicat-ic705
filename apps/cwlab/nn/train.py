#!/usr/bin/env python3
"""Train CW lab engine 5 (NN): conv + GRU, CTC, on synthetic CW (stimgen.py channel models).

Features come from the C front end itself (host/libcwfront.so, cwl_nn_features: identical code to the IC-705 app),
so training and the radio see the same numbers. Data is generated on the fly, every batch new:
  speed 10-40 WPM, fists machine / keyer / bug / straight (jitter 0.05-0.25), SNR -10..+15 dB(kd,2500)
  (15 % of cases -16..-10: run 1 drew uniformly from -16..+12, half the cases were uncopyable and the network
  learned to drop letters),
  impairments drawn at random (QSB Watterson / sine, QRN, QRM 1-2 stations, drift + chirp, AGC, hum + birdie,
  clicks), receiver filter none / 500 / 250 Hz, text from random groups, call signs and QSO phrases,
  tone 700 Hz +- 6 Hz (the acquisition error the app will see).
Training seeds start at 10^6: no overlap with the benchmark's dev (1000+) or test (1+) signals.

  python3 nn/train.py --steps 14000 --out nn/run1            (a Python with PyTorch, e.g. a venv)
Writes OUT/model.pt (best by validation CER), OUT/train.log."""
import argparse, ctypes, math, os, random, sys, time
from types import SimpleNamespace
import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

HERE = os.path.dirname(os.path.abspath(__file__))
LAB = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(LAB, "..", "..", "emulator", "bench"))
import stimgen  # noqa: E402

ALPHA = "\0 ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/?.,=+-"   # 0 = CTC blank, 1 = space
IDX = {c: i for i, c in enumerate(ALPHA)}
C1, C2, C3, H, K = 24, 32, 48, 96, len(ALPHA)
SECONDS = 8.0


class Net(nn.Module):
    def __init__(self):
        super().__init__()
        self.c1 = nn.Conv1d(3, C1, 7)
        self.c2 = nn.Conv1d(C1, C2, 5, stride=2)
        self.c3 = nn.Conv1d(C2, C3, 5, stride=2)
        self.gru = nn.GRU(C3, H, batch_first=True)
        self.out = nn.Linear(H, K)

    def forward(self, x):                       # x [B, T, 3] -> logits [B, T/4, K]
        x = x.transpose(1, 2)
        x = F.relu(self.c1(F.pad(x, (6, 0))))
        x = F.relu(self.c2(F.pad(x, (4, 0))))
        x = F.relu(self.c3(F.pad(x, (4, 0))))
        y, _ = self.gru(x.transpose(1, 2))
        return self.out(y)


_lib = None


def features(x16, tone):
    global _lib
    if _lib is None:
        _lib = ctypes.CDLL(os.path.join(LAB, "host", "libcwfront.so"))
        _lib.cwl_nn_features.restype = ctypes.c_int
    n = len(x16); maxt = n // 32 + 8
    out = np.zeros(maxt * 3, np.float32)
    nt = _lib.cwl_nn_features(x16.ctypes.data_as(ctypes.POINTER(ctypes.c_int16)), n, ctypes.c_float(tone),
                              out.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), maxt)
    return out[:nt * 3].reshape(nt, 3)


def sample(r):
    """one random training case -> (features [T,3], label indices)"""
    wpm = r.uniform(10, 40)
    fist = r.choice(["machine", "machine", "keyer", "bug", "straight", "straight"])
    noise = ["awgn"]
    for k, p in (("qsb", .3), ("qrn", .2), ("qrm", .25), ("drift", .1), ("chirp", .1), ("agc", .1), ("hum", .05),
                 ("birdie", .05), ("clicks", .05)):
        if r.random() < p:
            noise.append(k)
    kind = r.choice(["groups", "calls", "qso", "qso"])
    # text that fits SECONDS at this speed (PARIS: 50 units / word of 5 letters + space -> ~ wpm*50/60/... )
    for _ in range(20):
        txt = stimgen.corpus(kind, r, 6)
        words = txt.split()[: r.randint(1, 4)]
        txt = " ".join(words)
        marks, dur = stimgen.element_times(txt, wpm, fist, 0.15, 3.0, None, None, r)
        if dur < SECONDS - 0.6:
            break
    lead = r.uniform(0.15, max(0.2, SECONDS - dur - 0.3))
    a = SimpleNamespace(**dict(stimgen_defaults(), text=txt, wpm=wpm, fist=fist, jitter=r.uniform(0.05, 0.25),
                               dahratio=r.uniform(2.6, 3.6), noise=",".join(noise), snr=str(r.uniform(-16, -10) if r.random() < 0.15 else r.uniform(-10, 15)),
                               fade=r.choice(["watterson-quiet", "watterson-moderate", "watterson-disturbed", "sine:12:6"]),
                               filter=r.choice(["none", "none", "500", "250"]), seed=r.randrange(1 << 30),
                               lead=lead, tail=max(0.1, SECONDS - dur - lead), qrm=[f"{r.choice([-1,1])*r.uniform(70,400):.0f}:{r.uniform(-12,3):.1f}:{r.uniform(12,35):.0f}"],
                               qrn_rate=r.uniform(0.5, 5), qrn_level=r.uniform(10, 25), drift=r.uniform(-40, 40),
                               chirp=r.uniform(5, 40)))
    x, fs, meta = stimgen.gen_cw(a)
    x = x / max(1e-9, np.max(np.abs(x))) * r.uniform(0.1, 0.9)
    x16 = np.clip(np.round(x * 32767), -32768, 32767).astype(np.int16)
    f = features(x16, 700.0 + r.uniform(-6, 6))
    lab = [IDX[c] for c in meta["text"] if c in IDX]
    return f, lab


def stimgen_defaults():
    return dict(rate=8000, corpus="qso", seconds=0, tone=700.0, level=0.3, fade="watterson-moderate", qrn_rate=2.0,
                qrn_level=18.0, qrm=None, drift=40.0, chirp=30.0, hum=20.0, birdie="-60:0", agc_depth=10.0, edge=5.0,
                farnsworth=None, speedramp=None, kind="cw")


class Data(torch.utils.data.IterableDataset):
    def __init__(self, base):
        self.base = base

    def __iter__(self):
        w = torch.utils.data.get_worker_info()
        r = random.Random(self.base + (w.id if w else 0) * 1000003 + int(time.time()))
        while True:
            yield sample(r)


def collate(batch):
    T = max(f.shape[0] for f, _ in batch)
    x = torch.zeros(len(batch), T, 3)
    for i, (f, _) in enumerate(batch):
        x[i, : f.shape[0]] = torch.from_numpy(f)
    in_len = torch.tensor([(f.shape[0] + 3) // 4 for f, _ in batch])
    tg = torch.tensor([c for _, l in batch for c in l], dtype=torch.long)
    tg_len = torch.tensor([len(l) for _, l in batch])
    return x, in_len, tg, tg_len


def greedy(logits):
    best = logits.argmax(-1).tolist()
    out, prev = [], 0
    for b in best:
        if b != prev and b != 0:
            out.append(ALPHA[b])
        prev = b
    return " ".join("".join(out).split())


def lev(a, b):
    prev = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        cur = [i]
        for j, cb in enumerate(b, 1):
            cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb)))
        prev = cur
    return prev[-1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--steps", type=int, default=14000)
    ap.add_argument("--batch", type=int, default=48)
    ap.add_argument("--workers", type=int, default=12)
    ap.add_argument("--lr", type=float, default=3e-3)
    ap.add_argument("--out", default=os.path.join(HERE, "run1"))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    torch.set_num_threads(4)
    log = open(os.path.join(a.out, "train.log"), "a")
    def say(s):
        print(s, flush=True); log.write(s + "\n"); log.flush()
    rv = random.Random(7_000_001)                       # fixed validation set
    val = [sample(rv) for _ in range(160)]
    net = Net()
    say(f"params {sum(p.numel() for p in net.parameters())}")
    opt = torch.optim.AdamW(net.parameters(), lr=a.lr, weight_decay=1e-4)
    sched = torch.optim.lr_scheduler.OneCycleLR(opt, max_lr=a.lr, total_steps=a.steps, pct_start=0.05)
    dl = torch.utils.data.DataLoader(Data(1_000_000), batch_size=a.batch, num_workers=a.workers, collate_fn=collate,
                                     prefetch_factor=4)
    ctc = nn.CTCLoss(blank=0, zero_infinity=True)
    best, t0, step = 9.0, time.time(), 0
    for x, il, tg, tl in dl:
        net.train()
        lp = net(x).log_softmax(-1).transpose(0, 1)
        loss = ctc(lp, tg, il, tl)
        opt.zero_grad(); loss.backward()
        nn.utils.clip_grad_norm_(net.parameters(), 1.0)
        opt.step(); sched.step(); step += 1
        if step % 100 == 0:
            say(f"step {step} loss {loss.item():.3f} lr {sched.get_last_lr()[0]:.2e} {time.time() - t0:.0f}s")
        if step % 1000 == 0 or step == a.steps:
            net.eval(); e = n = 0
            with torch.no_grad():
                for f, l in val:
                    hyp = greedy(net(torch.from_numpy(f)[None])[0])
                    ref = "".join(ALPHA[i] for i in l)
                    e += lev(hyp.replace(" ", ""), ref.replace(" ", "")); n += len(ref.replace(" ", ""))
            cer = e / max(1, n)
            say(f"== step {step} validation CER {cer:.3f}")
            if cer < best:
                best = cer; torch.save(net.state_dict(), os.path.join(a.out, "model.pt")); say("   saved")
        if step >= a.steps:
            break
    say(f"done, best validation CER {best:.3f}")


if __name__ == "__main__":
    main()
