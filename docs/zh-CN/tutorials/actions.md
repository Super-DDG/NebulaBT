# 04–09 · 给工件生成检验单

[手册目录](../README.md) · [English](../../en/tutorials/actions.md)

先完成[安装](../getting-started/README.md)。目标是将工件 P42 转成检验单 QA-P42，下一步负责打印。打开 [label.cpp](../../../examples/learning/label.cpp) 和 [label.xml](../../../examples/learning/label.xml) 对照阅读。

## 04 选控制节点

| 需求 | 节点 | 何时停止 |
| --- | --- | --- |
| 先生成再打印 | Sequence | 子节点失败时停止，全部成功才成功 |
| 先试主通道再试备用 | Fallback | 第一个成功就结束，全部失败才失败 |
| 同一棵树推进多个分支 | Parallel | 达到配置的成功或失败阈值。同步调用仍会阻塞当前调度线程 |

## 05 实现一个动作

`Label` 继承 `NebulaAction`。`providedPorts()` 声明接口，`start()` 读取工件编号，空编号返回 FAILURE。调用 `engine.registerAction("Label", ...)` 注册后，XML 才能使用该标签。每次运行的数据放在端口中，避免在多个任务共用的动作对象上保存当前工件。

```cpp
class Label final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return {BT::InputPort<std::string>("part"), BT::OutputPort<std::string>("ticket")};
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    const auto id = ctx.in<std::string>("part");
    if (id.empty()) return BT::NodeStatus::FAILURE;
    ctx.out("ticket", std::string("QA-") + id);
    return BT::NodeStatus::SUCCESS;
  }
};
```

## 06–07 连通端口和黑板

```mermaid
flowchart TD
  A["TaskSpec.params"] --> B["id = P42"]
  C["Label.part"] -.->|read| B
  C --> D["Label.ticket"]
  D -->|write| E["result = QA-P42"]
  E --> F["Print.ticket"]
  C -->|empty| G["FAILURE"]
```

`part` 和 `ticket` 是节点接口名，`id` 和 `result` 是本次任务的黑板键。`ctx.out` 写出的字符串和下游 `ctx.in<std::string>` 类型一致。两个端口可以叫不同的名字，只要指向同一个键且类型兼容。

## 08 把流程单独存为 XML

```xml
<root BTCPP_format="4">
  <BehaviorTree ID="Inspection">
    <Sequence>
      <Label part="{id}" ticket="{result}"/>
      <Print ticket="{result}"/>
    </Sequence>
  </BehaviorTree>
</root>
```

## 09 运行并制造一次可控失败

```bash
cmake --build build/learning --target label
(cd build/learning && ./label)
```

预期打印 `QA-P42`。把源码中的 P42 改成 P43，重新构建后应看到 QA-P43。再把编号改成空字符串，预期退出码 2，Print 不执行。对比提交失败时的退出码 1 和 `task.error()`。最后还原 P42 并重新构建。

直接运行时必须进入 `build/learning`，程序从当前目录读取 `./label.xml`。编辑源 XML 后重新构建以刷新副本。

---

← [01–03 · 跑通第一棵树](../getting-started/README.md) · [10–13 · 等待传感器，并在中途取消](async.md) →
