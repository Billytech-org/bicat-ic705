# B-ICAT for the Icom IC-705

B-ICAT adds apps to the Icom IC-705, started from MENU > HOMEBREW: FT8, FT4, WSPR, Q65, JT4, PI4, JS8, B-BIT 2
(PSK, RTTY, CW, Olivia, Contestia, DominoEX, THOR, MFSK), CWDX, SSTV, Feld-Hell, WEFAX, NAVTEX, POCSAG, ACARS,
FreeDV 1600, FRANKEN-Verter (DMR, P25, NXDN, YSF and M17), BillyBEAST (APRS), a nixie clock, a backup tool and a
system monitor. It is a small runtime patched into **your own copy** of Icom's official firmware file, plus app
files on the SD card.

This repository is the source of release **PRJ-20261225rb2**: the files https://billytech.org/ham/icom/ic705/install/
serves, and the files of this repository's GitHub Release of the same name (see `SHA256SUMS` there).

## Status

**Beta, live code.** B-ICAT is operational on a real IC-705, with some minor bugs in the apps. Every B-ICAT firmware
the install page offers has passed the random-RAM boot gate in the emulator, and every release carries the same A/B
boot key (hold POWER at a cold power-on to start the other firmware slot for one boot). Read the safety notes below
before you install anything, and report problems in this repository's Issues tab.

## Install

Use the setup wizard at https://billytech.org/ham/icom/ic705/install/. It patches your own copy of Icom's firmware
file in your browser (nothing is uploaded) and writes the SD card. No Icom firmware is in this repository, in the
Release or on the site.

Manuals: The Operating Manual and the Quick Start Guide are assets of the GitHub Release PRJ-20261225rb2 and are on https://billytech.org/ham/icom/ic705/manuals/ (each PDF is larger than this tree's 1 MiB limit for binaries): `IC705_BICAT_QS.pdf` 15 pages, SHA-256 `5e3997e0c6e6fe32...` and `IC705_BICAT_OM.pdf` 221 pages, SHA-256 `8e89b187c6fa9d8d...`.

## Build from source

You need the Arm GNU Toolchain 13.3.rel1 (`arm-none-eabi`), Python 3.10 or newer, `node` 22 or newer for the installer
tests, and a C compiler for the host tests. Other toolchain versions build too; only 13.3.rel1 gives the bytes of the
published release.

    sh build.sh apps                                    # every app and module of the card (no Icom file needed)
    FW=E140 FW_DAT=/path/to/705E140.dat sh build.sh runtime
    FW=E140 FW_DAT=/path/to/705E140.dat REL=PRJ-20261225rb2 sh build.sh patch
    sh test.sh                                          # host tests (firmware checks skip without BICATPATCH_DAT)

`FW` is one of E140, J140, E141, J141 (firmware 1.40 or 1.41, Europe/USA or Japan). The runtime and the patch read
your own copy of Icom's official file (read only); the decoded image stays in `build/`, which git ignores. Never
commit or share it.

## Safety and legal

- Apps transmit only when you allow it in BICAT.CFG (`tx=1`). Staying within your licence is up to you (LICENSE,
  section 4).
- Keep the radio powered while Icom's updater writes the patched file. An interrupted update can stop the radio from
  starting.
- Icom and IC-705 are trademarks of Icom Incorporated. B-ICAT is an independent project, not made, endorsed or
  supported by Icom.

## What is not here

Icom's firmware in any form, anything decoded from it, an AMBE or AMBE+2 vocoder, the older B-ICAT line that included
other people's GPL code, recordings and captures with real call signs, and internal notes. `docs/PUBLIC.md` says why.

## Licence

B-ICAT Personal-Use Licence 1.0 (`LICENSE`): read it, build it, run it on your own IC-705, change it for that, send
your changes back, share the unmodified source. Distributing builds or changed versions, and commercial use, need
written permission. Files under other licences are listed in `docs/PUBLIC.md` and `third_party/README.md`.

Contact: billy@billytech.org. Source: https://github.com/Billytech-org/bicat-ic705
