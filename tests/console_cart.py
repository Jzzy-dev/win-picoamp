#!/usr/bin/env python3
# The game link console (the link firmware, LINK.ROM): a pty as the cartridge sends its hello
# (F0h op 6) and the MSX's keys; PicoAmp opens the console with its menu, the keys choose the
# game and the machine (MSX2 with C-BIOS, a 512 KB mapper, MSX-MUSIC) and start it in the
# blueMSX core; SELECT + STOP held opens the menu again. Shots of the menu and the game.
# console_cart.py PICOAMP_BIN CONFIG_DIR SHOT_PREFIX MACHINES_DIR -> lines the test checks.
import os, sys, struct, subprocess, time, select, tty, zlib

binp, cfg, shot, machines = sys.argv[1:5]
m, s = os.openpty()
env = dict(os.environ, PICOAMP_CONFIG=cfg, PICOAMP_USB=os.ttyname(s), PICOAMP_GAME_NOAUDIO='1')
shots = [(3.0, 1), (6.4, 2), (15.0, 3), (17.0, 4), (19.0, 5), (22.0, 6)]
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
def keys(rows, ja=0xFF):
    return head(req(b'\x01' + bytes(rows) + bytes([ja, 0xFF])))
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
op, st, text, _ = hello(); print('menu', text)
at(3.5)                                    # (shot 1 at 3 s: the menu)
press(*DOWN); press(*ENTER)                # Game -> the games
press(*DOWN); press(*DOWN); press(*ENTER)  # None (BASIC), [..], then Key test.rom
press(*DOWN); press(*DOWN); press(*DOWN); press(*ENTER)  # (Cartridge 2, Emulator) Machine -> the machines
press(*DOWN); press(*ENTER)                # the second: MSX2 - C-BIOS
press(*DOWN); press(*DOWN)                 # Video chip, RAM mapper
press(*RIGHT); press(*RIGHT); press(*RIGHT) # 512 KB
press(*DOWN); press(*DOWN); press(*DOWN)   # slot 3-3, SCC, FM-PAC
press(*RIGHT)                              # FM-PAC on
at(6.0)                                    # (shot 2 at 6.4 s: the menu, set)
at(6.8)
for i in range(13): press(*UPK, hold=0.06)  # back to Start
press(*ENTER)                              # start
op, st, text, _ = hello(); print('started', st, text)
cfgp = os.path.join(machines, 'PicoAmp Link', 'config.ini')
print('machine', ' | '.join(l.strip() for l in open(cfgp) if l[:1] in '023' or l.startswith('version')) if os.path.exists(cfgp) else 'none')
at(15.6)                                   # (shot 3 at 15 s: the game, nothing pressed)
a = list(UP); a[2] &= ~0x40
keys(a)
at(17.6); keys(UP, 0xFF & ~0x01)           # (shot 4 at 17 s: A; shot 5 at 19 s: the joystick up)
at(19.5); keys(UP)
sel = list(UP); sel[7] &= ~0x50            # SELECT + STOP held
keys(sel)
at(21.0); keys(UP)
op, st, text, _ = hello(); print('menu again', text)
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
for i in range(1, 7):
    p = '%s%d.png' % (shot, i)
    if not os.path.exists(p): print('shot', i, 'none'); continue
    w, h, c = px(p, 5, 5)
    print('shot', i, '%dx%d' % (w, h), name(c) if (w, h) != (320, 240) else 'menu')
