# From the wait chain to the failed frame

[Handbook](../README.md) · [简体中文](../../zh-CN/studio/replay.md)

## Replay without hardware

```bash
./build/release/tools/nebula studio build/release/demo.html
```

Open `build/release/demo.html`. Dispatch FAILED is intentional. This nine-frame recording uses different tasks from the live example.

![Inspect and its wait chain](../../images/studio.png)

Select Inspect at 420 ms. Solid lines show workflow dependencies. Orange dashed edges point to blockers. Inspect needs the camera, Pick needs the arm and Calibrate awaits arm.ready. Check ownership under **资源**. Restarting Inspect cannot make the arm ready.

![Dispatch timeout on the timeline](../../images/failure.png)

Choose **跳到失败** (jump to failure), check TASK_TIMEOUT and click **回看这一帧** (review frame). Compare command and reply correlation IDs in **事件**. A missing reply in a sample window cannot prove a device did nothing. Reconcile before retrying.

## Blackboard and recordings

```bash
./build/release/tools/nebula studio build/release/conveyor.html --sample
```

Open conveyor.html. Search for position and pin the field with the star. The screenshot shows live Conveyor data. In live mode freeze the view before inspecting reading.position_mm. Filter changes between frames and select **回到实时** to catch up. Both device and sampling continue while the view is frozen.

![Filtered and pinned position field on the live blackboard](../../images/studio/live.png)

Explicitly allow fields in your own host. See [recording options](../../studio/STUDIO_LIVE.md). Check for sensitive values before exporting a recording. Diagnostics cover the entire loaded window. Overlapping node totals cannot be summed as CPU time.

---

← [Check a branch in the offline simulator](debug.md) · [Choose a concurrency model](../guides/choose.md) →
