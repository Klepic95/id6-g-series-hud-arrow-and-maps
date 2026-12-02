#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
[ -f "$R/carfiles/LATEST" ] || { echo "SKIPPED: needs files copied from the car - run: sh maptool.sh collect"; exit 0; }
# Rehearsal of visit 2 on fake head units (no car): install / reinstall / uninstall of the boot line and files, the libconn
# guard, remove's guard, and boot.sh's behaviour (link, crash counter, auto switch-off, proof of life).
M=$R; C=$(cat $M/carfiles/LATEST)/files
pass=0; fail=0; chk() { if [ "$2" = "$3" ]; then echo "  ok   $1"; pass=$((pass+1)); else echo "  FAIL $1 ($2 != $3)"; fail=$((fail+1)); fi; }
h() { sha256sum < "$1" | cut -c1-16; }
mk() {  # a fake unit with the real libconn + Connectivity and a start_screen.sh like the car's (st1ng hook on line 2)
  rm -rf $1; mkdir -p $1/bin $1/opt/conn/bin $1/opt/conn/lib/carplay/devctrl $1/fs/sda1 $1/fs/sda0/opt/conn/bin
  cp $C/opt/conn/lib/carplay/devctrl/libconn_carplay.so $1/opt/conn/lib/carplay/devctrl/
  cp $C/opt/conn/bin/Connectivity $1/opt/conn/bin/
  cp $C/opt/conn/bin/Connectivity $1/fs/sda0/opt/conn/bin/
  printf '#!/bin/sh \nCPM_BOOT=/fs/sda1/x/boot.sh; [ -f $CPM_BOOT ] && /bin/ksh $CPM_BOOT > /dev/null 2>&1   # CarPlayMenu boot hook (carplay-advanced.sh)\necho start screen\nexit 0\n' > $1/bin/start_screen.sh
}
T=/tmp/fakeunit-v2; mk $T; before=$(h $T/bin/start_screen.sh)
echo "## install"
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh visit2-install > /tmp/v2.txt 2>&1
chk "hook line is line 3 (after st1ng's)" "$(sed -n 3p $T/bin/start_screen.sh | grep -c 'MapProject boot hook')" 1
chk "only one line added" "$(wc -l < $T/bin/start_screen.sh)" 5
chk "st1ng's line untouched on line 2" "$(sed -n 2p $T/bin/start_screen.sh | grep -c 'CarPlayMenu boot hook')" 1
chk "start_screen.sh still parses" "$(ksh -n $T/bin/start_screen.sh && echo ok)" ok
chk "Connectivity copy identical" "$(h $T/fs/sda1/mapproject/bin/Connectivity)" "$(h $C/opt/conn/bin/Connectivity)"
chk "hook library uploaded" "$(h $T/fs/sda1/mapproject/libcpmap.so)" "$(h $M/build/out/libcpmap.so)"
chk "enable flag set" "$([ -f $T/fs/sda1/mapproject/enable ] && echo yes)" yes
chk "pre-install copy kept" "$(h $T/fs/sda1/mapproject/orig/start_screen.sh)" "$before"
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh visit2-install > /tmp/v2.txt 2>&1
chk "install again: no second line" "$(grep -c 'MapProject boot hook' $T/bin/start_screen.sh)" 1
# visit-2 bug: a re-install while /opt/conn/bin/Connectivity is redirected to our wrapper must still copy BMW's program
cp $M/car/Connectivity.sh $T/opt/conn/bin/Connectivity; rm -f $T/fs/sda1/mapproject/bin/Connectivity
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh visit2-install > /tmp/v2.txt 2>&1
chk "re-install with the redirect active: copy is still BMW's program" "$(h $T/fs/sda1/mapproject/bin/Connectivity)" "$(h $C/opt/conn/bin/Connectivity)"
cp $C/opt/conn/bin/Connectivity $T/opt/conn/bin/Connectivity
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh remove > /tmp/v2.txt 2>&1
chk "remove refused while the boot line is in" "$(grep -c 'visit2-uninstall' /tmp/v2.txt)" 1
echo "## boot.sh (stubbed ln -sP / pidin)"
B=$T/fs/sda1/mapproject; S=/tmp/v2stubs; mkdir -p $S
printf '#!/bin/sh\necho "ln $*" >> /tmp/v2ln.txt\n' > $S/ln; printf '#!/bin/sh\nexit 0\n' > $S/pidin; chmod +x $S/ln $S/pidin
sed "s#^D=/fs/sda1/mapproject#D=$B#; s#^LOG=/dev/shmem/mapproject-boot.log#LOG=/tmp/v2boot.log#" $B/boot.sh > /tmp/v2boot.sh
rm -f /tmp/v2ln.txt /tmp/v2boot.log $B/boot_tries
for i in 1 2 3; do PATH=$S:$PATH ksh /tmp/v2boot.sh; done
chk "3 boots without proof of life: linked 3 times" "$(grep -c 'ln -sP' /tmp/v2ln.txt)" 3
chk "link target is our wrapper" "$(head -1 /tmp/v2ln.txt)" "ln -sP $B/Connectivity.sh /opt/conn/bin/Connectivity"
PATH=$S:$PATH ksh /tmp/v2boot.sh
chk "4th boot: switched off automatically" "$([ -f $B/enable.auto-off ] && [ ! -f $B/enable ] && echo yes)" yes
chk "4th boot: no link" "$(grep -c 'ln -sP' /tmp/v2ln.txt)" 3
touch $B/enable; rm -f $B/enable.auto-off; echo 2 > $B/boot_tries; rm -f /tmp/v2ln.txt
PATH=$S:$PATH ksh /tmp/v2boot.sh; echo 0 > $B/boot_tries   # the hook's proof of life resets the counter
for i in 1 2 3 4 5; do PATH=$S:$PATH ksh /tmp/v2boot.sh; echo 0 > $B/boot_tries; done
chk "with proof of life every boot: stays on" "$([ -f $B/enable ] && echo yes)" yes
cp $B/bin/Connectivity /tmp/v2conn.bak; echo '#!/bin/ksh' > $B/bin/Connectivity; echo 0 > $B/boot_tries; rm -f /tmp/v2ln.txt
PATH=$S:$PATH ksh /tmp/v2boot.sh
chk "wrong copy (a script): not linked" "$([ -f /tmp/v2ln.txt ] && echo linked || echo none)" none
cp /tmp/v2conn.bak $B/bin/Connectivity
rm -f $B/enable; rm -f /tmp/v2ln.txt; PATH=$S:$PATH ksh /tmp/v2boot.sh
chk "enable removed: no link (car as before)" "$([ -f /tmp/v2ln.txt ] && echo linked || echo none)" none
echo "## uninstall"
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh visit2-uninstall > /tmp/v2.txt 2>&1
chk "start_screen.sh byte-identical to before" "$(h $T/bin/start_screen.sh)" "$before"
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh remove > /tmp/v2.txt 2>&1
chk "remove: our folder gone" "$([ -e $T/fs/sda1/mapproject ] && echo present || echo gone)" gone
echo "## a different libconn build"
mk $T; printf 'x' >> $T/opt/conn/lib/carplay/devctrl/libconn_carplay.so; before=$(h $T/bin/start_screen.sh)
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh visit2-install > /tmp/v2.txt 2>&1
chk "refused" "$(grep -c 'not the analysed one' /tmp/v2.txt)" 1
chk "start_screen.sh untouched" "$(h $T/bin/start_screen.sh)" "$before"
chk "nothing uploaded" "$([ -e $T/fs/sda1/mapproject ] && echo present || echo none)" none
echo "RESULT: $pass passed, $fail failed"
