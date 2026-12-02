#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# Builds rx111 for the host (ASan + UBSan) and runs the end-to-end test. Needs: gcc, libssl-dev, python3-cryptography, ffmpeg.
set -e
export DEBIAN_FRONTEND=noninteractive
python3 -c 'import cryptography' 2>/dev/null || apt-get install -y -qq python3-cryptography >/dev/null
[ -f /usr/include/openssl/evp.h ] || apt-get install -y -qq libssl-dev >/dev/null
cd "$R"
mkdir -p /tmp/rx111test
gcc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -DRX111_HOST -Isrc/cphook \
    src/cphook/rx111.c tests/rx111_host.c -lcrypto -o /tmp/rx111test/rx111_host
python3 tests/test_rx111.py
