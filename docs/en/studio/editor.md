# Export a reusable project from the canvas

[Handbook](../README.md) · [简体中文](../../zh-CN/studio/editor.md)

## Add a three-second timeout to an acknowledgement

![Palette, tree canvas, XML and properties](../../images/editor.png)

1. Open studio.html offline and select **行为树编辑** (tree editor). Select the Sequence root, search for Timeout and add it.
2. Drag from the bottom connector of Timeout to WaitForAck. Moving cards only changes layout. Reconnecting changes the parent.
3. Select Timeout, set `msec=3000` and click **应用标签和属性** (apply). Check the XML on the right. SendCommand precedes Timeout and WaitForAck is its child. Undo mistakes and press F to fit.
4. Export XML to tree.xml in the repository root. Use **＋ 文件** (new file) before importing another XML to avoid replacing the current tab. Check the file with a Full build. Validate custom actions with their host too.

```bash
./build/release/tools/nebula validate tree.xml
```

## Import a node model or plugin

![Project panel with one imported node model](../../images/studio/models.png)

Save this fragment as models.xml. Under **工程** (project) choose **导入节点模型** (import node model). Close the panel and add Drive. Expect speed 3 and pose mapped to `{pose}`. A model describes ports. Register the action in C++ before execution. Download the current project first because importing replaces the existing business models.

```xml
<root BTCPP_format="4">
  <TreeNodesModel>
    <Action ID="Drive">
      <input_port name="speed" type="double" default="3"/>
      <output_port name="pose" type="Pose"/>
    </Action>
  </TreeNodesModel>
</root>
```

For plugins follow the [plugin guide](../../architecture/PLUGIN_TOOLS.md) to generate catalog.json. Choose **导入插件目录** (import plugin catalog), add Camera_Ping and inspect count. A successful import replaces the previous plugin groups.

## Save and hand off

| Goal | Control | Result |
| --- | --- | --- |
| Keep layout | 下载工程 | workspace.nebula.json retains XML, coordinates, models and dependencies. Breakpoints and sessions are omitted. |
| Share one tree | 导出 XML | XML without layout |
| Share a workflow | 任务 DAG → assign files, unique IDs and predecessors → 导出任务组 | task-group.json, see [loader](../../../tests/studio_group.cpp) |

The **双任务流程** preset creates Prepare → Finish and replaces the workspace. Try making Prepare depend on Finish. The editor rejects the cycle. Export does not deploy to a device.

---

← [18 · Studio handbook](README.md) · [Check a branch in the offline simulator](debug.md) →
