# 核心 API 速查

[手册目录](../README.md) · [English](../../en/reference/api.md)

[Engine](../../../include/nebulabt/core/engine.hpp) · [TaskSpec / TaskHandle](../../../include/nebulabt/core/task.hpp) · [NebulaAction](../../../include/nebulabt/sdk/action.hpp) · [EnginePool](../../../include/nebulabt/core/engine_pool.hpp) · [TaskGroup](../../../include/nebulabt/core/task_group.hpp)

下表按调用顺序列出常用 API，省略了重载与部分参数。完整签名见上方公开头文件。默认调度线程执行 start 和 halt，请勿在其中阻塞等待或等待自己的任务。

## Engine

| API | 调用约定 |
| --- | --- |
| `registerAction(tag, action)` | 建树前注册共享动作。重复激活可能重叠，状态按任务隔离。 |
| `submitFromText(xml, spec)` / `submitFromFile(path, spec)` | 返回 TaskHandle。先检查句柄，再查询状态。文件相对进程工作目录解析。 |
| `prepareTemplate(name, xml)` / `submitTemplate(name, spec)` | 准备失败抛异常并保留旧定义。提交产生独立树和黑板。 |
| `loadPack` / `submitTask` | 先注册动作，再加载包含 pack.json 的目录。按 task_type 选择业务。 |
| `submitGroup(group)` | 返回 TaskGroupHandle，先判有效再 join，results 按声明顺序返回。 |
| `setLimits` / `configureScheduling` | 启动前设置容量。无活动任务时配置调度，检查 bool 返回值。 |
| `resourceSnapshot()` | 查看占用、等待与容量。仅为采样，不能据此绕过准入。 |
| `setExternalLoop()` / `poll()` | 提交前切换，poll 返回工作计数。驱动、虚拟时钟推进和销毁留在同一宿主线程。 |
| `publishSignal(name, value)` | 线程安全，返回 bool。更新可合并。 |
| `setState` / `getState` | 带 TTL 的状态。缺失或过期返回空 optional。 |
| `subscribe` / `readEvent` | 返回游标，默认从当前尾部开始。每个可变游标只由一个调用者推进。 |
| `publishEvent` / `acknowledge` | 返回 bool，记录被拒绝时检查 eventStats，避免盲目重发。 |
| `setJournalSink` / `setDurableJournalSink` | 前者观察事件，后者只有达到持久化条件才能返回 true。 |
| `enableStudio(port)` / `disableStudio()` | 在宿主线程串行调用。默认 8765，返回私有 URL，端口冲突抛异常。 |

## TaskSpec · TaskHandle · NebulaAction

| 成员 | 语义 |
| --- | --- |
| `task_id` / `task_type` / `params` | 活动 ID 唯一，留空自动生成。类型用于选择任务，参数写入黑板。 |
| `resources` / `requests` / `resource_policy` | 独占名或类型化请求。默认 Reject，可选 Queue 或 Preempt。 |
| `priority` / `deadline_ms` / `timeout_ms` | 默认优先级数值大者优先。deadline 用于排序，timeout 才限制执行，0 关闭超时。 |
| `state()` / `wait()` / `waitFor(duration)` | 返回 TaskState。wait 阻塞到终态，waitFor 到期也可能返回 Running。 |
| `pause()` / `resume()` / `cancel()` | 返回请求是否被接受。暂停需要可抢占任务和 YieldPoint。恢复手动暂停的任务需重新排队。 |
| `error()` / `failures()` | 无效句柄查提交错误，有效任务查失败记录。 |
| `snapshot()` / `explain(true)` / `journal()` | 查看当前阻塞、含黑板的报告和事件序列。分享前清理敏感字段。 |
| `providedPorts()` / `start(ctx, done)` | 声明端口，返回 SUCCESS、FAILURE 或 RUNNING。回调只接受本轮首次完成。 |
| `ctx.in<T>` / `ctx.out` / `ctx.fail` | 在动作中按类型读写端口，失败时记录业务码及原因。 |
| `ctx.scheduleTimer` / `halt(ctx)` | 同一激活只保留一个定时器。halt 中请求取消外部操作，不阻塞调度线程。 |

## 生命周期的常见路径

```mermaid
stateDiagram-v2
  Queued --> Running
  Running --> Queued: ResourcePhase
  Running --> Pausing
  Pausing --> Paused
  Paused --> Running
  Running --> Succeeded
  Running --> Stopping
  Stopping --> Compensating
  Compensating --> Failed
  Running --> Failed
  Running --> Canceled
```

Succeeded、Failed、Canceled 是终态。图中仅画常见路径，所有非终态都可能失败或取消。 [TaskState](../../architecture/LIFECYCLE.md) · [EngineLimits](../../architecture/SCHEDULER.md) · [EventCursor](../../architecture/EVENTS.md) · [GroupRecovery](../../architecture/GROUP_RECOVERY.md)

---

← [如何选择并发模型](../guides/choose.md) · [XML 节点与端口](nodes.md) →
