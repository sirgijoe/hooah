#!/usr/bin/env python3
"""A logging TCP proxy: record_proxy.py <listen port> <server port> <out dir>.
Every accepted connection n is written to <out dir>/<n>.log as lines `C <hex>` (client to server) and `S <hex>` (server to client),
one line per chunk read. Used once to record the real conversations in plugins/postgres/tests/fixtures.hua (see gen_fixtures.py)."""
import os, socket, sys, threading

listen_port, server_port, out = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
os.makedirs(out, exist_ok=True)
lock = threading.Lock()
counter = [0]

def pump(src, dst, tag, log):
    try:
        while True:
            data = src.recv(65536)
            if not data:
                break
            with lock:
                log.write(f"{tag} {data.hex()}\n"); log.flush()
            dst.sendall(data)
    except OSError:
        pass
    finally:
        try: dst.shutdown(socket.SHUT_WR)
        except OSError: pass

def handle(cl, n):
    sv = socket.create_connection(("127.0.0.1", server_port))
    with open(os.path.join(out, f"{n}.log"), "w") as log:
        a = threading.Thread(target=pump, args=(cl, sv, "C", log)); b = threading.Thread(target=pump, args=(sv, cl, "S", log))
        a.start(); b.start(); a.join(); b.join()
    cl.close(); sv.close()

srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", listen_port)); srv.listen(16)
while True:
    c, _ = srv.accept()
    with lock:
        counter[0] += 1; n = counter[0]
    threading.Thread(target=handle, args=(c, n), daemon=True).start()
