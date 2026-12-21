"""Browser tests for isolated simulation, replay and live observation breakpoints."""

import json
import os
from pathlib import Path

from playwright.sync_api import expect, sync_playwright


def act(op):
    page.locator(f'[data-act="{op}"]').first.click()


def sample(i):
    frame = dict(
        ms=i * 250,
        tasks=[
            dict(
                task_id="Robot",
                state="RUNNING",
                blackboard={"count": i},
                tree=dict(
                    type="Inspect",
                    name="Inspect",
                    path="Inspect",
                    status="RUNNING",
                    attempts=1,
                    children=[],
                ),
            )
        ],
        groups=[],
        leases={"resources": {}},
        events=[],
        metrics={},
        event_stats={},
    )
    # Same path on another task hits the condition earlier. It must not steal focus.
    frame["tasks"].append(
        dict(frame["tasks"][0], task_id="Robot2", blackboard={"count": i + 1})
    )
    return frame


def configure():
    act("tab:1")
    act("watchNode")
    page.select_option("#watchState", "RUNNING")
    page.fill("#watchKey", "count")
    page.fill("#watchValue", "2")
    page.click("#saveWatch")
    expect(page.locator(".node.breakpoint")).to_have_count(1)


with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
    page = browser.new_page(viewport={"width": 1440, "height": 920})
    page.set_default_timeout(5000)
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    path = Path(__file__).resolve().parents[1] / "studio/studio.html"
    page.goto(path.as_uri())
    page.click("#editor")
    original = page.input_value("#code")
    act("simulate")
    page.click("#card2")
    page.fill("#mockMs", "125")
    page.fill("#mockWrite", '{"sent":true}')
    act("setMock")
    page.click("#card1")
    page.fill("#breakKey", "ready")
    page.fill("#breakValue", "false")
    act("setPoint")
    page.click("#card3")
    page.fill("#breakKey", "sent")
    act("setPoint")
    act("run")
    expect(page.locator("#simReason")).to_contain_text("断点命中 · WaitForAck")
    expect(page.locator("#legend")).to_contain_text("125 ms")
    expect(page.locator(".simValues")).to_contain_text("sent")
    act("back")
    act("back")
    expect(page.locator(".simValues")).not_to_contain_text("sent")
    expect(page.locator("#legend")).to_contain_text("0 ms")
    act("step")
    act("run")
    expect(page.locator("#simReason")).to_contain_text("断点命中")
    act("run")
    expect(page.locator("#simReason")).to_contain_text("结束 · SUCCESS")
    act("restart")
    act("run")
    act("halt")
    expect(page.locator("#simReason")).to_have_text("已暂停")
    page.click("#card2")
    page.select_option("#mockResult", "FAILURE")
    act("setMock")
    act("run")
    expect(page.locator("#simReason")).to_contain_text("结束 · FAILURE")
    expect(page.locator("#card3")).to_contain_text("IDLE")
    act("exitSim")
    assert page.input_value("#code") == original
    page.fill(
        "#code",
        original.replace(
            "<Sequence>", '<Parallel success_count="-1" failure_count="1">'
        ).replace("</Sequence>", "</Parallel>"),
    )
    act("simulate")
    expect(page.locator("#notice")).to_contain_text("暂不支持")
    page.fill(
        "#code",
        original.replace("<Sequence>", "<Fallback>").replace(
            "</Sequence>", "</Fallback>"
        ),
    )
    act("simulate")
    act("run")
    expect(page.locator("#simReason")).to_contain_text("结束 · SUCCESS")
    expect(page.locator("#card2")).to_contain_text("IDLE")
    page.click("#monitor")
    recording = {"format": "nebulabt.studio/1", "frames": [sample(i) for i in range(4)]}
    page.set_input_files(
        "#file",
        dict(
            name="samples.json",
            mimeType="application/json",
            buffer=json.dumps(recording).encode(),
        ),
    )
    expect(page.locator("#tasks")).to_contain_text("Robot")
    configure()
    act("task:1")
    page.click("#play")
    expect(page.locator("#notice")).to_contain_text("观察断点命中")
    expect(page.locator("#stamp")).to_contain_text("500 ms")
    expect(page.locator("#tasks .active")).to_contain_text("Robot")
    page.click("#next")
    expect(page.locator("#stamp")).to_contain_text("750 ms")
    # Deliver a batch through a controlled EventSource. The first hit must win
    # even when additional frames arrive in the same message.
    page.add_init_script(
        "window.EventSource=class {constructor(){window.feed=this} addEventListener(){} close(){}}"
    )
    page.route(
        "http://127.0.0.1:8765/",
        lambda r: r.fulfill(
            content_type="text/html",
            body=path.read_text().replace("<body>", '<body data-live="1">'),
        ),
    )
    page.goto("http://127.0.0.1:8765/")

    def send(start, end):
        records = [
            dict(format="nebulabt.studio/1", frames=[sample(i)])
            for i in range(start, end)
        ]
        page.evaluate(
            "data=>window.feed.onmessage({data:JSON.stringify(data)})",
            dict(records=records, last=end, bad=0),
        )

    send(0, 1)
    expect(page.locator("#tasks")).to_contain_text("Robot")
    configure()
    page.click("#freeze")
    send(1, 4)
    expect(page.locator("#stamp")).to_contain_text("500 ms")
    expect(page.locator("#source")).to_contain_text("已暂停")
    send(4, 6)
    expect(page.locator("#source")).to_contain_text("#6")
    expect(page.locator("#stamp")).to_contain_text("500 ms")
    page.click("#freeze")
    expect(page.locator("#stamp")).to_contain_text("1250 ms")
    assert not errors, errors
    browser.close()
print("Studio debugger passed")
