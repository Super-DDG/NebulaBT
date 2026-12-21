"""Verify diagnostic rules and navigation against bounded synthetic telemetry."""

import json
import os
from pathlib import Path
from playwright.sync_api import expect, sync_playwright


def sample(i, cost=60, cycle=True):
    def task(name, waiter):
        t = dict(task_id=name, state="RUNNING", elapsed_ms=i * 400)
        if waiter:
            t.update(
                waiting_for=[
                    dict(reason="RESOURCE_HELD", resource="arm", blocked_by=waiter)
                ],
                blocked_by=[waiter],
            )
        return t

    a = task("Pick", "Move" if i == 0 else None)
    b = task("Move", "Pick" if (i == 0 and cycle) or i == 1 else None)
    a.update(
        tree=dict(
            name="Drive",
            type="Drive",
            path="Drive",
            attempts=[1, 4, 7, 7][i],
            running_ms=[10, 20, cost, cost][i],
            status="RUNNING",
            children=[],
        ),
        blackboard=dict(sensor="PRIVATE" + str(i)),
    )
    if i >= 2:
        b.update(state="FAILED", errors=[dict(code="E_MOTION", node="CheckPose")])
    return dict(
        ms=1000 + 400 * i,
        tasks=[a, b],
        groups=[],
        events=[],
        event_stats={},
        metrics={},
        leases={"resources": {}},
        action_models=[
            [
                "Drive",
                [dict(name="speed", direction="input_port", type="double", value="")],
            ]
        ],
    )


def load(selector, cost=60, cycle=True):
    d = {
        "format": "nebulabt.studio/1",
        "frames": [sample(i, cost, cycle) for i in range(4)],
    }
    p.set_input_files(
        selector,
        dict(
            name="run.json", mimeType="application/json", buffer=json.dumps(d).encode()
        ),
    )


def act(key):
    p.click(f'[data-act="{key}"]')


def report():
    with p.expect_download() as dl:
        act("diagnosticExport")
    raw = dl.value.path().read_text()
    assert "PRIVATE" not in raw
    return json.loads(raw)


with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=os.environ.get("STUDIO_CHROMIUM"))
    p = browser.new_page(viewport={"width": 1440, "height": 930})
    errors = []
    p.on("pageerror", lambda e: errors.append(str(e)))
    p.set_default_timeout(8000)
    p.goto((Path(__file__).resolve().parents[1] / "studio/studio.html").as_uri())
    load("#file")
    expect(p.locator("#tasks")).to_contain_text("Pick")
    act("tab:6")
    for text in (
        "循环等待风险",
        "高频尝试",
        "E_MOTION",
        "CheckPose",
        "执行甘特图",
        "黑板变化",
    ):
        expect(p.locator("#view")).to_contain_text(text)
    load("#baseFile", 40)
    expect(p.locator("#view")).to_contain_text("+20 ms")
    r = report()
    assert len(r["changes"]) == 3 and r["nodes"][0]["ms"] == 60
    assert r["comparison"][0]["delta_ms"] == 20
    assert len(r["lanes"][1]["segments"]) == 2
    assert len([x for x in r["findings"] if x["kind"] == "高频尝试"]) == 1
    act("locate:0")
    expect(p.locator("#stamp")).to_contain_text("0 ms /")
    act("tab:6")
    act("adoptModels")
    p.click("#editor")
    p.click('[data-add="Drive"]')
    expect(p.locator("#fields")).to_contain_text("speed")
    p.click("#monitor")
    load("#file", cycle=False)
    expect(p.locator("#stamp")).to_contain_text("1200 ms /")
    act("tab:6")
    assert all(x["kind"] != "循环等待风险" for x in report()["findings"])
    assert not errors, errors
    browser.close()
print("Studio diagnostics passed")
