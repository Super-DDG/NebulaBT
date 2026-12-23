# 10–13 · Wait for a sensor and cancel an in-flight read

[Handbook](../README.md) · [简体中文](../../zh-CN/tutorials/async.md)

[Build the lessons](../getting-started/README.md). In [sensor.cpp](../../../examples/learning/sensor.cpp), compare two identical reads with different outcomes.

```bash
./build/learning/sensor
```

## 10 Complete one activation

`Sensor::start` simulates a 10 ms read with `ctx.scheduleTimer`. Return FAILURE if registration fails. Otherwise copy `done` and return RUNNING. The engine cancels this timer on halt. For a device client, copy inputs before returning and never capture `ctx` by reference. Request cancellation in `halt` and verify actual device stop. Discarding a late completion cannot stop external hardware.

```cpp
class Sensor final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    // Simulate a device without sleeping. The engine cancels this timer on halt.
    if (!ctx.scheduleTimer(10ms, [done] { done(BT::NodeStatus::SUCCESS, {}); }))
      return BT::NodeStatus::FAILURE;
    return BT::NodeStatus::RUNNING;
  }
};
```

```mermaid
sequenceDiagram
    participant Host
    participant Engine
    participant Sensor
    Host->>Engine: submit + poll
    Engine->>Sensor: start
    Sensor-->>Engine: RUNNING
    alt 10 ms
      Host->>Engine: advanceTime
      Engine->>Sensor: timer
      Sensor-->>Engine: done SUCCESS
    else cancel
      Host->>Engine: cancel + poll
      Engine->>Sensor: halt
      Engine-->>Host: Canceled
    end
```

Expect `read=Succeeded canceled=Canceled`. Advancing another 10 ms after cancellation leaves the second read Canceled. Moving cancellation after the advance gives completion a chance to win.

## 11 Choose a communication mechanism

| Fact | Interface | Watch for |
| --- | --- | --- |
| Camera readiness | publishSignal / WaitForSignal | Later tasks can see a retained value. |
| One part arrived | WaitForEvent | Use correlation_id per part and handle evicted history. |
| Stock reading is fresh | setState / CheckState | Synchronous freshness check. A state update does not wake the tree. |
| Command acknowledged | SendCommand / WaitForAck | Subscribe before submission. Check the business outcome separately. |

## 12 Timeouts and retries

```bash
./build/release/inspection
./build/release/examples/order_fulfillment/order_fulfillment
```

[Inspection](../../../examples/inspection.cpp) reaches TASK_TIMEOUT after 50 ms on the first run. Publishing a signal before the next poll produces SUCCESS on the second. The [order example](../../../examples/order_fulfillment/main.cpp) gives the primary provider three attempts 30 ms apart within two seconds before trying a backup. Shipping failure releases inventory. Reconcile external effects or use idempotency keys before retrying.

## 13 Stop and wait

`waitFor` bounds the caller's wait. A true return from `cancel()` means the request was accepted. Check the final state separately. In external mode keep calling `poll()` and avoid waiting on the driving thread. See [blocking isolation](../guides/choose.md) for synchronous libraries.

---

← [04–09 · Create an inspection ticket](actions.md) · [14–17 · Share one camera among three tasks](scheduling.md) →
