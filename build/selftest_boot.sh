#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# Self-test of car/boot.sh (the map hook's start-up and safety switch) on a fake head unit: the 2-minute healthy-start reset,
# the auto-off after 3 unhealthy starts, the automatic retry after 20 stock starts, and that a manual "off" never retries.
# BMW's process list (pidin) and the path-manager link (ln -sP) are simulated; the 2-minute wait is shortened to 1 s.
T=/tmp/selftest-boot; rm -rf $T; mkdir -p $T/d/bin $T/bin
for f in libcpmap.so Connectivity.sh cpmap.conf mapsvc.sh libmapplayer.so; do echo x > $T/d/$f; done
head -c 1100000 /dev/zero > $T/d/bin/Connectivity
printf '#!/bin/sh\n[ -f %s/running ] && echo " 123 Connectivity"\nexit 0\n' $T > $T/bin/pidin; chmod 755 $T/bin/pidin
printf '#!/bin/sh\nexit 0\n' > $T/bin/ln; chmod 755 $T/bin/ln
sed -e "s#^D=/fs/sda1/mapproject#D=$T/d#" -e "s#^LOG=/dev/shmem/mapproject-boot.log#LOG=$T/boot.log#" -e 's/sleep 120/sleep 1/' \
    -e 's#ksh $D/mapsvc.sh boot#true#' "$R/car/boot.sh" > $T/boot.sh
export PATH=$T/bin:$PATH
pass=0 fail=0
chk() { if [ "$2" = "$3" ]; then echo "  ok   $1"; pass=$((pass+1)); else echo "  FAIL $1 (got '$2', want '$3')"; fail=$((fail+1)); fi; }
state() { [ -f $T/d/enable ] && echo on || { [ -f $T/d/enable.auto-off ] && echo auto-off || echo off; }; }
start() { ksh $T/boot.sh; sleep "${1:-2}"; }   # one head-unit start, then wait past the (shortened) 2 minutes

echo "== healthy starts without the iPhone (Connectivity keeps running)"
echo 1 > $T/d/enable; touch $T/running
for i in 1 2 3 4 5; do start; done
chk "5 starts: counter back to 0 each time" "$(cat $T/d/boot_tries)" 0
chk "the map stays on" "$(state)" on

echo "== a real crash loop (Connectivity gone each time)"
rm -f $T/running
for i in 1 2 3; do start 1.5; done
chk "counter climbs to 3" "$(cat $T/d/boot_tries)" 3
start 1
chk "4th start: switched off automatically" "$(state)" auto-off

echo "== automatic retry after 20 stock starts"
for i in $(seq 1 19); do ksh $T/boot.sh; done
chk "19 starts: still off, counting" "$(state) $(cat $T/d/auto_off_starts)" "auto-off 19"
touch $T/running
start 2
chk "20th start: the map hook is tried again" "$(state)" on
chk "and that start was healthy: counter 0" "$(cat $T/d/boot_tries)" 0
chk "retry count cleared" "$([ -f $T/d/auto_off_starts ] && echo left || echo cleared)" cleared

echo "== a retry in a still-broken car switches off again after 3 crashed starts"
mv $T/d/enable $T/d/enable.auto-off; echo 19 > $T/d/auto_off_starts; rm -f $T/running
start 1.5
chk "retry start (crashes): hook on, counter 1" "$(state) $(cat $T/d/boot_tries)" "on 1"
start 1.5; start 1.5; start 1
chk "after 3 crashed starts: off again" "$(state)" auto-off
chk "retry count starts again from 0" "$([ -f $T/d/auto_off_starts ] && cat $T/d/auto_off_starts || echo 0)" 0

echo "== manual off (no enable, no enable.auto-off) never retries"
rm -f $T/d/enable $T/d/enable.auto-off $T/d/auto_off_starts
for i in $(seq 1 25); do ksh $T/boot.sh; done
chk "25 starts later: still off" "$(state)" off

echo "== a short wake-up (ends before 2 minutes) counts once, the next healthy start clears it"
echo 1 > $T/d/enable; echo 0 > $T/d/boot_tries; touch $T/running
sed 's/sleep 1$/sleep 30/' $T/boot.sh > $T/boot-short.sh; ksh $T/boot-short.sh; sleep 1; pkill -f "sleep 30" 2>/dev/null
chk "short wake-up: counter 1" "$(cat $T/d/boot_tries)" 1
start 2
chk "next healthy start: counter 0" "$(cat $T/d/boot_tries)" 0

rm -rf $T
echo "RESULT: $pass passed, $fail failed"
[ $fail = 0 ]
