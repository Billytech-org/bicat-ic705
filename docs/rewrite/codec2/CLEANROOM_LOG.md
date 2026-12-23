# Codec 2 / FreeDV 1600 clean room: log (build side)

Rules: `docs/REWRITE_AGENT_BRIEF.md`, `docs/REWRITE_PLAN.md`. This log records what the build-side agent read and ran,
so that the independence of `own_c2dsp.h`, `own_c2dec.h`, `own_c2enc.h`, `own_fdv1600.h` and `apps/freedv2/` can be
shown.

## Session a4a45e82 (build-side agent "codec2"), 2026-12-07

### Read

| What | Why |
|---|---|
| `docs/REWRITE_AGENT_BRIEF.md`, `docs/REWRITE_PLAN.md`, `docs/provenance.json` (entries only), `docs/rewrite/vocoder/JOURNAL.md`, `docs/rewrite/LESSONS.md` | rules, method |
| codec2 `doc/codec2.pdf` (D. Rowe, "Codec 2 Algorithm Description", rev. ff00a6e, Feb 2025), fetched from raw.githubusercontent.com, converted to text | the algorithm (sections 2-4); a document, not source |
| codec2 `README_fdmdv.md`, `README_freedv.md`, `README.md` (text only) | mode table, FDMDV overview |
| freedv.org/freedv-specification (HTML, text extracted) | modem description, varicode table |
| a web search result page (titles / snippets) about FDMDV | context; nothing used |
| `tests/golden/freedv/` README, `expected.json`, `tx/tx_expected.json`, `codec2/c2_expected.json`, the WAVs | golden data (spec side) |
| `tests/golden/check.py` (the freedv part), `tools/vox_score.py` | scoring |
| own code: `apps/common/app_api.h`, `view.h`, `wf.h`, `radio.h`, `about.h`, `mdsp.h`, `varicode.h`, `vox_fec.h`, `dv_vocoder.h`, `dv_rx.h` (M17 voice hand-over lines), `dv_tx.h` (M17 calls), `voxown_mod.h`; `apps/wefax/wefax.c`, `build.sh` (MIT, layout template); `apps/wspr/wspr.c` (@MYCALL lines); `apps/franken2/franken2.c`, `build.sh`, `test/voxtx.c`, `voxdec.c`; `tools/vox_own/mod/voxown_mod.c`, `build.sh`, `host_test.c`; `bicat/sdk/bicat.h` (API lines) | glue, UI, module |
| `docs/manual/BICAT_USER_MANUAL.md` section 3q, `docs/manual/screens/24_freedv/01_rx_sync.png`, `docs/SIZE_AND_STORAGE.md` (FreeDV lines), `docs/EMU_FARM.md` | today's UI and sizes |

### Not read

`apps/common/c2enc.h`, `c2dec.h`, `fdv1600.h`; anything under `apps/freedv/` (source, tests, build script, binary);
`apps/vocoder/` (C2ENC.MOD); `apps/franken-verter/`; `apps/common/test/t_c2enc.c`, `t_c2dec.c` (they test the derived
headers against libcodec2); `<work>/golden_build/`; any codec2 source tree (`src/`, `codebook/`, Octave
scripts, unittests), on the web or on disk; codec2 / freedv Python packages. The FreeDV binaries were not run.

### Measured rather than read

* The FreeDV 1600 frame (bit positions, Gray map, text bit, Golay word and parity positions, pilot pattern): from the
  phase strings in `tx_expected.json` by exhaustive correlation and a GF(2) solve (JOURNAL M1).
* The Codec 2 frame layouts, Gray coding, pitch / energy / LSP quantisers, the encoder's analysis timing and
  bandwidth expansion: from `c2_expected.json`, the input speech and `dec_*.wav` (JOURNAL C2-C6).
* Parameter values that the description prints (post filter beta, gamma, LF boost; voicing threshold; window
  lengths) were confirmed by sweeps against the golden decode, not taken on trust.

### A note on prior knowledge

The agent's general training includes public discussion of Codec 2. Every number in the own headers is either printed
in the sources above (cited in the file headers) or measured here and documented in the journal with the measurement
that produced it. Where a measurement left a choice (LSP 10 of 1300: medians 3400 / 3600 against thresholds 3300 /
3500), the choice was made by the encoder-agreement score, and both readings are in the journal.

### Produced

`apps/common/own_c2dsp.h`, `own_c2dec.h`, `own_c2enc.h`, `own_fdv1600.h`; `apps/freedv2/`; Codec 2 in
`tools/vox_own/mod/voxown_mod.c` (+ `host_test_c2.c`); FRANKEN2 M17 voice; `tools/c2own/` (host tests, scoring,
figures); `tests/golden/check.py` (freedv: reference files scored against `ref_clean`, negative frame offsets);
`docs/rewrite/codec2.md`, this journal and log.
