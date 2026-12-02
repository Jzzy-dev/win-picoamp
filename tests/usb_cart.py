#!/usr/bin/env python3
# The PicoTube cartridge on its USB cable, played by a pty: PicoAmp (vesp.c) as
# its ESP. usb_cart.py PICOAMP_BIN CONFIG_DIR PORT -> lines the test checks.
import os, sys, struct, subprocess, time, select, socket, threading

binp, cfg, port = sys.argv[1], sys.argv[2], int(sys.argv[3])
m, s = os.openpty()
env = dict(os.environ, PICOAMP_CONFIG=cfg, PICOAMP_USB=os.ttyname(s))
pa = subprocess.Popen([binp, 'msxlink on; usb on; wait 14000; usbstate; msxlink off; usb off'],
                      env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
import tty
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

def req(fn, payload=b'', t=6.0):
    os.write(m, bytes([fn, len(payload) >> 8, len(payload) & 255]) + payload)
    h = rd(4, t)
    if len(h) < 4: return None, None
    if h[0] != fn: return 'badfn', h
    n = h[2] << 8 | h[3]
    return h[1], rd(n, t) if h[1] == 0 else b''

# the hello, until PicoAmp answers
ok = False
for i in range(30):
    os.write(m, b'PICOTUBE USB 1\r\n')
    end = time.time() + 0.5
    while time.time() < end:
        r, _, _ = select.select([m], [], [], 0.05)
        if r:
            buf += os.read(m, 4096)
            if b'VESP 1\n' in buf:
                ok = True
                buf = buf[buf.index(b'VESP 1\n') + 7:]
                break
    if ok: break
print('hello', 'ok' if ok else 'none')
time.sleep(0.3); buf = b''
rc, p = req(3); print('netstate', rc, list(p or b''))
rc, p = req(206, b'\x00localhost'); print('dns', rc, '.'.join(map(str, p or b'')))
rc, p = req(206, b'\x00no.such.host.invalid'); print('dnsbad', rc)
# TCP: PicoAmp's own /speed, 2 MB, 4 KB a time
rc, p = req(13, bytes([127, 0, 0, 1]) + struct.pack('<HHH', port, 0xFFFF, 0) + b'\x00'); print('open', rc, list(p or b''))
cn = p[0] if rc == 0 else 1
q = b'GET /speed?kb=2048 HTTP/1.0\r\nHost: x\r\n\r\n'
rc, _ = req(17, bytes([cn, 1]) + q); print('send', rc)
got, t0, body = 0, time.time(), b''
while time.time() - t0 < 20:
    rc, p = req(18, bytes([cn, 0x00, 0x10]))
    if rc != 0: break
    got += len(p) - 2
    if len(body) < 300: body += p[2:]
dt = time.time() - t0
hdr = body.split(b'\r\n\r\n')[0]
print('http', hdr.split(b'\r\n')[0].decode(), 'length' , b'Content-Length: 2097152' in hdr)
print('rcv end rc', rc, 'bytes', got - len(hdr) - 4)
print('rate %d' % (got / 1024 / dt))
rc, p = req(16, bytes([cn])); print('state', rc, p[1] if p else None)
rc, _ = req(14, bytes([cn])); print('close', rc)
rc, _ = req(14, bytes([cn])); print('closeagain', rc)
rc, _ = req(13, bytes([127, 0, 0, 1]) + struct.pack('<HHH', 1, 0xFFFF, 0) + b'\x00'); print('refused', rc)
rc, _ = req(13, bytes([127, 0, 0, 1]) + struct.pack('<HHH', port, 0xFFFF, 0) + b'\x04'); print('tls', rc)
# UDP: a datagram to an echo here
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind(('127.0.0.1', 0)); up = u.getsockname()[1]
def echo():
    d, a = u.recvfrom(2000); u.sendto(b'HTTP/1.1 200 OK\r\nLOCATION: here\r\n\r\n' + d[:5], a)
threading.Thread(target=echo, daemon=True).start()
rc, p = req(8, b'\xff\xff\x01'); print('udpopen', rc, list(p or b''))
rc, _ = req(11, bytes([1, 127, 0, 0, 1]) + struct.pack('<H', up) + b'M-SEARCH * HTTP/1.1\r\n'); print('udpsend', rc)
for i in range(40):
    rc, p = req(12, b'\x01')
    if rc == 0: break
    time.sleep(0.05)
print('udprcv', rc, p[6:].split(b'\r\n')[0].decode() if rc == 0 else '', struct.unpack('<H', p[4:6])[0] == up if rc == 0 else '')
rc, _ = req(9, b'\x01'); print('udpclose', rc)
rc, _ = req(99); print('unknown', rc)
os.close(m)
out = pa.communicate(timeout=60)[0]
for l in out.splitlines():
    if l.startswith('usb '): print(l)
