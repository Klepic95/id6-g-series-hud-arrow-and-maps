R=$(cd "$(dirname "$0")/.." && pwd)
cd "$R/st1ng-switch"
for f in libCarPlayMenu-hud.so libCarPlayMenu.so librghook-kombi.so; do
  llvm-nm -D --undefined-only ours/$f | awk '{print $NF}' | sort > /tmp/ours.txt
  llvm-nm -D --undefined-only shipped/$f | awk '{print $NF}' | sort > /tmp/shipped.txt
  n1=$(llvm-readelf -d ours/$f | grep NEEDED | awk '{print $NF}' | tr -d '\n'); n2=$(llvm-readelf -d shipped/$f | grep NEEDED | awk '{print $NF}' | tr -d '\n')
  if cmp -s /tmp/ours.txt /tmp/shipped.txt && [ "$n1" = "$n2" ]; then echo "$f: imports and libraries identical to st1ng's"
  else echo "$f: DIFFERENT"; diff /tmp/ours.txt /tmp/shipped.txt; fi
done
