#!/bin/sh
# Build the B-ICAT runtime blob (bicat.bin, linked at 0x2036a000). BICAT_OWN_API: the app interface from our own
# apps/common/app_api.h (docs/rewrite/glue.md; builds bit-identical to the icap.h build).
#   FW=E140 (default, US/EU)  -> bicat/runtime/bicat.bin, bicat.elf (as always)
#   FW=J140 (Japan)           -> bicat/runtime/J140/bicat.bin, bicat.elf
#   FW=E141 / J141 (Icom 1.41) -> bicat/runtime/<FW>/; linked at fwaddr's 'entry' (E141 0x2036a200: Icom's 1.41 image
#                                 ends at 0x2036a1a0; docs/F141.md). The link script is bicat.ld with that origin.
# Icom's addresses differ per variant (docs/J140.md): gen_bind.py writes bicat/bind/<FW>/{bind_table,bind_table_idx,
# icom_addr}.h from bicat/bind/fwaddr.py and the stock main image of that variant (STOCK_MAIN; extracted from
# <work>/firmware/705<FW>.dat into build/<FW>/ when missing - Icom's file, git-ignored).
set -e
cd "$(dirname "$0")"
TC=${ARM_TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
FW=${FW:-E140}
case $FW in E140|J140|E141|J141) ;; *) echo "FW=$FW: E140, J140, E141 or J141"; exit 1;; esac
ENTRY=$(python3 -c "import sys; sys.path.insert(0, '../bind'); import fwaddr; print('%#x' % fwaddr.FIRMWARE['$FW']['entry'])")
O=.; [ $FW = E140 ] || O=$FW; mkdir -p $O
STOCK_MAIN=${STOCK_MAIN:-../../build/$FW/main.application.bin}
if [ ! -f "$STOCK_MAIN" ]; then
  mkdir -p "$(dirname "$STOCK_MAIN")"
  PYTHONPATH=../../tools python3 -m bicatpatch extract ${FW_DAT:?set FW_DAT to your own copy of the Icom file 705$FW.dat} "$STOCK_MAIN"
fi
F="-DBICAT_OWN_API -mcpu=cortex-a9 -marm -mfloat-abi=soft -O2 -ffreestanding -nostdlib -fno-builtin -fno-pic -Wall -I../bind/$FW"
# BICAT_LINE=prj (tools/mkrelease_prj.py): the own-code line's ABOUT card list and credits (builtin.c); default orig.
case ${BICAT_LINE:-orig} in prj) F="$F -DBICAT_LINE_PRJ";; orig) ;; *) echo "BICAT_LINE=$BICAT_LINE: orig or prj"; exit 1;; esac
python3 gen_fir.py >/dev/null
mkdir -p ../bind/$FW
python3 ../bind/gen_bind.py --fw $FW "$STOCK_MAIN" ../bind/$FW/bind_table.h ../bind/$FW/bind_table_idx.h ../bind/$FW/icom_addr.h
$TC/arm-none-eabi-gcc $F -c hook.S -o $O/hook.o
$TC/arm-none-eabi-gcc $F -I../gfx -c audio.c -o $O/audio.o
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../gfx -c overlay.c -o $O/overlay.o    # Thumb: B-ICAT task only, 20 Hz (-1 KB; API 32 QUICK button, 2026-12-08)
$TC/arm-none-eabi-gcc $F -Os -mthumb -c bind.c -o $O/bind.o      # Thumb-2: once at init (RB room, 2026-12-25)
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c task.c -o $O/task.o
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c probe.c -o $O/probe.o
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c sd.c -o $O/sd.o      # Thumb: task-only FS calls, cold (-720 B; card-full guard, 2026-12-06)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c loader.c -o $O/loader.o   # Thumb-2: once per app start; app_trampoline stays ARM (RTX task entry; RA room, 2026-12-24)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -I../gfx -c svc.c -o $O/svc.o   # Thumb-2: app-task service calls, no asm (room for net.c, 2026-12-20)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c net.c -o $O/net.o      # Thumb-2: network service (app task; 2026-12-20)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c cfg.c -o $O/cfg.o      # Thumb: cold, once per card read (saves ~400 B, 2026-12-06 hardening)
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c rxwide.c -o $O/rxwide.o
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c scopeal.c -o $O/scopeal.o   # API 33 scope auto level, API 34 scope_read / scope_win (once per sweep + task tick; Thumb-2)
RG=; case $FW in J*) RG=$O/region.o                               # J140/J141 band plan only (E: not linked, image unchanged)
$TC/arm-none-eabi-gcc $F -Os -mthumb -c region.c -o $O/region.o;; esac  # Thumb: cold, once a second
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c cursor.c -o $O/cursor.o
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -I../gfx -c builtin.c -o $O/builtin.o   # Thumb: cold pop-up code (-1 KB, room for API 29)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c frnk.c -o $O/frnk.o      # Thumb: B-ICAT task, MODE panel (-464 B; API 33 scope auto level, 2026-12-13)
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c crash.c -o $O/crash.o
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c stats.c -o $O/stats.o    # Thumb: cold, once a second (saves ~630 B)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c strip.c -o $O/strip.o    # Thumb: cold, 20 Hz text (saves ~470 B)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c gps.c -o $O/gps.o        # Thumb: B-ICAT task, once a second (-716 B; API 33)
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c freq.c -o $O/freq.o
$TC/arm-none-eabi-gcc $F -I../sdk -c tx.c -o $O/tx.o
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c tune.c -o $O/tune.o          # API 35 tune modes + restore (Thumb: app task / task tick, cold)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c miclisten.c -o $O/miclisten.o   # API 35 mic listen (Thumb: hook once per routing run, task tick)
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c memprobe.c -o $O/memprobe.o
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c mod.c -o $O/mod.o
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c backup.c -o $O/backup.o   # API 29 raw_read (Thumb: cold)
$TC/arm-none-eabi-gcc $F -I../sdk -c spk.c -o $O/spk.o
$TC/arm-none-eabi-gcc $F -Os -I../sdk -c rec.c -o $O/rec.o
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c input.c -o $O/input.o    # Thumb: panel task, once per touch / key read (-0.6 KB; API 32 mode-box hold, 2026-12-08)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c civ.c -o $O/civ.o        # Thumb: CI-V task, per command (-436 B; API 33)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -c log.c -o $O/log.o    # Thumb: B-ICAT task, every 2 s (-640 B; card-full guard)
$TC/arm-none-eabi-gcc $F -Os -mthumb -I../sdk -I../gfx -c digi.c -o $O/digi.o   # Thumb-2: decoder panel, 20 Hz (RA room, 2026-12-24)
$TC/arm-none-eabi-gcc $F -Os -I../sdk -I../gfx -c screen.c -o $O/screen.o
$TC/arm-none-eabi-gcc $F -Os -c ../gfx/gfx.c -o $O/gfx.o
$TC/arm-none-eabi-gcc $F -O1 -fno-tree-loop-distribute-patterns -c libc_min.c -o $O/libc_min.o
$TC/arm-none-eabi-gcc $F -Os -c ../gfx/frank_ui.c -o $O/frank_ui.o
# link script: bicat.ld with this variant's origin (unchanged text for 0x2036a000; the gap still ends at 0x2037fc00)
sed "s/ORIGIN = 0x2036a000, LENGTH = 0x15c00/ORIGIN = $ENTRY, LENGTH = $(printf '%#x' $((0x2037fc00 - $ENTRY)))/" bicat.ld > $O/bicat_fw.ld
grep -q "ORIGIN = $ENTRY," $O/bicat_fw.ld || { echo "link script: origin $ENTRY not set"; exit 1; }
$TC/arm-none-eabi-gcc $F -nostdlib -T $O/bicat_fw.ld $O/hook.o $O/audio.o $O/overlay.o $O/gfx.o $O/frank_ui.o $O/bind.o $O/task.o $O/probe.o $O/sd.o $O/loader.o $O/svc.o $O/net.o $O/cfg.o $O/rxwide.o $RG $O/scopeal.o $O/cursor.o $O/builtin.o $O/frnk.o $O/crash.o $O/stats.o $O/strip.o $O/gps.o $O/freq.o $O/tx.o $O/tune.o $O/miclisten.o $O/memprobe.o $O/mod.o $O/backup.o $O/spk.o $O/rec.o $O/input.o $O/screen.o $O/digi.o $O/civ.o $O/log.o $O/libc_min.o -lgcc -o $O/bicat.elf
# .bss goes INTO the blob as zeros: Icom's startup never clears the code gap, the radio's RAM holds garbage at power-up
# (the unpublished incident analysis: uninitialised bicat_tx_active crashed the 250 us audio tick, black screen).
$TC/arm-none-eabi-objcopy -O binary --set-section-flags .bss=alloc,load,contents $O/bicat.elf $O/bicat.bin
END=$($TC/arm-none-eabi-nm $O/bicat.elf | awk '$3=="__bss_end__"{print $1; exit}')
BLEN=$(stat -c %s $O/bicat.bin)
if [ -z "$END" ] || [ $BLEN -lt $((0x$END - $ENTRY)) ]; then
  echo "bicat.bin ($BLEN B) ends before .bss end (0x$END): .bss would stay uninitialised on the radio"; exit 1; fi
# RAM rule (docs/incident/HARDENING.md): every RAM address the runtime uses is image, copied/zeroed by Icom's start-up
# table, or documented in the tool's ALLOW list. Fails the build otherwise. --table stock: Icom's table only, because
# tools/mkrelease.sh still builds with bicat/make_image.py (no .bss entry); make_image_own.py checks its own image.
python3 ../../tools/check_ram_rule.py --fw $FW --table stock --elf $O/bicat.elf --blob $O/bicat.bin --stock "$STOCK_MAIN" > $O/ram_rule.txt || { cat $O/ram_rule.txt; exit 1; }
tail -1 $O/ram_rule.txt
# dirty-RAM unit test (tests/ramtest, Unicorn, ~2 s): Icom's start-up walker + every hook + init on 0xA5 / random RAM
python3 ../../tests/ramtest/ramtest.py --fw $FW --elf $O/bicat.elf --blob $O/bicat.bin --stock "$STOCK_MAIN" > $O/ramtest.txt && R=0 || R=$?
if [ $R = 1 ]; then cat $O/ramtest.txt; exit 1; elif [ $R != 0 ]; then echo "WARNING: dirty-RAM test not run: $(tail -1 $O/ramtest.txt)"; else tail -1 $O/ramtest.txt; fi
# card-full protection (docs/CARD_FULL.md, tests/cardfull, Unicorn, ~1 s): the runtime's write paths against a model FS
python3 ../../tests/cardfull/test_cardfull.py --fw $FW --elf $O/bicat.elf --blob $O/bicat.bin > $O/cardfull.txt && R=0 || R=$?
if [ $R = 1 ]; then cat $O/cardfull.txt; exit 1; elif [ $R != 0 ]; then echo "WARNING: card-full test not run: $(tail -1 $O/cardfull.txt)"; else echo "CARDFULL $(tail -1 $O/cardfull.txt)"; fi
# network service on the host (tests/net/test_net.c, fake SimpleLink functions, < 1 s): built in a temp dir, not the tree.
# Needs the third-party SDK header (icap.h) and tests/net, which the own-code -PRJ export does not carry: skipped there.
if [ ! -f ../sdk/icap.h ] || [ ! -f ../../tests/net/test_net.c ]; then
  echo "WARNING: network service host test not run: SDK header or tests/net missing (own-code export)"
else
NT=$(mktemp -d); gcc -O2 -Wall -DNET_HOST_TEST -I../sdk -I. -o $NT/test_net ../../tests/net/test_net.c net.c \
  && $NT/test_net > $NT/out.txt && R=0 || R=$?
if [ $R = 0 ]; then tail -1 $NT/out.txt; else cat $NT/out.txt 2>/dev/null || true; fi
rm -rf $NT; [ $R = 0 ] || { echo "network service host test failed"; exit 1; }
fi
# API 34 scope services on the host (tests/scopewin: scope_read, the window service against a model of Icom's setters)
if [ ! -f ../../tests/scopewin/test_scopewin.c ]; then echo "WARNING: scope service host test not run: tests/scopewin missing"
else sh ../../tests/scopewin/run.sh || { echo "scope service host test failed"; exit 1; }; fi
# API 35 (runtime release RB): heartbeat, HALT, limits, txpwr / txidle / txboot, mic listen, tune restore, DV hand-off
# (tests/runtime_rb, Unicorn: the built blob against a model of Icom, ~5 s)
if [ ! -f ../../tests/runtime_rb/test_rb.py ]; then echo "WARNING: RB host test not run: tests/runtime_rb missing"
else python3 ../../tests/runtime_rb/test_rb.py --fw $FW > $O/test_rb.txt && R=0 || R=$?
if [ $R = 1 ]; then grep -v "^ok" $O/test_rb.txt; exit 1; elif [ $R != 0 ]; then echo "WARNING: RB host test not run: $(tail -1 $O/test_rb.txt)"; else tail -1 $O/test_rb.txt; fi; fi
$TC/arm-none-eabi-nm -n $O/bicat.elf | grep -E " bicat_|_bicat" 
echo "B-ICAT runtime for $FW"; ls -la $O/bicat.bin
