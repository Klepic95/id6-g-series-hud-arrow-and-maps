#!/bin/bash
R=$(cd "$(dirname "$0")/.." && pwd)
# builds the st1ng switch package and checks the menu: ids unique, zoom rows in both menus, texts, imports as st1ng's
cd "$R"
bash build/stage_switch.sh 2>&1 | tail -2
R=$R python3 - <<'PY'
import re, zipfile, xml.etree.ElementTree as ET
import os
SW = os.environ['R'] + '/st1ng-switch/ours/'
ok = True
for f in ('CarPlayMenu.xml', 'CarPlayMenu-hud.xml'):
    t = open(SW + f).read()
    app = ET.fromstring(t[t.index('<pluginApps'):]).find('pluginApp')
    ids = [int(e.get('id')) for e in app.iter() if e.get('id') is not None]
    dup = sorted({i for i in ids if ids.count(i) > 1})
    actions = {int(a.get('id')) for a in app.find('actions') if a.get('id')}
    models = {int(m.get('id')) for m in app.find('models')}
    comps = [c for st in app.find('hmiStates') for c in st.find('components')]
    missing = [(c.tag, c.get('action'), c.get('model')) for c in comps
               if (c.get('action') and int(c.get('action')) not in actions) or (c.get('model') and int(c.get('model')) not in models)
               or (c.get('textModel') and int(c.get('textModel')) not in models)]
    zoom = [c.get('action') for c in comps if c.get('action') in ('116', '117')]
    turns = [(c.tag, c.get('model'), c.get('textModel')) for c in comps if c.get('action') == '122']
    print('%-22s ids unique: %s  references resolve: %s  zoom rows: %s  turns row: %s' % (f, 'yes' if not dup else dup, 'yes' if not missing else missing, zoom, turns))
    ok &= not dup and not missing and zoom == ['116', '117'] and turns == [('checkbox', '123', '124')]
z = zipfile.ZipFile(SW + 'CarPlayMenu_ALL_Texts.zip')
en = z.read('en-UK.txt').decode()
for k in ('26=Map in cluster instead of arrows', '27=Map zoom in', '28=Map zoom out', '29=Map with turns and street names'):
    print('texts:', k, 'present' if k in en else 'MISSING'); ok &= k in en
print('MENU CHECK', 'PASS' if ok else 'FAIL')
PY
bash build/cmp_st1ng_imports.sh
llvm-nm -D --undefined-only st1ng-switch/ours/libCarPlayMenu-hud.so | grep -cE ' (open|write|close)$' | sed 's/^/menu imports open\/write\/close (already used by st1ng): /'
