#!/usr/bin/env python3
"""Host test of libcpmap.so (the Connectivity hook) without the car:
hook_driver (plays Connectivity) -> [LD_PRELOAD libcpmap.so] -> fake libconn_carplay.so (BMW's library stand-in)
the fake iPhone streams type 111 to the data port the hook announced; a fake map player collects it; ffmpeg decodes it.
Runs AES and ChaCha sessions, and one with enable=0 (the hook must be invisible)."""
import os, socket, struct, subprocess, sys, threading, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from test_rx111 import make_stream, header
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305

B = '/tmp/hooktest'
UUID = '4D415043-4C55-5354-4552-303030303031'


def aes_keys(conn=777):
    mk = bytes(i * 3 + 1 for i in range(16))
    lo, hi = conn & 0xffffffff, conn >> 32
    key = bytes(mk[i % 16] ^ ((lo >> (8 * (i & 3))) & 0xff) for i in range(16))
    iv = bytes(((i * 7) ^ hi) & 0xff for i in range(16))
    return key, iv


def chacha_key(conn=777):
    salt, info = b'DataStream-Salt%d' % conn, b'DataStream-Output-Encryption-Key'
    return bytes(salt[i % len(salt)] ^ info[i % len(info)] ^ i for i in range(32))


def player(srv, res):
    c, _ = srv.accept()
    c.sendall(struct.pack('>II', 0x41435031, 1))
    data, kinds = bytearray(), []
    def rd(n):
        b = b''
        while len(b) < n:
            x = c.recv(n - len(b))
            if not x:
                return None
            b += x
        return b
    while True:
        h = rd(24)
        if h is None:
            break
        kind, ln = struct.unpack('>I', h[4:8])[0], struct.unpack('>I', h[12:16])[0]
        kinds.append(kind)
        if ln:
            data += rd(ln)
    res.update(kinds=kinds, data=bytes(data))


def run(mode, avcc, units, enable=1, switch=None):
    conf, log, evf = B + '/cpmap-%s.conf' % mode, B + '/cpmap-%s.log' % mode, B + '/events-%s.txt' % mode
    open(conf, 'w').write('enable=%d\nport=-55031\nsuggest=1\nshowui=1\nzoom_in=2\nzoom_delay_ms=100\n' % enable +('switch=%s\n' % switch if switch else ''))
    for f in (log,):
        if os.path.exists(f):
            os.remove(f)
    zoomfile = B + '/zoom-in-%s' % mode   # what the iDrive button "Map zoom in" writes (/dev/shmem/cpmap-zoom-in in the car)
    zlevel = B + '/zoom-level-%s' % mode  # the saved zoom level (/fs/sda1/mapproject/zoom_level in the car)
    for f in (zoomfile, zlevel):
        if os.path.exists(f):
            os.remove(f)
    env = dict(os.environ, LD_PRELOAD=B + '/libcpmap.so', LD_LIBRARY_PATH=B, CPMAP_CONF=conf, CPMAP_LOG=log, FAKE_EVENTS=evf,
               CPMAP_WANTED=B + '/wanted-%s' % mode, CPMAP_ZOOM_IN=zoomfile, CPMAP_ZOOM_OUT=B + '/zoom-out-%s' % mode,
               CPMAP_ZOOM_LEVEL=zlevel, CPMAP_ARROW=B + '/arrow-%s' % mode)
    srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); srv.bind(('127.0.0.1', 34980)); srv.listen(1)
    res = {}
    t = threading.Thread(target=player, args=(srv, res), daemon=True); t.start()
    d = subprocess.Popen([B + '/hook_driver', mode], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    out = []
    while True:
        l = d.stdout.readline()
        out.append(l.strip())
        if l.startswith('PORT') or not l:
            break
    port = int(out[-1].split()[1]) if out[-1].startswith('PORT') else 0
    if port:
        s = socket.create_connection(('127.0.0.1', port))
        s.sendall(header(len(avcc), 1) + avcc)
        if mode == 'aes':
            key, iv = aes_keys(); enc = Cipher(algorithms.AES(key), modes.CTR(iv)).encryptor()
        else:
            aead = ChaCha20Poly1305(chacha_key())
        for i, u in enumerate(units):
            body = b''.join(struct.pack('>I', len(n)) + n for n in u)
            if mode == 'aes':
                s.sendall(header(len(body), 0, i) + enc.update(body))
            else:
                h = header(len(body) + 16, 0, i)
                s.sendall(h + aead.encrypt(b'\0' * 4 + struct.pack('<Q', i), body, h))
        time.sleep(1.2)                      # the 2 automatic zoom steps (100 ms after the first frame, 400 ms apart)
        open(zoomfile, 'w').write('1\n')     # the driver presses "Map zoom in" while the map shows
        time.sleep(0.8)
        res['zoomfile_left'] = os.path.exists(zoomfile)
        res['zoom_saved'] = open(zlevel).read().strip() if os.path.exists(zlevel) else None
        s.close()
        time.sleep(1.5)
    d.stdin.write('done\n'); d.stdin.flush()
    rest = d.communicate(timeout=60)[0]
    out += rest.strip().splitlines()
    t.join(5)
    srv.close()
    data = res.get('data', b'')
    open(B + '/%s.h264' % mode, 'wb').write(data)
    probe = subprocess.run(['ffprobe', '-v', 'error', '-count_frames', '-select_streams', 'v:0', '-show_entries',
                            'stream=width,height,nb_read_frames', '-of', 'csv=p=0', B + '/%s.h264' % mode],
                           capture_output=True, text=True).stdout.strip() if data else ''
    events = open(evf).read() if os.path.exists(evf) else ''
    hooklog = open(log).read() if os.path.exists(log) else ''
    return d.returncode, out, probe, events, hooklog


def main():
    avcc, units = make_stream(4)
    n = len(units)
    ok_all = True
    for mode in ('aes', 'chacha'):
        rc, out, probe, events, hooklog = run(mode, avcc, units)
        o = '\n'.join(out)
        checks = {
            'driver ran': rc == 0,
            '/info: 2 displays, cluster 800x480 type 111, main uid = its uuid, edid not copied': 'displays=2 main_uid_ok=1 cluster_uuid=%s cluster_w=800 cluster_h=480 cluster_type=111 edid_removed=1' % UUID in o,
            '/info: altScreen advertised, 3 cluster URLs': 'ext_altScreen=1 urls=3' in o,
            '/info without a session: untouched': 'INFO_NOSESSION displays=0 ext_altScreen=0' in o,
            'SETUP: BMW sets up 110, hook adds 111 with a port': ('[110:6030]' in o and '[111:' in o and 'PORT 0' not in o),
            'SETUP: enabledFeatures has altScreen': 'enabled_altScreen=1' in o,
            'BMW code saw type 111 and skipped it (as the real one)': 'type 111 skipped by BMW code' in events,
            'firewall opened for the 111 port through BMW\'s callback': events.count('fw_open_original') >= 2,
            'firewall closed again at TEARDOWN': events.count('fw_close_original') >= 2,
            'key derivation path': ('PairingSessionDeriveKey salt=DataStream-Salt777' in events) == (mode == 'chacha'),
            'stream decoded by ffmpeg, every frame': probe == '800,480,%d' % n,
            'showUI sent to the iPhone after the first frame': 'command to iPhone: showUI' in events,
            'cluster command answered by the hook, BMW never saw it': 'cluster_cmd_rc=0' in o and 'BMW PlatformControl suggestUI' not in events,
            'suggestUI with cluster URLs (no uuid) acknowledged by the hook': 'SUGGEST rc=0' in o,
            'other commands still reach BMW': 'other_cmd_rc=-6714' in o and 'BMW PlatformControl requestSiri' in events,
            'every object made with BMW\'s callbacks': 'BAD_CALLBACKS 0' in o,
            'BMW TEARDOWN still called': 'TEARDOWN by BMW code' in events,
            'zoom: 2 automatic steps + 1 from the menu button (changeMapZoomLevel)': events.count('command to iPhone: changeMapZoomLevel') == 3,
            'zoom: the button press is saved (level 2 + 1 = 3)': os.path.exists(B + '/zoom-level-%s' % mode)
                and open(B + '/zoom-level-%s' % mode).read().strip() == '3',
        }
        print('== %s session' % mode.upper())
        for k, v in checks.items():
            print('  %s  %s' % ('ok  ' if v else 'FAIL', k))
            ok_all &= v
        if not all(checks.values()):
            print(o); print(events); print(hooklog)
    # the menu row OFF: the cluster stays announced (stable /info), the stream is drained, nothing reaches the player
    sw = B + '/cluster_map-switch'
    if os.path.exists(sw):
        os.remove(sw)
    rc, out, probe, events, hooklog = run('aes', avcc, units, switch=sw)
    o = '\n'.join(out)
    row_ok = (rc == 0 and 'INFO displays=2' in o and '[111:' in o and probe == '' and 'map row is OFF (arrows)' in hooklog
              and 'player released' not in hooklog and 'records %d' % (n + 1) in hooklog)
    print('== map row OFF\n  %s  cluster still announced, stream read, nothing shown (arrows take over)' % ('ok  ' if row_ok else 'FAIL'))
    if not row_ok:
        print(o); print(hooklog)
    ok_all &= row_ok
    # enable=0: the hook must be invisible
    rc, out, probe, events, hooklog = run('aes', avcc, units, enable=0)
    o = '\n'.join(out)
    off_ok = rc == 0 and 'INFO displays=1' in o and '[111:' not in o and 'enabled_altScreen=0' in o and 'BMW PlatformControl suggestUI' in events and 'SUGGEST rc=-6714' in o
    print('== enable=0\n  %s  hook passive: 1 display, no 111 stream, commands all go to BMW' % ('ok  ' if off_ok else 'FAIL'))
    ok_all &= off_ok
    print('TEST', 'PASS' if ok_all else 'FAIL')
    sys.exit(0 if ok_all else 1)


if __name__ == '__main__':
    main()
