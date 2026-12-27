#!/bin/sh
# MAIL.APP host tests (SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander):
#   the shared modules (apps/common/test t_md5, t_lzhuf, t_ax25, t_mailstore, t_b2f; with ASan + UBSan), MAIL's frame
#   frame classifier (t_mailrx), the generated N0 test channel decoded back (pktwav), and Winlink sessions of test/host_wl against test/fake_cms.py on
#   127.0.0.1 (never a real server). LHASA=/path/to/lhasa adds the black-box -lh1- check of the compressor.
#   v2 (1.1): t_pms (the answering mailbox against a simulated peer) and t_txguard (apps/common/txguard.h against a
#   model of B-ICAT's transmit path). FX.25 and IL2P (t_fec: the specifications' vectors, a published FX.25
#   codeblock, AFSK end to end through BEAST's receiver with MAIL's hook). 1.2: t_kiss (KISS TNC, G53) and t_hf300
#   (HF 300 Bd packet in noise with tuning offsets, G57).
#   sh apps/mail/test/run.sh            exit 1 on any failure
set -e
cd "$(dirname "$0")"
B=build; mkdir -p $B
CF="-O1 -g -Wall -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all"
C=../../common/test
fail=0
for t in t_md5 t_lzhuf t_ax25 t_b2f; do gcc $CF -include stdlib.h -o $B/$t $C/$t.c; done
gcc $CF -o $B/t_mailstore $C/t_mailstore.c
gcc $CF -I../../common -o $B/t_mailrx t_mailrx.c
gcc -O2 -Wall -o $B/lzh_tool lzh_tool.c
gcc -O2 -Wall -Wno-unused-function -Wno-misleading-indentation -I../../common -o $B/pktwav pktwav.c -lm
gcc $CF -I../../common -o $B/host_wl host_wl.c
gcc $CF -I../../common -o $B/t_pms t_pms.c
gcc $CF -o $B/t_txguard $C/t_txguard.c
gcc -O2 -Wall -Wno-unused-function -Wno-misleading-indentation -I../../common -o $B/t_fec t_fec.c -lm   # FX.25 / IL2P (gap G8)
gcc $CF -fno-sanitize=signed-integer-overflow -Wno-misleading-indentation -I../../common -o $B/t_kiss t_kiss.c -lm   # KISS TNC (G53); afsk1200.h's PLL wraps on purpose
gcc -O2 -Wall -Wno-unused-function -Wno-misleading-indentation -o $B/t_hf300 t_hf300.c -lm   # HF 300 Bd in noise (G57)
gcc -O2 -Wall -Wno-unused-function -Wno-misleading-indentation -I../../common -o $B/kiss_tcp kiss_tcp.c   # KISS on host TCP
$B/t_md5 || fail=1
TMPD=$B $B/t_lzhuf || fail=1
$B/t_ax25 | tail -6 || fail=1
mkdir -p $B/card && $B/t_mailstore $B/card || fail=1
$B/t_b2f || fail=1
$B/t_mailrx || fail=1
$B/pktwav $B/mail_n0test.wav || fail=1
rm -rf $B/pms && mkdir -p $B/pms
$B/t_pms $B/pms > $B/t_pms.out 2>&1 || { fail=1; cat $B/t_pms.out; }; tail -1 $B/t_pms.out
$B/t_txguard || fail=1             # the generated channel, decoded back by BEAST's receiver
$B/t_fec || fail=1                                  # FX.25 / IL2P: spec vectors, round trips, AFSK end to end
$B/t_kiss || fail=1                                 # KISS framing, the TNC service, PC -> air -> PC at 1200 / 300 Bd
$B/t_hf300 8000 ${HF_N:-10} > $B/t_hf300.json || fail=1   # 300 Bd decode rate per SNR and tuning offset
KP=${KISS_PORT:-18301}                                  # KISS over TCP on 127.0.0.1: tools/kiss_client.py against kiss_tcp
$B/kiss_tcp $KP 6 > $B/kiss_tcp.out 2>&1 & ksrv=$!; i=0; while [ $i -lt 50 ] && ! grep -q listening $B/kiss_tcp.out 2>/dev/null; do i=$((i+1)); sleep 0.1; done
python3 ../../../tools/kiss_client.py 127.0.0.1:$KP --txdelay 400 --send "N0TNC>APZBST,WIDE1-1:!3330.00N/08454.00W-from the PC" --listen 4 --count 3 > $B/kiss_client.out 2>&1 || fail=1
wait $ksrv 2>/dev/null || true
if grep -q "tx: 54 bytes, from N0TNC txdelay 400 ms" $B/kiss_tcp.out && grep -q "N0DEF-9>APZBST:>status from N0DEF" $B/kiss_client.out; then echo "PASS  KISS over TCP (kiss_client.py <-> kiss_tcp)"
else echo "FAIL  KISS over TCP"; cat $B/kiss_tcp.out $B/kiss_client.out; fail=1; fi

# ---- Winlink over telnet against the fake CMS (127.0.0.1)
PORT=${FAKE_CMS_PORT:-18772}
session() {   # name, fake_cms options, host_wl extra args, expected RESULT pattern
  name=$1; opts=$2; extra=$3; want=$4
  rm -rf $B/wl_$name; mkdir -p $B/wl_$name/card $B/wl_$name/cms
  $B/host_wl $B/wl_$name/card add N0BBS "Hello from MAIL" "Test body line one. Line two." >/dev/null
  $B/host_wl $B/wl_$name/card add friend@example.com "Second" "Another one." >/dev/null
  python3 fake_cms.py --port $PORT --out $B/wl_$name/cms --once --tool $B/lzh_tool $opts > $B/wl_$name/cms.out 2>&1 &
  srv=$!; i=0; while [ $i -lt 50 ] && ! grep -q listening $B/wl_$name/cms.out 2>/dev/null; do i=$((i+1)); sleep 0.1; done
  WL_TESTPASS=testpass $B/host_wl $B/wl_$name/card 127.0.0.1:$PORT N0TEST $extra > $B/wl_$name/client.out 2>&1 || true
  wait $srv 2>/dev/null || true
  if grep -q "$want" $B/wl_$name/client.out; then echo "PASS  session $name: $(grep RESULT $B/wl_$name/client.out)"
  else echo "FAIL  session $name (want '$want')"; cat $B/wl_$name/client.out $B/wl_$name/cms.out; fail=1; fi
}
session plain "--mail 2" "" "RESULT done rx 2/2 defer 0 tx 2/2"
session nocr "--mail 1 --nocr" "" "RESULT done rx 1/1 defer 0 tx 2/2"
session pq "--mail 3 --pq" "pr" "RESULT done rx 3/3 defer 0 tx 2/2"
session pq_none "--mail 1 --pq" "" "RESULT failed rx 0/0 defer 0 tx 0/0 crc_bad 0 err 'secure login asked; no answer available (D13)'"
session pq_wrong "--mail 1 --pq --testpass other" "pr" "RESULT failed.*Secure login failed"
session big "--mail 1 --big" "" "RESULT done rx 1/2 defer 1 tx 2/2"
session six "--mail 6" "" "RESULT done rx 6/6 defer 0 tx 2/2"
# what arrived where: the fake CMS kept our 2 (sizes and CRC good), the store has the server's mail in the inbox and ours in sent
d=$B/wl_plain
n=$(grep -c "got .* crc ok size ok" $d/cms.out || true)
[ "$n" = 2 ] && echo "PASS  fake CMS got our 2 messages intact" || { echo "FAIL  fake CMS got $n intact"; fail=1; }
grep -q "Hello from MAIL" $d/cms/*.b2f && echo "PASS  subject and body on the server side" || { echo "FAIL  message text on the server side"; fail=1; }
l=$($B/host_wl $d/card list)
echo "$l" | grep -q "^1 S " && echo "$l" | grep -q "^2 S " && echo "$l" | grep -c " I 0 FAKE" | grep -q 2 && echo "PASS  store: 2 sent, 2 in the inbox" || { echo "FAIL  store:"; echo "$l"; fail=1; }
$B/host_wl $d/card cat 3 | grep -q "Hello N0TEST, this is test message 1" && echo "PASS  inbox message text" || { echo "FAIL  inbox message text"; fail=1; }
# a second session: nothing left to send, the server's mail is not taken twice (it makes new Mids, so only check ours)
WL_TESTPASS=x python3 fake_cms.py --port $PORT --out $d/cms2 --once --tool $B/lzh_tool --mail 0 > $d/cms2.out 2>&1 & srv=$!
i=0; while [ $i -lt 50 ] && ! grep -q listening $d/cms2.out 2>/dev/null; do i=$((i+1)); sleep 0.1; done
$B/host_wl $d/card 127.0.0.1:$PORT N0TEST > $d/client2.out 2>&1 || true; wait $srv 2>/dev/null || true
grep -q "RESULT done rx 0/0 defer 0 tx 0/0" $d/client2.out && echo "PASS  second session: nothing to send twice" || { echo "FAIL  second session"; cat $d/client2.out; fail=1; }
[ $fail = 0 ] && echo "apps/mail/test/run.sh: ALL PASS" || echo "apps/mail/test/run.sh: FAILED"
exit $fail
