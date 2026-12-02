#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# Rebuild st1ng's binaries with our WSL toolchain (clang 14 + lld 14) to prove the toolchain makes car-compatible output.
set -e
cd "$R/st1ng"
mkdir -p bin; ln -sf "$(command -v llvm-nm)" bin/nm; export PATH="$PWD/bin:$PATH"
export LLD=$(command -v ld.lld)
sed 's#^\#!/bin/zsh#\#!/bin/bash#' build.sh > build-bash.sh
bash build-bash.sh > build.log 2>&1 || { tail -30 build.log; exit 1; }
echo BUILD_OK
for f in shipped/*.so; do b=$(basename $f); [ -f plugin/$b ] || continue
  printf '%-26s shipped %7d  ours %7d   ' $b $(stat -c%s $f) $(stat -c%s plugin/$b)
  a=$(llvm-nm -D --undefined-only $f | awk '{print $NF}' | sort | md5sum | cut -c1-8); c=$(llvm-nm -D --undefined-only plugin/$b | awk '{print $NF}' | sort | md5sum | cut -c1-8)
  n1=$(llvm-readelf -d $f | grep NEEDED | awk '{print $NF}' | tr -d '\n'); n2=$(llvm-readelf -d plugin/$b | grep NEEDED | awk '{print $NF}' | tr -d '\n')
  echo "imports $([ $a = $c ] && echo SAME || echo DIFF)  needed $([ "$n1" = "$n2" ] && echo SAME || echo DIFF) $n2"
done
