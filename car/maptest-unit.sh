#!/bin/ksh
# maptest-unit.sh - runs ON the head unit (hu-omap), from /fs/sda1/mapproject. Started by maptool.sh on the laptop.
#   ksh maptest-unit.sh preflight    read-only checks (NBT-AAD supervisor's safety checks, done in shell) + library probe
#   ksh maptest-unit.sh inspect      read-only Screen check of the cluster video output
#   ksh maptest-unit.sh test [sec]   display test: shows the test video in the cluster/HUD map window for up to 55 s
#   ksh maptest-unit.sh cleanup      removes the temporary network alias and stops any leftover player (safe to repeat)
# Nothing here starts at boot and nothing in /fs/sda0 (the system area) is touched. Everything lives in /fs/sda1/mapproject.

D=/fs/sda1/mapproject
LIB=$D/libmapplayer.so
ALIAS=160.48.199.120          # the factory map producer's address on the KOMBI network (NBT-AAD G30 profile)
IF=vlan73
HU=160.48.199.119
FLAGS=/net/hu-jacinto/var/opt/sys
export LD_LIBRARY_PATH=/opt/mm/lib:/opt/conn/lib/carplay:/opt/conn/lib/carplay/mmedia:/boot/lib:/lib:/usr/lib:/opt/os/lib:/opt/sys/lib:/opt/core/lib:/opt/car/lib:/lib/graphics/omap5430

say() { echo "$*"; }
fail() { echo "MAPTEST_STOP $*"; exit 1; }

run_lib() {  # run_lib <mode> [env...]  - the player library inside /bin/cat (st1ng's LD_PRELOAD method)
    ( export MAP_MODE=$1; shift; for a in "$@"; do export "$a"; done
      LD_PRELOAD=$LIB exec /bin/cat < /dev/null )
}

preflight() {
    ok=1
    n=$(uname -n)
    [ "$n" = hu-omap ] && say "ok   node $n" || { say "FAIL node is '$n', expected hu-omap"; ok=0; }
    [ -f $LIB ] && say "ok   player present ($(wc -c < $LIB) bytes)" || { say "FAIL $LIB missing"; ok=0; }
    if [ -d $FLAGS ]; then
        if [ -e $FLAGS/APIX_DRIVER_OFF ] || [ -e $FLAGS/APIX_DFE_1920 ]; then say "FAIL APIX flag set in $FLAGS"; ok=0
        else say "ok   no APIX override flags"; fi
    else say "FAIL $FLAGS not readable"; ok=0; fi
    if ifconfig $IF 2>/dev/null | grep -q "inet $HU "; then say "ok   $IF has $HU"
    else say "FAIL $IF does not have $HU (not an Ethernet KOMBI car?)"; ok=0; fi
    if ifconfig -a 2>/dev/null | grep -qE "inet (alias )?$ALIAS "; then say "WARN alias $ALIAS already present (left over? run cleanup)"; ok=0
    else say "ok   $ALIAS free on this unit"; fi
    if arp -n $ALIAS 2>/dev/null | grep -qi '[0-9a-f][0-9a-f]:[0-9a-f][0-9a-f]:'; then say "FAIL another device answers on $ALIAS"; ok=0
    else say "ok   no other device on $ALIAS"; fi
    ls /dev/screen >/dev/null 2>&1 && say "ok   /dev/screen present" || { say "FAIL no /dev/screen"; ok=0; }
    if pidin -p mm-ipod >/dev/null 2>&1 || pidin | grep -q mm-ipod; then say "info mm-ipod running"; fi
    [ -e /dev/shmem/nbt-aad-kombi-video.active ] && say "WARN a player marker exists (/dev/shmem/nbt-aad-kombi-video.active)"
    say "---- library probe (read-only)"
    run_lib probe
    [ $? = 0 ] || ok=0
    [ $ok = 1 ] && say "MAPTEST_PREFLIGHT_OK" || say "MAPTEST_PREFLIGHT_FAILED"
    [ $ok = 1 ]
}

cleanup() {
    if [ -f $D/pids ]; then
        for p in $(cat $D/pids); do kill -0 $p 2>/dev/null && { kill -TERM $p; say "stopped player/sender pid $p"; }; done
        sleep 4
        for p in $(cat $D/pids); do kill -0 $p 2>/dev/null && { kill -KILL $p; say "forced stop pid $p"; }; done
        rm -f $D/pids
    fi
    if ifconfig -a 2>/dev/null | grep -qE "inet (alias )?$ALIAS "; then
        ifconfig $IF inet $ALIAS -alias && say "alias $ALIAS removed" || say "WARN could not remove alias $ALIAS"
    else say "alias $ALIAS not present"; fi
    rm -f /dev/shmem/nbt-aad-kombi-video.active
    say "MAPTEST_CLEANUP_DONE"
}

test_display() {
    secs=${1:-55}
    preflight || fail "preflight failed - nothing was started"
    say "---- inspect (read-only Screen check)"
    run_lib inspect || fail "Screen inspection failed - nothing was started"
    trap 'cleanup' EXIT INT TERM HUP
    ifconfig $IF inet $ALIAS netmask 255.255.255.255 alias || fail "could not add alias $ALIAS"
    say "alias $ALIAS added (temporary; removed at the end)"
    say "---- player start (stops by itself after 65 s)"
    run_lib play > $D/player.log 2>&1 &
    PP=$!
    echo "$PP" > $D/pids
    sleep 1
    say "---- sending test video for $secs s: look at the cluster (and HUD)"
    run_lib send MAP_FILE=$D/maptest.acp1 > $D/sender.log 2>&1 &
    SP=$!
    echo "$PP $SP" > $D/pids
    i=0
    while [ $i -lt $((secs + 12)) ] && kill -0 $PP 2>/dev/null; do sleep 1; i=$((i + 1)); done
    kill -0 $SP 2>/dev/null && kill -TERM $SP
    kill -0 $PP 2>/dev/null && { kill -TERM $PP; sleep 4; }
    say "---- player log"; cat $D/player.log
    say "---- sender log"; cat $D/sender.log
    grep -q 'AA_CLUSTER_POST' $D/player.log && say "MAPTEST_FRAMES_POSTED" || say "MAPTEST_NO_FRAMES_POSTED"
}

case "$1" in
    preflight) preflight ;;
    inspect) run_lib inspect ;;
    test) test_display "$2" ;;
    cleanup) cleanup ;;
    *) echo "usage: $0 preflight|inspect|test [seconds]|cleanup"; exit 2 ;;
esac
