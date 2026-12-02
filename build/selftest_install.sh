#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# Self-test of the installer's helpers on a fake head unit (no car): first-install menu defaults, keeping the driver's
# choice on later runs, the CarPlay firmware check, and that every entry script parses.
cd "$R"
pass=0 fail=0
chk() { if [ "$2" = "$3" ]; then echo "  ok   $1"; pass=$((pass+1)); else echo "  FAIL $1 (got '$2', want '$3')"; fail=$((fail+1)); fi; }
T=/tmp/fake-hu-install; rm -rf $T; mkdir -p $T/fs/sda1/mapproject $T/opt/conn/lib/carplay/devctrl
export MAPTOOL_TEST_ROOT=$T
C=$T/var/opt/hmi/data/rw/carplaymenu
sh maptool.sh defaults > /dev/null
chk "first install: HUD directions ticked" "$([ -f $C/hud_guidance ] && echo yes)" yes
chk "first install: map row ticked" "$([ -f $C/cluster_map ] && echo yes)" yes
rm $C/cluster_map
sh maptool.sh defaults > /dev/null
chk "reinstall: the driver's unticked map row stays unticked" "$([ -f $C/cluster_map ] && echo yes || echo no)" no
echo "another build" > $T/opt/conn/lib/carplay/devctrl/libconn_carplay.so
sh maptool.sh firmware-ok > /dev/null 2>&1; chk "other CarPlay build: map refused" $? 1
for f in install.sh uninstall.sh tools/map-menu.sh tools/find_host.sh tools/prereqs.sh maptool.sh; do sh -n $f; chk "$f parses" $? 0; done
chk "install.sh --help works" "$(sh install.sh --help | grep -c 'Usage')" 1
rm -rf $T
echo "RESULT: $pass passed, $fail failed"
[ $fail = 0 ]
