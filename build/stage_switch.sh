#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# Stages the st1ng menu-switch package (st1ng-switch/): our rebuilt st1ng files (ours/) + the st1ng originals they replace
# (shipped/, hashes for the install guard). shipped/ and the patch are refreshed only when st1ng's original download is
# available (ST1NG_ORIGINAL, default ../nbtevo-carplay-advanced next to this repo); otherwise the copies in the repo are kept.
set -e
cd "$R"
bash build/rebuild_st1ng.sh >/dev/null
S=st1ng-switch; mkdir -p $S/ours $S/shipped
P=st1ng/plugin
cp $P/libCarPlayMenu.so $P/libCarPlayMenu-hud.so $P/CarPlayMenu.xml $P/CarPlayMenu-hud.xml $P/CarPlayMenu_ALL_Texts.zip $P/librghook-kombi.so $S/ours/
ORIG=${ST1NG_ORIGINAL:-$R/../nbtevo-carplay-advanced}
if [ -d "$ORIG/plugin" ]; then
    O=$ORIG/plugin
    cp $O/libCarPlayMenu.so $O/libCarPlayMenu-hud.so $O/CarPlayMenu.xml $O/CarPlayMenu-hud.xml $O/CarPlayMenu_ALL_Texts.zip $O/librghook-kombi.so $S/shipped/
    diff -ru "$ORIG/src" st1ng/src > $S/st1ng-map-switch.patch || true
    diff -u $O/CarPlayMenu.xml $P/CarPlayMenu.xml >> $S/st1ng-map-switch.patch || true
    diff -u "$ORIG/build.sh" st1ng/build.sh >> $S/st1ng-map-switch.patch || true
    echo "patch: $(grep -c '^[+-][^+-]' $S/st1ng-map-switch.patch) changed lines"
else
    echo "(st1ng original not found: st1ng-switch/shipped and the patch kept as they are)"
fi
(cd $S && sha256sum ours/* shipped/* > SHA256SUMS)
echo "staged:"; awk '{print substr($1,1,12), $2}' $S/SHA256SUMS
grep -c 'action="112"' $S/ours/CarPlayMenu-hud.xml | sed 's/^/HUD-only menu has the map row: /'
