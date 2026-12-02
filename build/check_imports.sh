R=$(cd "$(dirname "$0")/.." && pwd)
[ -f "$R/carfiles/LATEST" ] || { echo "SKIPPED: needs files copied from the car - run: sh maptool.sh collect"; exit 0; }
cd "$R"; bash build/build.sh 2>&1 | grep -E 'warning|error' ; C=$(cat carfiles/LATEST)
for lib in libmapplayer.so libcpmap.so; do
  llvm-nm -D --undefined-only build/out/$lib | awk '{print $NF}' | sort -u > /tmp/imp.txt
  miss=$(comm -23 /tmp/imp.txt $C/car-exports.txt | tr '\n' ' ')
  echo "$lib: $(wc -l < /tmp/imp.txt) imports, missing in the car's libc/libsocket/libscreen: ${miss:-none}"
done
L=$C/files/opt/conn/lib/carplay/devctrl/libconn_carplay.so
for s in $(grep -o '"[A-Za-z_][A-Za-z0-9_]*"' src/cphook/cphook.c | tr -d '"' | sort -u); do
  case $s in AirPlay*|CF*|kCFL*|_Z2*|Pairing*|Server*|AES_CTR*|chacha*) grep -qE " $s\$" /tmp/lc_exports.txt || echo "  libconn lacks: $s";; esac
done; echo "libconn lookups checked"
