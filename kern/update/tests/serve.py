# A tiny static file server for the updater's tests: python3 serve.py DIR PORT [CERT KEY [VERSION]]. HTTP/1.1 with
# Content-Length, /redir -> /stable/manifest.json, /chunk (chunked body); HTTPS when CERT and KEY are given, with TLS 1.2 at most (default), or 1.3 only (VERSION 1.3), or 1.1 at most (VERSION 1.1).
import http.server, os, ssl, sys

root, port = sys.argv[1], int(sys.argv[2])
os.chdir(root)

class H(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def do_GET(self):
        if self.path == "/redir":
            self.send_response(302); self.send_header("Location", "/stable/manifest.json"); self.send_header("Content-Length", "0"); self.end_headers(); return
        if self.path == "/chunk":
            self.send_response(200); self.send_header("Transfer-Encoding", "chunked"); self.end_headers()
            for part in (b"hello ", b"chunked ", b"world"): self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
            self.wfile.write(b"0\r\n\r\n"); return
        return super().do_GET()
    def log_message(self, *a): pass

srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), H)
if len(sys.argv) > 4:
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(sys.argv[3], sys.argv[4])
    ver = sys.argv[5] if len(sys.argv) > 5 else "1.2"
    if ver == "1.3":
        ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    elif ver == "1.1":
        ctx.set_ciphers("ALL:@SECLEVEL=0")
        ctx.minimum_version = ssl.TLSVersion.TLSv1
        ctx.maximum_version = ssl.TLSVersion.TLSv1_1
    else:
        ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
srv.serve_forever()
