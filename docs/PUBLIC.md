# What is public here, and why

This repository holds B-ICAT for the IC-705 as published: the runtime, the boot key, the own patcher (Python and Go),
the apps and their shared code, FRANKEN-Verter's own DV stack, BillyBEAST, the in-browser installer and setup
wizard, the host tools a user or contributor needs, and the host tests. Source: https://github.com/Billytech-org/bicat-ic705

## Licences of the files

| Files | Licence |
|---|---|
| everything not listed below | B-ICAT Personal-Use Licence 1.0 (`LICENSE`, SPDX `LicenseRef-BICAT-Proprietary`) |
| the files below that carry `SPDX-License-Identifier: MIT` | MIT (the licence text is in each file's header or `apps/beast/`) |
| the files in `third_party/README.md` | their own licences |

Files carrying the MIT identifier:

- `apps/beast/afsk1200.h`
- `apps/beast/aprs_parse.h`
- `apps/beast/aprs_tx.h`
- `apps/beast/beast.c`
- `apps/beast/beastcfg.h`
- `apps/beast/beastlog.h`
- `apps/beast/beastnav.h`
- `apps/beast/beastovl.h`
- `apps/beast/beastui.h`
- `apps/beast/beastui_scr.h`
- `apps/beast/nav/navcore.h`
- `apps/beast/nav/navq.c`
- `apps/beast/nav/navroads.c`
- `apps/beast/nav/navs.c`
- `apps/beast/nav/navsearch.h`
- `apps/beast/nav/navset.py`
- `apps/beast/test/beast_atest.c`
- `apps/beast/test/beast_decode.c`
- `apps/beast/test/t_ui.c`
- `apps/beast/test/t_ui.py`
- `apps/beast/tools/mkui.py`
- `apps/common/about.h`
- `apps/common/imgscale.h`
- `apps/common/jpeg_dec.h`
- `apps/common/jpeg_enc.h`
- `apps/common/jpeg_tab.h`
- `apps/common/osk.h`
- `apps/common/pocsag.h`
- `apps/common/qr.h`
- `apps/common/radio.h`
- `apps/common/sstv_tx.h`
- `apps/common/tone.h`
- `apps/common/txmem.h`
- `apps/common/tzgps.h`
- `apps/common/view.h`
- `apps/common/viterbi.h`
- `apps/common/wefax_rx.h`
- `apps/common/wf.h`
- `apps/cwlab/app/cwapp.c`
- `apps/cwlab/app/mem.c`
- `apps/cwlab/cwl_front.c`
- `apps/cwlab/cwl_front.h`
- `apps/cwlab/cwl_nn_w.h`
- `apps/cwlab/cwl_util.h`
- `apps/cwlab/cwlab.h`
- `apps/cwlab/eng_bayes.c`
- `apps/cwlab/eng_fit.c`
- `apps/cwlab/eng_mf.c`
- `apps/cwlab/eng_nn.c`
- `apps/cwlab/host/cwbench.c`
- `apps/cwlab/lm/mklm.py`
- `apps/hell/hell.c`
- `apps/launch/launch.c`
- `apps/launch/test/lhost.c`
- `apps/nixie/nixie_draw.c`
- `apps/nixie/nixie_draw.h`
- `apps/nixie/nixie_ham.c`
- `apps/nixie/nixie_ham.h`
- `apps/nixie/nixie_map.c`
- `apps/nixie/nixie_map.h`
- `apps/nixie/nxcfg.h`
- `apps/nixie/nxgeo.h`
- `apps/nixie/nxlog.h`
- `apps/nixie/nxmath.h`
- `apps/nixie/nxmoon.h`
- `apps/nixie/nxsun.h`
- `apps/nixie/test/fetch_usno_moon.py`
- `apps/nixie/test/ham_preview.c`
- `apps/nixie/test/map_preview.c`
- `apps/nixie/test/ref_mask.py`
- `apps/nixie/test/run.sh`
- `apps/nixie/test/t_geo.c`
- `apps/nixie/test/t_log.c`
- `apps/nixie/test/t_map.c`
- `apps/nixie/test/t_moon.c`
- `apps/nixie/test/t_sun.c`
- `apps/nixie/test/t_tz.c`
- `apps/nixie/test/tz_cityvec.py`
- `apps/pocsag/pocsag.c`
- `apps/sstv/sstv.c`
- `apps/sysmon/sysmon_ram.h`
- `apps/wefax/wefax.c`
- `bicat/gfx/frank_ui.c`
- `bicat/gfx/frank_ui.h`
- `bicat/gfx/gfx.c`
- `bicat/gfx/gfx.h`
- `bicat/gfx/gfx_shared.c`
- `bicat/gfx/gfx_shared.h`
- `bicat/runtime/log.c`
- `bicat/runtime/stats.c`
- `bicat/runtime/strip.c`
- `bicat/sdk/bicat.h`
- `bicat/sdk/bicat_tasks.h`
- `tests/cfgschema/host/nixie_utcoff.c`
- `tests/installer/e2e_roadpacks.py`
- `tools/mktz.py`
- `tools/mkworld.py`
- `tools/radio_bench.py`

## What is not public, and why

| Not here | Why |
|---|---|
| Icom's firmware, its decoded images, EEPROM data, service-manual material | Icom's; the patcher works on your own copy |
| AMBE and AMBE+2 | not in the IC-705 line; patents |
| the older B-ICAT line with other people's MIT / GPL / LGPL code | replaced by own rewrites; not published |
| golden captures, recordings, test logs from the air | they hold other stations' call signs and signals |
| development notes, plans, the project journal | internal; the journey is published on billytech.org |

## How this repository is made

The development repository is private. `tools/mkrepo_public.py` exports its committed own-code files, scrubs them,
adds this text, the licence and the checklist, and makes one commit with a neutral author. `tools/publish_scan.py`
must pass on the result (tree, history, gitleaks) before anything is pushed. Each later publication is one more
commit on top.
