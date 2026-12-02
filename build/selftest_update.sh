#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
[ -f "$R/carfiles/LATEST" ] || { echo "SKIPPED: needs files copied from the car - run: sh maptool.sh collect"; exit 0; }
# Rehearsal of "maptool.sh update" on fake units: hook files + the right st1ng variant, only with st1ng's backup present.
M=$R; C=$(cat $M/carfiles/LATEST)/files; SW=$M/st1ng-switch
pass=0; fail=0; chk() { if [ "$2" = "$3" ]; then echo "  ok   $1"; pass=$((pass+1)); else echo "  FAIL $1 ($2 != $3)"; fail=$((fail+1)); fi; }
h() { sha256sum < "$1" | cut -c1-16; }
mk() {  # <root> <hud|full> <backup yes|no>
  rm -rf $1; mkdir -p $1/bin $1/opt/conn/bin $1/opt/conn/lib/carplay/devctrl $1/fs/sda1 $1/fs/sda0/opt/conn/bin
  cp $C/opt/conn/lib/carplay/devctrl/libconn_carplay.so $1/opt/conn/lib/carplay/devctrl/
  cp $C/opt/conn/bin/Connectivity $1/opt/conn/bin/; cp $C/opt/conn/bin/Connectivity $1/fs/sda0/opt/conn/bin/
  printf '#!/bin/sh \necho start\n' > $1/bin/start_screen.sh
  P=$1/var/opt/hmi/data/rw/Plugins/CarPlayMenu; mkdir -p $P
  s=; [ $2 = hud ] && s=-hud
  cp $SW/shipped/libCarPlayMenu$s.so $P/libCarPlayMenu.so; cp $SW/shipped/CarPlayMenu$s.xml $P/CarPlayMenu.xml
  cp $SW/shipped/CarPlayMenu_ALL_Texts.zip $P/; cp $SW/shipped/librghook-kombi.so $P/librghook.so
  if [ $3 = yes ]; then mkdir -p $1/fs/sda1/mapproject/st1ng-backup; cp $P/libCarPlayMenu.so $P/CarPlayMenu.xml $P/CarPlayMenu_ALL_Texts.zip $P/librghook.so $1/fs/sda1/mapproject/st1ng-backup/; fi
}
for v in hud full; do
  T=/tmp/fu-$v; mk $T $v yes; P=$T/var/opt/hmi/data/rw/Plugins/CarPlayMenu; s=; [ $v = hud ] && s=-hud
  MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh update > /tmp/fu.txt 2>&1
  echo "## $v menu, backup present"
  chk "hook uploaded" "$(h $T/fs/sda1/mapproject/libcpmap.so)" "$(h $M/build/out/libcpmap.so)"
  chk "settings uploaded" "$(h $T/fs/sda1/mapproject/cpmap.conf)" "$(h $M/car/cpmap.conf)"
  chk "menu = ours$s" "$(h $P/libCarPlayMenu.so)" "$(h $SW/ours/libCarPlayMenu$s.so)"
  chk "menu xml = ours$s" "$(h $P/CarPlayMenu.xml)" "$(h $SW/ours/CarPlayMenu$s.xml)"
  chk "arrow sender = ours" "$(h $P/librghook.so)" "$(h $SW/ours/librghook-kombi.so)"
  chk "st1ng backup untouched" "$(h $T/fs/sda1/mapproject/st1ng-backup/libCarPlayMenu.so)" "$(h $SW/shipped/libCarPlayMenu$s.so)"
  MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh switch-revert > /tmp/fu.txt 2>&1
  chk "switch-revert: st1ng's original menu back" "$(h $P/libCarPlayMenu.so)" "$(h $SW/shipped/libCarPlayMenu$s.so)"
  chk "switch-revert: st1ng's original arrows back" "$(h $P/librghook.so)" "$(h $SW/shipped/librghook-kombi.so)"
done
echo "## no backup on the unit"
T=/tmp/fu-nb; mk $T hud no; P=$T/var/opt/hmi/data/rw/Plugins/CarPlayMenu
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh update > /tmp/fu.txt 2>&1
chk "st1ng menu not touched" "$(h $P/libCarPlayMenu.so)" "$(h $SW/shipped/libCarPlayMenu-hud.so)"
chk "said why" "$(grep -c 'no backup on the unit' /tmp/fu.txt)" 1
echo "RESULT: $pass passed, $fail failed"
