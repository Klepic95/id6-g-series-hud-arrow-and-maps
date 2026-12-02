#!/usr/bin/env python3
"""Makes an ACP1 test stream for the map player: ffmpeg renders a 800x480 H.264 test video, this wraps each access unit
in the player's 24-byte header (magic "ACP1", kind, epoch, length, 64-bit pts in microseconds; big-endian).
Stream = Reset, Video..., Stop. Our own implementation of the documented NBT-AAD loopback format."""
import struct, subprocess, sys, os

def au_split(data):
    """Split an Annex-B stream into access units at access-unit delimiters (NAL type 9, made with x264 aud=1)."""
    starts, i = [], 0
    while True:
        i = data.find(b'\x00\x00\x01', i)
        if i < 0: break
        if i + 3 < len(data) and (data[i + 3] & 31) == 9:
            starts.append(i - 1 if i > 0 and data[i - 1] == 0 else i)
        i += 3
    return [data[a:b] for a, b in zip(starts, starts[1:] + [len(data)])]

def pkt(kind, epoch, payload=b'', pts=0):
    return struct.pack('>IIIIII', 0x41435031, kind, epoch, len(payload), pts >> 32, pts & 0xffffffff) + payload

def main(out, seconds=55, fps=10, label='MAP TEST'):
    h264 = out + '.h264'
    vf = ("testsrc2=size=800x480:rate=%d,format=yuv420p,"
          "drawbox=x=0:y=0:w=800:h=480:color=white@1:t=6,"
          "drawtext=text='%s  %%{n}':fontcolor=white:fontsize=56:box=1:boxcolor=black@0.7:x=(w-tw)/2:y=40,"
          "drawtext=text='R G B  check':fontsize=40:x=40:y=400:fontcolor=red,"
          "drawtext=text='if red looks blue, colours are swapped':fontsize=22:x=40:y=448:fontcolor=white" % (fps, label))
    subprocess.check_call(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', vf, '-t', str(seconds),
                           '-c:v', 'libx264', '-profile:v', 'baseline', '-level', '3.1', '-pix_fmt', 'yuv420p',
                           '-g', str(fps * 2), '-keyint_min', str(fps * 2), '-bf', '0', '-b:v', '1200k',
                           '-x264-params', 'aud=1:repeat-headers=1', '-f', 'h264', h264])
    aus = au_split(open(h264, 'rb').read())
    with open(out, 'wb') as f:
        f.write(pkt(1, 1))
        for n, au in enumerate(aus):
            f.write(pkt(2, 1, au, n * 1000000 // fps))
        f.write(pkt(3, 1))
    os.remove(h264)
    print('%s: %d access units, %d bytes, %.0f s' % (out, len(aus), os.path.getsize(out), len(aus) / fps))

def check(path):
    """Validate a file the way the player's valid_header() does, plus SPS/PPS/IDR presence."""
    d, i, kinds, idr, sps = open(path, 'rb').read(), 0, [], 0, 0
    while i < len(d):
        magic, kind, epoch, ln, hi, lo = struct.unpack('>IIIIII', d[i:i + 24])
        assert magic == 0x41435031 and 1 <= kind <= 3, 'bad header at %d' % i
        assert (0 < ln <= 512 * 1024) if kind == 2 else ln == 0, 'bad length at %d' % i
        p = d[i + 24:i + 24 + ln]
        if kind == 2:
            types = [p[j + 3] & 31 for j in range(len(p) - 3) if p[j:j + 3] == b'\x00\x00\x01']
            idr += 5 in types; sps += 7 in types
            if len(kinds) == 1: assert 7 in types and 8 in types and 5 in types, 'first frame must carry SPS+PPS+IDR'
        kinds.append(kind); i += 24 + ln
    assert kinds[0] == 1 and kinds[-1] == 3
    print('CHECK OK: %d packets, %d IDR frames, %d with SPS, largest ok' % (len(kinds), idr, sps))

if __name__ == '__main__':
    if sys.argv[1] == 'check': check(sys.argv[2])
    else: main(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 55)
