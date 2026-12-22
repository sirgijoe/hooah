#!/usr/bin/env python3
# Helper servers for run.sh (python3 standard library only). Run with python3 -I.
#   silent <port> <seconds>              accept connections and say nothing (a stalled peer)
#   trunc <port> <cert> <key> <clean>    a TLS server that sends 12 bytes of body and then ends the connection: clean=1 with close_notify, 0 without
#   fuzz <port> <upstream port> <seed> <count>   for <count> connections, one at a time: random bytes, record-shaped random bytes, or a proxy to a
#                                        real TLS server (the upstream) that flips one byte or cuts the stream, in what the server sends
import random, select, socket, ssl, sys, time

def listen(port):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", int(port))); s.listen(8); print("ready", flush=True); return s

def silent(port, secs):
    s = listen(port); end = time.time() + float(secs); keep = []
    s.settimeout(0.2)
    while time.time() < end:
        try: keep.append(s.accept()[0])
        except OSError: pass

def trunc(port, cert, key, clean):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert, key)
    s = listen(port)
    while True:
        c, _ = s.accept()
        try:
            t = ctx.wrap_socket(c, server_side=True)
            t.recv(4096)
            t.sendall(b"HTTP/1.0 200 ok\r\n\r\n123456789012")
            if clean == "1": t.unwrap()
            t.close()
        except Exception: c.close()

def record_shaped(r):
    out = b""
    for _ in range(r.randint(1, 4)):
        n = r.choice([0, 1, 5, 50, 300, 4000, 16384, 16385, 20000])
        out += bytes([r.choice([20, 21, 22, 23, 24, 0, 255]), 3, r.choice([1, 3, 4]), n >> 8 & 255, n & 255]) + bytes(r.getrandbits(8) for _ in range(min(n, 3000)))
    return out

def proxy(c, up_port, r, mode):
    u = socket.create_connection(("127.0.0.1", up_port)); sent = 0
    flip_at = r.randint(0, 3500); cut_at = r.randint(0, 3500)
    c.settimeout(5); u.settimeout(5)
    try:
        while True:
            rd, _, _ = select.select([c, u], [], [], 3)
            if not rd: return
            if c in rd:
                d = c.recv(65536)
                if not d: return
                u.sendall(d)
            if u in rd:
                d = u.recv(65536)
                if not d: return
                b = bytearray(d)
                if mode == "flip" and sent <= flip_at < sent + len(b): b[flip_at - sent] ^= 1 << r.randint(0, 7)
                if mode == "cut" and sent + len(b) >= cut_at:
                    c.sendall(bytes(b[:max(0, cut_at - sent)])); return
                sent += len(b); c.sendall(bytes(b))
    except OSError: pass
    finally:
        u.close()

def fuzz(port, up, seed, count):
    r = random.Random(int(seed)); s = listen(port)
    for i in range(int(count)):
        c, _ = s.accept()
        try:
            m = i % 4
            if m == 0:
                c.recv(65536); c.sendall(bytes(r.getrandbits(8) for _ in range(r.choice([1, 5, 100, 5000]))))
            elif m == 1:
                c.recv(65536); c.sendall(record_shaped(r))
            else:
                proxy(c, int(up), r, "flip" if m == 2 else "cut")
        except OSError: pass
        finally: c.close()

if __name__ == "__main__":
    a = sys.argv[1:]
    {"silent": silent, "trunc": trunc, "fuzz": fuzz}[a[0]](*a[1:])
