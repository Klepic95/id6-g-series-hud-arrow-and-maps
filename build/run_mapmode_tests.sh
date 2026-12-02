#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# map-mode tests of the patched arrow sender, in a /tmp copy with the same Linux-only test adjustments as run_st1ng_tests.sh
rm -rf /tmp/st1ng-mm; cp -r "$R/st1ng" /tmp/st1ng-mm; d=/tmp/st1ng-mm
python3 - "$d" <<'PY'
import sys
d = sys.argv[1]
k = open(d + '/src/kombi.h').read()
r = open(d + '/src/rghook.c').read().replace('0x301', '(01 | 0100 | 01000) /* linux test only: O_WRONLY|O_CREAT|O_TRUNC */')
open(d + '/src/rghook.c', 'w').write(r)
k = k.replace('    a.len = sizeof a;\n    a.family = kAfInet;', '    a.len = kAfInet;  // linux test only\n    a.family = 0;')
open(d + '/src/kombi.h', 'w').write(k)
t = d + '/tests/test_rgkombi.py'
s = open(t).read().replace("['clang', '-w', '-c'", "['clang', '-w', '-D__stdinp=stdin', '-D__stdoutp=stdout', '-c'").replace("0x601 /* O_WRONLY|O_CREAT|O_TRUNC */", "(01 | 0100 | 01000) /* linux: O_WRONLY|O_CREAT|O_TRUNC */")
open(t, 'w').write(s)
PY
cd $d && timeout 600 python3 -m unittest -v tests.test_mapmode 2>&1 | grep -E 'ok$|FAIL|ERROR|Ran|OK|Error|assert' | head -30
