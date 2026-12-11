#!/usr/bin/env python3
# The game link's mouse: LINK.ROM's inputs with an MSX mouse in port A (the mice byte, X and Y added up)
# go to the blueMSX core as a mouse in port 1; mousetest.rom shows what it reads. Shots: nothing (magenta),
# moved right (red), moved down (green), its left button (blue); then the mouse "none": a joystick port,
# its 255 (red, as moved right) though nothing moves.
# mouse_cart.py PICOAMP_BIN CONFIG_DIR SHOT_PREFIX -> lines the test checks.
import os, sys, struct, subprocess, time, select, tty, zlib

binp, cfg, shot = sys.argv[1:4]
m, s = os.openpty()
env = dict(os.environ, PICOAMP_CONFIG=cfg, PICOAMP_USB=os.ttyname(s), PICOAMP_GAME_NOAUDIO='1')
shots = [(6.0, 1), (8.0, 2), (10.0, 3), (12.0, 4), (28.0, 5)]
script = 'usb on'
last = 0.0
for t, i in shots:
    script += '; wait %d; gameshot %s%d.png' % (int((t - last) * 1000), shot, i)
    last = t
script += '; wait 1500; usb off'
pa = subprocess.Popen([binp, script], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
t0 = time.time()
tty.setraw(m)
buf = b''
def rd(n, t=5.0):
    global buf
    end = time.time() + t
    while len(buf) < n and time.time() < end:
        r, _, _ = select.select([m], [], [], 0.02)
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
UP = [0xFF] * 11
mx = [0, 0]
def keys(rows, ja=0xFF, mice=1):
    return head(req(b'\x01' + bytes(rows) + bytes([ja, 0xFF, mice, mx[0] & 255, mx[1] & 255])))
def move(dx, dy, until, ja=0xFF):
    # (the MSX's way: left and up positive; a step each 20 ms, as a mouse moved, until the time given)
    while time.time() < t0 + until:
        mx[0] += dx; mx[1] += dy
        keys(UP, ja); time.sleep(0.02)
def hello():
    return head(req(b'\x06' + bytes([0x91, 0x11, 0x01])))     # (an international MSX2)
last_hello = [0.0]
def at(t):
    # (waiting, the MSX says its hello once a second, as LINK.ROM: without, the PC takes the link as lost)
    while True:
        d = t0 + t - time.time()
        if d <= 0: return
        if time.time() - last_hello[0] > 1.0 and last_hello[0]:
            last_hello[0] = time.time(); hello()
        time.sleep(min(d, 0.1))
def press(row, bit, hold=0.12):
    r = list(UP); r[row] &= ~bit
    keys(r); time.sleep(hold); keys(UP); time.sleep(0.12)
DOWN = (8, 0x40); UPK = (8, 0x20); RIGHT = (8, 0x80); ENTER = (7, 0x80)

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
op, st, text, _ = hello(); print('console', op, text)
last_hello[0] = time.time()
at(1.5)
press(*ENTER)                              # Start (the game set: mousetest.rom)
keys(UP)
at(5.0)
op, st, text, _ = hello(); print('playing', text)
at(6.5); move(-2, 0, 8.5)                  # (shot 1 at 6 s: nothing; shot 2 at 8 s: moving right)
move(0, -2, 10.5)                          # (shot 3 at 10 s: moving down)
keys(UP, 0xFF & ~0x10); at(12.5); keys(UP) # (shot 4 at 12 s: its left button)
sel = list(UP); sel[7] &= ~0x50            # the menu, the mouse "none", back to the game
keys(sel); time.sleep(1.0); keys(UP); time.sleep(0.3)
for i in range(30): press(*DOWN, hold=0.04)  # (to the end: MSX keys, then the mouse above it)
press(*UPK, hold=0.05); press(*RIGHT); press(*RIGHT); press(*RIGHT)   # the MSX's, port 1, port 2, none
for i in range(40): press(*UPK, hold=0.03)
press(*ENTER)
at(28.5)                                   # (shot 5 at 28 s: no mouse: the port reads 255, red)
op, st, text, _ = hello(); print('mouse', repr(open(os.path.join(cfg, 'gamelink.ini')).read().split('mouse = ')[1].split()[0]))
out = pa.communicate(timeout=40)[0]
for l in out.splitlines():
    if l.startswith('gameshot'): print(l.split(' frames')[0])
    if os.environ.get('GAME_DEBUG'): print('  |', l)
def px(path, x, y):
    d = open(path, 'rb').read()
    w, h = struct.unpack('>II', d[16:24])
    i, idat = 8, b''
    while i < len(d):
        n, typ = struct.unpack('>I4s', d[i:i + 8])
        if typ == b'IDAT': idat += d[i + 8:i + 8 + n]
        i += 12 + n
    raw = zlib.decompress(idat)
    stride = 1 + w * 3
    return w, h, tuple(raw[y * stride + 1 + x * 3: y * stride + 4 + x * 3])
def name(c):
    r, g, b = c
    if r > 150 and b > 150 and g < 120: return 'magenta'
    if r > g and r > b: return 'red'
    if g > r and g > b: return 'green'
    if b > r and b > g: return 'blue'
    return 'other %s' % (c,)
for i in range(1, 6):
    p = '%s%d.png' % (shot, i)
    if not os.path.exists(p): print('shot', i, 'none'); continue
    w, h, c = px(p, 5, 5)
    print('shot', i, '%dx%d' % (w, h), name(c) if (w, h) != (320, 240) else 'menu')
