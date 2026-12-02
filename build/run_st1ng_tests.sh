#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# st1ng's host tests (written for macOS) for the KOMBI arrow sender: run on the ORIGINAL and on OUR patched copy, from /tmp copies.
# Linux-only adjustments, in the copies only: macOS stdio names -> glibc, BSD sockaddr (len, family bytes) -> Linux (u16 family).
rm -rf /tmp/st1ng-orig /tmp/st1ng-ours
ORIG=${ST1NG_ORIGINAL:-$R/../nbtevo-carplay-advanced}; [ -d "$ORIG" ] && cp -r "$ORIG" /tmp/st1ng-orig || echo "(st1ng original not found - set ST1NG_ORIGINAL to compare; testing ours only)"
cp -r "$R/st1ng" /tmp/st1ng-ours
for d in /tmp/st1ng-orig /tmp/st1ng-ours; do
  python3 - "$d" <<'PY'
import sys
d = sys.argv[1]
k = open(d + '/src/kombi.h').read()
r = open(d + '/src/rghook.c').read().replace('0x301', '(01 | 0100 | 01000) /* linux test only: O_WRONLY|O_CREAT|O_TRUNC */')
open(d + '/src/rghook.c', 'w').write(r)
k = k.replace('    a.len = sizeof a;\n    a.family = kAfInet;', '    a.len = kAfInet;  // linux test only\n    a.family = 0;')
open(d + '/src/kombi.h', 'w').write(k)
for t in ('tests/test_rgkombi.py', 'tests/test_kombi.py'):
    s = open(d + '/' + t).read()
    s = s.replace("['clang', '-w', '-c'", "['clang', '-w', '-D__stdinp=stdin', '-D__stdoutp=stdout', '-c'")
    s = s.replace("0x601 /* O_WRONLY|O_CREAT|O_TRUNC */", "(01 | 0100 | 01000) /* linux: O_WRONLY|O_CREAT|O_TRUNC */")
    open(d + '/' + t, 'w').write(s)
PY
  echo "######## $d"
  cd $d && timeout 600 python3 -m unittest tests.test_rgkombi tests.test_kombi 2>&1 | tail -4
done
