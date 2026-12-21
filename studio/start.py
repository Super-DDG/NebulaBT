"""Local Studio workstation. Requires Python 3.9+, no runtime installation."""

import http.client
import json
from connections import Device, Sessions, upstream
import re
import secrets
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sessions = Sessions()
HERE = Path(__file__).resolve().parent
ROOT = "/" + secrets.token_hex(24) + "/"
HOME = (HERE / "index.html").read_bytes()
OFFLINE = (HERE / "studio.html").read_bytes()
VIEW = (
    (HERE / "studio.html")
    .read_text(encoding="utf-8")
    .replace("<body>", '<body data-live="1">', 1)
    .replace("default-src 'none';", "default-src 'none'; connect-src 'self';", 1)
    .encode()
)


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

    def route(self):
        authority = "127.0.0.1:" + str(self.server.server_port)
        origin = "http://" + authority
        if (
            self.headers.get("Host") != authority
            or self.headers.get("Origin", origin if self.command == "GET" else "")
            != origin
            or not self.path.startswith(ROOT)
        ):
            return None
        return self.path[len(ROOT) :]

    def do_POST(self):
        if (
            self.route() != "connect"
            or self.headers.get_content_type() != "application/json"
        ):
            return self.send_error(404)
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if not 0 < size <= 1024:
                raise ValueError
            self.connection.settimeout(5)
            device = Device.parse(json.loads(self.rfile.read(size)))
            ticket = sessions.create(device)
        except (ValueError, RecursionError):
            return self.send_error(400)
        except OverflowError:
            return self.send_error(429)
        self.reply("text/plain", ticket.encode())

    def do_GET(self):
        route = self.route()
        if route is None:
            return self.send_error(404)
        if route == "offline":
            return self.reply("text/html", OFFLINE)
        if not route:
            return self.reply("text/html", HOME)
        match = re.fullmatch(r"([0-9a-f]{48})/(events)?", route)
        if not match:
            return self.send_error(404)
        ticket, events = match.groups()
        device = sessions.lookup(ticket)
        if not device:
            return self.send_error(404)
        if not events:
            return self.reply("text/html", VIEW)
        self.connection.settimeout(5)
        self.reply("text/event-stream")
        try:
            with upstream(device) as response:
                if (
                    response.status != 200
                    or response.headers.get_content_type() != "text/event-stream"
                ):
                    self.wfile.write(b"event: invalid\ndata: session\n\n")
                    return
                while True:
                    line = response.readline(1024 * 1024 + 32)
                    if not line or not line.endswith(b"\n"):
                        return
                    self.wfile.write(line)
                    if line.startswith(b"id: "):
                        sessions.lookup(ticket)
        except (OSError, http.client.HTTPException):
            try:
                self.wfile.write(b"retry: 5000\nevent: unavailable\ndata: retry\n\n")
            except OSError:
                pass


if __name__ == "__main__":
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        url = f"http://127.0.0.1:{server.server_port}{ROOT}"
        print(url, flush=True)
        threading.Thread(target=webbrowser.open, args=(url,), daemon=True).start()
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
