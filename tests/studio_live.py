"""Exercise the actual installed/build-tree Studio bridge using the local engine."""

import http.client
import json
import os
from pathlib import Path
import signal
import time
import subprocess
import sys
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright

cli = Path(sys.argv[1]).resolve()
bridge = cli.with_name("nebula-live")


def stop(server):
    server.send_signal(signal.SIGINT)
    server.wait(timeout=10)


def replay_window(frame):
    with subprocess.Popen(
        [sys.executable, bridge], stdin=subprocess.PIPE, stdout=subprocess.PIPE
    ) as server:
        try:
            url = urlsplit(server.stdout.readline().decode().strip())
            server.stdin.write(b"invalid\n")
            for i in range(125):
                frame["ms"] = i
                packet = {"frames": [frame], "format": "nebulabt.studio/1"}
                server.stdin.write(json.dumps(packet).encode() + b"\n")
            server.stdin.close()

            def read(cursor):
                conn = http.client.HTTPConnection(url.hostname, url.port, timeout=8)
                conn.request(
                    "GET", url.path + "events", headers={"Last-Event-ID": str(cursor)}
                )
                response = conn.getresponse()
                assert response.status == 200
                lines = response.read().splitlines()
                conn.close()
                packets = [
                    json.loads(line[6:])
                    for line in lines
                    if line.startswith(b"data: {")
                ]
                assert packets[-1]["last"] == 125 and packets[-1]["bad"] == 1
                return [
                    r["frames"][0]["ms"]
                    for packet in packets
                    for r in packet["records"]
                ]

            assert read(122) == [122, 123, 124]
            assert read(0) == list(range(5, 125))
        finally:
            stop(server)


def wait_sequence(page, minimum):
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        if page.evaluate("lastSeq") >= minimum:
            return
        page.wait_for_timeout(50)
    raise AssertionError(page.inner_text("#source"))


def monitor(page):
    with subprocess.Popen(
        [sys.executable, bridge, "--demo"], stdout=subprocess.PIPE
    ) as server:
        try:
            url = server.stdout.readline().decode().strip()
            # Close the first SSE response at EOF. Browser retries go to the real bridge.
            page.route(
                "**/events",
                lambda route: route.fulfill(
                    content_type="text/event-stream",
                    body="retry: 1400\nevent: heartbeat\ndata: 0\n\n",
                ),
                times=1,
            )
            page.goto(url, wait_until="domcontentloaded")
            expect(page.locator("#source")).to_contain_text("重连", timeout=8000)
            expect(page.locator("#source")).to_contain_text("已连接")
            expect(page.locator("#fieldList")).to_contain_text("reading.position_mm")
            wait_sequence(page, 4)
            page.click("#freeze")
            stamp = page.inner_text("#stamp")
            seq = page.evaluate("lastSeq")
            wait_sequence(page, seq + 2)
            assert stamp == page.inner_text("#stamp")
            page.fill("#boardQuery", "position")
            assert page.locator("#fieldList .card").count() == 1
            page.click('[data-act^="pin:"]')
            expect(page.locator("#fieldList")).to_contain_text("★")
            page.fill("#boardQuery", "")
            page.click('[data-act="changes"]')
            expect(page.locator("#fieldList")).not_to_contain_text("station")
            page.click("#freeze")
            expect(page.locator("#source")).to_contain_text("已连接")
            assert page.inner_text("#stamp") != stamp
            page.click("#freeze")
            page.once("dialog", lambda dialog: dialog.dismiss())
            with page.expect_download() as download:
                page.click("#export")
            assert "blackboard" not in download.value.path().read_text()
            page.once("dialog", lambda dialog: dialog.accept())
            with page.expect_download() as download:
                page.click("#export")
            report = json.loads(download.value.path().read_text())
            assert "not for export" not in json.dumps(report)
            assert "reading" in report["frames"][-1]["tasks"][0]["blackboard"]
            return report["frames"][-1]
        finally:
            stop(server)


with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
    page = browser.new_page()
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.set_default_timeout(8000)
    try:
        sample = monitor(page)
        assert not errors, errors
    finally:
        browser.close()
replay_window(sample)
print("Live Studio and SSE replay passed")
