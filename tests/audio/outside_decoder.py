#!/usr/bin/env python3
"""Checks our ADPCM decoder against ffmpeg's, which nobody here wrote.

  test_audio FOLDER                 writes tone.dsp and tone.s16 (our decode of it)
  outside_decoder.py FOLDER FFMPEG  wraps the same frames in a BRSTM file, a container of
                                    this format that ffmpeg reads, and compares the samples

ffmpeg does not round the way the chip does, so the comparison is made in two halves: this
script's decoder without the rounding constant against ffmpeg, and with it against ours.
"""
import struct
import subprocess
import sys

d = sys.argv[1]
dsp = open(d + '/tone.dsp', 'rb').read()
n = struct.unpack('>I', dsp[:4])[0]
rate = struct.unpack('>I', dsp[8:12])[0]
coefs, body = dsp[0x1C:0x3C], dsp[0x60:]
body += bytes(-len(body) % 32)
info = struct.pack('>BBBBHHIIIIIIIIIII', 2, 0, 1, 0, rate, 0, 0, n, 0, 1, len(body), n, len(body), n, len(body), n, 4)
h1, h3 = 0x18, 0x50
table = coefs + bytes(24)
# offsets inside HEAD count from byte 8 of the chunk
head = struct.pack('>IIIIII', 0x01000000, h1, 0x01000000, h1 + 0x34, 0x01000000, h3) + info
head += bytes(h3 - len(head)) + struct.pack('>IIIII', 0x01000000, 0x01000000, h3 + 12, 0x01000000, h3 + 20)
head = head[:h3 + 4 + 8] + struct.pack('>II', 0x01000000, h3 + 20) + table
head += bytes(-(len(head) + 8) % 32)
head = head.ljust(256, b'\0')
ho, ao = 0x40, 0x40 + 8 + len(head)
adpc = bytes(24)
do = ao + 8 + len(adpc)
start = do + 0x20
head = head[:h1 + 16] + struct.pack('>I', start) + head[h1 + 20:]
data = struct.pack('>I', 0x18) + bytes(0x14) + body
out = b'RSTM' + struct.pack('>HBBIHHIIIIII', 0xFEFF, 1, 0, do + 8 + len(data), 0x40, 2, ho, 8 + len(head), ao, 8 + len(adpc), do, 8 + len(data))
out = out.ljust(0x40, b'\0')
out += b'HEAD' + struct.pack('>I', 8 + len(head)) + head + b'ADPC' + struct.pack('>I', 8 + len(adpc)) + adpc + b'DATA' + struct.pack('>I', 8 + len(data)) + data
open(d + '/tone.brstm', 'wb').write(out)
r = subprocess.run([sys.argv[2], '-v', 'error', '-i', d + '/tone.brstm', '-f', 's16le', '-'], capture_output=True)
if r.returncode or not r.stdout:
    sys.exit('ffmpeg could not read the wrapped file: ' + r.stderr.decode())


def decode(rounding):
    """The format written out once more, with or without its rounding constant."""
    c = struct.unpack('>16h', coefs)
    p1 = p2 = 0
    o = []
    for f in range(0, (n + 13) // 14 * 8, 8):
        ps = body[f]
        c1, c2 = c[2 * (ps >> 4 & 7)], c[2 * (ps >> 4 & 7) + 1]
        for i in range(14):
            q = body[f + 1 + i // 2]
            q = q >> 4 if i % 2 == 0 else q & 15
            q -= 16 if q > 7 else 0
            v = ((q << (ps & 15) << 11) + rounding + c1 * p1 + c2 * p2) >> 11
            p2, p1 = p1, max(-32768, min(32767, v))
            o.append(p1)
    return struct.pack('<%dh' % n, *o[:n])


ours, theirs = open(d + '/tone.s16', 'rb').read(), r.stdout[:2 * n]
# ffmpeg leaves out the +1024 that rounds to nearest. The console's chip has it.
a, b = decode(0) == theirs, decode(1024) == ours
print('%d samples: without the rounding constant equal to ffmpeg: %s; with it equal to our decoder: %s' % (n, a, b))
print('PASS' if a and b else 'FAIL')
sys.exit(not (a and b))
