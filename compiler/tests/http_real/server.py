# A tiny local HTTP(S) server for compiler/tests/http_real/run.sh. Prints its port on the first line.
#   GET /text -> 200 "hello"      GET /missing -> 404 "nope"      GET /bin -> the 256 byte values, twice
#   GET /big -> 3 MB of a repeating pattern      POST /echo -> the request body, exactly
import sys, ssl, socketserver
from http.server import BaseHTTPRequestHandler, HTTPServer

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def _send(self, code, body, ctype="application/octet-stream"):
        self.send_response(code); self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
    def do_GET(self):
        if self.path == "/text": self._send(200, b"hello", "text/plain")
        elif self.path == "/bin": self._send(200, bytes(range(256)) * 2)
        elif self.path == "/big": self._send(200, (bytes(range(251)) * 12000)[:3000000])
        else: self._send(404, b"nope", "text/plain")
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        self._send(200, self.rfile.read(n))

cert = sys.argv[1] if len(sys.argv) > 1 else None
# HTTPServer looks up this machine's name when it binds; on a Mac CI machine that can take longer than the test waits
class S(HTTPServer):
    def server_bind(self):
        socketserver.TCPServer.server_bind(self); self.server_name, self.server_port = "127.0.0.1", self.server_address[1]
srv = S(("127.0.0.1", 0), H)
if cert:
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert)
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
print(srv.server_address[1], flush=True)
srv.serve_forever()
