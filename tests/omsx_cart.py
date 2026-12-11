#!/usr/bin/env python3
# The console's openMSX choice (V9990, network): with gamelink.ini set for openMSX, the MSX's Enter
# on Start starts the stand-in for openMSX (tests/fake_tools/openmsx), which writes down its
# arguments and the keys it gets. omsx_cart.py PICOAMP_BIN CONFIG_DIR LOG -> lines.
import os, sys, subprocess, time, select, tty
binp, cfg, logp = sys.argv[1:4]
m, s = os.openpty()
env = dict(os.environ, PICOAMP_CONFIG=cfg, PICOAMP_USB=os.ttyname(s), FAKE_OPENMSX_LOG=logp)
pa = subprocess.Popen([binp, 'usb on; wait 9000; usb off'], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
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
def req(p):
    os.write(m, bytes([0xF0, len(p) >> 8, len(p) & 255]) + p)
    h = rd(4)
    return rd(h[2] << 8 | h[3]) if len(h) == 4 else None
UP = [0xFF] * 11
def keys(r, ja=0xFF): req(b'\x01' + bytes(r) + bytes([ja, 0xFF]))
for i in range(30):
    os.write(m, b'PICOAMP USB 1\r\n')
    time.sleep(0.3)
    r, _, _ = select.select([m], [], [], 0.2)
    if r:
        buf += os.read(m, 4096)
        if b'VESP 1\n' in buf: buf = b''; break
req(b'\x06\x91\x11\x01')
time.sleep(1.5)
e = list(UP); e[7] &= ~0x80
keys(e); time.sleep(0.15); keys(UP); time.sleep(1.0)   # Enter on Start
a = list(UP); a[2] &= ~0x40
keys(a, 0xFF & ~0x08); time.sleep(0.3); keys(UP); time.sleep(0.5)
st = req(b'\x06\x91\x11\x01')
print('state', st[2:st.index(0, 2)].decode())
pa.communicate(timeout=30)
print('log', ';'.join(l.strip() for l in open(logp)))
