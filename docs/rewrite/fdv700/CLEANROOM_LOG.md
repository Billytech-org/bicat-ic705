# FreeDV 700D / 700E and Codec 2 700C clean room: log

Rules: `docs/REWRITE_PLAN.md` ("Method: spec side and build side"), `docs/REWRITE_AGENT_BRIEF.md`. This log records who
read and ran what, so that the independence of the build side's code can be shown. The build side appends its own
section below the spec side's.

## Spec side (session a4a45e82, agent "fdv700 spec"), 2026-12-11, branch `work/fdv700`

Role: golden data. **May read anything, hands over data only.**

### Read

| What | Why |
|---|---|
| `docs/REWRITE_PLAN.md` (method), `docs/REWRITE_AGENT_BRIEF.md`, `docs/rewrite/codec2.md`, `docs/rewrite/codec2/JOURNAL.md`, `CLEANROOM_LOG.md`, `tests/golden/README.md`, `tests/golden/freedv/README.md`, `tests/golden/check.py`, `tools/vox_score.py`, `docs/SIZE_AND_STORAGE.md` (FreeDV and window lines), `apps/common/varicode.h` (own table, for a check) | process, conventions, scoring |
| `<work>/golden_build/freedv/`, `fdvref/`, `common/gl.py`, `regen.sh` | earlier spec-side harnesses (conventions) |
| codec2 at commit `c7d739e5` (cloned into `<work>/golden_build/codec2_ref`): `README_freedv.md`, `README_ofdm.md`, `doc/codec2.tex` (sections 700C, bit allocation, modes); source files `freedv_api.c`, `freedv_700.c`, `ofdm.c` (create, txframe, packet assembly, stats), `ofdm_mode.c` (700D / 700E entries), `interldpc.c`, `newamp1.c`, `codec2.c` (700C encode / decode), `reliable_text.c`, `varicode.c` (code 3), `gp_interleaver.c`, headers of the internal structs | to design the probes and to call the library's own stages; nothing of it was copied |
| web: rowetel.com (retired; search page), a mirror of "FreeDV 700E and Compression" (Dec 2020) | public facts for the brief |

### Ran

The reference library and programs, built unmodified (`build/`, and `build_fm/` with -ffast-math for one float
sensitivity test): `freedv_tx`, `freedv_rx` (reliable text), and the harness `golden_build/fdv700/fdv700_ref` that
calls the API and exported library functions (TX / RX through `freedv_api`; unit-vector probes of the LDPC encoder;
marker probes of the interleavers and the packet assembly; single-symbol OFDM frames; rate K decoder probes; the
Codec 2 700C encoder / decoder; reliable-text blocks; malloc / stack accounting).

### Handed over (all data, `tests/golden/freedv700/`)

Waveforms, bit streams, JSON of measured responses, `vq_probe.f32` and `dec_model.bin` (measured decoder responses),
`resources.json`. Our own channel models (AWGN, offset, drift, Watterson fading, clock error) are in the generator
outside the repo. `tests/golden/check.py` gained a `freedv700` scorecard and `--c2enc` / `--c2dec` (comparison code
only, written here).

### Not handed over

No code, comments, identifiers or literal tables from codec2 in the repo. Numbers that are protocol facts (carrier
bins, pilot signs, unique-word positions, LDPC parity, interleaver permutation, codec bit fields) appear as measured
data with the probe that produced them.

### Licence notes for the owner

* codec2 is LGPL-2.1. Measured responses and waveforms are data, but **`vq_probe.f32` is the 700C decoder's VQ
  response, i.e. the reference's two trained 512 x 20 codebooks up to a constant vector**; interoperating with Codec 2
  700C is impossible without these values. Before publishing a FreeDV 700 binary or source that embeds them, decide
  whether to treat them as interoperability data or as LGPL material (keeping them in a separate data file on the
  card, as FreeDV 1600's tables were planned, keeps the option open).
* The same applies, more weakly, to the pilot signs and the two LDPC codes (protocol constants).

## Build side (session a4a45e82, agent "fdv700 build"), 2026-12-11..13, branch `work/fdv700`

Role: own code from the public documents and the golden data. Journal: `JOURNAL.md` (this folder).

### Read

| What | Why |
|---|---|
| `BUILD_BRIEF.md`, `SPEC_JOURNAL.md`, this log, `tests/golden/freedv700/README.md`, `docs/rewrite/LESSONS.md`, `docs/rewrite/codec2.md`, `docs/rewrite/codec2/JOURNAL.md` | the task, the measured structure, conventions |
| `tests/golden/freedv700/` (all JSON, WAV and binary data), `tests/golden/check.py` | golden data and scoring |
| codec2.pdf (D. Rowe, "Codec 2 Algorithm Description", downloaded fresh from the public repository's `doc/` as a PDF, converted to text with pymupdf) | vocoder algorithm (P3 of the brief): sections 3.2-3.8 |
| our own code: `apps/common/own_c2dsp.h`, `own_c2dec.h`, `own_c2enc.h`, `own_fdv1600.h`, `varicode.h`, `apps/freedv2/` (app and build), `apps/common/app_api.h` (file and heap calls); `apps/cwdx/cwdx.c` (heap and card-file loading pattern), `apps/common/test/t_c700.c` and our new files | house pattern, app glue |
| `docs/provenance.json`, `tools/mkcard.py`, `docs/SIZE_AND_STORAGE.md`, `docs/MEMORY_MOVES.md`, `docs/EMU_FARM.md`, `docs/SYSMON.md`, `docs/manual/BICAT_USER_MANUAL.md` (FreeDV section), `docs/manual/tour.txt` (FreeDV line) | card, memory, emulator, manual |

### Ran

gcc / arm-none-eabi-gcc on our own files; our host tests (`run_fdv700.py txm / tx / rx / loop`, `run_c700.py`,
`check.py freedv700`, `--tx`, `--c2enc`, `--c2dec`); scratch analysis scripts (numpy) on the golden data and our own
outputs (LDPC tuning, CRC search, pitch-grid and voicing fits); the emulator farm (instances 27 / 28: B-ICAT release
20261211-e207f6f with our FREEDV.APP and FDV700C.BIN; golden WAVs played into the receive audio);
`tools/gate_randomram.sh --app FREEDV`. **No reference binary was run** (no `freedv_rx`, `freedv_tx`, `c2enc`,
`c2dec`, no library).

### Not opened

`<work>/golden_build/` (none of it: `codec2_ref`, `fdv700`, `freedv`), any codec2 source on disk or on the
web (only the PDF document), `/usr/share/doc/codec2`, the system libcodec2, `apps/freedv/`, `apps/vocoder/`,
`apps/common/c2enc.h`, `c2dec.h`, `fdv1600.h`, freedv-gui / ezDV / SM1000 sources, the Dfinitski repository, codec2
Python packages, any FreeDV implementation. `apps/common/test/t_c2dec.c` / `t_c2enc.c` (older harnesses) include the
derived headers; the headers themselves were not opened.

**One incident:** a recursive `grep` for `icap_open("` over `apps/*/*.c` (looking for the card-file pattern) printed
one line of `apps/freedv/freedv.c`: an `icap_open("@MYCALL", ...)` call of the old app's glue (reading the call sign
setting). No modem or codec content; nothing used from it (our app already read `@MYCALL` the same way since 0.2).
Later searches excluded `apps/freedv/`.

### Results handed to the lead

See `JOURNAL.md` (B1-B11) and the final report: TX bit-exact, receive scorecard PASS (76 / 76), `--c2dec` PASS,
`--c2enc` PASS, reliable text both ways, FREEDV.APP 0.4.0 with modes 1600 / 700D / 700E.
