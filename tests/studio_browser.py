"""Run with the built nebula executable and Playwright Chromium installed."""

from playwright.sync_api import sync_playwright, expect
import tempfile
import subprocess
import os, sys, json
from pathlib import Path

tmp = tempfile.TemporaryDirectory()
root = Path(tmp.name)
cli = str(Path(sys.argv[1]).resolve())
subprocess.run([cli, "studio", root / "demo.html"], check=True)
pw = sync_playwright().start()
b = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
p = b.new_page(viewport={"width": 1440, "height": 930})
errors = []
p.on("pageerror", lambda e: errors.append(str(e)))
p.set_default_timeout(7000)
p.goto((root / "demo.html").as_uri())


def has(sel, *keys):
    value = p.locator(sel).inner_text()
    assert all(k in value for k in keys), (value, keys)


def act(name):
    p.locator(f'[data-act="{name}"]').first.click()


has("#details", "camera", "arm.ready", "Calibrate", "Pick")

p.locator("#details .chain").last.locator(".link").last.click()
has("#details", "arm.ready", "Calibrate")
act("tab:1")
has("#view", "WaitForSignal")
act("tab:2")
has("#view", "camera", "arm", "Calibrate")
p.click("#failure")
has("#details", "Dispatch", "TASK_TIMEOUT", "dispatch")
p.get_by_text("回看这一帧", exact=False).click()
has("#stamp", "1810")
p.click("#failure")
act("tab:3")
has("#view", "dispatch", "pack", "ACK")
act("tab:4")
with p.expect_download() as dl:
    act("metrics")
assert "max_timer_lateness_ms" in dl.value.path().read_text()
p.click("#prev")
has("#stamp", "1810")
p.click("#play")
expect(p.locator("#stamp")).to_contain_text("2210 ms /")
has("#stamp", "2210")
with p.expect_download() as dl:
    p.click("#export")
doc = json.loads(dl.value.path().read_text())
assert len(doc["frames"]) == 9
p.set_input_files(
    "#file",
    {
        "name": "report.json",
        "mimeType": "application/json",
        "buffer": json.dumps(doc).encode(),
    },
)
expect(p.locator("#details")).to_contain_text("Inspect")
p.fill("#search", "camera")
has("#tasks", "Inspect", "Pick")
p.click("#editor")
p.drag_and_drop('[data-add="AlwaysSuccess"]', '[data-act="xml:0"]')
assert "AlwaysSuccess" in p.input_value("#code")
act("undo")
p.click('[data-add="AlwaysSuccess"]')
assert "AlwaysSuccess" in p.input_value("#code")
act("up")
assert p.input_value("#code").index("AlwaysSuccess") < p.input_value("#code").index(
    "WaitForAck"
)
act("undo")
act("delete")
assert "AlwaysSuccess" not in p.input_value("#code")
act("xml:1")
p.fill("#attrs", '<CheckState key="arm" equals="true"/>')
act("apply")
assert 'key="arm"' in p.input_value("#code")
with p.expect_download() as dl:
    act("download")
dl.value.save_as(root / "tree.xml")
subprocess.run([cli, "validate", root / "tree.xml"], check=True)
p.fill("#code", "<broken")
has("#validation", "XML 语法错误")
act("undo")
has("#validation", "基础结构检查通过")
p.click("#monitor")
p.set_viewport_size({"width": 390, "height": 844})
p.wait_for_timeout(250)
assert p.evaluate("document.body.scrollWidth<=innerWidth")
doc["frames"][0]["tasks"][0][
    "task_type"
] = "</script><script>window.injected=true</script>"
(root / "custom.json").write_text(json.dumps(doc))
subprocess.run([cli, "studio", root / "custom.html", root / "custom.json"], check=True)
p.goto((root / "custom.html").as_uri())
assert not p.evaluate("!!window.injected")
has("#details", "Inspect")
assert not errors, errors
print("PASS")
b.close()
pw.stop()
tmp.cleanup()
