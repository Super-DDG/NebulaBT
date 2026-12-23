# 04–09 · Create an inspection ticket

[Handbook](../README.md) · [简体中文](../../zh-CN/tutorials/actions.md)

Complete [installation](../getting-started/README.md). Turn part P42 into ticket QA-P42 and print it in a second step. Read [label.cpp](../../../examples/learning/label.cpp) alongside [label.xml](../../../examples/learning/label.xml).

## 04 Choose a control node

| Goal | Node | Stop condition |
| --- | --- | --- |
| Generate before printing | Sequence | Stop at failure. All children must succeed. |
| Try a backup provider | Fallback | Stop at first success. Fail if all fail. |
| Advance several branches in one tree | Parallel | Stop at configured success or failure thresholds. Synchronous calls still block the scheduler. |

## 05 Implement an action

`Label` derives from `NebulaAction`. Declare its interface in `providedPorts()`. Read the part ID in `start()` and return FAILURE for an empty ID. Register the XML tag with `engine.registerAction("Label", ...)` before loading the tree. Keep per-run values in ports because tasks can share an action object.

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

## 06–07 Connect ports through the blackboard

```mermaid
flowchart TD
  A["TaskSpec.params"] --> B["id = P42"]
  C["Label.part"] -.->|read| B
  C --> D["Label.ticket"]
  D -->|write| E["result = QA-P42"]
  E --> F["Print.ticket"]
  C -->|empty| G["FAILURE"]
```

`part` and `ticket` name ports. `id` and `result` name keys local to this task. The string written by `ctx.out` matches the downstream `ctx.in<std::string>`. Two ports can have different names if they map to the same key with compatible types.

## 08 Keep the flow in a separate XML file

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

## 09 Run and introduce a controlled failure

```bash
cmake --build build/learning --target label
(cd build/learning && ./label)
```

Expect `QA-P42`. Change P42 to P43 in the source, rebuild and expect QA-P43. Try an empty string. The program exits with 2 and skips Print. Compare that with exit code 1 and `task.error()` for a rejected submission. Restore P42 and rebuild.

Run from `build/learning` because `./label.xml` resolves against the current directory. Rebuild after editing the source XML to refresh its copy.

---

← [01–03 · Run a tree and install the SDK](../getting-started/README.md) · [10–13 · Wait for a sensor and cancel an in-flight read](async.md) →
