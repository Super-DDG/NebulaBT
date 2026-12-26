# XML nodes and ports

[Handbook](../README.md) · [简体中文](../../zh-CN/reference/nodes.md)

The first five rows cover common BehaviorTree.CPP nodes, followed by NebulaBT extensions and a client-backed action. Arrows mark output ports.

| XML | Usage and constraints |
| --- | --- |
| `Sequence` / `Fallback` | Run in order. Stop on failure or success respectively. |
| `Parallel` | success_count and failure_count set completion thresholds. |
| `Timeout` / `RetryUntilSuccessful` | msec bounds subtree time. num_attempts controls attempts. |
| `SubTree` | Select by ID and explicitly remap values. |
| `ForEach` | array, element →, element_json →, continue_on_failure defaults to false. Iterate over items. |
| `WhileLoop` | Condition then body. A false condition exits successfully. max_iterations defaults to 1000. |
| `SwitchN` | Match variable against case_1 through case_32. Last child is the default. |
| `RetryWithDelay` | attempts defaults to 1 including the first call. delay_ms and budget_ms default to 0. Zero budget disables the time cap. |
| `ReactiveGuard` | while_true references a boolean key. period_ms defaults to 100. Missing or false halts the subtree. |
| `WaitForSignal` | key, optional JSON literal equals, value →. Without equals, presence suffices. |
| `CheckState` | key, equals, max_age_ms, value →. Synchronous freshness check. |
| `WaitForEvent` | topic, correlation_id, after, sequence →, value →. Handle history gaps. |
| `SendCommand` | topic, JSON payload, command_id →. Subscribe first. |
| `WaitForAck` | command_id, value →. Negative replies count as received. Check the payload. |
| `ResourcePhase` | Literal phase. Release the full old set and queue again. Incompatible with Compensable in the same tree. |
| `YieldPoint` | No ports. Place at a safe suspension point after stopping hardware. |
| `Checkpoint` | Unique id per tree. Snapshot after child success and reuse committed results on recovery. |
| `Compensable` | id and two children, work then compensation. Successful work arms reverse-order compensation on failure. |
| `LLMDecision` | Register LlmDecision with a client separately. prompt, branches, timeout_ms, branch →, reason →. |

## Command and acknowledgement

```xml
<Sequence>
  <SendCommand topic="prepare" payload="42" command_id="{cid}"/>
  <WaitForAck command_id="{cid}" value="{reply}"/>
</Sequence>
```

This is a fragment. Subscribe in the host first, read the command and acknowledge its correlation ID. Set a task timeout. [Events](../../architecture/EVENTS.md) · [Retry](../../../examples/order_fulfillment/main.cpp) · [YieldPoint](../../../examples/robot_delivery/handoff_pack/) · [LLMDecision](../../../include/nebulabt/nodes/llm_decision.hpp)

---

← [Core API reference](api.md) · [Diagnose by symptom](../troubleshooting/README.md) →
