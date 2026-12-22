"""Verify installed CLI, generated C++ plugin and offline catalog together."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from playwright.sync_api import expect, sync_playwright


prefix = Path(sys.argv[1]).resolve()
cli = prefix / "bin/nebula"


def plugin(*args, success=True):
    result = subprocess.run([cli, "plugin", *args], capture_output=True, text=True)
    assert (result.returncode == 0) == success, (args, result.stdout, result.stderr)
    if not success:
        assert not result.stdout and result.stderr
    return result.stdout


with TemporaryDirectory() as folder:
    root = Path(folder)
    camera, base = root / "Camera", root / "Base"
    plugin("init", "Camera", camera)
    plugin("init", "Base", base)
    plugin("init", "../Escape", root / "wrong", success=False)
    assert not (root / "wrong").exists()
    plugin("init", "Camera", camera, success=False)
    build = root / "build"
    subprocess.run(["cmake", "-S", camera, "-B", build, f"-DCMAKE_PREFIX_PATH={prefix}"], check=True)
    subprocess.run(["cmake", "--build", build], check=True)
    subprocess.run(["ctest", "--test-dir", build, "--output-on-failure"], check=True)

    a, b = camera / "plugin.json", base / "plugin.json"
    camera_data = json.loads(a.read_text())
    base_data = json.loads(b.read_text())
    plugin("check", a, a, success=False)
    a.write_text('{"version":"0.0.1",' + a.read_text()[1:])
    plugin("check", a, success=False)
    for key, value in [("sdk_min", "1.99.0"), ("version", "01.0.0"),
                       ("dependencies", {"Base": "2.0.0"})]:
        a.write_text(json.dumps({**camera_data, key: value}))
        plugin("check", a, b, success=False)
    for field, value in [("value", "2147483648"), ("direction", "output_port"),
                         ("name", "echo"), ("type", "unknown")]:
        bad = json.loads(json.dumps(camera_data))
        bad["nodes"]["Ping"][0][field] = value
        a.write_text(json.dumps(bad))
        plugin("check", a, success=False)
    camera_data["dependencies"] = {"Base": "1.0.0"}
    a.write_text(json.dumps(camera_data))
    plugin("check", a, success=False)
    b.write_text(json.dumps({**base_data, "dependencies": {"Camera": "1.0.0"}}))
    plugin("check", a, b, success=False)
    b.write_text(json.dumps(base_data))
    catalog = plugin("check", a, b)
    assert catalog == plugin("check", b, a)
    assert [p["id"] for p in json.loads(catalog)["plugins"]] == ["Base", "Camera"]
    path = root / "catalog.json"
    path.write_text(catalog)

    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
        page = browser.new_page(viewport={"width": 1440, "height": 940})
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.goto((prefix / "bin/studio.html").as_uri())
        page.click("#editor")
        page.click("#project")
        page.set_input_files("#catalogInput", path)
        expect(page.locator("#pluginCount")).to_contain_text("2 个插件")
        invalid = json.loads(catalog)
        invalid["plugins"].reverse()
        path.write_text(json.dumps(invalid))
        page.set_input_files("#catalogInput", path)
        expect(page.locator("#projectError")).to_contain_text("依赖不匹配")
        page.click("#closeProject")
        page.click('[data-add="Camera_Ping"]')
        expect(page.locator('[data-property="count"]')).to_have_value("1")
        expect(page.locator('[data-property="echo"]')).to_have_value("{echo}")
        xml = page.input_value("#code")
        page.fill("#code", xml.replace('count="1"', 'count="bad"'))
        expect(page.locator("#validation")).to_contain_text("count")
        page.fill("#code", xml)
        page.click("#project")
        with page.expect_download() as download:
            page.click("#saveProject")
        saved = download.value.path()
        assert json.loads(saved.read_text())["catalog"] == json.loads(catalog)
        page.once("dialog", lambda dialog: dialog.accept())
        page.set_input_files("#projectInput", saved)
        expect(page.locator("#projectDialog")).not_to_be_visible()
        expect(page.locator('[data-add="Base_Ping"]')).to_be_visible()
        expect(page.locator("#code")).to_have_value(xml)
        assert not errors, errors
        browser.close()
print("Installed plugin and Studio catalog passed")
