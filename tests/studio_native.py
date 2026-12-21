"""Exercise an ordinary no-argument host, including lifecycle and multiple viewers."""
import http.client
import os
import subprocess
import sys
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright

host = sys.argv[1]


def rejected(path, **headers):
    client = http.client.HTTPConnection("127.0.0.1", 8765, timeout=3)
    client.request("GET", path, headers=headers)
    assert client.getresponse().status == 404
    client.close()


with subprocess.Popen([host], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as app:
    try:
        url = app.stdout.readline().strip()
        assert url.startswith("http://127.0.0.1:8765/")
        path = urlsplit(url).path
        rejected("/")
        rejected(path, Host="example.org")
        rejected(path + "events", Origin="http://example.org")
        conflict = subprocess.run([host], input="", capture_output=True, text=True, timeout=5)
        assert conflict.returncode and "Studio bind" in conflict.stderr
        with sync_playwright() as pw:
            browser = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
            for _ in range(2):
                page = browser.new_page()
                page.goto(url)
                expect(page.locator("#source")).to_contain_text("已连接")
                for task in ("Conveyor", "Inspection"):
                    expect(page.locator("body")).to_contain_text(task)
            page.click("#freeze")
            page.click('[data-act="tab:6"]')
            page.click('[data-act="adoptModels"]')
            page.click("#editor")
            page.click('[data-add="InspectPart"]')
            expect(page.locator("#fields")).to_contain_text("station")
            app.stdin.write("\n")
            app.stdin.flush()
            new_url = app.stdout.readline().strip()
            assert new_url and new_url != url
            rejected(path)
            page.goto(new_url)
            expect(page.locator("#source")).to_contain_text("已连接")
            app.stdin.close()
            assert app.wait(timeout=5) == 0
            browser.close()
    finally:
        if app.poll() is None:
            app.kill()
subprocess.run([host], input="", capture_output=True, text=True, timeout=5, check=True)
print("Native Studio passed")
