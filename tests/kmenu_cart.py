#!/usr/bin/env python3
# PicoAmp for MSX's K page: its own menu, the PC's values. KMENU (8): the values (the console opens),
# a value changed, Start, the menu (the game waits), back to the game, back to PicoAmp; KFILES (9):
# a list (at the one chosen), a folder gone into, a file chosen.
# kmenu_cart.py PICOAMP_BIN CONFIG_DIR -> lines the test checks.
import os, sys, subprocess, time, select, tty

binp, cfg = sys.argv[1:3]
m, s = os.openpty()
env = dict(os.environ, PICOAMP_CONFIG=cfg, PICOAMP_USB=os.ttyname(s), PICOAMP_GAME_NOAUDIO='1')
logf = open(os.path.join(cfg, 'run.log'), 'w')
pa = subprocess.Popen([binp, 'usb on; wait 16000; usb off'], env=env, stdout=logf, stderr=subprocess.STDOUT, text=True)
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
I_START, I_RESET, I_GAME, I_CART2, I_EMU, I_MACHINE, I_SCC = 0, 1, 2, 3, 4, 5, 10
def kmenu(act, item=0, arg=0):
    op, st, text, rest = head(req(bytes([8, 0x91, 0x11, 0x01, act, item, arg])))
    assert rest[0] == act
    rest = rest[1:]
    global bar, pcver
    bar, pcver = rest[1], rest[2]
    flags, n, p, vals = rest[0], rest[3], 4, []
    for i in range(n):
        z = rest.index(0, p + 1)
        vals.append((rest[p], rest[p + 1:z].decode())); p = z + 1
    return flags, vals, text
def kfiles(act, item=0, index=0):
    op, st, text, rest = head(req(bytes([9, act, item, index & 255, index >> 8])))
    if rest[0] == 1: return 'chosen'
    total, sel, first, n = rest[1] | rest[2] << 8, rest[3] | rest[4] << 8, rest[5] | rest[6] << 8, rest[7]
    z = rest.index(0, 8); path = rest[8:z].decode().strip(); p = z + 1; ents = []
    for i in range(n):
        z = rest.index(0, p); ents.append(rest[p:z].decode().strip()); p = z + 1
    return total, sel, first, os.path.basename(path.rstrip('/')), ents
def state():
    return head(req(b'\x05'))[2]
def value(vals, i):
    return dict(vals).get(i)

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
flags, vals, text = kmenu(0)
print('items', len(vals), 'first', [i for i, v in vals[:6]], 'playing', flags & 1, 'menu', flags >> 1 & 1)
print('machine', value(vals, I_MACHINE), '| game', value(vals, I_GAME))
flags, vals, text = kmenu(1, I_SCC, 1)
print('scc', value(vals, I_SCC))
flags, vals, text = kmenu(1, I_SCC, 255)
print('scc back', value(vals, I_SCC))
print('list', kfiles(0, I_GAME))
print('into', kfiles(2, I_GAME, 2))                # ([More])
print('pick', kfiles(2, I_GAME, 2))                # (More/Key test 2.rom)
flags, vals, text = kmenu(0)
print('game', value(vals, I_GAME))
print('machines', kfiles(0, I_MACHINE)[:3])
kmenu(2, I_START); time.sleep(2.0)
flags, vals, text = kmenu(0); time.sleep(0.3)       # (the menu: the game waits)
print('menu', state(), 'playing', flags & 1, 'reset shown', value(vals, I_RESET) is not None)
kmenu(2, I_START); time.sleep(0.5)
print('back', state())
kmenu(3); time.sleep(0.5)
print('left', state())
flags, vals, text = kmenu(4, I_MACHINE); time.sleep(0.3)
flags, vals, text = kmenu(5)
print('bar follows', bar, 'pcver', pcver)
kmenu(0); time.sleep(0.3)                          # (the menu; then a key the window's menu takes)
v0 = pcver
r = [0xFF] * 11; r[8] &= ~0x40
req(b'\x01' + bytes(r) + bytes([0xFF, 0xFF])); time.sleep(0.15)
req(b'\x01' + bytes([0xFF] * 11) + bytes([0xFF, 0xFF])); time.sleep(0.3)
kmenu(5)
print('window moved', bar, 'pcver', (pcver - v0) & 255)
pa.wait(timeout=30)
