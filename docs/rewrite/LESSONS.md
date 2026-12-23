# Rewrite lessons (to fold into LESSONS_LEARNED.md)

Lessons from the clean-room rewrite agents. They live here while LESSONS_LEARNED.md has uncommitted edits in the main checkout; the lead folds them in at the next quiet moment.

- **2026-12-11 - SSTV on the emulator: tell decoder faults from input faults by replaying the same WAV through the
  platform's own filter chain on the host.** Pictures received on the farm had a few lines shifted sideways (Martin M4
  32.8 dB, Robot 36 30.1 dB against 44.6 / 37.4 dB on the host). The same concatenated WAV, resampled to 48 kHz and
  decimated with B-ICAT's own `FIR_D6` table (bicat/runtime/fir_tables.h), decodes clean on the host (M4 43.95 dB, no
  bad row), and the artifact matches host runs with 6-24 samples cut out (one to four 0.75 ms Icom audio blocks). So
  the input has slips before B-ICAT's ring; the receiver only re-locks (0.25 phase gain, 3-4 lines). B-ICAT's
  `overruns` (ctl +0x1c) does not see such losses, and it counts from boot (32,710 before SSTV read a sample): read
  it as a delta.
- **2026-12-11 - A tracking tweak that helps the symptom is not a fix.** A step detector in `sstv_rx.h` (two syncs off
  the same way by > 0.4 ms: take the whole step) left the 28-mode golden table identical to 0.01 dB but gave -0.36 ..
  +0.64 dB on drop tests across ten modes. Mixed, so it was reverted; the golden table byte-identical to the committed
  one stays the regression gate for any receiver change.
- **2026-12-11 - Emulator drivers: wait on B-ICAT's control block, not on the daily log read from the card.**
  `emu_sstv24.py tx` waited for `SSTV sent` in the last log lines. Two traps: an earlier transmission's line ended the
  wait at once, and lines written while the app runs showed up in the card image (pyfatfs reads the directory entry's
  size) up to ~20 minutes late, so one wait timed out and the next step's taps (SEND = STOP) landed in a running
  transmission. It now reads `tx_count` / `tx_keyed` / `tx_blocks` / `tx_under` (ctl +0x1c4 / +0x1c0 / +0x1c8 /
  +0x1cc) with `emu_local.py peek`, and its time-out follows `GUEST_SPEED` (the farm ran at 0.055-0.07x, not 0.1x).
  Also: several IMAGE taps while a big picture loads count once (the app keeps the last button of the queue), so
  "N taps from here" is only safe with a wait longer than the slowest preview.
- **2026-12-11 - B-ICAT's `tx_under` counts key-up and key-down too.** SSTV PD 120 (127 s): 18 blocks before the
  first samples (the app opens the picture after keying), 166 while the ring drains at the end, 0 during the picture.
  Read it during the transmission to see real underruns. The emulator's TX audio (DR_AF L in `emu_local.py rec`) has
  about one 1.4 ms insertion every 5 s with no underrun: two 0.75 ms blocks repeated on Icom's side, the TX mirror of
  the receive slips above.
- **2026-12-08 - ACARS: the BCS parameters are in no public summary; measure them on a public-domain recording.**
  Wavecom, the Stanford lab and the blogs give only "16-bit BCS". Brute force over the usual CRC-16 variants (poly
  0x1021 / 0x8005, reflected or not, init 0 / FFFF, xorout 0 / FFFF, from SOH or from mode) against one real block
  (Wikimedia Commons `Acars_sample.ogg`, public domain) left exactly one: 0x1021 reflected, init 0, no xorout, from
  the mode character through ETX, parity bits included, low byte first. Without a real recording the generator and
  the decoder would only have agreed with each other.
- **2026-12-08 - ACARS "NRZI coded coherent MSK" means: mix at the upper tone and the data bit is a sign.** At 2400 Hz
  (one cycle per bit at 24 kHz, so a 10-entry mixer table) a "same" bit is a constant phasor and a "flip" turns it by pi,
  so a coherent matched filter (half-sine over 2T, Pasupathy) gives the bits with no differential decoding. The
  phase-blind energy detector (1200 vs 2400 Hz per bit) failed on the real recording: the receiver's tilt and the
  Vorbis codec bias it. A frequency or differential detector integrates the flips, so one wrong decision inverts the
  rest of the block.
- **2026-12-08 - Sync statistics: check them on noise and on the preamble, not only on signal.** A normalised
  differential correlation (sum p_i D_i / sum |D_i|) has heavy tails and fired ~5 syncs per frame in noise. A plain
  coherent known-pattern correlation is exponential on noise (fine) but dies at a 25 Hz offset. Segments summed
  without phase (sum |S_k|^2) survive the offset but fired on the all-ones pre-key alone, about 100 bits early. Four
  segments joined differentially (|sum S_k+1 S_k*|) solved both, and their phase gives the frequency for free.
- **2026-12-08 - An always-on adaptive equaliser costs SNR on a flat channel.** Training NLMS on 52 known bits with a
  large step put enough noise into the taps to lose 10 points at 6 dB. Gentle steps, 3 taps instead of 5, and
  "keep it for this block only if the training residual drops below 0.6 of the flat one" kept the flat case and still
  fixed a 4 dB tilt.
- **2026-12-08 - Check the impairment model is physical.** The generator's "6 dB / 10 dB tilt" was a first-order
  low-pass whose 2400 / 1200 Hz ratio cannot go below -6 dB; the corner search ran to its 300 Hz floor, so the test
  was an integrator and every frame failed. Solve the model in closed form and refuse impossible values; apply the
  receiver's audio response to signal *and* noise, as a radio does.
- **2026-12-08 - A repaired block at very low SNR is probably a CRC coincidence.** With up to 64 Chase candidates plus
  the "one bad BCS bit" rule, two wrong blocks passed at 1-3 dB (both with an Eb/N0 estimate of -1 dB, while every
  right one was >= 1 dB). Rejecting repairs below 1 dB removed them: 0 false decodes in 10,600 frames and 600 s of noise.
- **2026-12-08 - The .APP CRC covers image + relocations, not the header.** A capability bit in the flags word can be
  set on a finished app (`tools/appcap.py`) without rebuilding it. This is how BEAST, packed by the ICAP SDK's mkapp.py,
  got its tune right for API 31.

- **2026-12-04 — An ABI can be measured from our own build instead of read from a third-party header (glue rewrite).**
  The service table's field order: dump `bicat_svc_table` from `bicat.elf` and match each word to `nm` symbols of
  `svc.c`; header offsets and error codes: `objdump -d loader.o / svc.o` (`ldr [sp,#off]`, `mvn r0,#k`). Proof of an
  exact header: rebuild the runtime with the new header and `bicat/sdk/icap.h` deleted -> `bicat.bin` bit-identical.
  The first try differed in 188 bytes: the old header defines `icap__svc` as a weak object (`nm`: `V`); an `extern`
  shifted the runtime's bss. Also: `bicat_ctl` is at `0x2036a080` now (entry block word 1), not 0x2036a040 as BICAT.md says.
- **2026-12-04 — `grep -q 'cd "$(dirname "$0")"' f` inside a double-quoted outer command expands `$0`** (the check never
  matched, a second `cd` went into six build.sh files and they failed with "can't cd"). Single-quote the whole script
  or test with `grep -F` on a file of patterns.

- **2026-12-04 - The session scratchpad is shared by all agents of one lead session:** the NAVTEX rewrite agent's
  `scratchpad/card` SD folder was overwritten by another agent's card build (same generic name), so the emulator ran
  the old NAVTEX.APP and the smoke test looked like a pass of the wrong binary. Name scratch folders per agent
  (`card_navtex`), and check the app on screen (or the file size on the card) before trusting a smoke test.
- **2026-12-04 - NAVTEX golden generator: phasing the other way round from the ITU spec:** `mknavtex.py` sends idle
  alpha in DX and RQ in RX; M.476 s.3.2.1.2 / M.625 s.4.4.2 say RQ (phasing 2) in DX, alpha (phasing 1) in RX. A
  receiver that trusts phasing for DX / RX decodes the golden set on the wrong twin. The own receiver accepts both
  and lets the traffic repetition decide. Also: all 7 rotations of idle alpha are valid letters (A Z O CR V K), so an
  element slip in the idle tail prints KKKK.
- **2026-12-04 — Clean-room table recovery: score partial hypotheses with conditional means, not midpoints (vocoder).**
  When a bit allocation is found plane by plane from measured coefficients, decode each partially known value as
  the Gaussian mean over its known interval, and let inactive coefficients predict 0. Midpoints make the empty
  hypothesis win. Loop over the top plane explicitly, because MSB evidence does not say which plane it sits in.
  Validate on allocations known from elsewhere (patent figure, flip probes) before trusting the rest.
- **2026-12-04 — Measure the noise floor before chasing a spectral-distance target.** Decoding the same frames twice
  with two noise seeds gave LSD 4.3-5.0 dB, so the suggested "< 1 dB against the reference" can't be met by any
  decoder with its own noise. Compare against the floor.
- **2026-12-04 — Patent equations can be misprinted.** US 5,517,511 prints the IMBE repeat test as "ε0 ≤ 2 and εT ≤ 11"
  (must be ≥, and the threshold depends on εR) and the amplitude threshold τ_M without decay. Fit forms against the
  logs and the FEC audio instead of trusting the print.
- **2026-12-04 — Python 3.14 multiprocessing uses forkserver:** a script without `if __name__ == "__main__"` re-imports
  itself in the workers and dies with "Connection reset by peer". For jobs that are subprocess calls, use
  `multiprocessing.pool.ThreadPool`.
- **2026-12-04 — FRANKEN rewrite: a receiver fed by an interpolator must run once per interpolated sample.** Pushing the
  three 24 kHz samples of one 8 kHz input and then running the receivers made every receiver see only every third time
  step (YSF / M17 at 8 kHz decoded nothing while DMR looked fine). Test both input rates from the first run.
- **2026-12-04 — Hamming (15,11) is a perfect code**: every 15-bit word "decodes", so "BPTC decoded without error" says
  nothing on random data. Only the burst's own CRC / RS is a validity check; CRC-less DMR blocks only inside a data call.
- **2026-12-04 — Clip soft bits on FM-demodulated 4FSK.** Below FM threshold, clicks give symbols far outside +-3; unclipped
  they became "very sure" wrong bits and soft Viterbi decoded worse than hard decisions.
- **2026-12-04 — Complementary sync patterns** (DMR voice/data, M17 LSF/stream 0x55F7 / 0xFF5D) cannot tell polarity:
  decide with a validated frame, never with the sign of the correlation alone.
- **2026-12-04 — A protocol without a public standard (YSF) can be measured from golden frames**: search interleave /
  generator / CRC variants until Viterbi cost 0 and the inner code words are valid; whitening = decoded XOR known text;
  bit maps by correlating each air bit with each known source bit across many frames. Document every step for the clean-room log.
- **2026-12-04 — check.py franken pairs an ID-less current call with any candidate call of the mode**, and requires current
  heard-list calls even when their IDs are wrong (8k/nxdn_cn07 "4242 > 32", truth 33). Lead: filter calls by truth as the
  ID-line check does. (Done 2026-12-04, 19ef8d6.)
- **2026-12-05 — OCR'd patent tables: parse by line, accept OCR letters in index lines, and cross-check against a
  second typeset copy (vocoder).** The Google Patents text of US 8,359,197 lost 323 of 512 PRBA13 rows to a single
  "i89" index. A line parser that checks consecutive indices recovered them all. The EPO's own typesetting
  (EP 1 465 158 B1) of the same family then confirmed 2 333 of 2 336 values. Application publications may run index
  digits into values and can't be aligned.
- **2026-12-05 — Refactor shared DSP under a bit-exact check.** Before pulling the analysis out of the IMBE encoder
  for the AMBE+2 encoder, save one encoding and `diff` it after the refactor. "IDENTICAL" is the whole test, and it
  is cheap.
- **2026-12-05 — mkmod rewrite: when a packer's output differs only in the CRC, compare the lists as sets first.**
  Our relocation list had the same words as `mkmod.py`'s and differed only in order (offset order vs ascending u32
  with the type in the top bits). One `sorted(a) == sorted(b)` printed it at once, and the change was one line.
  The order is not read by `mod.c`; picking the reference's order made all eight vocoder modules byte-identical.
- **2026-12-05 — The app loader's rules are not the module loader's.** `loader.c` refuses an app word whose linked
  value lies past the image + bss. `mod.c` does not, and S + addend past the module is rebased correctly. Copying the
  app packer's check refused a valid test module. Write a packer's checks from the loader it serves.
- **2026-12-05 — Test a relocating packer against the linker itself.** Link the same objects at 0 (packed, then
  rebased the way the loader does it, in Python) and at the load address; the two images must be byte-identical.
  That one comparison covers every relocation kind, addends, absolute symbols and PIC veneers. GCC (`-marm`,
  cortex-a9) used a literal pool instead of MOVW/MOVT, so the ARM MOVT case needed explicit `movw/movt` in asm, and a
  REL MOVW/MOVT addend is signed 16 bits (`sym + 0x10000` does not assemble).
- **2026-12-05 — mod_load -8 is the app's stack size.** With `t2exec=1` an app with a stack of 16 KB or less gets
  the 248 KB module region as its heap (`ctl.heap_t2`), and `mod_load` answers ICAP_E_BUSY. Reproduced with the
  same code packed at 16 KB (-8) and at 20 KB (loads). Apps that load modules need `--stack` above 16384. A CRC error
  answers ICAP_E_IO, not ARG.
- **2026-12-05 — Black-box a tool through a shim, not its source.** Replacing `tools/mkmod.py` in a copy of the tree
  by a logger that records argv + input files and then runs the real tool gives the command lines and reference
  outputs of an unread build. No build script or tool source has to be opened.
- **2026-12-05 — In the emulator, look for the speaker in both `rec` channels.** The L slot was all zeros and the
  decoded voice was in R (LESSONS_LEARNED 2026-11-25: the slot order is not stable). The 8 kHz speaker signal is
  held over 6 samples on the 48 kHz link, so most of the energy shows above 4 kHz. Judge speech by the 0-4 kHz
  spectrogram and pitch periodicity.

- **2026-12-05 — A byte-identical patcher has to reproduce the compressor, not just the format.** The patch's
  `output.md5` pins one exact LZSS stream; any other valid stream boots but is refused. The encoder's tie rules
  (longest match, nearest first, 256-candidate cut, one-step look-ahead that excludes the current position) are
  part of the spec (`docs/rewrite/patcher/SPEC.md` 6.3). Also: the LZSS window starts at 0x00, not spaces; Icom's
  own 705E140 stream reads 5 unwritten window bytes, so a space-filled window gives a wrong image. The main slot
  ends at body 0x262000 (not 0x600000): a fixed component follows. Use the `identity` vector first.
- **2026-12-05 — Own font: an app-side font swap is a runtime-only change.** Apps draw text through B-ICAT's shared gfx
  (`gfx_shared.c` -> service table), so replacing `font.h` left all 14 gfx .APPs bit-identical, and `bicat.bin` changed
  only inside the 6 KB of font arrays (verify with `cmp -l`: one contiguous span). Only the runtime needs re-flashing.
- **2026-12-05 — Clean-room pixel fonts: take the metrics as numbers, not as shapes.** First and last ink rows and
  columns of H / x / g / ( / _ give the baseline, x-height and descender, so layouts stay pixel-identical without
  looking at a glyph. Render the old specimen to a file but open it only after the new art is done. Then measure
  overlap (IoU, identical glyphs) and document it: at 8 x 16 with 2-px stems, H L T U O n o p have essentially one bold
  form, so some identical glyphs are expected and say nothing about copying.
- **2026-12-05 — Emulator: `launch N APP` (CI-V 12 23) can NAK and start nothing.** Seen on instance 14 for SYSMON, twice.
  Tapping the launcher tile always worked. The launcher remembers its last tab (APPS / UTILITIES), so after `homebrew`
  check the screen before you tap a tile position (a tap meant for FRANKEN started AUDMON). FRANKEN's banner is a .BIC
  drawn after the first decode, so the start screen shows no banner row.
- **2026-12-05 — A module test app needs a carved stack (> 16 KB).** With `t2exec=1` an app packed with the classic
  16 KB stack gets the tier-2 region as its heap, and `bicat_mod_load` returns ICAP_E_BUSY (−8) for every module.
  Pack with `--stack 20480`, as FRANKEN2 does. `tools/mkmod_own.py check FILE` names the code a file would get.
- **2026-12-05 — Prove an on-radio port with a PCM fingerprint, not by ear.** VOXPLAY hashes all decoded PCM (FNV-1a)
  on the emulator. The host build of the same module source gives the same hash, so the ARM build is sample-identical
  (`-ffp-contract=off` on both). The emulator's speaker recording (`emu_local.py rec`) came out on the right
  channel, not the left as `docs/EMU_FARM.md` says. Look for the non-silent channel.
- **2026-12-05 — Patcher build side: lazy insertion makes SPEC 6.3's `r` free.** Put each position into its key's
  candidate list only when the parse passes it. Then, at the moment `Best(i, i)` and the look-ahead `Best(i+1, i)`
  are computed, the lists hold exactly the positions before `i`. The "only positions before i" rule of the look-ahead
  needs no filter at all. With "a farther candidate wins only if strictly longer", the identity vector's stream
  (2 033 048 bytes) matched on the first run. A brute-force transcription of the spec's `Cand` / `Best` / parse
  (slow, 30 lines) in the test is the best guard for later optimisations.
- **2026-12-05 — The LZSS window can be the output itself.** Window position `q` after `k` bytes is output
  `k - ((0xFEE + k - q) mod 4096 or 4096)`, and a negative index is the 0x00 fill. No ring buffer is needed, and
  non-overlapping references become slice copies (Python decodes 3.5 MB in 0.7 s).
- **2026-12-05 — A feedback scrambler is vectorisable in the direction where the clear text is known.**
  `c = p xor (p_prev + n - K)`: scrambling builds the keystream with 256 `bytes.translate` calls (one per `n mod
  256` class) and one big-integer XOR (0.3 s for 10 MB in Python). Descrambling stays a loop.
- **2026-12-05 — Rebuild a tool's output files byte for byte to learn its free parameters.** `make_patch`'s
  merge gap ("runs closer than 16 bytes") was settled by rebuilding all ten release JSONs: gaps 15 and 16 match, 17
  does not. The same comparison caught the one formatting detail: the release files have no final newline.
- **2026-12-05 — A shared scratchpad is not a clean room.** The build side's session folder already held the spec
  side's files (same session id). Write only new, distinctly named files there, and never list-and-open. A test that
  needs data from a forbidden tree (`--sq6emm-dir`) should get the files copied into `tests/golden/` as data by the
  spec side, so that the build side does not have to name that folder at all.
- **2026-12-06 — Prove a pipeline swap by rebuilding old releases from git, not from release folders.** The release
  folders kept no `bicat.bin`. Each runtime was rebuilt from `git archive <commit> bicat apps/common` with the same
  toolchain. Match the folder to the patch by the `.dat`'s MD5; the folder name is the commit. The new pipeline then
  had to reproduce three things: the image MD5, the `.dat` MD5 and the patch JSON byte for byte. The GCC build is
  reproducible, so this works without any kept build output.
- **2026-12-06 — Hard-coded repo paths in build tools defeat worktrees.** `make_image.py` read
  `<work>/usb-debug-monitor/bicat/runtime/bicat.bin` whatever tree it ran in, so a worktree release would
  silently use the main checkout's runtime. Take defaults from the script's own location.
- **2026-12-06 — Swap a dependency through the names its caller uses, not through the replaced file.** `main.go`
  took four names from the untracked `patch.go` (`fwPatch`, `parsePatch`, `applyFirmwarePatch`, `md5hex`). A
  40-line adapter provides them on the new package, so `main.go` does not change. Compiling a scratch copy of the
  caller with the adapter, without opening `patch.go`, proved the swap.
- **2026-12-06 — Emulator: B-ICAT's microphone stream carries the SSIF `af` source, not `mic`.** PTT voice tests must inject
  the speech with `--source af`; with `--source mic` the transmitted voice decodes to noise.
- **2026-12-06 — B-ICAT drops old receive samples silently** (`ring_put` moves the read index; `audio_read` never returns
  OVERRUN then). Check `rx_overruns` in the stats block (`0x2083088c`), not the return code.
- **2026-12-06 — A DMR receiver needs timing tracking between syncs**: B-F bursts carry no sync; decision-directed
  re-timing (+-1 sample) plus a learned frame-to-frame drift keeps lock through slips and +-1000 ppm (host: 33 -> 92 of 92).
- **2026-12-06 — A freestanding memset compiled on the host at -O2 recurses into itself** (gcc turns the loop into a call to
  memset). Host builds of module sources need `-fno-tree-loop-distribute-patterns`, as the radio builds already have.
- **2026-12-06 — Recording the app's input through the 8 KB rec ring stalls the app** (48 KB/s at 24 kHz); a capture tool must
  drop, not wait.
- **2026-12-06 — Icom's start-up region table is the earliest safe hook, and it cannot grow in place.** E140's walker
  (Thumb `0x200052c8`) takes `{src, dst, len, fn}` entries between the two pointers at `0x200052e4`/`0x200052e8`; code
  follows the table at `0x2000533c`. Moving it into the zero fill between Icom's image end and the blob (`0x20369de0`)
  and re-pointing the two words costs no runtime space. Icom's own zero routine (`0x200052fc`) loops while `len != 0`
  in steps of 4: an entry whose length is not a multiple of 4 never ends. The builder asserts alignment.
- **2026-12-06 — One magic word gates every hook, but a single gate is not enough on its own.** With garbage RAM the
  gate keeps all 13 hooks on Icom's path until init, and init can clear `.bss` itself. A warm restart keeps the
  previous run's RAM, ready word included, so the hooks would run on stale state at once. Only a clear before any
  interrupt (image zeros, Icom's table entry) covers that case. `tests/ramtest` has a "warm restart" fill for it.
- **2026-12-06 — Unicorn reproduces the black screen in a second.** Running Icom's own walker, then the TX hook on
  dirty RAM, faults at `0x203735b4` in `bicat_tx_fill`, the radio's PC. A host test of Icom code plus our hooks is
  worth more than a 10-minute emulator boot for this bug class; keep the emulator gate for what the host cannot see.
- **2026-12-06 — A link-time rule needs the code's addresses, not only the sections.** gcc at `-O2` builds addresses
  with `movw`/`movt` and reaches `.bss` objects through one anchor (`__bss_start__` + offset). `check_ram_rule.py`
  reads literal-pool loads and `movw`/`movt` pairs from `objdump` and checks every ALLOC section; range ends such as
  `__bss_end__` are limits, not state.
- **2026-12-06 — The farm's USB does not answer in DC-only standby after a while.** About 35 s after reset (power key
  pulsed) USB enumerates and CI-V `18 01` powers on; after ~200 s of standby `INTENB0` is 0 and enumeration fails.
  Set the CDC link up early without `18 01` (emu_local's `enum` sends it) and it stays usable: after minutes of
  standby `18 01` over it answers `FB` and powers on (`tools/gate_randomram.sh`).

- **2026-12-06 — Boot key: Icom's main firmware finds "its" slot from the marker, not from where the loader loaded it.**
  `0x20104a40` compares `0x18BF0000` with the tag and sets `0x2038089d`; the SD updater targets the other slot by that
  flag, and the drawing code reads slot-resident data through XIP with `+0x5F0000` by the same flag. Any loader that
  boots a slot the marker does not name (a one-boot override) runs a main that writes updates into the slot it is
  running from and reads its XIP data from the other slot. Harmless for factory vs B-ICAT (same fixed region), not
  in general. Check what the next stage derives from state you override.
- **2026-12-06 — A POWER press from Icom's "off" is usually not a cold start.** Main enters RZ/A1H deep standby
  (`0x20078278`, wake on P8_7 / P3_9) or resets through the watchdog (`0x2007805c`) on power-off. A deep-standby wake
  re-runs the loader (DSFR flags set), a watchdog reset sets WRCSR.WOVF. A real "cold" test needs all three: WOVF
  clear, DSFR flags clear, the loader's wake byte clear; and the user procedure must remove all power.
- **2026-12-06 — Never let a normal boot wait on a timer you have not proven on the real chip.** The first boot-key
  draft waited 10 µs on the PMU cycle counter before even looking at the key; if Secure-state counting were off on the
  radio, every cold boot would have hung. Normal path: a plain loop and one pin read; the timer only starts once the
  key is down, and every wait also ends when the key is released.
- **2026-12-06 — Emulator: hold an input "at power-on" with `QEMU_EXTRA=-S` plus a second QMP socket.** usbhost owns
  the first QMP socket and the CPU starts at once, so a `pin` set after start is too late for the loader. `-S`, then
  `qom-set /machine/gpio pin 8.7=0` on `-qmp unix:inst/N/qmp2.sock`, then `cont`. Registers that are plain RAM in the
  model (DSFR at `0xFCFF1808`) can be preset with `-device loader,addr=...,data=...,data-len=2`. usbhost's `hist()`
  stops and continues the VM after 20 s: a GDB batch must loop `continue` until it is at the breakpoint it wants.
  QEMU's PMCCNTR runs at 1 GHz of virtual time, so a 2.5 s hold on the radio (400 MHz) is 1 s in the emulator.
- **2026-12-06 — Icom's flash window faults while Icom writes flash (backup).** Entering SPI mode (705E140
  `FUN_200692f8`) remaps `0x18000000-0x1BFFFFFF` to AP = 00 (no access) with IRQs off before it sets CMNCR.MD; leaving
  clears MD first and restores the read-only mapping last. A memory-mapped flash read from another task must check
  both (L1 entry AP = 11 and MD = 0) with IRQs off and copy in the same critical section. Icom's attribute words
  (`0x20380be8`/`bfc`) are built on demand by `FUN_20124c54` and read 0 until the first flash write: compare the
  descriptor's AP bits, not those words.
- **2026-12-06 — Icom's RIIC0 EEPROM driver has no lock (backup).** `FUN_2005bbc4` (read) and `FUN_2005bb18` (write)
  share one state block (`0x20399f24`) and only wait for BBSY. Do not call them from another task. Icom's main loop
  serves a request block at `0x20399f78` (`FUN_2005e8cc`, state 1 = read through the bit-bang path `FUN_2005e3d8`):
  posting there runs the read in Icom's own task, serialised with its writes. Same RAM addresses in J140 (Curium
  lists both), different code addresses.
- **2026-12-06 — B-ICAT's "mkdir" was Icom's set-attributes request (backup).** `sd_mkdir` was bound to
  `FUN_201f28f0`, which is FS request **0x0E**: it writes an existing entry's attributes from a 0x34-byte block. It
  returns 0 on an existing folder and -5 on a missing one, so `LOGS\` and `BACKUP\` were never created. Icom's own folder
  set-up (`FUN_200669c4` -> `FUN_200664b8`) uses **request 1**, `FUN_201f2450(path, 0, zeroed ctx36)`. Found with GDB on
  the emulator. Breakpoints after each `fs_wait` in `sd_append` / `mkdir_icom` printed the results, and then the
  `blx` target was redirected live to request 1 (it returned 0 and `BACKUP\` appeared; the rebuilt runtime then made both folder levels by itself). Read the
  request type (`mov r5, #n` before `bl 0x201f239c`) of every FS wrapper you bind; the names in our notes were
  guesses. Two more on the same path: an open in a missing folder returns -5 through `fs_wait` (Icom's own wrapper maps
  -5 to -8), so `sd_create`'s `r == -8` test never fired; and its retry used `0x8401` (no O_CREAT). A path that has
  never run is not a feature: test the folder-missing case on a fresh card.
- **2026-12-06 — The bind table holds at most 32 entries.** `ctl.bind_bad` is one bit per entry (`1u << i`); entry 33
  would silently wrap. `gen_bind.py` now asserts it. The table is full after API 29: the next binding needs a second
  mask or a group-level check.
- **2026-12-06 — Building a cold ARM file Thumb is the cheapest gap space.** `builtin.c` (pop-ups) went from 5 692 to
  4 660 bytes with `-mthumb`, no source change; calls into it from ARM files become BLX through the linker. That paid
  for the whole API 29 service (649 bytes) with room to spare.
- **2026-12-06 — A relocated constant can hide in `buf + (CONST - off)` (mkapp_own).** GCC folded
  `((uint8_t *)bufa)[0xBF0000 - off + i]` into the literal `bufa + 0xBF0000`, which mkapp_own refuses (points past the
  app). An empty `asm("" : "+r"(k))` on the index keeps the sum at run time.
- **2026-12-06 — The emulator cannot read the IC-705 settings EEPROM the way Icom does (backup).** Icom's main read
  path (`FUN_2005e3d8`) bit-bangs I2C on the RIIC0 pins in GPIO mode (SDA from PPR1 bit 1). The emulator attaches the
  at24c models only to the RIIC0 peripheral, so the bit-bang reads all 0x00 while the at24c files hold the settings.
  Anything that reads the EEPROM through Icom's normal path can be proven only on the radio, not in the emulator; a
  blank result must be detected, not trusted (BACKUP reports FLASH_ONLY).
- **2026-12-06 — `icap_ticks()` is the 48 kHz audio clock; in the emulator under load it ran ~25x slower than wall
  time** (a backup of 224 s host time reported 9.6 s). Time emulator runs from the host clock; the radio's ticks are real ms.
- **2026-12-06 — A failed write that fills the card breaks Icom's own features (backup).** After BACKUP's card-full test
  left an 8 MiB partial FLASH.BIN, Icom's GPS logger stopped with its own "SD card full" pop-up. Without a delete
  service the app now truncates its partial files (open for write, close) before writing the FAILED manifest. Clear
  every field of a run's result at its start, or a failed run's manifest shows the previous run's hashes.
- **2026-12-06 — Icom's free space is a cached copy that only Icom's mount refreshes (cardfull).** `FUN_20065240(0)`
  (FS request 0x17, the mounted drives) stores free / total 512-byte blocks at `0x203802fc` / `0x20380300`; the QSO
  recorder (`0x200ba73c`, "< 2 blocks"), the file writer `FUN_20067860` and SD Card Info read that copy, and Icom
  refreshes it only at mount, format and one message of its own. Anything else that writes leaves Icom's copy too
  high, so Icom's pre-checks pass and its writers fail half-way with their own pop-up. Calling the same function
  after our writes keeps both views true; it costs one FS request (the FAT layer keeps the count, no FAT scan).
- **2026-12-06 — A full bind table: give up a reference-only entry, not a check (cardfull).** `svcThreadCreate` was
  hashed but never called; its slot now binds `FUN_20065240`. When a binding's data address comes from the function's
  literal pool, check that literal at run time too (`0x20064b28 == 0x203802bc`): the hash covers only 32 bytes.
- **2026-12-06 — "Never write into the reserve" must still let a file be rewritten in its own space (cardfull).**
  ICAP decoders rewrite their capture files every period and settings forms rewrite their file; a guard that refuses
  every write on a full card makes a settings save truncate the file and then refuse the rewrite, losing it. A
  truncate-open of an existing file gets a per-handle credit of its old clusters (in bytes: per-write block rounding
  undercounts a file written in uneven chunks). Credit must be per handle: a global one is taken by whichever file
  writes next (the decode log ate the capture file's credit in the host test).
- **2026-12-06 — Card full is a pause, not a fault (cardfull).** `bicat_logs_append` counted any append failure as a
  broken LOGS folder and after three moved the logs to the Apps folder for the session; FRANKEN's heard list fell
  back to LOG.CSV and then disabled itself. A distinct code (`SD_E_FULL` / `ICAP_E_FULL` -13) keeps the fallbacks for
  real folder faults. Use hysteresis (256 KiB above the reserve) before resuming, or logging flaps at the boundary.
- **2026-12-06 — Unicorn runs the runtime against a Python file system in under a second (cardfull).** Hooking the
  bind addresses (FS wrappers, `fs_wait`, `FUN_20065240`) and answering in Python tests every write path of the real
  `bicat.bin` (ARM and Thumb) on a nearly full card: `tests/cardfull`. Set CPSR to SYS mode before SP/LR (they are
  banked), and take Thumb entry points from `readelf -s` (bit 0), not `nm`.
- **2026-12-06 — mksdimg's `--cluster-kb 32` does not take on a 128 MiB image (cardfull).** pyfatfs picked 512-byte
  clusters there (only the size rows the patch replaces change). Read the boot sector before trusting a cluster-size
  argument; the guard's one-cluster slack per write covers both.
- **2026-12-07 — "Zeroed at boot" is not "ours" (digifix).** The decoder lines sat at `0x20830a40-0x20830e40` for a week
  and passed the RAM rule, because Icom's zero fill covers that range. It is the CPU's exception-mode stacks (Icom's reset
  code: UND top `0x20830e40`, ABT `0x20830d40`, FIQ/IRQ `0x20830c40`, SYS `0x20830b40`), the 1 KB right above Icom's old
  malloc pool end `0x20830a40` where our carve stops. A carve's end is the end of the pool that was cut, not the end of
  the zero fill: read the pool literal (`0x202d3b44`), not the table. `check_ram_rule.py` now reads the stacks from the
  reset code every build and keeps the fixed buffers in one list (`FIXED`) with sizes and owner areas.
- **2026-12-07 — Code constants alone cannot police fixed buffers (digifix).** objdump shows a buffer's base address, not
  its size, and the compiler often builds an address from a neighbour (`0x2082c400` never appears as a literal; the
  console shows up as its end `0x2082e8c4`). An address at a buffer's exact end is also the base of whatever comes next,
  so accepting "end bounds" in general let an undeclared buffer at `0x2082c200` pass as "end of the overlay". Declare
  each buffer with its size and accept an end address only for buffers known to be used as a loop limit (`END_REFS`).
- **2026-12-07 — Free carve space hides in rounding (digifix).** The overlay is 480 x 120 x 2 = 115,200 B, so it ends at
  `0x2082c200`, not at the speaker ring's `0x2082c400`: 512 B nobody had listed. Compute each buffer's end from its
  dimensions before declaring the carve full.
- **2026-12-07 — The session scratchpad is shared, generic names collide (digifix).** `scratchpad/img` and `old` already
  held another agent's files and were overwritten by `make_image_own.py`. Use per-task names (`digifix_img`) from the
  first command, and check `ls` before writing into a scratch folder.
- **2026-12-07 — A modem's frame layout can be read off a phase dump (FreeDV 1600 rewrite).** Golden TX data that
  gives every carrier's phase quadrant after every symbol fixes the whole frame: difference the quadrants, correlate
  each (symbol, carrier, bit) with each payload bit under the four 2-bit maps, and solve the left-over positions over
  GF(2) against the payload bits. The solve returned the Golay word (bits 0-7 and 11-14, text bit included) and its
  parity positions at once; the one payload bit that matched only 56 % was the text channel.
- **2026-12-07 — A checker that aligns frames with one fixed offset punishes a receiver that drops a frame mid-file**
  (every later frame is off by one) **and one that locks earlier than the reference** (offset < 0 not searched). Never
  drop a frame in the middle; end the sync instead. When a golden set's "truth" is the current decoder's own output,
  ask for the error-free decode of the clean file as truth (FreeDV ref_*: done in rewrite/codec2's check.py).
- **2026-12-07 — Simulate the ideal detector before chasing the last 0.1 % of BER.** At -2 dB (Es/N0 2.8 dB) ideal DQPSK
  gives 17.1 %, four-symbol differential detection 17.4 %, coherent detection 16.9 %: nothing to gain there, while
  the four-symbol detector gains ~1 dB at 2 dB and above. Switch detectors on the receiver's own SNR estimate.
- **2026-12-07 — Read the printed equation literally.** Codec 2's voicing SNR (Rowe eq. 24) is a *sum* of per-band
  ratios; computed as a ratio of sums it called 40 % of the frames unvoiced (60 % agreement with the reference,
  90 % once implemented as printed).
- **2026-12-07 — Quantiser grids from encoder decisions: use the cell thresholds, not the cell medians.** The medians
  of "own measurement given the reference's index" are pulled towards where the data is; the best-separating
  threshold between two neighbouring cells sits at the midpoint of the levels and gives the grid directly (Codec 2
  1300 LSP 10: medians said 3400 / 3600 Hz, thresholds 3300 / 3500).
- **2026-12-07 — Rebuild every host tool after changing a shared header before comparing outputs** (a "module decode
  differs" scare was a stale c2test binary built before the decoder's gain changed).

- **2026-12-07 — A convolutional code with a zero tail can be inverted by hand to read a protocol's source encoding
  off TX vectors (JT4 / PI4).** Strip the sync bit, undo the interleaver, then each new input bit = first code bit XOR
  parity(old register AND polynomial 1) (the polynomial's lowest bit is 1); a wrong interleaver guess shows at once as
  a non-zero tail. That gave the JT4 call / locator / report / free-text bit layout that the K1JT paper leaves to its
  Fortran source, without opening any source. It also showed two things no document says: the radio's JT4 sync
  vector is the User Guide's listing shifted by one symbol, and report messages (-NN, R-NN) go with the sync inverted
  (receiver: try both polarities).
- **2026-12-07 — Pick a decoder's fine parameters by the raw sync sum, gate it by the normalised one (JT4).** The sync
  metric divided by the total energy saturates near 1 on strong signals, so a 1 Hz offset looked as good as the right
  one and the SNR report came out 8 dB low on the clean files; the raw (energy) sum keeps its peak.
- **2026-12-07 — A sequential decoder offset two tones above a sync-bit 4-FSK signal decodes the all-zero message
  (PI4 "00000000" next to every strong decode).** The data-1 symbols read as data 0, the others are noise, and the
  all-zero codeword fits. Refuse all-zero data, and skip candidates one to three tone spacings from a decode.
- **2026-12-07 — 4-bit block-floating capture (Max step 0.335 sigma per 64-sample block) costs nothing measurable on
  noise-limited weak-signal audio** (JT4 55 s in 220 KB, golden scorecard unchanged; 2-bit loses ~0.5 dB of SNR report,
  decodes unchanged). Keeps the 248 KB heap free of card capture files.
- **2026-12-07 — B-BIT wave 2: decode the golden TX stream with the published code before writing a transmitter.**
  A few lines of Python that run the spec's code backwards over `tx_expected.json` (deinterleave, Viterbi, Walsh
  transform) settled every open point in minutes: bit order, polarity, Gray direction, preamble / tail lengths. The
  MFSK16 spec's C.13 table (tone 4 = weight 0110) is the inverse of what the modems send (tone = Gray code of the bits);
  only tones 0-3 agree both ways, so a check on low tones alone passes the wrong mapping.
- **2026-12-07 — Olivia sync figure: |peak| / sum |v| is fooled by impulses.** One huge soft value makes every Walsh
  coefficient equal to it, so the "fit" goes to 1 on noise_impulses. |peak| / sqrt(N sum v^2) (the normalised
  correlation) is 1 for a clean row and 1/sqrt(N) for a single spike.
- **2026-12-07 — Noise-relative thresholds: keep rejected candidates out of the statistics.** Carrier blocks scored 0
  pulled the mean to ~0 and every threshold with it (32/1000 printed 28 characters on noise_carriers); with all
  candidates rejected the mean never got a value at all. Also: a strong signal's neighbours lift the statistics, so the
  thresholds need absolute caps or a clean signal is acquired late.
- **2026-12-07 — Squelch a decoded bit at the time it was on the air, not when it leaves the decoder.** THOR / MFSK bits
  come out 3 L + depth / 2 = 54 symbols after they were sent; gating them with the squelch of "now" printed junk from
  the preamble region and cut the last characters. Also: the Viterbi path's agreement with the hard decisions is about
  0.75 on noise (the decoder picks the agreeing path), useless as a squelch; how far the strongest tone stands out is
  not.
- **2026-12-07 — IFK+ (DominoEX / THOR) needs only the fraction of the tone grid.** A comb search that also picks whole
  tones jumped by one tone between symbols and turned single nibbles into off-by-one errors; IFK+ differences do not
  care which tone is "0" as long as the grid covers the signal (+-4 extra tones).
- **2026-12-07 — -O2 inlines whole modems into the main loop.** BBIT2 went from 47.6 to 70.2 KB of text with wave 2 at
  -O2 (`audio_poll` 15.6 KB, `app_main` 17 KB); -Os gave 53.6 KB, and `__attribute__((optimize("O2")))` on the six inner
  loops keeps their speed. -Os then calls `memset` for local array initialisers: the app needs its own.
- **2026-12-07 — The 2009 DominoEX varicode table lists 0,8,10 for both ':' and '<'.** Look for duplicates in any
  transcribed code table (a `set()` of the codes); the free code of that run (0,10,8) is the likely intent.

- **2026-12-07 — Q65: a code's tables can be measured from a handful of codewords when its structure is known
  (q65).** The User Guide says "(65,15) code, six-bit symbols, CRC-12 punctured, RA". For an accumulator code, the XOR
  of consecutive parity symbols must be one information symbol times a fixed weight. XOR is GF(2^m) addition in every
  field, so the test also picks the field: only x^6 + x + 1 explained 44 of 50 steps on 16 golden codewords; the 6
  unexplained steps grouped into two constant-ratio families = the two punctured CRC symbols, whose values (up to a
  weight) then made the CRC search a 1-in-73 728 hit (reflected 0xF01). 16 codewords over-determine every step, and
  the encoder was bit-exact on the first run. `apps/q65/test/derive_code.py`.
- **2026-12-07 — Fit the whole sync peak, don't take its top point (q65).** At 60A -27 dB the sync energy versus time
  was flat within 4 % over a quarter symbol; the largest sample sat 0.2 symbol off and BP failed, while the true timing
  decoded in 2 iterations. Correlating 9 samples with the expected shape ((1 - |dt|)^2 in time, sinc^2 in frequency)
  fixed it and cost fewer evaluations than the greedy search.
- **2026-12-07 — A strong in-band carrier breaks two things a noise-only test never shows (q65).** (1) The coarse
  sync score "sync rows minus bin mean" does not cancel it: the carrier x noise cross term makes the bin fluctuate by
  sqrt(2 C N), so it needs its own spread; but giving every bin that spread flattens real sync peaks (their bin mean
  holds their own sync energy) and cost 0.3 dB. Apply it only to stationary bins: (mean sqrt E)^2 / mean E is ~1 for a
  carrier, pi/4 for noise, far less for a tone that is on in 22 of 85 symbols. (2) Rectangular symbol windows leak a
  carrier between bins into all 64 tone bins, so whitening per bin is not enough; detect the carrier (strong,
  stationary, the largest within +-12 bins: its sidelobes are stationary too and filled the list first) and subtract
  it per two-symbol block before searching again. -23 dB 30A with a +10 dB carrier: 5/40 -> 40/40.
- **2026-12-07 — Monte Carlo comparisons need matched seeds (q65).** The same seed with a different SNR list gives
  different signals at each SNR; a "loss" of 5/60 between two runs was the RNG. Bisect variants on identical calls.
- **2026-12-07 — The worktree has no `build/E140` stock flash: `emu_local.py up --release` fails there (mkflash).**
  Run the farm driver from the main checkout (`<work>/usb-debug-monitor/tools/emu_local.py`); the random-RAM
  gate works from either. For a random-RAM functional run use the gate's mechanism:
  `QEMU_EXTRA="-device loader,file=RAM.bin,addr=0x20000000,force-raw=on" emu_local.py up|card ...`.

- **2026-12-07 - A code nobody published can be measured from a few dozen codewords (JS8 LDPC (174,87)).** With
  CRC-checked codewords from the golden TX tones and the golden audio (32) plus clean on-air frames, a meet-in-the-middle
  search for weight <= 7 vectors orthogonal to all of them (three-column XOR table, look up the other three / four
  columns; `apps/js8_test/measure/dual.c`, 13 s) gave exactly 87 checks at rank 49 already: every bit in exactly 3
  checks, rank 87, invertible on the parity half. Spurious low-weight vectors come from bits that never vary (type MSB,
  CRC LSB): drop them and treat those bits as known zeros. Validate with held-out frames: parity predicted exactly
  (87 bits) for every clean on-air frame, and the TX golden passed bit-exact on the first run.
- **2026-12-07 - Brute-force a CRC on XOR differences of frames, not on frames.** Differences cancel init and xorout, so
  one loop over (polynomial, zero padding, reflection) finds the linear part; the constant is then one XOR. JS8's
  CRC-12 came out as polynomial word 0xc06, one padding zero, XOR 0x02a: its low bit is always 0 (an 11-bit check in
  practice), which matters for the false-decode rate of OSD.
- **2026-12-07 - A prefix code solves uniquely from a dozen known texts.** Backtracking over the 13 golden data frames
  (header 2 bits, codes, a 0 end mark, then 1s) gave one solution for 38 characters; on-air Huffman frames then read
  as real text ("ME MICHEL QTH", "BONNE FETES DE F"), which confirms it. Characters that never occur stay unknown.
- **2026-12-07 - Public SDRs are a clean source of on-air test data.** `kiwirecorder.py` (KiwiSDR client) on four public
  receivers (3.578 / 7.078 / 10.130 / 14.078 MHz USB) gave hundreds of real JS8 frames in 30 minutes: an independent
  check of the decoder, the frame formats and the command numbers. The KiwiSDR WAV header says 11999 Hz: treat 12 kHz.
- **2026-12-07 - The average-spectrum noise floor must be wider than the signal.** A 30 % quantile over 32-bin (100 Hz)
  segments sat on the signal itself for 80 / 160 Hz wide JS8 Fast / Turbo frames, and the comb (signal / floor) then
  peaked 20-30 Hz below the true frequency, outside the sync search. Segments of at least 4 signal widths fixed all
  clean-file misses. Also clamp the floor of noise-free input (40 dB under the peak), else window side lobes win.
- **2026-12-07 - check.py js8 crashes when the candidate reports an SNR and the current decoder did not** (`d['snr']`
  KeyError in check_frames). Write the estimate under another key (`snr_est`) until the checker is fixed (lead).

- **2026-12-08 - A shell redirect after a `#` is a comment (mkrelease.sh since 9012209).** The image step read
  `(cd bicat && python3 ../tools/make_image_own.py build/E140_bicat)   # own pipeline ... > /tmp/mkrel_img.log 2>&1`,
  so the log was never written and the "re-decode check: identical" grep passed on whatever an older run had left in
  /tmp. Put comments on their own line above a command whose output is checked, and `rm -f` the log first.
- **2026-12-08 - Turning a bootstrap change on by default touches every tool that compares the boot block.** Besides
  the builders: the random-RAM gate asserted Icom's block (it now installs the file's block, frozen key or Icom's
  only), and the dump checkers (`verify_ic704_dump.py`, `verify_backup.py`) would have called a good dump of a
  keyed radio "NOT TRUSTWORTHY" (567 bytes differ). Both now accept the frozen block and say which. Still comparing
  stock only (untracked, main checkout, other session): `tools/grab_ic704.py`, `tools/restore_slot_a.py`.
- **2026-12-08 - Worktrees under <work>/wt break `dirname(repo)` paths.** `tools/mkcard.py` finds sq6emm's
  apps at `dirname(ROOT)/icap-sdk` and `verify_ic704_dump.py` the decoder at `parents[1]/ic705-...-firmware`: from a
  worktree both point into `<work>/wt/`. Fix used: symlink `<work>/wt/icap-sdk ->
  ../icap-sdk` (mkrelease.sh then builds the full card); for the decoder, `PYTHONPATH=<that folder>`.
- **2026-12-08 - On the farm, Icom's touch UI needs held touches and a verified walk.** The guest runs at ~0.1x real
  time, so usbhost's 0.6 s `tap` is ~60 ms of radio time: many taps were never seen, and the fixed-wait menu walk of
  the laptop rig drifted (it ended on "Unmount OK?"). Hold 2 s (`touch X Y;wait 2;untouch`; 1 s on scroll arrows);
  the final YES of the firmware update is a long press that needs ~40 s wall here (7 s on the laptop; 7 and 12 s did
  nothing). Identify screens before acting: comparing only the bright text (> 200 grey, 240 x 136) with the reference
  screens in docs/fwupdate/ gives < 0.1 % differing pixels for the right screen and > 0.35 % for any other, and
  ignores the blue selection bar (a plain grey difference scored 27 for the right screen with a row selected).
  `tools/emu_fwupdate_farm.py` does this and can `--attach` to a running instance to recover.
- **2026-12-08 - `pkill -f PATTERN` from a Bash tool call can kill that call's own shell** (its command line holds the
  pattern): exit 144 and nothing after it ran. Use `pgrep -f` and kill the listed PID, or a pattern that cannot
  match the shell (`[e]mu_fwupdate_farm`).
- **2026-12-08 — Browser installer: port the patcher to JavaScript rather than compile Go to WebAssembly.** The Go
  package as `GOOS=js GOARCH=wasm` is 4.06 MB (1.11 MB gzip) plus a version-locked `wasm_exec.js`; the JS port is
  28 KB, loads as a plain `<script>` from a double-clicked `file://` page, and is the same file node runs for the
  golden vectors (41/41 first try, because it follows the Go code function by function). docs/INSTALLER.md.
- **2026-12-08 — `JSON.parse` cannot check a patch file.** It turns `3.0` / `3e0` into 3 and has no hook to refuse
  them; the patch format needs JSON integers only. A 100-line strict parser that keeps each number's text passes the
  shared 64-case bad-patch table. Also: null-prototype objects, or a `"__proto__"` key changes the object.
- **2026-12-08 — `file://` pages cannot `fetch()` their neighbours** (Chromium blocks it), so a page that must work
  from a downloaded release folder gets its data through `<script src="release.js">` (patch JSON embedded as text),
  and a long computation yields from a generator instead of using a Web Worker.
- **2026-12-08 — Name the browser's output `705EBICT.dat`, not `705E140.dat`:** Icom's updater lists any `.dat` in
  `\IC-705\` (emulator, docs/FIRMWARE_UPDATE_EMU.md), the SD-card writer already uses that 8.3 name, and a patched
  file named like the official one gets mixed up with it on the user's disk.


- **2026-12-08 - On B-ICAT's decoder panel the only grant that needs no touch is the CQ grant (`@QTXC`), and that is
  enough for automation.** It needs CQ armed by the owner and keeps the half (even / odd period) of its first grant,
  so FT8 / JT4 automation sends every step on a CQ grant: arming CQ is the consent, and the automation stays in that
  half. No runtime change (424 B free) was needed.

- **2026-12-08 - `c & 0xdf` upper-cases letters but breaks digits** ('4' & 0xdf = 0x14): AUTOSET matched the
  starting app's name that way, so FT4 / JS8 / Q65 / JT4 all fell back to FT8 and it edited FT8.CFG (found on the
  emulator; the form's title said "FT8 AUTO SEQUENCE" after SET in FT4). Upper-case only `a`-`z`.
- **2026-12-08 - Farm WAV injection drifts against the radio's clock under load** (16 instances busy: the scripted
  FT4 band WAV stayed slot-aligned only for its first slot). Prove QSOs with a reactive responder instead: watch
  B-ICAT's statistics block `tx` flag (0x208308c8), then play one guest-clock-synced slot per reply
  (scratchpad ft4resp.py pattern). With it a full FT4 QSO, cooldown and watch-list run passed first time.

- **2026-12-08 - GCC tail-calls across ARM / Thumb inside one file, and that needs a linker veneer.** Marking cold
  functions `__attribute__((target("thumb")))` (or `#pragma GCC target("thumb")` around a header) in an ARM app is a
  cheap way to win KBs, but GCC still emits `b func` sibling calls between a Thumb and an ARM static function; the
  linker then adds `__x_from_thumb` / `_from_arm` veneers with absolute addresses the B-ICAT loader never rebases
  (`mkapp_own.py` refuses them). Build mixed apps with `-fno-optimize-sibling-calls` (FT8 / FT4 / Q65 / JT4 / JS8 /
  AUTOSET now do); plain BL calls become BLX and need nothing.
- **2026-12-08 - A shared helper header compiled into five apps costs five times its size: measure it in the
  tightest app first.** autoseq.h came out at 8.2 KB of Thumb in FT4 (2 KB of room). Turning a field-by-field ADIF
  macro into one function and a key table instead of eleven parse lines saved ~1 KB; cold headers (message packing,
  ABOUT + QR) to Thumb and the QR scratch (3.3 KB) from the bss to the 20 KB stack (`QR_STACK`) paid for the rest.
- **2026-12-08 - N0CALL is not a standard call for 77-bit FT messages** (the suffix has four letters): the FT8 / FT4
  packers refuse `K1ABC N0CALL EM73`, so an emulator QSO test with the tour card's `mycall=N0CALL` never transmits.
  Use a standard test call (N0BIC) for FT tests.
- **2026-12-08 - "Order heard" is not "first in the WAV": our FT decoders list a slot's decodes in candidate-score
  order, which is mostly strongest first.** A test that expects the first CQ to be picked must make it the stronger one.


- **2026-12-09 - A big-stack app's window is 96 KB, not 80 KB.** `loader.c` gives an app whose stack (> 16 KB) comes
  off the heap ICAP's stack area as well (window `0x20831000-0x20849000`, 98,304 B; `mkapp_own.py` WINDOW_BIG).
  bbit.md and SIZE_AND_STORAGE.md said "of the 80 KB window" for BBIT2 (20 KB stack). Read the limit from the loader
  (or from mkapp's "of N B" line), not from an earlier note.
- **2026-12-09 - `#pragma GCC target("thumb")` does not reach a function GCC inlines into an ARM caller.** BBIT2's
  `bbit_main` (Thumb) was called once from the thin ARM `app_main`, so -Os inlined it, and the whole UI (11.6 KB)
  came out as ARM inside `app_main`. Mark the Thumb body `noinline`; check with `nm --size-sort` that the ARM entry
  is a few bytes.
- **2026-12-09 - Every string copy into a fixed buffer needs a bound, also "short" status texts.** BBIT2's
  `refuse()` copied a 53-character BAND message into `refusal[48]`; on the emulator the statistics counter next to it
  read `CQ 1095522080`, and a later 76-character cooldown text corrupted enough state that the app's screen vanished
  with B-ICAT still reporting the app running and no fault. A message grows when someone adds a word; the buffer
  does not. Use a bounded copy (`as__cpy`) for every message buffer.
- **2026-12-09 - Decoders garble the first character of a transmission.** On the emulator the answer to our CQ came
  out as `oN0BIC DE K1ABC` and `u0BIC DE K1ABC`: an exact match on our call missed both. "Our call heard" now takes the
  word's last len(call) characters with one character wrong; the RST after `UR` is looked for in the next three words
  (`UR 57V 579`, `UR 5 d9 579`).
- **2026-12-09 - A waterfall "busy" map built from the maximum of single FFT lines marks all noise as busy** (a noise
  bin's log power spreads about 1.85 log2 units, so its maximum over a minute sits ~12 dB over the mean). FREE averages
  each bin over 2 s (31 lines, spread about 1 dB) and keeps the loudest 2-s row of the last 40 s.
- **2026-12-09 - Two touches less than a second apart: B-ICAT kept only the first** (emulator, `tap` then `tap`: MORE
  opened page 2, BAND never opened). Proof scripts wait 1-2 s between touches.
- **2026-12-09 - B-ICAT's virtual files and Icom's file system flush late:** an ADIF record written and closed by the
  app was not in the card image when the instance was killed; after EXIT and CI-V `18 00` (power off) and a minute,
  every file was there. Power the radio off before `down` when the proof needs the card's files.
- **2026-12-09 - The farm's DR_AF recording: R (transmitter) stayed silent on instance 17; L (the speaker monitor of
  the transmission) decodes.** Decode TX back from L (`txdec.py ... 0`).
- **2026-12-09 - B-ICAT's form keyboard has only `A-Z 0-9 / - . space`** (screen.c `keyrows`, and the CI-V keyboard
  path filters to the same set): FT free text needs `+ ? `, JS8 `@ALLCALL`. AUTOSET's user slots therefore have their
  own editor. To get a touch on a form row back without a form change: make the row an OPT with two identical entries
  ("TEXT|TEXT"); a touch flips the value 0 <-> 1, the app sees the change, puts the value back and opens its page
  (the ABOUT row trick, reused).
- **2026-12-09 - A static function called with a constant argument is cloned without the other branch:** FT8.APP's
  `ftx_pack(m, a, FTX_RULES_STRICT)` was `ftx_pack.part.0.constprop.0` (876 B) with the whole ANY path gone; one call
  with `FTX_RULES_ANY` brought it back (+1.9 KB, over FT8's 81,920 B window). A small dedicated packer for just the
  slot messages (`ftx_pack_slot`: CQ modifier + type 0.0 free text, ~0.3 KB) gives the same bits (host-checked against
  the ANY rules for every slot). Before adding a call with another constant, check `nm` for `.constprop`.
- **2026-12-09 - Per-function `static int16_t ab[256]` audio blocks add up:** FT4 / Q65 had two, JS8 three, FT8 and
  JT4 a read and a write block. Merged into one file-scope block each (the readers never nest; `transmit` calls
  `pump()` only between full blocks): 512-1,024 B of bss per app, which paid for the user slots.
- **2026-12-09 - Freestanding `-Os` turns a struct assignment into a `memcpy` call** (BBIT2: `SF0 = SF` linked against a
  missing `memcpy`), like local array initialisers into `memset`. Give the app its own `memcpy` next to `memset`, or
  avoid the copy (BBIT2 now re-reads the file instead of keeping a 1.5 KB undo copy).
- **2026-12-09 - UI code is the expensive part of an automation feature:** BBIT2's QSO scripts (state machine,
  parser, writer: ~4 KB) came with ~10 KB of screen, editor and strip code. A 1.3 KB starter text became a 0.3 KB seed
  table written out by the file writer the editor needs anyway; check `nm --size-sort` against the previous build to
  see where the bytes went (here `handle` stopped being inlined into `bbit_main`, which hid the growth at first).
- **2026-12-09 - A "send once" request across an app restart must not survive the restart that uses it:** AUTOSET
  writes `AUTOSEND.TXT`, the app takes the message only if it could empty the file first; if the card refuses the
  write (full), the message is dropped rather than risk sending it at every start.
- **2026-12-09 - B-ICAT's form redraws only after an input event or when the form pointer changes** (screen.c
  `drawn_for`; `struct bicat_form.redraw` is not read): an app that sets `status` after SAVE, or draws its own page over
  the form (ABOUT, AUTOSET's slot editor), is not shown until the next touch, so a refusal reason looks like nothing
  happened. AUTOSET keeps two `bicat_form` structs and copies the state into the other one when it needs a redraw.
  The status line shares the title bar: about 32 characters fit next to a long title.
- **2026-12-09 - PSK31 noise prints in lower case and sticks to the next word:** the answer to our CQ decoded as
  `ooN0BIC DE J1ABC K1ABC KN` on the emulator. Dropping leading lower-case letters glued to an upper-case word, and
  taking the LAST call of a row after `DE` (the first copy is the one the receiver garbles while it syncs), let the
  script read it; a test that the whole word must be a call is too strict for text that comes out of a decoder.
- **2026-12-09 - A PSK receiver's phase quality does not show IMD:** BBIT2 2.4's RSQ "Q" was to come from the PSK
  receiver's phase figure (DCD). On the host bench a PSK31 transmitter hard-clipped at 10 % of its peak still read
  99.7 at +20 dB: the matched filter takes the sidebars off before the phase is judged. The sidebars are only visible
  in the spectrum, so Q now comes from the waterfall (power just outside the signal's width against the power inside:
  clean -25 to -33 dB, clipped at 70 / 50 / 20 % -24 / -20 / -15 dB). Measure a quality figure against the defect it
  is meant to show before mapping it to a report.
- **2026-12-09 - The waterfall's log2 line is a free power spectrum:** wf.h's `wf__log2` is the bit-pattern
  (Mitchell) log; writing the float back from the same bits inverts it exactly, so an app gets linear bin powers with
  no `exp`. By Parseval the sum of a signal's Hann bins and the noise per bin carry the same window gain: SNR in
  2.5 kHz = signal / (noise per bin x 160), no correction factor; the bench read the true SNR within 0.1 dB (PSK31,
  -15 to +20 dB). Host tests must build their synthetic lines with the same Mitchell log, not `log2f` (a 0.2 dB
  mismatch made one check fail).
- **2026-12-09 - Keyed modes spill into the noise bins next to them:** CW, RTTY and the MFSK family read 1.5-3 dB low
  at +20 dB with the noise taken 2 bins beside the signal (keying sidebands). Six bins of margin cut it to 1-1.5 dB;
  PSK needs only its IMD range (2 + width / 62.5 bins).
- **2026-12-09 - Calibrate a report against the error rate, not against intuition:** each mode's readability
  thresholds are the decoder quality figure at which the bench (own transmitter + white noise -> own receiver, the
  app's measurement code) measured 5 / 20 / 60 / 80 % character errors (RSQ's R5 / R4 / R3 / R2). The figures differ a
  lot between modes (PSK DCD 65 for R5, Olivia's sync 98, QPSK 94), so one table for all would have been wrong.
- **2026-12-09 - QPSK31 found losing its decode at +7 Hz offset when strong:** `loop.py --modes QPSK31 --snr
  0,2,4,10 --off 7`: 0 % errors at 0 dB, 100 % at +2, +4, +10 dB (QPSK63 fine; QPSK31 at 0 Hz offset fine). Seen while
  calibrating the report; psk.h not changed in this branch (an existing receiver issue to look at). **Fixed
  2026-12-10**, see the next entries and `apps/bbit2/test/t_pskoff.c`.
- **2026-12-09 - A received word left pending across our own transmission glues onto their next over:** BBIT2 builds
  received words character by character and ends a word at the next space or newline. Their last word (`KN`, `SK`) is
  often followed by nothing, so it stayed in the buffer through our transmission, and their next over's first word
  became `KNN0BIC`: not our call, so the Hunt script ignored their `73 SK` and repeated its report after the wait
  (emulator, 2.4 proof run 1). It went unseen in 2.3 because the leftover there was a single `K`, and `bb_mycall`
  forgives one stray character in front. Fix: `word_end()` when our transmission starts (their last word counts at
  that moment). The host test of the state machine passes whole words and could not see it; an app-level glue bug
  needs the emulator (or a host test that feeds characters through the app's own word builder).
- **2026-12-09 - Read an emulator's SD card only after the radio has closed its files:** after `down` the card held the
  ADIF records and daily-log lines up to a few seconds before the stop; the last QSO (and in one run all of the last
  22 guest seconds) was missing even after 90 s of wall-clock idling. Leaving the app (EXIT) and powering the radio
  off by CI-V `18 00` before `down` put everything on the card. Also: an app started while the fake DSP plays its idle
  1 kHz test tone makes the CW receiver learn the carrier as one long dash (5 WPM) and then miss 20 WPM CW; start a
  noise WAV before the app, or change mode once with noise playing.
- **2026-12-10 - A non-data-aided AFC on d^M is blind to whole multiples of baud / M, and so is a lock test on
  cos(M arg d).** QPSK31 7 Hz off tune decoded nothing from +2 dB up because the fine loop (d^4) pulled to the false
  point 7.81 Hz (= 31.25 / 4) away and the "locked" test (cos(4 arg d), high there too) then kept the coarse search
  from moving the receiver by less than 0.35 baud - while QPSK's false points are 0.25 baud apart. The strong signal
  was the trigger: only a strong signal let the fine loop start before the search had placed the receiver. The same
  trap caught QPSK63 / 125 on tune after the receiver had wandered on noise before the signal came (100 % lost at
  +4 / +10 dB in the sweep). Rule: the fine loop holds while the M-th power search keeps seeing the carrier more than
  half the blind spacing away, and a locked receiver may be moved by such a line (psk.h `psk__far`, `psk__amb`).
- **2026-12-10 - Phase reversals put a side line in the M-th power spectrum that the receive filter makes as strong as
  the carrier's.** Reversals are two tones baud / 2 either side of the carrier; their 4th power has lines at the
  carrier and one baud / M either side. Our filter is centred on our frequency, so the side line towards us gains:
  QPSK31 8 Hz off, the preamble showed it 0.8 dB OVER the carrier's line (2.7 dB at 10 Hz), and the search picked it
  - exactly the fine loop's false point, so both agreed on the wrong answer. On tune both side lines are ~9 dB down
  and alike, so "a line 4 bins further out within 4 dB, with the other side line 10 dB under the best" marks the
  carrier; the floor for the line's SNR leaves those bins out. Measure the search spectrum (dB per bin) before
  tuning thresholds: tightening agreement counts and SNR limits only moved the losses around.
- **2026-12-10 - Sweep offset x SNR with one seed per cell before calling an AFC fixed.** The single-case repro (7 Hz)
  was fixed by the first change, while the 21 x 16 sweep per mode showed on-tune QPSK63 / 125 losing everything at
  random SNRs (the wander-then-false-lock path) and a quick "false-lock signature" rule making QPSK63 worse. A
  semi-global edit distance (noise printed before / after the signal is free) keeps the sweep about decoding.
- **2026-12-10 - An app that hands over to a settings app comes back as a fresh start: keep its view in its file.**
  SET in Q65 and JS8 runs AUTOSET.APP, whose EXIT starts the app again from scratch; Q65 came back on 30A after 15A
  had been chosen (emulator), JS8 would come back on NORMAL / 1500 Hz. Both now keep MODE / speed, DEEP-WIDE and the
  marker / TX frequency in their `<APP>.CFG` (written at SET and EXIT only when changed; read before the receiver is
  set up, or the receiver runs the default mode while the screen shows the stored one). On a full card the rewrite
  is allowed as long as the file does not grow (CARD_FULL.md rule 4): new keys grow it once.
- **2026-12-10 - A control that only appears after an action is a trap:** JT4 printed its `SET:` line (the way to
  AUTOSET) only when CQ was armed, so changing a setting meant arming CQ first, i.e. a transmission. FT8 prints it at
  the start; JT4 does now too. Check every app of a family for the same entry points when one of them is tested.
- **2026-12-10 - A status line that predicts must ask the same gate as the action:** autoseq's strip said `TX in 0.7 s
  CQ` while `as_want_tx` refused the CQ (outside the scheduled window). `as_will_tx` (the strip's question) did not
  know the window; it now reads a flag `as_want_tx` sets. A host test of the action passed; only the screen showed it.
- **2026-12-10 - Emulator taps: app coordinates are screen y - 20.** Q65 / JS8 test `y >= 222` in app coordinates for
  their buttons: a tap at screen y 236 is app 216 and missed MODE and SET (nothing happened, no error). Tap the
  middle of what the screenshot shows (y 256 for a bottom row), and screenshot after every tap of a new screen.
- **2026-12-10 - `pkill -f PATTERN` / `pgrep -f PATTERN | kill` from a shell whose own command line contains PATTERN
  kills that shell** (exit 144, twice). Write the pattern so it does not match itself: `pgrep -f "[r]un_ft4"`.
- **2026-12-10 - An AFC that runs on noise walks the whole range, and a transmitter that follows the receiver takes
  the walk on the air.** RTTY's AFC (rtty.h) updated on every step; on noise between overs the receive frequency went
  1000 -> 1033 -> 1052 Hz (emulator), up to the +-68 Hz limit on the host, and B-BIT 2 sends on the receive frequency,
  so each CQ went out somewhere else. Gate an AFC on evidence of a signal: characters decoding, or the estimate's own
  steadiness (mean^2 > 4 x variance catches a signal 40 Hz off that does not decode yet; noise never passes it), and
  drift back to the tuned frequency otherwise. The decoding tests had all passed: they start on tune or on the signal,
  never after a minute of noise.
- **2026-12-10 - A fix in a shared modem header can overflow the app window by a few bytes:** the RTTY AFC gate put
  BBIT2 32 B over its 98,304 B window (the modems are ARM, -Os). Hooks in the header (`PSK_COLD`, `RTTY_COLD`, default
  `static`) let the app build the slow parts (the AFC search every 2 symbols, the RTTY AFC step ~45 / s) as Thumb-2:
  -560 B, and the host build is unchanged.
- **2026-12-11 - Icom's updater skips an equal boot block on a second install: that is the design, shown with a live
  trace.** Installing `R2_bootkey.dat` over a farm flash that already holds the frozen boot-key block (after the
  first install `R1_bootkey.dat`, which erased block 0 once and wrote 16 pages): the first flash operation is `erase
  64K at 0x010000` (slot A, the inactive slot), the bootstrap region gets 0 erases / 0 programs, and the same trace
  has 804 WDT lines and 294 slot-A operations, so it was recording. A "0 ops" summary alone proves nothing: the
  earlier rescue run's trace had no lines at all.
- **2026-12-11 - A key-held boot on the farm writes no WDT debug lines** (0 in the rescue boot, 808 in the same
  harness without the key), so "no `rza1h:wdt` lines" is not a sign that `RZA1H_DEBUG` was off. For a "nothing was
  written" claim, run a positive control in the same harness (an update that must write something).
- **2026-12-11 - gitleaks' generic-api-key rule fires on any identifier containing `key` set to a 32-hex string**
  (`BootkeyStockMD5 = "9f97..."` in Go blocked the commit; Python's `STOCK_MD5` never did). Name MD5 constants
  without `key` (`StockBootMD5`, `FrozenBootMD5`) instead of `--no-verify`.
- **2026-12-11 - Random-RAM gate seeds that end with "could not start SYSMON.APP / no SD card" on a loaded farm are
  the card not mounted yet**, not a firmware fault: on 2026-12-08 (main screen after 1450-1600 s) seeds 1 and 2
  failed so, seed 3 and 0xFF passed with the same build. Look at the `*_fail.png` before believing a gate failure,
  and re-run when the farm is quieter.
- **2026-12-11 - A second copy of frozen bytes needs a test that ties it to the first.** The Go `make` carries the
  boot-key code as a constant; `tests/bootkey` compares it with `bootkey.py` and runs both command lines' `make` on
  the same image (byte-identical JSON), so the copies cannot drift apart silently.
- **2026-12-11 - The random-RAM gate died on a farm command timeout, not on a verdict.** With three other instances
  running, `e.screen_pixels()` (a `shot` through usbhost's command file) sometimes took more than 120 s while the
  gate waited for the main screen; the `SystemExit` ended the whole gate (`ff` in one run, `seed3` in the next) and
  `mkrelease.sh` renamed the release `.GATE_FAILED`, although every run that got its answer passed. The gate now
  treats a late screen check as "not yet" (the main-screen limit and the abort-loop check still decide).
- **2026-12-11 - Farm boot under load: the radio stops reading CI-V from USB right after boot.** With `emu_local.py up`
  (enum boot) at host load 15-18, the post-boot CI-V `1A 05 01 64 00` was taken and then every later CI-V sat in pipe 1
  (`1:0/11`, `in 2 NAK`): no `{FREQ}`, no `launch`, no `USB COM` on the status bar, while touch and keys worked. Pushing
  the CDC set-up of `emu_txsetup.py` (branch work/txcampaign, `USB_UP`: attach, reset, descriptors, SET_CONFIG, line
  coding, control line state) to the running instance with `emu_local.py cmd N "attach;..."` brought the link back at
  once (`USB COM` shown, CI-V answered); no reboot needed. Check for `USB COM` in the first screenshot.
- **2026-12-11 - `{SYNC15}` is an emu2.py macro only; emu_local.py raises `ValueError: SYNC`.** A slot-synced start
  works by polling the guest RTC (`peek N 0x20380640 8`: word 7 bits 8-15 = seconds) and starting `audio ... --loop`
  when (sec + 1) % 15 == 0. The first word read can be all zeros (retry). At 0.06x guest speed this takes minutes.
- **2026-12-11 - A status line that wraps a long message must give the line back.** FT4's first wrap of a refusal into
  the second status line hid the strip, so a newer autoseq reason (`cannot send to K1ABC`) was invisible while the
  old refusal stayed. Wrap only while autoseq is idle and its `why` is still the one seen at the refusal.
- **2026-12-11 - Our own call matters for FT tests:** N0CALL is not a standard call (4-letter suffix), so FT4 / FT8
  cannot address a standard call with it ("cannot send to K1ABC"); CQ still packs. Use it to test refusals; for a
  full QSO on the emulator a standard test call is needed (emu_txsetup.py uses one for that reason).

- **2026-12-08 - Icom's QUICK / SET / MENU lists are data in RAM (UI style).** E140's menu nodes are a 0x48-byte table
  at `0x202e66b0` (literal `0x200cde6c`); each QUICK variant's items are u16 node ids at node + 0x44, and the opener
  `FUN_200ce6fc` calls node + 8 of the chosen id. Because the main image runs from RAM, a future native B-ICAT row in
  Icom's QUICK list is a run-time table hook (copy one id list, add an id with a ready-gated handler), not a code
  patch. Blocked today only by the full bind table (32 entries, `bind_bad` is one word). docs/UI_STYLES.md 3a / 3c.
- **2026-12-08 - BICAT.CFG has a hidden 511-byte limit.** cfg.c reads `char buf[512]` once; keys after byte 511 are
  silently ignored. The settings writer now builds the file, drops comment lines if it is longer, and refuses beyond
  that; it also shows a warning for a longer file edited on a PC. Any tool that appends keys (mkrelease.sh rxwide=,
  the SD writer) must keep the file short.
- **2026-12-08 - No rename on the card means "write the copy first, repair an empty original".** B-ICAT's FS has no
  rename / remove binding. Settings SAVE writes BICAT.SAV, reads it back, then rewrites BICAT.CFG and reads it back;
  the launcher puts an *empty* BICAT.CFG back from BICAT.SAV (power lost mid-write), but leaves a *missing* one alone
  (deleted on purpose on a PC). On a full card the new BICAT.SAV is refused first, so BICAT.CFG is never truncated.
- **2026-12-08 - Thumb-2 is the cheapest room in the runtime.** overlay.c and input.c (task / panel-task code, not
  per-sample) went Thumb for -1.6 KB; GNU ld turns hook.S's `bl` into `blx` with no veneer (check with objdump), and
  the dirty-RAM unit test still runs every hook through them.
- **2026-12-08 - form_poll redraws only for a form it did not draw last** (`drawn_for`). An app that calls it with a
  stack form after drawing its own screen gets no redraw when the address repeats: alternate two static forms.
- **2026-12-08 - `pkill -f PATTERN` inside a bash command kills that bash too** when PATTERN appears in the command
  line itself (exit 144). Stop farm instances with `emu_local.py down N` only.
- **2026-12-11 - Two branches can claim the same API level and the same control-block offset.** work/uistyle and main
  both took API 31 and `bicat_ctl` +0x3fc while apart. At the merge the shipped one (main: `app_caps`) keeps both; the
  other moves (UI style: API 32, +0x400). LAUNCH.APP reads the style through the probe (`BICAT_F_UI`), never by
  offset, so only the header and the docs had to change. Check `git show main:bicat/runtime/bicat_ctl.h` and
  `BICAT_API_VERSION` on main before numbering new fields.
- **2026-12-11 - Farm `cmd N "key QUICK"` kills usbhost (raw `key` takes a bit number only; QUICK = 9, MENU = 3,
  EXIT = 10) and leaves QEMU running without it.** `status` then says `down`, the next `up` dies with a QMP broken
  pipe because the old QEMU still holds `inst/N/qmp.sock`. Find the QEMU of `inst/N` with `ps` and kill that PID;
  use `emu_local.py key N QUICK` (names) outside `cmd`.
- **2026-12-11 - The control block is at 0x2036a080, not 0x2036a040.** The entry block is 68 bytes (4 words + 13 hook
  branches), so `ALIGN(64)` puts `.bicat_ctl` at +0x80. Tools that follow the pointer at 0x2036a004 never noticed;
  `emu_local.py peek` with the old address reads code. `nm bicat.elf | grep bicat_ctl`.
- **2026-12-13 - The zero fill below the runtime ends at 0x2036a000: test data poked there must end before it.**
  A 120-byte list poked at 0x20369fc0 ran into the B-ICAT entry block; the J140 farm instance sat in Icom's abort
  loop (`0x201256b4`, faulting PC 0x2036a020 = slot 0x20). `tools/emu_gdbcall.py` uses `0x20369f00` as its return
  address: put lists at `0x20369f40` and check `addr + len <= 0x2036a000`.
- **2026-12-13 - Linking an empty object changes the binary.** An empty Thumb `region.o` in the E140 link reordered
  the linker's interworking veneers (`__..._from_arm` / `_from_thumb`), and the E140 runtime MD5 changed with no
  code change. To keep a variant byte-identical, leave the file out of that variant's link (`build.sh` `RG=`).
- **2026-12-13 - A noise-floor quantile moves with the busy fraction of the span** (-10 log10(1 - busy): +1.8 dB at
  a third busy, about +2.4 dB under a busy FT8 segment). The mode of a time-averaged level histogram does not move
  while noise is still the largest group (`bicat/runtime/scopeal.h`, tests/scopeal).
- **2026-12-13 - TX edges on the farm: read CI-V 1E 00 / 1E 01 (Icom's own TX band report from the TX list), do not
  key.** The farm J140 shows TX on screen in every case, and Icom's `tx_permitted()` (J `0x201092f4`) answered 1 at
  every frequency through the GDB stub: neither says whether the band is allowed.
- **2026-12-13 - A farm instance without the "USB COM" icon answers no CI-V** (`civ` gives `-`): USB enumeration
  failed at boot, and re-sending `enum` did not help. Memory reads through GDB still work; reboot the instance for
  CI-V.
- **2026-12-13 - A per-subframe analysis dump lets the build side fit each encoder stage alone.** With the
  reference's Wo and voicing per 10 ms subframe (fdv700 spec side), the pitch grid became visible (every Wo is
  8000 / (3.125 b) + 0.25 k samples: a period-domain refinement on an integer NLP bin), and the NLP and voicing could be
  scored separately ("exact Wo" fraction, voicing agreement where Wo is exact). The encoder went from 0.895 / 0.733 to
  0.983 / 0.984 (voicing / pitch) in a few hours. Ask the spec side for internal-stage dumps, not only outputs.
- **2026-12-13 - Read "SNR = sum A_m^2 / E_m" as total over total, not as a sum of ratios.** With a least-squares band
  fit every ratio is >= 1, so a sum of ratios has a floor of 10 log10(bands) - above the 6 dB threshold for any pitch
  under ~130 Hz. The tripled-pitch probes (unvoiced in the reference) decide it in one run.
- **2026-12-13 - Probe tables beat guessing for a check value.** The reliable-text check was found by an exhaustive
  search over CRC-8 parameters (poly x init x reflection x xorout x input form x bit order) against 96 probes:
  exactly one hit. Search the whole small space before reasoning about it.
- **2026-12-13 - A host scorecard can lose a count to a display buffer.** The receiver's 48-character text buffer
  scrolled the first "N0CA" out of a 51-character golden string; the count dropped by one. Size buffers for the test
  through a macro (O7_TEXT_LEN) and keep the app's small.
- **2026-12-13 - An LDPC "converged" flag is not proof of a good frame.** On noise or a misaligned frame, min-sum can
  converge to a wrong codeword. A sync-loss counter that resets on "LDPC OK" kept 700E falsely in sync for 63 frames
  after a 121 ms TX underrun on the emulator. Lose sync on (bad unique word AND (LDPC fail OR UW badly wrong)), reset
  only on a frame good on both. Test receivers with an audio gap, not only with clean starts and ends.
