# Mic path research: clean-room log

SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander

What the mic-path research (docs/MIC_PATH.md, MICPROBE.APP, the B-ICAT `BICAT_STREAM_MIC_DIRECT` option) read and ran,
so that anyone can check the work is our own. The rule: facts from a third party's **documents** only; our own
disassembly of Icom's **stock** 1.40 images (E140, J140); the IC-705 service manual; our emulator. Never opened:
the third party's `src/` files, any BI1BIF tree, `<work>/ic705-ic9700-ic905-bring-your-own-firmware`.

## Session a4a45e82, mic-path agent, 2026-12-11 (worktree `wt/micpath`, branch `work/micpath` from `dae3755`)

### Read: third-party documents (facts only, nothing copied)

Dfinitski, IC-705-Main-CPU-Firmware (no licence; built on BI1BIF 1.8.1, J140 AL6 image), `docs/` at commit
`f167568d`, fetched with `gh api repos/Dfinitski/IC-705-Main-CPU-Firmware/contents/docs/<file> --jq .content | base64 -d`
into the session scratchpad (not into the repo):

| File | Used for |
|---|---|
| `IC705_FreeDV_TX_Log.md` | the radio observations (A/B carry the transmit mix; mask 08 no voice, 09 both on air; MIC GAIN 0 silences both; linear path, FIR subtraction 40-45 dB; Bluetooth claim). Their addresses (J AL6: `0x200ffc70`, `0x200ffd48`, `0x200fff4c`, `0x20060c74`, `0x20060d28`, `0x202e0451`) were used only as "look near here" hints and every one was found again in our own stock images (table in docs/MIC_PATH.md 2) |
| `IC705_FreeDV_RX.md` | context: their module's audio input (`0x204014A2 + 72*slot`) = our ring A, which confirms ring A carries receive audio on a radio |
| `IC705_E140_FreeDV_Port.md`, `IC705_BI1BIF_Firmware_Mods.md`, `IC705_RADE_Port.md` | context only (their E/J data region is identical, which we checked ourselves) |

### Read: our own documents and code

`docs/BICAT.md` (API 4, "How the IC-705 is keyed"), `docs/VOCODER_PLAN.md` 1h, 3, 3a, 3b, `docs/AUDIO_PATHS.md`,
`docs/PROCESSORS_RESEARCH.md`, `docs/EMU_FARM.md`, `emulator/DSP.md`, `bicat/runtime/{audio.c,hook.S,svc.c,tx.c,
bicat_ctl.h}`, `bicat/sdk/bicat.h`, `bicat/bind/{E140,J140}/icom_addr.h`, `apps/{freedv2,parrot,pttscan,voxtest,backup}`.
The emulator's `fake_dsp.c` opcode table (farm copy of our QEMU machine) for the DSP word names.

### Read: Icom's stock firmware (our own disassembly, read-only)

Tools: Ghidra 12.2 headless on a scratch copy of our `HM` project (E140 `main.elf`, `-readOnly`), our own scripts
`DecompList.java` and `LitXref.java` (literal-pool cross references), `arm-none-eabi-objdump -b binary -marm` on
`build/E140/main.application.bin` and `build/J140/main.application.bin`, small Python readers for literal words and
the settings table. Everything found is listed with its address in docs/MIC_PATH.md 2-4.

### Read: IC-705 service manual (`<work>/manuals/ic-705_sm.pdf`)

Pages 77 (block diagram), 81 (IF-DSP: IC202 ADSP-21478BBCZ, IC251/IC301 AK4951AEN codecs, MIC jack), 83 (FPGA,
IC553 IS25LP016D), 84 (DV-DSP IC602 TMS320C5517AZCHA20), 87 (Bluetooth IC1131 HRM1016, USB codec IC1191 PCM2901E),
rendered with PyMuPDF and read as pictures.

### Ran

- `dsp.image.bin` structure scan (regions, headers, a 48-bit decode of the SHARC region): own Python, docs/MIC_PATH.md 6.
- Emulator farm instance 14 (`--debug dspctl`; `--debug dsp` logs nothing on the 705), release 20261211-e207f6f:
  DSP command words per state (USB / USB-D, DATA MOD MIC / WLAN, CI-V 1C keying, VOX 16 46, VOICE DELAY poked at
  0x203eb137 through the GDB stub), docs/MIC_PATH.md 3c. RF power at minimum, TX into the emulator only.
- Same instance with a test flash from this branch (`tools/make_image_own.py`, TEST ONLY, scratch folder) and a
  scratch copy of the release card plus MICPROBE.APP (BICAT.CFG tx=1): MICPROBE stages 1-6 driven by
  `radio_bench.t_micprobe` through a scratch adapter over `emu_local.py cmd`; app TX in stages 5-6 (gate 0, keyed);
  a 700 Hz tone injected with `emu_local.py audio --source mic` shows on the B and RING meters. Screenshots show no
  callsign. No 1A D0 sent. Nothing from the farm committed.
- `dsp.image.bin` region scan repeated 2026-12-13 (own Python: 4 KiB page fill map, entropy, first bytes).
