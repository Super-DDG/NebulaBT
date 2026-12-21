"""Copy just studio/ to a clean workstation directory and start before the runtime."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

from playwright.sync_api import expect, sync_playwright

with TemporaryDirectory() as temp, sync_playwright() as pw:
    folder = shutil.copytree(
        Path(__file__).resolve().parents[1] / "studio", Path(temp) / "studio"
    )
    browser = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
    with subprocess.Popen(
        [sys.executable, "start.py"],
        cwd=folder,
        stdout=subprocess.PIPE,
        text=True,
        env=dict(os.environ, BROWSER="true"),
    ) as studio:
        try:
            home = browser.new_page()
            home.goto(studio.stdout.readline().strip())
            home.fill("#url", "http://example.org/")
            home.click("#connect")
            expect(home.locator("#message")).to_contain_text("请检查")
            with home.context.expect_page() as opened:
                home.click("a")
            offline = opened.value
            offline.click("#editor")
            offline.close()
            with subprocess.Popen(
                [sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True
            ) as runtime:
                try:
                    url = runtime.stdout.readline().strip()
                    home.fill("#url", url[:-49] + "0" * 48 + "/")
                    with home.context.expect_page() as opened:
                        home.click("#connect")
                    invalid = opened.value
                    expect(invalid.locator("#source")).to_contain_text("会话无效")
                    invalid.close()
                    for _ in range(2):
                        home.fill("#url", url)
                        with home.context.expect_page() as opened:
                            home.click("#connect")
                        viewer = opened.value
                        expect(viewer.locator("#source")).to_contain_text("已连接")
                        assert url.split("/")[-2] not in viewer.url
                        expect(viewer.locator("body")).to_contain_text("Conveyor")
                        expect(home.locator("#url")).to_have_value("")
                    studio.terminate()
                    studio.wait(timeout=5)
                    assert runtime.poll() is None
                    runtime.stdin.close()
                    assert runtime.wait(timeout=5) == 0
                finally:
                    if runtime.poll() is None:
                        runtime.kill()
        finally:
            if studio.poll() is None:
                studio.terminate()
            browser.close()
print("Standalone Studio passed")
