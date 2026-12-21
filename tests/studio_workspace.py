"""Round-trip a real Studio project and run its trusted fixture through Engine."""

import json
import os
from pathlib import Path
import subprocess
import sys
from playwright.sync_api import expect, sync_playwright


def download(selector):
    with page.expect_download() as result:
        page.click(selector)
    return result.value.path()


def prompt(selector, value):
    page.once("dialog", lambda d: d.accept(value))
    page.click(selector)


with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
    page = browser.new_page(viewport={"width": 1440, "height": 940})
    page.set_default_timeout(6500)
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto((Path(__file__).resolve().parents[1] / "studio/studio.html").as_uri())
    page.click("#editor")
    page.click("#project")
    page.set_input_files(
        "#modelInput",
        dict(
            name="models.xml",
            mimeType="text/xml",
            buffer=b'<root><TreeNodesModel><Action ID="Drive"><input_port name="speed" default="3" type="double"/><output_port name="pose"/></Action></TreeNodesModel></root>',
        ),
    )
    expect(page.locator("#modelCount")).to_contain_text("1")
    page.click("#closeProject")
    page.click('[data-add="Drive"]')
    expect(page.locator('[data-property="speed"]')).to_have_value("3")
    expect(page.locator('[data-property="pose"]')).to_have_value("{pose}")
    page.fill(
        "#code",
        '<root BTCPP_format="4"><BehaviorTree ID="Main"><Sequence><AlwaysSuccess/></Sequence></BehaviorTree></root>',
    )
    page.click("#card0")
    prompt("#newFile", "Child")
    page.click('[data-file="0"]')
    prompt("#linkTree", "Child")
    assert 'SubTree ID="Child"' in page.input_value("#code")
    page.click("#jumpSub")
    expect(page.locator("#code")).to_have_value(
        '<root BTCPP_format="4"><BehaviorTree ID="Child"><Sequence><AlwaysSuccess/></Sequence></BehaviorTree></root>'
    )
    prompt("#linkTree", "Main")
    expect(page.locator("#notice")).to_contain_text("循环")
    card = page.locator("#card1").bounding_box()
    page.mouse.move(card["x"] + 25, card["y"] + 25)
    page.mouse.down()
    page.mouse.move(card["x"] + 80, card["y"] + 60, steps=4)
    page.mouse.up()
    page.click("#dagOpen")
    page.fill("#jobName", "First")
    page.select_option("#jobFile", "0")
    page.click("#commitJob")
    page.fill("#jobName", "Second")
    page.select_option("#jobFile", "1")
    page.check("#requires input")
    page.click("#commitJob")
    page.click('[data-job="0"]')
    page.check("#requires input")
    page.click("#commitJob")
    expect(page.locator("#projectError")).to_contain_text("环")
    page.check("#autoSave")
    expect(page.locator("#draftStatus")).to_contain_text("已保存")
    project = download("#saveProject")
    data = json.loads(project.read_text())
    assert data["files"][1]["views"]["0"]["pinned"]["1"]["x"] == 55
    group = download("#exportGroup")
    tasks = json.loads(group.read_text())["tasks"]
    assert tasks[1]["depends_on"] == ["First"]
    assert 'BehaviorTree ID="Child"' in tasks[0]["xml"]
    subprocess.run([sys.argv[1], group], check=True, timeout=10)
    page.reload()
    page.click("#editor")
    page.click("#project")
    page.once("dialog", lambda d: d.accept())
    page.click("#restoreDraft")
    expect(page.locator("#dagOpen")).to_contain_text("2")
    page.click("#project")
    page.once("dialog", lambda d: d.accept())
    page.set_input_files("#projectInput", project)
    expect(page.locator("#projectDialog")).not_to_be_visible()
    expect(page.locator('[data-file="1"]')).to_have_class("on")
    assert abs(page.locator("#card1").bounding_box()["x"] - card["x"] - 55) < 1
    expect(page.locator('[data-add="Drive"]')).to_have_count(1)
    page.click("#project")
    page.click("#deleteFile")
    expect(page.locator("#projectError")).to_contain_text("任务")
    prompt("#renameFile", "Delivery.xml")
    expect(page.locator('[data-job="1"]')).to_contain_text("Delivery.xml")
    page.set_input_files(
        "#projectInput",
        dict(name="bad.json", mimeType="application/json", buffer=b"{}"),
    )
    expect(page.locator("#projectError")).to_contain_text("工程格式")
    page.click("#closeProject")
    expect(page.locator('[data-file="1"]')).to_contain_text("Delivery.xml")
    assert not errors, errors
    browser.close()
print("Studio workspace passed")
