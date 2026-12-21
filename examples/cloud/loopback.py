"""Installed SDK test with ephemeral, loopback-only HTTP and MQTT endpoints."""
import asyncio
import os
import sys
from amqtt.broker import Broker
from amqtt.client import MQTTClient


async def main(binary):
    if not __debug__:
        raise RuntimeError("Enable assertions for this integration test")
    requests = []
    waiting = asyncio.Event()
    disconnected = asyncio.Event()

    async def handle(reader, writer):
        try:
            method, path, _ = (await reader.readline()).decode().split()
            headers = {}
            while line := (await reader.readline()).strip():
                name, value = line.decode().split(":", 1)
                headers[name.lower()] = value.strip()
            data = await reader.readexactly(int(headers.get("content-length", 0)))
            requests.append((method, path, data, headers.get("idempotency-key")))
            if path in ("/slow", "/wait"):
                if path == "/wait":
                    waiting.set()
                await reader.read()
                if path == "/wait":
                    disconnected.set()
                return
            code, body = 200, b"order=42"
            if path == "/submit":
                code = 503 if sum(r[1] == path for r in requests) == 1 else 201
                body = b"accepted-42"
            elif path == "/busy":
                code = 503
            elif path == "/reject":
                code = 400
            elif path == "/large":
                body = b"123456789"
            writer.write(f"HTTP/1.1 {code} Test\r\nContent-Length: {len(body)}\r\n"
                         "Connection: close\r\n\r\n".encode() + body)
            await writer.drain()
        finally:
            writer.close()

    server = await asyncio.start_server(handle, "127.0.0.1", 0)
    broker = Broker({"listeners": {"default": {"type": "tcp", "bind": "127.0.0.1:0"}},
                     "plugins": {"amqtt.plugins.authentication.AnonymousAuthPlugin":
                                 {"allow_anonymous": True}}})
    await broker.start()
    port = broker._servers["default"].instance.sockets[0].getsockname()[1]
    mqtt = f"mqtt://127.0.0.1:{port}"
    client = MQTTClient()
    process = None
    try:
        await client.connect(mqtt)
        granted = await client.subscribe([("orders/ready", 0)])
        assert granted == [0]
        process = await asyncio.create_subprocess_exec(
            binary, f"http://127.0.0.1:{server.sockets[0].getsockname()[1]}", mqtt,
            stdin=asyncio.subprocess.PIPE, env={**os.environ, "no_proxy": "127.0.0.1"})
        message = await client.deliver_message(timeout_duration=8)
        assert message and message.data == b"accepted-42"
        await asyncio.wait_for(waiting.wait(), 5)
        process.stdin.write(b"cancel\n")
        await process.stdin.drain()
        await asyncio.wait_for(disconnected.wait(), 3)
        result = await asyncio.wait_for(process.wait(), 5)
        assert result == 0
        assert [r[1] for r in requests] == [
            "/order", "/submit", "/submit", "/busy", "/busy", "/busy", "/reject", "/large", "/slow", "/wait"]
        assert requests[1:3] == [("POST", "/submit", b"order=42", "order-42")] * 2
        print("HTTP retry, MQTT receipt, error limits and cancellation passed")
    finally:
        if process and process.returncode is None:
            process.kill()
            await process.wait()
        await client.disconnect()
        await broker.shutdown()
        server.close()
        await server.wait_closed()


if __name__ == "__main__":
    asyncio.run(main(sys.argv[1]))
