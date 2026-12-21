"""Local Studio workstation. Requires Python 3.9+, no runtime installation."""
import http.client
import re
import secrets
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = "/" + secrets.token_hex(24) + "/"
HOME = (HERE / "index.html").read_bytes()
OFFLINE = (HERE / "studio.html").read_bytes()
VIEW = (HERE / "studio.html").read_text(encoding="utf-8").replace(
    "<body>", '<body data-live="1">', 1
).replace("default-src 'none';", "default-src 'none'; connect-src 'self';", 1).encode()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass  # Session paths are private.

    def reply(self, mime, body=None):
        self.send_response(200)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        if body is not None:
            self.wfile.write(body)

    def do_GET(self):
        authority = "127.0.0.1:" + str(self.server.server_port)
        if (self.headers.get("Host") != authority or
                self.headers.get("Origin", "http://" + authority) != "http://" + authority or
                not self.path.startswith(ROOT)):
            return self.send_error(404)
        route = self.path[len(ROOT):]
        if route == "offline":
            return self.reply("text/html", OFFLINE)
        if not route:
            return self.reply("text/html", HOME)
        match = re.fullmatch(r"([0-9]{1,5})/([0-9]{1,5})/([0-9a-f]{48})/(events)?", route)
        if not match:
            return self.send_error(404)
        local, remote, token, events = match.groups()
        if not all(0 < int(p) <= 65535 for p in (local, remote)):
            return self.send_error(400)
        if not events:
            return self.reply("text/html", VIEW)

        # An SSH forward may use a different local port on the workstation.
        # Never follow redirects or connect to arbitrary user-provided hosts.
        upstream = http.client.HTTPConnection("127.0.0.1", int(local), timeout=6)
        started = False
        try:
            upstream.request("GET", "/" + token + "/events",
                             headers={"Host": "127.0.0.1:" + remote})
            response = upstream.getresponse()
            if response.status != 200 or response.headers.get_content_type() != "text/event-stream":
                return self.send_error(502)
            self.reply("text/event-stream")
            started = True
            self.connection.settimeout(5)
            while True:
                line = response.readline(1024 * 1024 + 32)
                if not line or not line.endswith(b"\n"):
                    return
                self.wfile.write(line)
        except (OSError, http.client.HTTPException):
            if not started:
                self.send_error(502)
        finally:
            upstream.close()


if __name__ == "__main__":
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        url = f"http://127.0.0.1:{server.server_port}{ROOT}"
        print(url, flush=True)
        threading.Thread(target=webbrowser.open, args=(url,), daemon=True).start()
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
