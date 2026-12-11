#!/usr/bin/env python3
# The game link console, its newer parts: folders gone through for the game (a subfolder) and
# cartridge 2 (with the SCC then in slot 2), the link lost (the game waits) and back, the MSX
# reset (its first hellos say so: the game stops, the menu), None (BASIC).
# console2_cart.py PICOAMP_BIN CONFIG_DIR MACHINES_DIR -> lines the test checks.
import os, sys, subprocess, time, select, tty

binp, cfg, machines = sys.argv[1:4]
m, s = os.openpty()
env = dict(os.environ, PICOAMP_CONFIG=cfg, PICOAMP_USB=os.ttyname(s), PICOAMP_GAME_NOAUDIO='1')
logf = open(os.path.join(cfg, 'run.log'), 'w')
pa = subprocess.Popen([binp, 'usb on; wait 26000; usb off'], env=env, stdout=logf, stderr=subprocess.STDOUT, text=True)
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
def hello(fresh=0):
    return head(req(b'\x06' + bytes([0x91, 0x11, 0x01, fresh])))
def state():
    return head(req(b'\x05'))[2]
def press(row, bit, hold=0.1):
    r = list(UP); r[row] &= ~bit
    keys(r); time.sleep(hold); keys(UP); time.sleep(0.1)
def ini(key):
    for l in open(os.path.join(cfg, 'gamelink.ini')):
        if l.split('=')[0].strip() == key: return l.split('=', 1)[1].strip()
    return '?'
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
print('first', hello(1)[2])                 # (the MSX just started, nothing running: the menu)
time.sleep(1.5)
press(*DOWN); press(*ENTER)                 # Game -> its folder: None, [..], [More], Key test.rom
press(*DOWN); press(*DOWN); press(*ENTER)   # into More: None, [..], Key test 2.rom
press(*DOWN); press(*DOWN); press(*ENTER)
print('game', os.path.relpath(ini('game'), os.path.dirname(cfg)))
press(*DOWN); press(*ENTER)                 # Cartridge 2 (the games folder): None, [..], [More], Key test.rom
press(*DOWN); press(*DOWN); press(*DOWN); press(*ENTER)
print('cart2', os.path.basename(ini('cart2')))
for i in range(6): press(*DOWN, hold=0.06)  # Emulator, Machine, Video chip, RAM mapper, slot 3-3, SCC
press(*RIGHT)                               # SCC on
for i in range(10): press(*UPK, hold=0.06)
press(*ENTER)                               # start
time.sleep(2.0)
hello()
print('playing', state())
cfgp = os.path.join(machines, 'PicoAmp Link', 'config.ini')
print('scc', ' | '.join(l.strip() for l in open(cfgp) if l.startswith('2 ')))
time.sleep(4.0)                             # (nothing from the MSX: the link lost)
print('lost', state())
keys(UP); time.sleep(0.5)
print('back', state())
hello(1); time.sleep(0.8)                   # (the MSX reset)
print('reset', state())
hello(1); time.sleep(0.5)                   # (its next hellos still say so: once is enough)
hello(0)
press(*DOWN); press(*ENTER)                 # Game (on the one chosen) -> up to None (BASIC)
for i in range(3): press(*UPK, hold=0.06)
press(*ENTER)
print('none', repr(ini('game')))
pa.wait(timeout=40)
out = open(os.path.join(cfg, 'run.log')).read()
if os.environ.get('GAME_DEBUG'):
    for l in out.splitlines(): print('  |', l)
