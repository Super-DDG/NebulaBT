# XML 节点与端口

[手册目录](../README.md) · [English](../../en/reference/nodes.md)

前五行是常用 BehaviorTree.CPP 节点，随后是 NebulaBT 扩展及需注入客户端的决策动作。→ 表示输出端口。

| XML | 用法与约束 |
| --- | --- |
| `Sequence` / `Fallback` | 按顺序执行，分别在失败或成功时短路。 |
| `Parallel` | success_count、failure_count 决定结束条件。 |
| `Timeout` / `RetryUntilSuccessful` | msec 限制子树时间，num_attempts 控制尝试次数。 |
| `SubTree` | 用 ID 引用子树，显式映射输入输出。 |
| `ForEach` | array，element →，element_json →，continue_on_failure 默认 false。逐项执行子树。 |
| `WhileLoop` | 先条件后循环体。条件失败正常退出，max_iterations 默认 1000。 |
| `SwitchN` | variable 与 case_1 到 case_32 匹配，最后一个子节点为默认路径。 |
| `RetryWithDelay` | attempts 默认 1，包含首次。delay_ms 和 budget_ms 默认 0。预算为 0 表示不限。 |
| `ReactiveGuard` | while_true 指向布尔键。period_ms 默认 100。缺失或为假时停止子树。 |
| `WaitForSignal` | key，equals 可选 JSON 字面量，value →。不指定 equals 时已有值即可满足。 |
| `CheckState` | key、equals、max_age_ms、value →。同步检查时效。 |
| `WaitForEvent` | topic、correlation_id、after，sequence →、value →。检查历史缺口。 |
| `SendCommand` | topic、payload（JSON），command_id →。先订阅。 |
| `WaitForAck` | command_id，value →。收到否定应答也算收到，另查业务结果。 |
| `ResourcePhase` | phase 必须是字面量。释放整套旧租约，重新排队。禁止与 Compensable 同树。 |
| `YieldPoint` | 无端口。在可安全暂停处交接，不能代替停止设备。 |
| `Checkpoint` | id 在树内唯一。子树成功后保存快照，恢复时复用已提交结果。 |
| `Compensable` | id，两个子节点依次为业务与补偿。业务成功后登记，失败路径逆序补偿。 |
| `LLMDecision` | 另行注册 LlmDecision 客户端。prompt、branches、timeout_ms，branch →、reason →。 |

## 命令与应答

```xml
<Sequence>
  <SendCommand topic="prepare" payload="42" command_id="{cid}"/>
  <WaitForAck command_id="{cid}" value="{reply}"/>
</Sequence>
```

这是树内片段。宿主先 subscribe，读取命令后按关联 ID 调用 acknowledge。为任务设置超时。 [Events](../../architecture/EVENTS.md) · [Retry](../../../examples/order_fulfillment/main.cpp) · [YieldPoint](../../../examples/robot_delivery/handoff_pack/) · [LLMDecision](../../../include/nebulabt/nodes/llm_decision.hpp)

---

← [核心 API 速查](api.md) · [按症状排查](../troubleshooting/README.md) →
