# A tiny HTTP/1.1 server (plain or TLS) for compiler/tests/http_tls/run.sh. Prints its port on the first line.   python3 -I server.py [cert.pem key.pem]
#   /text 200 "hello"   /chunked 200 chunked "chunk one|chunk two|chunk three"   /gzip 200 gzip-compressed body (header Content-Encoding gzip) of "zipped hello" (always)
#   /redir 302 -> /text   /redir_abs 302 -> absolute url on this host   /redir3 307 -> /echo (a POST keeps its body); POST /redir_post 302 -> /text (becomes a GET)   /loop 302 -> /loop
#   /big 1 MB (Content-Length)   /close 200 with no length, ends by closing   /hang accepts, sends nothing for 60 s   /trunc says 100 bytes, sends 10
#   /stream 3 pieces 0.3 s apart   /head HEAD-able   POST /echo returns the body   /who returns the Authorization header   /bad  garbage, not HTTP
import gzip, socket, socketserver, ssl, sys, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

BIG = (bytes(range(251)) * 5000)[:1048576]

class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    def finish(self):   # a TLS connection ends with close_notify, as a well-behaved server does
        try:
            self.wfile.flush()
            if isinstance(self.request, ssl.SSLSocket): self.request.unwrap()
        except Exception: pass
        super().finish()
    def _send(self, code, body, extra=(), ctype="text/plain"):
        self.send_response(code); self.send_header("Content-Type", ctype); self.send_header("Content-Length", str(len(body)))
        for k, v in extra: self.send_header(k, v)
        self.send_header("Connection", "close"); self.end_headers()
        if self.command != "HEAD": self.wfile.write(body)
        self.close_connection = True
    def do_HEAD(self): self.do_GET()
    def do_GET(self):
        p = self.path
        if p == "/text": self._send(200, b"hello")
        elif p == "/who": self._send(200, (self.headers.get("Authorization") or "none").encode())
        elif p == "/chunked":
            self.send_response(200); self.send_header("Transfer-Encoding", "chunked"); self.send_header("Connection", "close"); self.end_headers()
            for part in (b"chunk one|", b"chunk two|", b"chunk three"):
                self.wfile.write(b"%x\r\n" % len(part) + part + b"\r\n"); self.wfile.flush(); time.sleep(0.05)
            self.wfile.write(b"0\r\nX-Trailer: 1\r\n\r\n"); self.close_connection = True
        elif p == "/gzip": self._send(200, gzip.compress(b"zipped hello"), [("Content-Encoding", "gzip")])
        elif p in ("/badlen", "/twolen", "/badstatus"):
            head = {"/badlen": "200 OK\r\nContent-Length: 5x", "/twolen": "200 OK\r\nContent-Length: 5\r\nContent-Length: 4", "/badstatus": "99999 No\r\nContent-Length: 5"}[p]
            self.wfile.write(("HTTP/1.1 " + head + "\r\nConnection: close\r\n\r\nhello").encode()); self.close_connection = True
        elif p == "/filelink": self._send(302, b"", [("Location", "file:///etc/hostname")])
        elif p == "/redir_who": self._send(302, b"", [("Location", "who")])
        elif p == "/redir": self._send(302, b"", [("Location", "/text")])
        elif p == "/redir_abs": self._send(302, b"", [("Location", "%s://%s/text" % (self.server.scheme, self.headers["Host"]))])
        elif p == "/redir_rel": self._send(301, b"", [("Location", "text")])
        elif p == "/redir3": self._send(307, b"", [("Location", "/echo")])
        elif p == "/loop": self._send(302, b"", [("Location", "/loop")])
        elif p == "/down": self._send(302, b"", [("Location", "http://127.0.0.1:1/text")])
        elif p == "/big": self._send(200, BIG, ctype="application/octet-stream")
        elif p == "/close":
            self.send_response(200); self.send_header("Connection", "close"); self.end_headers(); self.wfile.write(b"until close"); self.close_connection = True
        elif p == "/hang": time.sleep(60); self.close_connection = True
        elif p == "/trunc":
            self.send_response(200); self.send_header("Content-Length", "100"); self.send_header("Connection", "close"); self.end_headers(); self.wfile.write(b"0123456789"); self.close_connection = True
        elif p == "/stream":
            self.send_response(200); self.send_header("Connection", "close"); self.end_headers()
            for part in (b"one,", b"two,", b"three"):
                self.wfile.write(part); self.wfile.flush(); time.sleep(0.3)
            self.close_connection = True
        elif p == "/bad":
            self.wfile.write(b"this is not http\r\n\r\n"); self.close_connection = True
        else: self._send(404, b"nope")
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0")); body = self.rfile.read(n)
        if self.path == "/redir3": self._send(307, b"", [("Location", "/echo")])
        elif self.path == "/redir_post": self._send(302, b"", [("Location", "/text")])
        else: self._send(200, body, ctype="application/octet-stream")

# HTTPServer looks up this machine's name when it binds; on a Mac CI machine that can take longer than the test waits
class S(ThreadingHTTPServer):
    daemon_threads = True
    scheme = "http"
    def server_bind(self):
        socketserver.TCPServer.server_bind(self); self.server_name, self.server_port = "127.0.0.1", self.server_address[1]

srv = S(("127.0.0.1", 0), H)
if len(sys.argv) > 2:
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(sys.argv[1], sys.argv[2])
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True); srv.scheme = "https"
print(srv.server_address[1], flush=True)
srv.serve_forever()
