#!/usr/bin/env python3
"""Host test of the iDrive row "Map with turns and street names" (cpmap.conf turns_switch) in libcpmap.so.
The fake iPhone streams type 111 the whole time; the test plays its suggestUI lists and flips the row's file:
  row off                        -> the map page only (as before the row existed)
  row on, page offered           -> showUI maps:/car/instrumentcluster at once (no restart)
  row off again                  -> back to the map page
  iPhone stops offering the page -> map page; offers it again -> turn page
  iPhone withdraws right after   -> turn page given up for this session; when it comes back: map page
Also: a session with the row on but the page never offered never asks for it."""
import os, socket, struct, subprocess, sys, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from test_rx111 import make_stream, header
from test_hook import aes_keys, B
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

MAP, TURNS, CARD = 'maps:/car/instrumentcluster/map', 'maps:/car/instrumentcluster', 'maps:/car/instrumentcluster/instructioncard'


def players(srv, stop):
    """accepts the map player connection again after every release, reads and drops everything"""
    srv.settimeout(0.2)
    conns = []
    while not stop.is_set():
        try:
            c, _ = srv.accept()
        except socket.timeout:
            continue
        except OSError:
            break
        c.sendall(struct.pack('>II', 0x41435031, 1))
        c.settimeout(0.05)
        conns.append(c)
        def drain(c=c):
            while not stop.is_set():
                try:
                    if not c.recv(65536):
                        return
                except socket.timeout:
                    pass
                except OSError:
                    return
        threading.Thread(target=drain, daemon=True).start()
    for c in conns:
        c.close()


def session(name, steps, avcc, units, guard_ms=1500, extra_conf='', keep_level=False):
    row = B + '/cluster_turns-' + name
    mapsw = B + '/cluster_map-' + name
    conf, log, evf = B + '/cpmap-t-%s.conf' % name, B + '/cpmap-t-%s.log' % name, B + '/events-t-%s.txt' % name
    zl, arrow = B + '/zoom_level-' + name, B + '/arrow-' + name
    zin, zout = B + '/zin-' + name, B + '/zout-' + name
    for f in (row, log, arrow, zin, zout) + (() if keep_level else (zl,)):
        if os.path.exists(f):
            os.remove(f)
    open(mapsw, 'w').write('1')
    open(conf, 'w').write('enable=1\nport=-55031\nsuggest=1\nshowui=1\nkeyframe_ms=4000\nswitch=%s\nturns_switch=%s\n'
                          'turns_url=%s\nturns_guard_ms=%d\n' % (mapsw, row, TURNS, guard_ms) + extra_conf)
    env = dict(os.environ, LD_PRELOAD=B + '/libcpmap.so', LD_LIBRARY_PATH=B, CPMAP_CONF=conf, CPMAP_LOG=log, FAKE_EVENTS=evf,
               CPMAP_WANTED=B + '/wanted-t-' + name, CPMAP_ZOOM_LEVEL=zl, CPMAP_ARROW=arrow,
               CPMAP_ZOOM_IN=zin, CPMAP_ZOOM_OUT=zout)
    srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); srv.bind(('127.0.0.1', 34980)); srv.listen(4)
    stop = threading.Event()
    threading.Thread(target=players, args=(srv, stop), daemon=True).start()
    d = subprocess.Popen([B + '/hook_driver', 'aes'], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    out = []
    while True:
        l = d.stdout.readline()
        out.append(l.strip())
        if l.startswith('PORT') or not l:
            break
    port = int(out[-1].split()[1]) if out[-1].startswith('PORT') else 0
    marks = []  # (step label, hook log size before the step)
    if port:
        s = socket.create_connection(('127.0.0.1', port))
        s.sendall(header(len(avcc), 1) + avcc)
        key, iv = aes_keys(); enc = Cipher(algorithms.AES(key), modes.CTR(iv)).encryptor()
        sending = threading.Event(); sending.set()
        def stream():
            i = 0
            while sending.is_set():
                body = b''.join(struct.pack('>I', len(n)) + n for n in units[i % len(units)])
                try:
                    s.sendall(header(len(body), 0, i) + enc.update(body))
                except OSError:
                    return
                i += 1
                time.sleep(1 / 30)
        tx = threading.Thread(target=stream, daemon=True); tx.start()
        time.sleep(0.6)
        for step in steps:
            label, act = step[0], step[1]
            marks.append((label, os.path.getsize(log) if os.path.exists(log) else 0))
            if act == 'arrow on':
                open(arrow, 'w').write('1')
            elif act == 'arrow off':
                os.remove(arrow)
            elif act in ('zoom in', 'zoom out'):
                open(zin if act == 'zoom in' else zout, 'w').write('1')
            elif act == 'row on':
                open(row, 'w').write('1')
            elif act == 'row off':
                os.remove(row)
            elif act.startswith('S'):
                d.stdin.write(act + '\n'); d.stdin.flush()
                out.append(d.stdout.readline().strip())
            time.sleep(step[2] if len(step) > 2 else 0.6 if act != 'wait' else 2.0)
        marks.append(('end', os.path.getsize(log)))
        sending.clear(); tx.join(2)
        s.close()
        time.sleep(0.8)
    d.stdin.write('done\n'); d.stdin.flush()
    out += d.communicate(timeout=60)[0].strip().splitlines()
    stop.set(); srv.close()
    hooklog = open(log).read() if os.path.exists(log) else ''
    # the hook log of each step: what it was cut into
    parts = {}
    for (label, a), (_, b) in zip(marks, marks[1:]):
        parts[label] = hooklog[a:b]
    zlv = open(zl).read().strip() if os.path.exists(zl) else None
    return d.returncode, out, hooklog, parts, zlv


def shown(part):
    """the pages asked for with showUI in this part of the hook log"""
    r = []
    for l in part.splitlines():
        if 'sent showUI ' in l:
            r.append(l.split('sent showUI ', 1)[1].rsplit(' to the iPhone', 1)[0])
    return r


def main():
    avcc, units = make_stream(2)
    ok_all = True

    steps = [
        ('1 row off, iPhone offers map + turn page', 'S %s %s' % (MAP, TURNS)),
        ('2 row ticked', 'row on'),
        ('3 row unticked', 'row off'),
        ('4 row ticked again', 'row on'),
        ('5 iPhone stops offering the turn page', 'S %s' % MAP),
        ('6 iPhone offers it again (with the card)', 'S %s %s %s' % (MAP, CARD, TURNS)),
        ('7 iPhone withdraws right after', 'S'),
        ('8 iPhone back', 'S %s %s' % (MAP, TURNS)),
        ('9 later', 'wait'),
    ]
    rc, out, log, p, _ = session('live', steps, avcc, units, extra_conf='withdraw_keep=0\n')
    checks = {
        'driver ran': rc == 0,
        '1 row off: map page only': shown(p[steps[0][0]]) == [MAP] and TURNS + ' to' not in log.split('turns row is ON')[0].replace(MAP, ''),
        '2 row ticked: turn page asked at once': shown(p[steps[1][0]]) == [TURNS] and 'cluster page change' in p[steps[1][0]],
        '3 row unticked: map page again': shown(p[steps[2][0]]) == [MAP],
        '4 row ticked again: turn page': shown(p[steps[3][0]]) == [TURNS],
        '5 not offered: map page': shown(p[steps[4][0]]) == [MAP] and 'no longer offers the turn page' in p[steps[4][0]],
        '6 offered again: turn page': shown(p[steps[5][0]]) == [TURNS] and 'offers the turn page' in p[steps[5][0]],
        '7 withdrawn right after: turn page given up, arrows meanwhile': 'turn page off for this session' in p[steps[6][0]]
            and 'withdrew the cluster map (arrows take over)' in p[steps[6][0]] and shown(p[steps[6][0]]) == [],
        '8 back: the map page, not the turn page': shown(p[steps[7][0]]) == [MAP],
        '9 stays on the map page': shown(p[steps[8][0]]) == [],
        'every suggestUI answered by the hook': all('rc=0' in l for l in out if l.startswith('SUGGESTED')),
        'no player / stream errors': 'auth_failures 0' in log and 'FATAL' not in log,
    }
    print('== turns row, live')
    for k, v in checks.items():
        print('  %s  %s' % ('ok  ' if v else 'FAIL', k))
        ok_all &= v
    if not all(checks.values()):
        print('\n'.join(out)); print(log)

    # row on, but this app never offers the turn page (e.g. another navigation app): the map page only, never the turn page
    steps2 = [('1 row on, only the map page offered', 'row on'), ('2 suggest map only', 'S %s' % MAP), ('3 later', 'wait')]
    rc, out, log, p, _ = session('never', steps2, avcc, units)
    never_ok = rc == 0 and TURNS + ' to the iPhone' not in log and 'sent showUI %s' % MAP in log and 'turns row is ON' in log
    print('== turns row on, page never offered\n  %s  map page only, turn page never asked for' % ('ok  ' if never_ok else 'FAIL'))
    if not never_ok:
        print(log)
    ok_all &= never_ok
    print('TEST', 'PASS' if ok_all else 'FAIL')
    sys.exit(0 if ok_all else 1)


if __name__ == '__main__':
    main()
