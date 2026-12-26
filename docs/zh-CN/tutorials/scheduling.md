# 14–17 · 三个任务共用一台相机

[手册目录](../README.md) · [English](../../en/tutorials/scheduling.md)

完成[练习项目构建](../getting-started/README.md)。先预测 [queue.cpp](../../../examples/learning/queue.cpp) 的执行顺序，再运行。

```bash
./build/learning/queue
```

## 14–15 并发提交，互斥使用

三个 TaskSpec 都把 `camera` 放进 `resources` 并指定 `ResourcePolicy::Queue`。先提交 A 并调用 poll 让它持有相机，再提交 B 和 C。此时三个句柄都有效，只有 A 在运行。分别发布 `release.A`、`release.C`、`release.B`，避免保留的信号误放行后续任务。

```cpp
  auto submit = [&](const std::string& id, int priority) {
    TaskSpec spec;
    spec.task_id = id;
    spec.resources = {"camera"};
    spec.resource_policy = ResourcePolicy::Queue;
    spec.priority = priority;
    // Each job has a distinct release signal. A retained value must not release its successor.
    return engine.submitFromText(
        R"(<root BTCPP_format="4"><BehaviorTree ID="Inspect"><WaitForSignal key="release.)" +
        id + R"(" equals="true"/></BehaviorTree></root>)", spec);
  };
```

```mermaid
flowchart TD
  A["A holds camera"] --> R["release.A"]
  B["B · priority 1"] --> Q["Queue"]
  C["C · priority 10"] --> Q
  Q --> D["C holds camera"]
  R --> D
  D -->|release.C| E["B holds camera"]
```

预期输出 `camera: A -> C -> B`。C 的优先级为 10，B 为 1。C 会在 A 释放后先获得相机。将 C 改成 1，再把后两次释放和断言按 B、C 顺序调整，同优先级下先提交的 B 先运行。检查 `engine.resourceSnapshot()` 看持有者，查看 `b.snapshot()` 找等待原因。

## 16 让配送为回充让路

```bash
./build/release/examples/robot_delivery/robot_delivery
```

观察[配送示例](../../../examples/robot_delivery/main.cpp)的场景 F。配送任务启用 `preemptible`，树中包含 YieldPoint。回充任务请求相同的 drive_base，使用 Preempt 和更高优先级。

1. 收到停止请求，配送处于 Pausing，回充仍为 Queued。
2. 模拟设备确认停止，配送到达安全交接点后变成 Paused。回充开始。
3. 充电完毕，配送恢复。示例检查导航启动两次、抓取仅一次。

高优先级排队不会中断正在使用设备的动作。实际接入需通过 `onHandoffRequested` 请求停止，在设备确认后再完成动作。所有冲突持有者都要满足交接条件。详见[资源调度规则](../../architecture/SCHEDULING.md)。

## 17 把先后关系写成依赖

```bash
./build/learning/workflow
```

```mermaid
flowchart TD
  A["inventory"] -->|success| D["dispatch"]
  P["payment"] -->|success| D
  A -->|failure| S["skip dispatch"]
  P -->|failure| S
```

[workflow.cpp](../../../examples/learning/workflow.cpp) 把三个 AlwaysSuccess 树作为独立任务。前两个都成功后才可发货。输出 `completed: 3`，示例还检查整组成功。将 payment 的前置任务设为 dispatch 会形成环，提交应被拒绝。边只描述依赖，不复制数据。[工位交接](../../../examples/shift_handoff.cpp)展示如何显式复制保留的快照。

---

← [10–13 · 等待传感器，并在中途取消](async.md) · [18 · Studio 使用手册](../studio/README.md) →
