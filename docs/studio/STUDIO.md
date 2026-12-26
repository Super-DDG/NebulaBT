# NebulaBT Studio

[中文手册](../zh-CN/studio/README.md) · [English handbook](../en/studio/README.md)


For live streaming and explicit blackboard selection, see [Live Studio](STUDIO_LIVE.md).
Build with NEBULABT_BUILD_TOOLS enabled (default). Generate a self-contained
interactive example using the actual engine and a virtual clock.

```sh
cmake --preset dev
cmake --build --preset dev -j4
./build/dev/tools/nebula studio demo.html
```

Open demo.html in a browser. The interface is currently in Chinese. The example
intentionally ends with a Dispatch timeout. It does not contact any device.

1. At 420 ms, Inspect waits for a camera reservation by Pick. Pick needs the
   arm owned by Calibrate. Select Calibrate and inspect its arm.ready signal.
2. Select 资源 to see owners and queue order. Amber dashed edges point toward
   blockers. Solid lines show workflow dependencies.
3. Click 跳到失败 and then 回看这一帧 to see Dispatch awaiting an acknowledgement.
   Compare the pack and dispatch correlation IDs in 事件. A missing reply in
   the visible window alone does not prove a command failed.
4. Use the arrow keys or timeline to step. Space toggles playback when focus
   is outside a control. The timeline shows sampled states, not exact spans.
   Playback clamps very long gaps. 指标 exports scheduler wall-clock metrics.
5. 行为树编辑 opens a separate XML workspace. Import a file, select a parent,
   drag or click a node type, edit attributes and export. Changes are local
   and unsaved until export. The visual view covers one BehaviorTree at a time.
   Keep a copy of the original XML. Run nebula validate on the exported tree
   and validate custom actions in your host application.

## M08.2 canvas

Drag the background to pan, scroll to zoom around the cursor and press F to fit.
Shift-drag selects multiple cards. Use the minimap to navigate and the fold button
to hide descendants. Card positions are local to the view. Drag from a parent output
to a child card to reparent it. Use the up and down buttons for execution order.
Copy and paste selected subtrees with Ctrl+C and Ctrl+V. Ctrl+Z and Ctrl+Shift+Z
undo and redo up to 60 steps. On macOS use Command. Edit fields and apply before
export. The XML contains no canvas coordinates.

## M08.3 visual debugging

Use 离线调试 in the editor for simulated execution. Configure business leaves with a result, virtual duration and JSON writes. Set pre-entry breakpoints, step forward with F10 or rewind up to 200 transitions. The simulator handles basic sequential and fallback control flow. It does not invoke the C++ engine.

In a live or recorded tree, choose 设置观察断点 on a node. Optional status and sampled blackboard equality conditions pause the viewer on matching transitions. Device execution continues. Sampling can miss transitions. See the [worked example and supported nodes](../studio/README.md).

## M08.4 workspace

Open 工程 in the editor. Save the workspace to retain file tabs, tree layouts, model metadata and task dependencies. The optional local draft is scoped to the current browser origin. Exporting a task group resolves explicit SubTree references across documents. See the [workspace guide](../studio/README.md) and the [trusted fixture consumer](../../tests/studio_group.cpp).

## M08.5 window diagnostics

Choose 诊断 to inspect the entire retained window. Wait cycles are evaluated per frame. Attempt bursts require at least five additional attempts within a positive interval of at most one second. Both rules provide investigation leads. Compare another recording using stable task IDs and identical tree paths and node indices. The JSON report omits raw blackboard values but includes names and paths.

To share registered action signatures with the editor, set StudioOptions::publish_action_models and call engine.enableStudio(8765, options). This is disabled by default. See the [worked example](../studio/README.md).

## Capture a running host

```cpp
#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/studio.hpp>

int main() {
  nebulabt::Engine engine;
  nebulabt::StudioRecorder recorder(120);
  auto task = engine.submitFromText(R"(<root BTCPP_format="4"><BehaviorTree ID="Main">
    <WaitForSignal key="go"/></BehaviorTree></root>)");
  if (!task) return 1;
  recorder.capture(engine, {}, {task}, true);
  engine.publishSignal("go", true);
  task.wait();
  recorder.capture(engine, {}, {task}, true);
  recorder.write("run.json");
}
```

Use `nebula studio report.html run.json` or 打开记录 in an existing report.
For a group, pass a map such as `{{"delivery", groupHandle}}` as the second
argument. Pass retained TaskHandles for finished standalone tasks. Use unique
task IDs for the recording. For an external loop, capture after poll with
trees=false. With trees=true, call only on a separate host thread. All active
tasks share a 150 ms inspection wait by default. Node running_ms accumulates
completed intervals in wall-clock time. Frame timestamps use the engine clock.

To follow a file, periodically capture and write from a single host thread.
In Chromium browsers supporting showOpenFilePicker, click 跟踪文件 and grant
read access to that JSON file. Studio checks for changes once per second.
Other browsers can reopen the JSON. Use a private writable directory. The
writer stages beside the destination in a .partial directory. After a crash,
inspect that directory before removing it. This export is diagnostic data,
not durable recovery storage.

## Recording boundary

- One recorder per engine, serialized access. Default retention is 120 frames.
  Each frame includes at most 64 recent journal rows per task and 128 event
  headers. The recorder copies the current task journal during sampling.
  Bound journal size and sample frequency for resource-constrained targets.
- Group dependency names remain available after join. Restored outcomes
  lack a live task handle. No missing task history is reconstructed.
- The JSON format is nebulabt.studio/1. By default blackboards, input values and event
  payloads are omitted. Treat identifiers and topic names as potentially private.
- No remote execution, interactive breakpoints or hardware fault injection.
  The optional Groot2 adapter remains available.
- Browser test command after installing Playwright and Chromium:
  `python3 tests/studio_browser.py build/dev/tools/nebula`. Set STUDIO_CHROMIUM
  to an existing Chrome executable to use it instead of a Playwright download.
