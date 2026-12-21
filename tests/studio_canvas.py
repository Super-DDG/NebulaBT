"""Exercise the standalone canvas through real pointer and keyboard input."""

import os
import subprocess
import sys
from pathlib import Path
import xml.etree.ElementTree as ET

from playwright.sync_api import expect, sync_playwright


def act(name):
    page.click(f'[data-act="{name}"]')


def box(selector):
    return page.locator(selector).bounding_box()


def center(selector):
    b = box(selector)
    return b["x"] + b["width"] / 2, b["y"] + b["height"] / 2


def drag(start, end):
    page.mouse.move(*start)
    page.mouse.down()
    page.mouse.move(*end, steps=8)
    page.mouse.up()


def xml():
    return page.input_value("#code")


with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
    page = browser.new_page(viewport={"width": 1440, "height": 930})
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.set_default_timeout(4000)
    page.goto((Path(__file__).resolve().parents[1] / "studio/studio.html").as_uri())
    page.click("#editor")
    original = xml()
    page.fill("#filterNodes", "sIgNaL")
    expect(page.locator("[data-add]:visible")).to_have_count(1)
    page.fill("#filterNodes", "")
    x, y = center("#card0")
    page.mouse.move(x, y)
    page.mouse.wheel(0, -160)
    expect(page.locator('[data-act="reset"]')).not_to_have_text("100%")
    assert abs(center("#card0")[0] - x) < 1
    view = box("#view")
    a, b = view["x"] + 28, view["y"] + 35
    drag((a, b), (a + 70, b + 40))
    assert abs(center("#card0")[0] - x - 70) < 1
    act("fit")
    x, y = center("#card1")
    drag((x, y), (x, y + 60))
    assert abs(center("#card1")[1] - y - 60) < 1
    assert xml() == original
    act("undo")
    assert abs(center("#card1")[1] - y) < 1
    act("redo")
    assert abs(center("#card1")[1] - y - 60) < 1
    act("layout")
    assert abs(center("#card1")[1] - y) < 1
    page.keyboard.down("Shift")
    drag((x - 96, y - 50), (x + 285, y + 50))
    page.keyboard.up("Shift")
    expect(page.locator("#world .active")).to_have_count(2)
    page.keyboard.press("Control+c")
    act("xml:0")
    page.keyboard.press("Control+v")
    assert len(ET.fromstring(xml()).find(".//Sequence")) == 5
    page.keyboard.press("Control+z")
    assert xml() == original
    act("xml:1")
    page.fill('[data-property="key"]', 'arm & "ready"')
    act("apply")
    assert ET.fromstring(xml()).find(".//CheckState").get("key") == 'arm & "ready"'
    act("undo")
    act("xml:0")
    page.click('[data-add="Fallback"]')
    drag(center("#card4 .out"), center("#card1"))
    assert ET.fromstring(xml()).find(".//Fallback/CheckState") is not None
    connected = xml()
    drag(center("#card3 .out"), center("#card0"))
    assert xml() == connected
    page.click("#card3 .fold")
    expect(page.locator("#world .node")).to_have_count(4)
    page.click("#card3 .fold")
    expect(page.locator("#world .node")).to_have_count(5)
    assert xml() == connected
    page.click("#map")
    page.keyboard.press("f")
    page.fill(
        "#code",
        '<root BTCPP_format="4"><BehaviorTree ID="A"><Sequence><AlwaysSuccess/>'
        '</Sequence></BehaviorTree><BehaviorTree ID="B"><Fallback><AlwaysFailure/>'
        '</Fallback></BehaviorTree></root>',
    )
    page.select_option("#which", "1")
    page.click('[data-add="AlwaysSuccess"]')
    assert len(ET.fromstring(xml())[1][0]) == 2
    act("undo")
    expect(page.locator("#which")).to_have_value("1")
    expect(page.locator('[data-act="redo"]')).to_be_enabled()
    page.click('[data-add="CheckState"]')
    expect(page.locator('[data-act="redo"]')).to_be_disabled()
    assert len(ET.fromstring(xml())[0][0]) == 1
    page.select_option("#which", "0")
    expect(page.locator("#card0")).to_contain_text("Sequence")
    # Follow the Timeout example from the workstation guide and validate its export.
    page.reload()
    page.click("#editor")
    page.click('[data-add="Timeout"]')
    drag(center("#card4 .out"), center("#card3"))
    act("xml:3")
    page.fill('[data-property="msec"]', "3000")
    act("apply")
    with page.expect_download() as download:
        act("download")
    exported = download.value.path()
    assert ET.parse(exported).find(".//Timeout[@msec='3000']/WaitForAck") is not None
    subprocess.run([sys.argv[1], "validate", exported], check=True)
    assert not errors, errors
    browser.close()
print("Studio canvas passed")
