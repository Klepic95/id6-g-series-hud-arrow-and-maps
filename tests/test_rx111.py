#!/usr/bin/env python3
"""End-to-end host tests of rx111 (the cluster-stream receiver).
fake iPhone (stream-111 records: 128-byte header, avcC config, AVCC access units; AES-128-CTR or ChaCha20-Poly1305 as in BMW's
own screen receiver) -> rx111 -> fake map player (checks every ACP1 packet like player.cpp's valid_header) -> ffmpeg must
decode what the player received.
Cases: 1 AES, player ready   2 ChaCha, player ready, last frame tampered   3 AES, player starts 1 s late (paced stream)."""
import os, socket, struct, subprocess, sys, threading, time
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305

OUT = '/tmp/rx111test'
os.makedirs(OUT, exist_ok=True)


def nals(annexb):
    starts, i = [], 0
    while True:
        j = annexb.find(b'\x00\x00\x01', i)
        if j < 0:
            break
        starts.append(j + 3)
        i = j + 3
    out = []
    for n, s in enumerate(starts):
        e = starts[n + 1] - 3 if n + 1 < len(starts) else len(annexb)
        while e > s and annexb[e - 1] == 0:
            e -= 1
        out.append(annexb[s:e])
    return out


def make_stream(seconds=6):
    h = OUT + '/src.h264'
    subprocess.check_call(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', 'testsrc2=size=800x480:rate=30',
                           '-t', str(seconds), '-c:v', 'libx264', '-profile:v', 'high', '-pix_fmt', 'yuv420p',
                           '-g', '60', '-bf', '0', '-x264-params', 'aud=1', '-f', 'h264', h])
    units, cur, sps, pps = [], [], None, None
    for n in nals(open(h, 'rb').read()):
        t = n[0] & 31
        if t == 9:
            if cur:
                units.append(cur)
            cur = []
        elif t == 7:
            sps = n
        elif t == 8:
            pps = n
        elif t != 6:
            cur.append(n)
    if cur:
        units.append(cur)
    avcc = (bytes([1, sps[1], sps[2], sps[3], 0xFF, 0xE1]) + struct.pack('>H', len(sps)) + sps + b'\x01'
            + struct.pack('>H', len(pps)) + pps)
    return avcc, units


def header(size, op, pts=0):
    return struct.pack('<IB3xQ', size, op, pts) + bytes(128 - 16)


def iphone(port, avcc, units, mode, key, iv, pace=0.0, tamper_last=False):
    enc = Cipher(algorithms.AES(key[:16]), modes.CTR(iv)).encryptor() if mode == 'aes' else None
    aead = ChaCha20Poly1305(key) if mode == 'chacha' else None
    s = socket.create_connection(('127.0.0.1', port))
    s.sendall(header(0, 5))
    s.sendall(header(len(avcc), 1) + avcc)
    for i, u in enumerate(units):
        body = b''.join(struct.pack('>I', len(n)) + n for n in u)
        if mode == 'aes':
            s.sendall(header(len(body), 0, i * 33333) + enc.update(body))
        else:
            h = header(len(body) + 16, 0, i * 33333)
            ct = bytearray(aead.encrypt(b'\0' * 4 + struct.pack('<Q', i), body, h))
            if tamper_last and i == len(units) - 1:
                ct[5] ^= 1
            s.sendall(h + bytes(ct))
        if i == 10:
            s.sendall(header(4, 2) + b'abcd')
        if pace:
            time.sleep(pace)
    s.close()


def player(srv, result, delay):
    time.sleep(delay)
    srv.listen(1)
    c, _ = srv.accept()
    c.sendall(struct.pack('>II', 0x41435031, 1))
    got, kinds, epochs = bytearray(), [], set()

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
        magic, kind, epoch, ln = struct.unpack('>IIII', h[:16])
        assert magic == 0x41435031 and 1 <= kind <= 3, 'bad ACP1 header'
        assert (0 < ln <= 512 * 1024) if kind == 2 else ln == 0, 'bad ACP1 length'
        kinds.append(kind)
        epochs.add(epoch)
        if ln:
            got += rd(ln)
    result.update(kinds=kinds, data=bytes(got), epochs=epochs)


def run_case(name, mode, avcc, units, delay=0.0, pace=0.0, tamper=False, port=46111):
    key, iv = os.urandom(32 if mode == 'chacha' else 16), os.urandom(16)
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('127.0.0.1', 34980))
    if not delay:
        srv.listen(1)
    res = {}
    t = threading.Thread(target=player, args=(srv, res, delay))
    t.start()
    rx = subprocess.Popen([OUT + '/rx111_host', mode, str(port), key.hex(), iv.hex()], stdout=subprocess.PIPE, text=True)
    assert rx.stdout.readline().strip() == 'READY'
    iphone(port, avcc, units, mode, key, iv, pace, tamper)
    log = rx.communicate(timeout=120)[0]
    t.join(30)
    srv.close()
    result = [l for l in log.splitlines() if l.startswith('RESULT')][0]
    open(OUT + '/%s.h264' % name, 'wb').write(res.get('data', b''))
    probe = subprocess.run(['ffprobe', '-v', 'error', '-count_frames', '-select_streams', 'v:0', '-show_entries',
                            'stream=width,height,nb_read_frames', '-of', 'csv=p=0', OUT + '/%s.h264' % name],
                           capture_output=True, text=True).stdout.strip()
    return rx.returncode, res, probe, result


def main():
    avcc, units = make_stream()
    n = len(units)
    ok_all = True
    # 1: AES, player ready
    rc, res, probe, result = run_case('aes', 'aes', avcc, units)
    ok = rc == 0 and res['kinds'][0] == 1 and res['kinds'][-1] == 3 and res['kinds'].count(2) == n and probe == '800,480,%d' % n
    print('1 AES, player ready:      %s | %s | decoded %s' % ('PASS' if ok else 'FAIL', result, probe)); ok_all &= ok
    # 2: ChaCha, last frame tampered -> rejected, everything else decoded
    rc, res, probe, result = run_case('chacha', 'chacha', avcc, units, tamper=True, port=46112)
    ok = rc == 0 and res['kinds'].count(2) == n - 1 and probe == '800,480,%d' % (n - 1) and 'auth_failures=1' in result
    print('2 ChaCha, tampered frame: %s | %s | decoded %s' % ('PASS' if ok else 'FAIL', result, probe)); ok_all &= ok
    # 3: player 1 s late, stream paced at 30 fps: stream read throughout, player joined at a later IDR (every 2 s)
    rc, res, probe, result = run_case('late', 'aes', avcc, units, delay=1.0, pace=1 / 30.0, port=46113)
    got = res['kinds'].count(2)
    ok = rc == 0 and 0 < got < n and got % 60 == 0 and probe == '800,480,%d' % got and 'records=%d' % (n + 3) in result
    print('3 AES, player 1 s late:   %s | %s | decoded %s' % ('PASS' if ok else 'FAIL', result, probe)); ok_all &= ok
    print('TEST', 'PASS' if ok_all else 'FAIL')
    sys.exit(0 if ok_all else 1)


if __name__ == '__main__':
    main()
