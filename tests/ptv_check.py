#!/usr/bin/env python3
# A PicoTube movie (NAME.PTV, src/ptvwrite.h): its packets, its sound, its index
import struct, sys
kb = '--kbps' in sys.argv
note = None
nt = '--note' in sys.argv
rt = '--rate' in sys.argv
sr = '--src' in sys.argv
src = ''
apos = []
d = open(sys.argv[-1], 'rb').read()
assert d[:4] == b'PTV1'
i, n, ver, snd, pics, aud, keys, kat = 4, 0, 0, 0, 0, 0, None, None
while i + 3 <= len(d):
    t, ln = chr(d[i]), d[i + 1] | d[i + 2] << 8
    b = d[i + 3:i + 3 + ln]
    if t == 'M': ver, snd, scr = b[0], b[12] & 1 if b[0] >= 2 else 0, b[1]
    elif t == 'F': pics += 1
    elif t == 'U': src = b.decode('utf-8', 'replace')
    elif t == 'N' and len(b) >= 8:
        note = struct.unpack('<HHHb', b[1:8])
    elif t == 'A':
        aud += 1
        apos.append((struct.unpack('<I', b[:4])[0], i))
        if aud == 1 and len(b) > 8:
            h = b[4:8]   # the first MP3 frame's head: its bit rate (MPEG-1 layer III)
            rate = [0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0][h[2] >> 4]
    elif t == 'K': kat = i; keys = [struct.unpack('<II', b[2 + 8 * j:10 + 8 * j]) for j in range(b[0] | b[1] << 8)]
    elif t == 'Z': z = struct.unpack('<I', b)[0]
    i += 3 + ln
ok = keys is not None and z == kat and all(chr(d[p]) in 'AF' for _, p in keys)
print('version %d sound %d pictures %d audio %d keys %d index %s' % (ver, snd, pics, aud, len(keys or []), 'ok' if ok else 'BAD'))
if sr: print('src %s' % (src or '-'))
if kb: print('kbps %d screen %d' % (rate, scr))
if rt:
    # KB a second: the whole, and the most in any second (between sound packets a second apart)
    ms = struct.unpack('<I', d[4 + 3 + 6:4 + 3 + 10])[0]
    most = 0
    for a in range(len(apos)):
        for b2 in range(a + 1, len(apos)):
            if apos[b2][0] - apos[a][0] >= 1000:
                most = max(most, (apos[b2][1] - apos[a][1]) * 1000 / (apos[b2][0] - apos[a][0]) / 1024)
                break
    print('rate %d most %d' % (len(d) * 1000 / ms / 1024, most))
if nt: print('note', 'none' if note is None else 'sound %d limit %d avg %d light %d' % note)
