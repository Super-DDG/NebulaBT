# 从画布导出可复用工程

[手册目录](../README.md) · [English](../../en/studio/editor.md)

## 给等待应答加 3 秒超时

![左侧节点库、中间行为树、右侧 XML 和属性](../../images/editor.png)

1. 离线打开 studio.html，进入“行为树编辑”。选根节点 Sequence，在左侧搜索并添加 Timeout。
2. 从 Timeout 底部的圆点拖到 WaitForAck。移动卡片只改布局，连线才改父子关系。
3. 选 Timeout，填 `msec=3000`，点击“应用标签和属性”。检查右侧 XML，SendCommand 应在 Timeout 之前，WaitForAck 是 Timeout 的子节点。误操作可撤销，按 F 适配视图。
4. 导出 XML，保存为仓库根目录的 tree.xml。为避免覆盖当前文件，导入其他 XML 前先点“＋ 文件”。用 Full 构建检查文件，业务节点还要在相应宿主验证。

```bash
./build/release/tools/nebula validate tree.xml
```

## 导入业务节点或插件

![工程面板中已导入一个节点模型](../../images/studio/models.png)

将下段保存为 models.xml，在“工程”中选择“导入节点模型”。关闭面板，在节点库添加 Drive。检查 speed 默认 3、pose 映射到 `{pose}`。模型只描述端口，运行前必须在 C++ 注册动作。导入前请下载当前工程，导入会替换已有业务模型。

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

插件目录使用不同入口。按[插件教程](../../architecture/PLUGIN_TOOLS.md)生成 catalog.json，选择“导入插件目录”，添加 Camera_Ping 并检查 count。一次成功导入会替换旧插件组。

## 保存与交付

| 目标 | 操作 | 结果 |
| --- | --- | --- |
| 保存布局 | 下载工程 | workspace.nebula.json 保存 XML、坐标、模型和依赖。断点和会话不保存 |
| 只交付当前树 | 导出 XML | 布局不随 XML 传递 |
| 交付多任务 | 在“任务 DAG”里选择文件，设置唯一 ID 和前置任务，导出任务组 | task-group.json，见[加载示例](../../../tests/studio_group.cpp) |

用“双任务流程”新建工程可看到 Prepare → Finish。新建会替换工作区。尝试给 Prepare 反向添加 Finish 依赖，应拒绝环路。导出不会部署到设备。

---

← [18 · Studio 使用手册](README.md) · [在离线仿真里验证分支](debug.md) →
