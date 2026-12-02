#!/bin/bash
R=$(cd "$(dirname "$0")/../.." && pwd)
# Builds the hook for the host (ASan + UBSan) with the fake BMW library and runs the end-to-end test.
set -e
cd "$R"
B=/tmp/hooktest; mkdir -p $B
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
gcc -O1 -g -fPIC -shared -Wall -Wl,-soname,libconn_carplay.so -o $B/libconn_carplay.so tests/hook/fake_libconn.c -lcrypto
gcc -O1 -g -fPIC -shared -Wall -Wno-unused-function -DCPMAP_HOST -DRX111_HOST $SAN -Isrc/cphook -o $B/libcpmap.so \
    src/cphook/cphook.c src/cphook/rx111.c -ldl -lpthread
gcc -O1 -g -Wall -o $B/hook_driver tests/hook/hook_driver.c -L$B -lconn_carplay -ldl -Wl,-rpath,$B
# ASan must be first in the process when it is in a preloaded library
export ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0
python3 tests/hook/test_hook.py
python3 tests/hook/test_turns.py
python3 tests/hook/test_memory.py
