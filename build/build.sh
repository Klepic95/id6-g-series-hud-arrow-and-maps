#!/bin/bash
# Builds libmapplayer.so for NBT Evo (QNX 6.5, ARMv7 Cortex-A15) with clang + ld.lld only - no QNX SDK.
# Same method st1ng uses for its car-proven binaries: freestanding compile, empty soname stand-ins for the car's libraries.
set -e
cd "$(dirname "$0")/.."
OUT=build/out; mkdir -p $OUT/stubs $OUT/obj
RES=$(clang -print-resource-dir)
CF=(-target armv7-none-eabi -mcpu=cortex-a15 -mfloat-abi=soft -marm -ffreestanding -fPIC -O2 -fno-exceptions -fno-rtti
    -fno-threadsafe-statics -fvisibility=hidden -fno-builtin -nostdinc -isystem "$RES/include" -isystem src/qnxsys -Isrc/qnxsys -Isrc/aad
    -D__QNXNTO__ -D_QNX_SOURCE -DNBT_CLUSTER_VIDEO -DNBT_CLUSTER_PROFILE_G30 -mno-unaligned-access)
CXF=("${CF[@]}" -std=gnu++11 -Wno-everything)
LD=(ld.lld -shared -z max-page-size=4096 -z common-page-size=4096 -z norelro -z noseparate-code --no-rosegment
    --hash-style=sysv --no-eh-frame-hdr -z nognustack --allow-shlib-undefined)
V=src/aad/cluster/video
clang "${CXF[@]}" -Dmain=aad_player_main -c $V/player.cpp -o $OUT/obj/player.o
clang "${CXF[@]}" -c $V/hardware_decoder.cpp -o $OUT/obj/hardware_decoder.o
clang "${CXF[@]}" -c src/ours/entry.cpp -o $OUT/obj/entry.o
clang "${CXF[@]}" -c src/ours/rt.cpp -o $OUT/obj/rt.o
# soname stand-ins (empty): the dynamic linker binds the real car libraries at run time
echo > $OUT/stubs/empty.c
clang -target armv7-none-eabi -ffreestanding -fPIC -c $OUT/stubs/empty.c -o $OUT/stubs/empty.o
for s in libc.so.3 libsocket.so.3 libscreen.so.1; do "${LD[@]}" -soname $s -o $OUT/stubs/$s $OUT/stubs/empty.o; done
"${LD[@]}" -soname libmapplayer.so -o $OUT/libmapplayer.so $OUT/obj/*.o -L$OUT/stubs -l:libscreen.so.1 -l:libsocket.so.3 -l:libc.so.3 --version-script build/local.map
llvm-strip --strip-all $OUT/libmapplayer.so
echo "== built $(stat -c%s $OUT/libmapplayer.so) bytes"
echo "== NEEDED:"; llvm-readelf -d $OUT/libmapplayer.so | awk '/NEEDED/{print "   ",$NF}'
echo "== imports (resolved by the car's libraries at run time):"
llvm-nm -D --undefined-only $OUT/libmapplayer.so | awk '{print $NF}' | sort | tr '\n' ' '; echo
echo "== exported (should be only the init/linker symbols):"; llvm-nm -D --defined-only $OUT/libmapplayer.so | awk '{print $NF}' | tr '\n' ' '; echo
llvm-readelf -A $OUT/libmapplayer.so | grep -E 'Tag_CPU_name|Tag_ABI_FP|Tag_DIV' || true

# ---- libcpmap.so: the CarPlay cluster hook, preloaded into Connectivity --------------------------------------------------
CF=(-target armv7-none-eabi -mcpu=cortex-a15 -mfloat-abi=soft -marm -ffreestanding -fPIC -O2 -fno-builtin -nostdinc
    -isystem "$RES/include" -isystem src/qnxsys -Isrc/qnxsys -Isrc/cphook -mno-unaligned-access -fvisibility=hidden -Wall -Wno-unused-function)
clang "${CF[@]}" -std=gnu11 -c src/cphook/cphook.c -o $OUT/obj-hook-cphook.o
clang "${CF[@]}" -std=gnu11 -c src/cphook/rx111.c -o $OUT/obj-hook-rx111.o
clang "${CXF[@]}" -c src/ours/rt.cpp -o $OUT/obj-hook-rt.o
"${LD[@]}" -soname libcpmap.so -o $OUT/libcpmap.so $OUT/obj-hook-*.o -L$OUT/stubs -l:libsocket.so.3 -l:libc.so.3 --version-script build/hook.map
llvm-strip --strip-all $OUT/libcpmap.so
echo "== libcpmap.so $(stat -c%s $OUT/libcpmap.so) bytes; exports: $(llvm-nm -D --defined-only $OUT/libcpmap.so | awk '{print $NF}' | tr '\n' ' ')"
echo "== libcpmap.so imports: $(llvm-nm -D --undefined-only $OUT/libcpmap.so | awk '{print $NF}' | tr '\n' ' ')"
