"""Read-only Studio endpoints. The runtime always sees a loopback HTTP request."""

from contextlib import contextmanager
from dataclasses import dataclass, field
import http.client
import os
import re
import secrets
import socket
import subprocess
import threading
import time


@dataclass(frozen=True)
class Device:
    host: str
    port: int
    local: int
    token: str = field(repr=False)

    @classmethod
    def parse(cls, data):
        if not isinstance(data, dict):
            raise ValueError
        host = data.get("host", "")
        local = data.get("local", "")
        url = data.get("url", "")
        if not all(isinstance(v, str) for v in (host, local, url)):
            raise ValueError
        if host and (
            local
            or len(host) > 255
            or not re.fullmatch(
                r"(?:[a-zA-Z0-9_][a-zA-Z0-9_.-]*@)?[a-zA-Z0-9][a-zA-Z0-9.-]*", host
            )
        ):
            raise ValueError
        match = re.fullmatch(
            r"http://127\.0\.0\.1:([1-9][0-9]{0,4})/([a-f0-9]{48})/", url
        )
        if not match or (local and not re.fullmatch(r"[1-9][0-9]{0,4}", local)):
            raise ValueError
        port = int(match[1])
        forwarded = int(local or port)
        if max(port, forwarded) > 65535:
            raise ValueError
        return cls(host, port, forwarded, match[2])


class Sessions:
    """Keep credentials out of browser URLs. Expire unused reconnect tickets."""

    def __init__(self):
        self.entries = {}
        self.lock = threading.Lock()

    def create(self, device):
        with self.lock:
            self.expire()
            if len(self.entries) >= 64:
                raise OverflowError
            ticket = secrets.token_hex(24)
            self.entries[ticket] = (device, time.monotonic())
            return ticket

    def lookup(self, ticket):
        with self.lock:
            self.expire()
            if ticket in self.entries:
                device, _ = self.entries[ticket]
                self.entries[ticket] = (device, time.monotonic())
                return device

    def expire(self):
        cutoff = time.monotonic() - 3600
        self.entries = {k: v for k, v in self.entries.items() if v[1] > cutoff}


@contextmanager
def upstream(device):
    connection = http.client.HTTPConnection("127.0.0.1", device.local, timeout=10)
    process = None
    try:
        if device.host:
            if os.name != "posix":
                raise OSError("Use manual forwarding on this platform")
            # Direct stdio forwarding avoids allocating or racing a local TCP port.
            connection.sock, child = socket.socketpair()
            with child:
                connection.sock.settimeout(12)
                process = subprocess.Popen(
                    [
                        "ssh",
                        "-T",
                        "-oBatchMode=yes",
                        "-oStrictHostKeyChecking=yes",
                        "-oConnectTimeout=6",
                        "-oForwardAgent=no",
                        "-oPermitLocalCommand=no",
                        "-W",
                        f"127.0.0.1:{device.port}",
                        "--",
                        device.host,
                    ],
                    stdin=child,
                    stdout=child,
                    stderr=subprocess.DEVNULL,
                )
        connection.request(
            "GET",
            "/" + device.token + "/events",
            headers={"Host": f"127.0.0.1:{device.port}"},
        )
        with connection.getresponse() as response:
            yield response
    finally:
        connection.close()
        if process is not None:
            if process.poll() is None:
                process.terminate()
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
