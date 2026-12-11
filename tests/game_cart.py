#!/usr/bin/env python3
# The game link on the USB cable: a pty as the cartridge (PicoAmp for MSX's Game link
# page, its requests 0xF0); the game runs in the blueMSX core inside PicoAmp
# (retrohost.c). With a test ROM (its backdrop colour shows what is pressed) the
# picture says whether the MSX's keys and joystick arrived.
# game_cart.py PICOAMP_BIN CONFIG_DIR SHOT_PREFIX -> lines the test checks.
import os, sys, struct, subprocess, time, select, tty, zlib

binp, cfg, shot = sys.argv[1], sys.argv[2], sys.argv[3]
m, s = os.openpty()
env = dict(os.environ, PICOAMP_CONFIG=cfg, PICOAMP_USB=os.ttyname(s), PICOAMP_GAME_NOAUDIO='1')
script = 'usb on; wait 10000; gameshot %s1.png; wait 2000; gameshot %s2.png; wait 2000; gameshot %s3.png; wait 2000; gameshot %s4.png; wait 2500; usb off' % ((shot,) * 4)
pa = subprocess.Popen([binp, script], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
t0 = time.time()
tty.setraw(m)
buf = b''
def rd(n, t=5.0):
    global buf
    end = time.time() + t
    while len(buf) < n and time.time() < end:
        r, _, _ = select.select([m], [], [], 0.05)
        if r: buf += os.read(m, 65536)
    out, buf = buf[:n], buf[n:]
    return out
def req(payload, t=6.0):
    os.write(m, bytes([0xF0, len(payload) >> 8, len(payload) & 255]) + payload)
    h = rd(4, t)
    if len(h) < 4 or h[0] != 0xF0 or h[1]: return None
    return rd(h[2] << 8 | h[3], t)
def head(a):
    z = a.index(0, 2)
    return a[0], a[1], a[2:z].decode(), a[z + 1:]
def at(t):
    d = t0 + t - time.time()
    if d > 0: time.sleep(d)
def keys(rows, ja=0xFF):
    return head(req(b'\x01' + bytes(rows) + bytes([ja, 0xFF])))

ok = False
for i in range(30):
    os.write(m, b'PICOAMP USB 1\r\n')
    end = time.time() + 0.5
    while time.time() < end:
        r, _, _ = select.select([m], [], [], 0.05)
        if r:
            buf += os.read(m, 4096)
            if b'VESP 1\n' in buf:
                ok = True; buf = buf[buf.index(b'VESP 1\n') + 7:]; break
    if ok: break
print('hello', 'ok' if ok else 'none')
time.sleep(0.3); buf = b''
op, st, text, rest = head(req(b'\x02' + struct.pack('<HB', 0, 16)))
print('list', st, text, '|'.join(n.decode() for n in rest[3:].split(b'\0')[:rest[2]]))
# the MSX reset while the cable stays (its hello again, in the middle of the session): answered, and on
os.write(m, b'PICOAMP USB 1\r\n')
again = rd(7, 3.0)
print('rehello', 'ok' if again == b'VESP 1\n' else repr(again))
op, st, text, _ = head(req(b'\x03' + struct.pack('<H', 99))); print('badgame', st, text)
op, st, text, _ = head(req(b'\x03' + struct.pack('<H', 0))); print('start', st, text)
up = [0xFF] * 11
a_down = list(up); a_down[2] &= ~0x40
at(10.6); keys(a_down)                     # shot 2 (12 s): A held
at(12.6); keys(up, 0xFF & ~0x01)           # shot 3 (14 s): joystick up
at(14.6); keys(up, 0xFF & ~0x10)           # shot 4 (16 s): joystick button A
at(16.6); keys(up)
op, st, text, _ = head(req(b'\x04')); print('stop', st, text)
out = pa.communicate(timeout=30)[0]
for l in out.splitlines():
    if l.startswith('gameshot'): print(l if os.environ.get('GAME_DEBUG') else l.split(' frames')[0])
    if os.environ.get('GAME_DEBUG') and 'game core' in l: print(l)

def border(path):
    # a pixel of the PNG's border, the backdrop (png.c writes RGB, filter 0 rows)
    d = open(path, 'rb').read()
    w, h = struct.unpack('>II', d[16:24])
    i, idat = 8, b''
    while i < len(d):
        n, typ = struct.unpack('>I4s', d[i:i + 8])
        if typ == b'IDAT': idat += d[i + 8:i + 8 + n]
        i += 12 + n
    raw = zlib.decompress(idat)
    stride = 1 + w * 3
    y, x = 5, 5
    return tuple(raw[y * stride + 1 + x * 3: y * stride + 4 + x * 3])
def name(c):
    r, g, b = c
    if r > 150 and b > 150 and g < 120: return 'magenta'
    if r > g and r > b: return 'red'
    if g > r and g > b: return 'green'
    if b > r and b > g: return 'blue'
    return 'other %s' % (c,)
for i in range(1, 5):
    p = '%s%d.png' % (shot, i)
    print('colour', i, name(border(p)) if os.path.exists(p) else 'none')
