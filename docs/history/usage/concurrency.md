# 历史手册 · 生命周期、调度、事件和任务组

[返回索引](../../USAGE.md) · [当前开发手册](../../zh-CN/README.md)

> 此页保留早期版本示例和迁移记录。当前用法请优先查阅开发手册。

## 任务生命周期诊断（1.10）

`engine.activeTasks()` 返回按任务 ID 排序的活动句柄。每个 `task.snapshot()`
独立采样，不投递行为树作业。空句柄返回 JSON null，拒绝原因见 `task.error()`。
`explain()` 还会读取树和失败记录，树的采样时刻可能更晚。

| 排查问题 | 查看字段 |
| --- | --- |
| 为什么相机空闲，任务仍在等 | `waiting_for` 的 RESOURCE_RESERVED 表示前序预约，RESOURCE_HELD 表示实际持有。顺着 `blocked_by` 查看直接阻塞者 |
| 当前暂停能否自动恢复 | MANUAL_RESUME 表示需要人工恢复，RESOURCES 表示等待资源，HANDOFF 表示等待交接 |
| 哪个任务发起抢占 | 暂停阶段的 `requested_by` 记录最初发起者 |
| 信号是否到达 | `waiting_signals` 列出当前注册的信号键，不返回值。并行分支可能仍在推进 |
| 时间花在哪里 | `elapsed_ms` 是总耗时，`state_ms` 是当前区间耗时，`durations_ms` 按状态累计，含当前区间。进入终态后冻结 |
| 任务为何结束 | `outcome_code` 用于分类，`reason` 给出描述，节点失败码见 `failures()` |
| 任务从何处提交 | `source` 为 TEXT、FILE 或 PACK，`recovered` 表示是否带恢复日志 |

`engine.onStateChanged(callback)` 注册单个迁移观察者，传入空回调可取消订阅。
观察者在调度线程发布状态并释放锁后同步执行，可调用 snapshot()。避免阻塞和等待任务。
取消订阅不会中止已经捕获的回调，引用对象应覆盖引擎析构阶段。初始 QUEUED 不单独通知。
详情见[状态迁移表和示例](../../LIFECYCLE.md)。



## 阻塞任务隔离（1.11）

短同步动作和已有异步回调继续使用 registerAction。对可以安全丢弃结果的阻塞调用，
用 registerBlockingAction 指定执行器。引擎默认不创建工作线程。以下示例创建两个工作线程，
最多容纳 32 个等待作业。

```cpp
auto io = std::make_shared<nebulabt::ThreadPoolExecutor>(2, 32);
engine.registerBlockingAction("Read", io, [](const nebulabt::WorkContext& w) {
  if (w.cancellation.stopRequested())
    return nebulabt::WorkResult{BT::NodeStatus::FAILURE, {}};
  return nebulabt::WorkResult{BT::NodeStatus::SUCCESS, {{"value", 42}}};
}, {BT::OutputPort<int>("value")}, std::chrono::milliseconds(500));
```

- 工作线程读取 w.inputs 输入副本，XML 字面量保留字符串类型。输出由调度线程写回。
- 队列满或关闭时分别报告 EXECUTOR_FULL、EXECUTOR_CLOSED。已取消的排队作业在出队时跳过。
- 截止时间从节点激活开始，包含排队。超时报告 WORK_DEADLINE，工作函数抛异常报告 WORK_EXCEPTION。
- 取消是协作式的。超时可以先结束任务并释放资源，底层调用仍可能继续。设备动作需要确认实际停止时，
  请使用带交接确认的 NebulaAction。外部副作用仍需自行实现幂等与恢复。
- 关闭时停止提交，调用 io->close()，完成或取消任务，再在宿主线程释放最后一个池引用。
  若底层调用无法返回，等待线程退出可能一直阻塞。
- io->stats() 查看队列和并发统计。engine.schedulerStats() 查看调度延迟、当前作业耗时和慢启动次数。
  setSlowActionThreshold 默认关闭，设置正阈值可记录同步启动耗时告警。

完整示例和测试方法见 [EXECUTORS.md](../../EXECUTORS.md)。



## 多任务调度与阶段资源（1.12）

在没有活动任务时调用 configureScheduling。默认沿用优先级排序和严格预约。旧的
resources 表示独占，同一个阶段可为其他资源添加 requests。

```cpp
nebulabt::SchedulingOptions options;
options.max_running = 4;
options.capacities["gpu"] = 8;
options.aging_interval_ms = 1000;
if (!engine.configureScheduling(options)) return;

nebulabt::TaskSpec spec;
spec.resource_policy = nebulabt::ResourcePolicy::Queue;
spec.requests = {{"model", nebulabt::ResourceMode::Shared},
                 {"gpu", nebulabt::ResourceMode::Capacity, 3}};
spec.dedup_key = "inference-42";
```

| 选项 | 使用约定 |
| --- | --- |
| QueueOrder::Fifo | 按接纳顺序，不与老化同时设置 |
| QueueOrder::Priority | 优先级高者先运行，等待每满一个老化周期加一分，在重新调度时计算 |
| QueueOrder::EarliestDeadline | 按提交时间加 deadline_ms 排序。到期失败另设 timeout_ms |
| priority_for | 自定义任务基础优先级函数，在提交线程、引擎锁外调用 |
| ReservationMode::Strict | 被阻塞的任务为自己预约整组资源 |
| ReservationMode::WorkConserving | 可绕过暂时无法运行的任务，持续插队可能使大请求长时间等待 |
| max_running | 限制已获得运行资格的任务数量，0 表示不限 |
| delay_ms | 延迟进入竞争，不占资源。需使用 Queue 或 Preempt，任务超时包含这段时间 |
| dedup_key | 拒绝同一引擎内重复的活动任务，终态后可以复用 |

周期触发可使用 `auto stop = engine.every(1s, callback);`。回调在调度线程执行，
应快速返回。调用 `stop()` 可取消后续触发。错过多个周期时合并触发，不追补全部次数。

为 spec.resource_phases 声明下一阶段所需的全部资源，用
`<ResourcePhase phase="pick"/>` 释放旧资源后整组申请新资源。空集合会释放所有命名资源。
只允许顺序路径，禁止与 Compensable 混用。阶段切换前应用必须确认旧设备可交接。
需要连续持有的资源不能跨越这种切换。恢复提交时需重新提供资源定义。

`engine.resourceSnapshot()` 可以查看持有者、容量用量及排队任务。
`engine.setResourceQuarantine("base", true)` 阻止新任务获得底盘，原持有者仍保留控制权。
设备核对通过后传 false 解除隔离。隔离只保存在当前引擎内存中。
容量抢占会检查全部相关持有者，全部可让出且排序和优先级均满足时才请求交接。

详见[可编译示例与调度约定](../../SCHEDULING.md)。

## M05 Events

同一个传感器连续两次上报 true，原来的 WaitForSignal 会保留最新值。
需要逐条处理时，使用 publishEvent 和 WaitForEvent。下面从引擎启动时开始读取，
第二个节点接着第一个节点的序号读，两条消息即使同时到达也能分开处理。

```xml
<Sequence>
  <WaitForEvent topic="order.created" after="0" sequence="{last}" value="{first}"/>
  <WaitForEvent topic="order.created" after="{last}" value="{second}"/>
  <CheckState key="inventory.available" equals="true" max_age_ms="500"/>
  <SendCommand topic="prepare" command_id="{cid}"/>
  <WaitForAck command_id="{cid}" value="{reply}"/>
</Sequence>
```

省略 after 时从节点第一次执行开始监听。宿主在提交树前调用
`engine.subscribe("prepare", nebulabt::EventKind::Command)`，在自己的事件循环中
用 readEvent 读取命令，完成工作后用 acknowledge 回传原始 correlation_id 和结果。
收到回执只代表消息到达，业务成功与否由下游节点检查。请设置任务超时。

所有主题共用默认 1024 条内存历史。覆盖时读取可能返回 Gap，此时先对账再重新订阅。
选择 RejectNewest 时需要主动清理已处理的历史，给回执留出空间。请勿提前清理在途命令。
setState 的 TTL 到期即失效，max_age_ms 允许等于上限。进程重启后状态和事件均不保留。
详见[接口说明](../../EVENTS.md)。

## M06 Task Groups

订单发货前需要完成库存检查和支付确认，两者可同时开始。以下变量分别保存完整的行为树 XML。

```cpp
nebulabt::TaskGroup group;
group.max_parallel = 2;
group.tasks = {{"stock", stockXml}, {"payment", paymentXml},
               {"ship", shipXml, {"stock", "payment"}}};
auto run = engine.submitGroup(std::move(group));
if (!run) throw std::runtime_error(run.error());
auto outcome = run.join();
auto children = run.results();
```

提交前检查依赖和所有 XML。实际占用资源时仍可能被拒绝。建议有资源竞争的子任务
将 TaskSpec 的 resource_policy 设为 Queue。并发上限计入排队任务，默认 0 表示组内不限。
依赖只约束启动顺序，数据需显式传递。结果按声明顺序返回，已启动任务可通过 task.explain(true) 查看黑板。

默认 FailFast 遇错会请求取消其他已接收任务。若独立分支需要继续运行，可将
failure_policy 设为 nebulabt::GroupFailurePolicy::ContinueIndependent。
调用 run.cancel() 后请等待收尾；waitFor 超时只返回当前状态。调度线程内不要调用 join()，
外部循环模式需继续 poll()。取消不会回滚外部操作，任务组本身不跨进程恢复。
详见[完整示例和接口语义](../../TASK_GROUPS.md)。

## M07 Group Recovery

默认任务组仍在内存中执行。需要跨进程恢复时，为每次业务操作分配唯一 ID 和独立文件。
首次提交使用 Create。重启后使用原来的任务定义、动作版本和文件，显式指定 Resume。

```cpp
nebulabt::GroupRecovery options{
    nebulabt::fileGroupStore("order-42.snapshot"), "order-42-v1"};
options.mode = nebulabt::RecoveryMode::Resume;
options.reconcile = [](const nebulabt::UncertainChild& child) {
    // 用 child.task_id 查询设备或业务服务。没有可靠证据时保留未知状态。
    return nebulabt::Resolution::Unknown;
};
auto run = engine.submitGroup(plan, options);
```

已完成的子任务会跳过，结果中 restored 为 true，没有本进程的 TaskHandle。
只有执行意图、缺少结果时，默认返回 UNKNOWN_OUTCOME。确认整个子任务完成后返回
Succeeded，确认失败返回 Failed。仅在整棵子树能安全重跑时返回 Retry。
多条未决记录必须全部对账后才会启动任务。对账函数可能重复调用，应只查询状态。

下游可用 NebulaCtx::taskId() 加业务动作名作为幂等键。重试沿用原任务 ID，
attempt 递增。存储失败会停止派发，检查 run.persistenceError()。
本地文件后端同步写入完整快照，可能增加调度延迟。请使用独立受控目录，
保留锁文件，不要将敏感参数放入公开目录。任务组不保存实时黑板和外部系统状态。
详见[恢复示例与限制](../../GROUP_RECOVERY.md)。
