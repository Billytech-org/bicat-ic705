# CW lab: five CW decoders for the IC-705

Five receive-only CW decoder apps, built from one code base (`apps/cwlab/`), so they can be compared fairly on the
same signals. Results: [CW_BENCHMARK.md](CW_BENCHMARK.md). Background: the research report
`<work>/reports/Weak signal CW decoding methods.md`.

| App | Decoder | How it works, in one line |
|---|---|---|
| `CWMF.APP` | 1 Matched filter | Classic: filter that follows the sending speed, adaptive on/off threshold, dit/dah timing from recent marks |
| `CWFIT.APP` | 2 Window fit | Every half second tries every speed and threshold on the last 3 s and keeps the best fit to 1:3:7 timing |
| `CWSKIM.APP` | 3 SKIM | EA5JLJ's skim-ic705 decoder core (MIT), single station, its automatic threshold/Viterbi detector |
| `CWBAYES.APP` | 4 Bayesian | Probability model of marks and gaps with per-sender timing, then a search over letters with a light letter model |
| `CWNN.APP` + `CWNN.BIN` | 5 Neural network | Small network (about 58k weights, 8-bit) trained here on synthetic CW; the weights are a separate file (`CWNN.BIN`, 63 KB) loaded into the app heap, because the app with built-in weights is too big for B-ICAT's app window |

Decoders 1, 2, 4 and 5 share one front end: it finds the strongest keyed tone (it ignores steady carriers), tunes to
it, follows drift, and replays the last 2 s at lock so the first call sign is not lost.

## On the radio screen

```
HELLBILLY CWSKIM v0.1 - skim-ic705 (EA5JLJ)        <- app and decoder
tone 701 Hz  20 WPM  sig 12 dB  -  55 s            <- tone, speed, signal over noise, key (# down), seconds of audio
(five lines of decoded text, newest at the bottom)
```

"searching..." means no keyed signal found yet. Put the radio in CW (or USB) with the station at your sidetone pitch.

## Settings: `\IC-705\Apps\CWLAB.CFG` (optional, shared by all five)

```
tone=0        0 = search 300-1200 Hz for the strongest keyed tone; or a fixed pitch in Hz, e.g. tone=700
tmin=300      search range, Hz
tmax=1200
wpm=20        starting speed guess (all decoders adapt)
lm=1          decoder 4 only: letter model weight (0 = off, for random code groups)
matched=1     decoders 1, 2, 4: speed-matched filter (0 = fixed 100 Hz, for comparison)
```

## Testing at home in the emulator

1. Double-click **IC-705 Hellbilly** on the laptop desktop. Wait about 3 minutes for the radio's main screen.
2. In the **Test Bench** window pick a decoder under **CW lab**, press **Start app**, then **Set radio: CW 7.030 MHz**.
3. Press a receive preset (for example "Busy band") or use the **Signal generator**: speed, SNR, fist (machine, keyer,
   bug, straight key), noise types (QRN crashes, QSB fading, QRM stations, drift, chirp, hum, birdie, AGC pumping,
   key clicks) and the radio filter (none, 500, 250, 100 Hz).
4. When the signal has finished playing (the RX pill says "done"), press **Score CW decode**: the bench reads the
   app's own text out of the radio's memory and shows the reference, the decoded text and the character error rate.

The emulator runs at about 1/5 real speed: a 40 s test signal takes about 3.5 minutes.

## Rebuilding and re-running the benchmark

```sh
cd <work>/usb-debug-monitor/apps/cwlab
sh build.sh                                  # the five .APP files
sh host/build.sh                             # PC build: host/cwbench, host/libcwfront.so
python3 bench/cwlab_bench.py full --set test # all conditions, all decoders (a few minutes on 16 cores)
python3 bench/report.py --pdf                # docs/CW_BENCHMARK.md + .pdf
../../tools/emu_refresh.sh --restart         # put the new apps on the emulator's SD card
```

Tuning uses only the *dev* signals (`--set dev`); the published numbers use the separate *test* signals.
The neural network: `nn/train.py` (training, about 3 hours on the NAS), `nn/export.py RUN/model.pt` (weights into
`cwl_nn_w.h`).
