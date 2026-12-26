# 14–17 · Share one camera among three tasks

[Handbook](../README.md) · [简体中文](../../zh-CN/tutorials/scheduling.md)

[Build the lessons](../getting-started/README.md). Predict the order in [queue.cpp](../../../examples/learning/queue.cpp) before running it.

```bash
./build/learning/queue
```

## 14–15 Submit concurrently and acquire exclusively

All three TaskSpec objects list `camera` in `resources` and select `ResourcePolicy::Queue`. Submit A and poll to acquire the camera before submitting B and C. All handles are valid, but only A is running. Publish `release.A`, `release.C` and `release.B` separately so a retained signal cannot release another task.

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

Expect `camera: A -> C -> B`. C has priority 10 and B has 1. C gets the camera when A releases it. Change C to 1 and swap the last two releases and corresponding assertions. Earlier admission breaks the tie in B's favor. Check `engine.resourceSnapshot()` for owners and `b.snapshot()` for blockers.

## 16 Yield the drive base for charging

```bash
./build/release/examples/robot_delivery/robot_delivery
```

Watch scenario F in [robot delivery](../../../examples/robot_delivery/main.cpp). Delivery sets `preemptible` and its tree includes YieldPoint. Recharge requests the same drive_base with Preempt and a higher priority.

1. Stop requested. Delivery is Pausing and recharge is still Queued.
2. The simulated device confirms stop. Delivery reaches the safe point and becomes Paused. Recharge starts.
3. Delivery resumes after charging. The example checks two navigation starts and exactly one pickup.

Queue priority alone cannot interrupt an owner. Use `onHandoffRequested` to initiate a real stop and complete the action only after confirmation. Every conflicting owner must qualify for handoff. See [resource rules](../../architecture/SCHEDULING.md).

## 17 Express dependencies between tasks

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

[workflow.cpp](../../../examples/learning/workflow.cpp) uses three AlwaysSuccess trees. Dispatch requires success from both predecessors. Expect `completed: 3`. The example also checks group success. Making dispatch a predecessor of payment creates a cycle and should reject submission. Edges carry dependencies only. See [station handoff](../../../examples/shift_handoff.cpp) for explicit copying of retained data.

---

← [10–13 · Wait for a sensor and cancel an in-flight read](async.md) · [18 · Studio handbook](../studio/README.md) →
