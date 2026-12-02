#!/usr/bin/env python3
# PicoTube's side of the MSX link, for the tests: the list of screens and
# windows, then the pictures of one for a few seconds (vstream.h), decoded as
# the cartridge does. Prints what it saw; saves the last picture as a PNG.
#
#   video_client.py <port> <seconds> <source id[&mode=..&crop=..]> [out.png]
import socket, sys, time, struct, urllib.request, zlib

PORT, SECS, SRC = int(sys.argv[1]), float(sys.argv[2]), sys.argv[3]
OUT = sys.argv[4] if len(sys.argv) > 4 else None
BASE = 'http://127.0.0.1:%d' % PORT

for _ in range(150):
    try:
        socket.create_connection(('127.0.0.1', PORT), timeout=1).close()
        break
    except OSError:
        time.sleep(0.1)

with urllib.request.urlopen(BASE + '/video/sources', timeout=5) as r:
    print('sources:', r.status, r.read().decode('latin-1').strip().replace('\n', ' | '))

s = socket.create_connection(('127.0.0.1', PORT), timeout=5)
s.sendall(('GET /video?src=%s HTTP/1.0\r\nHost: x\r\n\r\n' % SRC).encode())
f = s.makefile('rb')
print('status:', f.readline().decode().strip())
while f.readline().strip():
    pass
print('magic:', f.read(4))

fb = bytearray(13824)
pal = bytes(32)
w = h = 0
s8 = False
pics = byts = pals = 0
info = ''
times = 0
kind = '?'
t0 = time.time()
first_ms = last_ms = None
while time.time() - t0 < SECS:
    hd = f.read(3)
    if len(hd) < 3:
        print('the stream ended')
        break
    t, n = hd[0], hd[1] | hd[2] << 8
    p = f.read(n)
    byts += 3 + n
    if t == ord('P'):
        pal = p; pals += 1
    elif t == ord('I'):
        info = p.decode('latin-1')
    elif t == ord('T'):
        times += 1
        kind = chr(p[4])
    elif t == ord('F'):
        fl, nw, nh = p[0], p[1], p[2]
        ms = struct.unpack('<I', p[3:7])[0]
        ns8 = bool(fl & 2)
        if fl & 1 or nw != w or nh != h or ns8 != s8:
            fb = bytearray(13824)
        w, h, s8 = nw, nh, ns8
        total, i, k = (w if s8 else w // 2) * h, 0, 7
        while k < n:
            c = p[k]; k += 1
            if c < 0x80:
                i += c + 1
            elif c < 0xC0:
                l = c - 0x7F; fb[i:i + l] = p[k:k + l]; k += l; i += l
            else:
                l = c - 0xBE; fb[i:i + l] = bytes([p[k]]) * l; k += 1; i += l
        assert i == total, (i, total)
        pics += 1
        if first_ms is None: first_ms = ms
        last_ms = ms
dt = time.time() - t0
print('size: %dx%d%s' % (w, h, ' SCREEN 8' if s8 else ''))
print('pictures: %d in %.1f s = %.1f a second, %d palettes' % (pics, dt, pics / dt, pals))
print('bytes: %d = %.1f KB/s, %.0f a picture' % (byts, byts / dt / 1024, byts / max(pics, 1)))
print('info:', info.replace('\n', ' / '))
print('pc times: %d, how: %s' % (times, kind))
s.close()

with urllib.request.urlopen(BASE + '/cmd?k=vol&d=-5', timeout=5) as r:
    print('vol d=-5:', r.status, r.read())

if OUT and w:
    rows = []
    for y in range(h):
        row = bytearray([0])
        for x in range(w):
            if s8:
                b = fb[y * w + x]
                row += bytes([(b >> 2 & 7) * 255 // 7, (b >> 5) * 255 // 7, (b & 3) * 255 // 3])
                continue
            b = fb[y * (w // 2) + x // 2]
            c = (b >> 4) if x % 2 == 0 else (b & 15)
            r, bl, g = (pal[c * 2] >> 4) & 7, pal[c * 2] & 7, pal[c * 2 + 1] & 7
            row += bytes([r * 255 // 7, g * 255 // 7, bl * 255 // 7])
        rows.append(bytes(row))
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) \
        + chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b'')
    open(OUT, 'wb').write(png)
    print('saved', OUT)
