#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# Rehearsal of maptool.sh on fake head-unit trees (no car): upload, switch install/revert (full + HUD-only menu), refuse, remove.
M=$R; S=$M/st1ng-switch/shipped; O=$M/st1ng-switch/ours
h() { sha256sum < "$1" | cut -c1-12; }
pass=0; fail=0; chk() { if [ "$2" = "$3" ]; then echo "  ok   $1"; pass=$((pass+1)); else echo "  FAIL $1 ($2 != $3)"; fail=$((fail+1)); fi; }
mk() {  # mk <root> <full|hud>
  rm -rf $1; P=$1/var/opt/hmi/data/rw/Plugins/CarPlayMenu; mkdir -p $P $1/fs/sda1 $1/var/opt/hmi/data/rw/carplaymenu
  if [ $2 = full ]; then cp $S/libCarPlayMenu.so $S/CarPlayMenu.xml $P/; else cp $S/libCarPlayMenu-hud.so $P/libCarPlayMenu.so; cp $S/CarPlayMenu-hud.xml $P/CarPlayMenu.xml; fi
  cp $S/CarPlayMenu_ALL_Texts.zip $P/; cp $S/librghook-kombi.so $P/librghook.so; echo keep > $P/boot.sh
}
for menu in full hud; do
  T=/tmp/fakeunit-$menu; mk $T $menu; P=$T/var/opt/hmi/data/rw/Plugins/CarPlayMenu
  sfx=; [ $menu = hud ] && sfx=-hud
  echo "## $menu menu"
  before=$(cd $P && sha256sum * | sha256sum | cut -c1-12)
  MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh upload > /tmp/o.txt 2>&1; chk "upload: player on unit" "$(h $T/fs/sda1/mapproject/libmapplayer.so)" "$(h $M/build/out/libmapplayer.so)"
  MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh switch-install > /tmp/o.txt 2>&1
  chk "install: menu lib = ours$sfx" "$(h $P/libCarPlayMenu.so)" "$(h $O/libCarPlayMenu$sfx.so)"
  chk "install: menu xml = ours$sfx" "$(h $P/CarPlayMenu.xml)" "$(h $O/CarPlayMenu$sfx.xml)"
  chk "install: librghook.so = ours" "$(h $P/librghook.so)" "$(h $O/librghook-kombi.so)"
  chk "install: boot.sh untouched" "$(cat $P/boot.sh)" "keep"
  MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh switch-install > /tmp/o.txt 2>&1; chk "install again: no-op" "$(grep -c 'already installed' /tmp/o.txt)" "1"
  MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh remove > /tmp/o.txt 2>&1; chk "remove refused while switch installed" "$(grep -c 'switch-revert' /tmp/o.txt)" "1"
  touch $T/var/opt/hmi/data/rw/carplaymenu/cluster_map; touch $T/var/opt/hmi/data/rw/carplaymenu/cluster_turns
  MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh switch-revert > /tmp/o.txt 2>&1
  chk "revert: plugin folder identical to before" "$(cd $P && sha256sum * | sha256sum | cut -c1-12)" "$before"
  chk "revert: switch file removed" "$([ -e $T/var/opt/hmi/data/rw/carplaymenu/cluster_map ] && echo present || echo gone)" "gone"
  chk "revert: turns switch file removed" "$([ -e $T/var/opt/hmi/data/rw/carplaymenu/cluster_turns ] && echo present || echo gone)" "gone"
  MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh remove > /tmp/o.txt 2>&1; chk "remove: our folder gone" "$([ -e $T/fs/sda1/mapproject ] && echo present || echo gone)" "gone"
done
echo "## unknown st1ng version"
T=/tmp/fakeunit-x; mk $T full; echo other > $T/var/opt/hmi/data/rw/Plugins/CarPlayMenu/libCarPlayMenu.so; before=$(cd $T && find . -type f | xargs sha256sum | sha256sum)
MAPTOOL_TEST_ROOT=$T sh $M/maptool.sh switch-install > /tmp/o.txt 2>&1
chk "refused" "$(grep -c 'nothing changed' /tmp/o.txt)" "1"
chk "nothing changed" "$(cd $T && find . -type f | xargs sha256sum | sha256sum)" "$before"
echo "RESULT: $pass passed, $fail failed"
