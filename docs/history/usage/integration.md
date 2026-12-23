# 历史手册 · 设备状态、恢复、黑板与外部循环

[返回索引](../../USAGE.md) · [当前开发手册](../../zh-CN/README.md)

> 此页保留早期版本示例和迁移记录。当前用法请优先查阅开发手册。

## 18. 设备状态、持久化操作与异步补偿

### 等待设备状态

```xml
<Sequence>
  <WaitForSignal key="navigation/ready" equals="true"/>
  <WaitForSignal key="navigation/localization" value="{localization}"/>
</Sequence>
```

任意线程可调用 `engine.publishSignal("navigation/ready", true)`。
`equals` 是可省略的 JSON 字面量。省略时等待该键首次出现；`value` 输出保留原 JSON 类型。
每键只保留最新状态，快速更新会合并。默认最多保留 256 个键，可通过 `EngineLimits.max_signal_keys` 调整。
任务可用 `timeout_ms` 限制等待时长。

### 持久化设备调用

```cpp
JournalFileWriter journal;
if (!journal.open(path, /*append=*/true, JournalFsync::PerEvent)) {
  throw std::runtime_error("cannot open operation journal");
}
Engine engine;
engine.setDurableJournalSink([&](const JournalEvent& event) { return journal.append(event); });
```

动作通过 `operationId(ctx)` 返回任务内稳定的业务步骤 ID，例如订单加操作类型。
循环中每次独立设备操作都应有自己的 ID。引擎将它与任务恢复标识组合为 `ctx.operationKey()`。
`start()` 应将这个键传给设备，成功时经 `done(SUCCESS, outputs)` 返回 JSON 对象，并从 `start()` 返回 `RUNNING`。
外部调用之前意图需要得到 durable sink 的确认。结果获得持久化确认后，树才继续推进。

恢复时，已提交结果直接写回动作输出。只有意图的调用进入 `recover(ctx, done)`，适配器按原键查询设备，
或按设备支持的幂等协议重发。结果未知时，适配器应返回失败并留下诊断。此前使用的
`setJournalSink()` 仍可用于普通观察和旧版检查点；持久化操作需要能确认写入的 sink。
跨进程恢复应保留完整的任务 journal。给不同的外部效果复用一个 ID 会复用已有结果。

### 异步补偿

设置 `spec.compensation_timeout_ms = 5000` 为每条补偿设置等待上限。任务失败后进入 `COMPENSATING`，
现有 `Compensable` 补偿分支可用 `Done` 完成，并按武装顺序逆序运行。租约在补偿阶段保留。
超时会调用对应节点的 halt、记录失败并继续下一条补偿。设备适配器负责自己的停止与结果核对。
保持该字段为零时，保留原有同步补偿行为。补偿日志用于分析进度；进程重启后的设备副作用核对使用上面的持久化操作接口。

## 19. 追踪、恢复预演与回滚

设置 `spec.trace_nodes = true` 后，journal 会包含节点状态、信号消费和失败摘要。
应将 journal 按需落盘。JSON 日志可能包含信号值、操作结果、失败消息和检查点数据。

```bash
nebula --version
nebula trace task.journal --task delivery-42 --json
nebula replay task.journal --task delivery-42 --until 80 --json
```

`trace` 按任务执行顺序播放记录，`replay` 汇总检查点、操作提交状态和补偿进度。
`--until N` 先截取文件中前 N 条有效记录。离线工具根据日志还原现象，不会运行树或调用设备。

```cpp
engine.loadPack("packs/delivery/1.0.0");
engine.loadPack("packs/delivery/1.1.0");
engine.activatePackVersion("delivery", "1.0.0");
engine.setCanary("delivery", "1.1.0", 10);
// 如果需要回滚
engine.activatePackVersion("delivery", "1.0.0");
// 在真正提交恢复请求前检查原版本
auto error = engine.checkRecoveryPack(journal);
```

激活版本只影响新提交，回滚会清除该包的灰度规则。显式版本和恢复日志优先级保持不变。
树包必须按版本归档并保持可读；预检查会用已注册动作解析历史任务对应的树文件。

---

## 20. 跨任务黑板继承(M9)

task-per-cycle 常驻业务(循环播放/轮询采集)每轮是新黑板。跨轮记忆不再手工
搬运 params:提交时声明来源任务,引擎把它**终态时的黑板快照**并入本任务
(同键由 params 覆盖):

```cpp
// 每轮结束(任务终态)时引擎自动捕获快照(默认保留最近 64 条,
// EngineLimits::max_retained_blackboards,0 = 关闭)
TaskSpec next;
next.inherit_blackboard_from = previous.taskId();   // 并入上一轮黑板
next.params["pos"] = "dock";                        // 同键覆盖
auto task = engine.submitFromText(xml, next);
```

- 快照在本进程内保留;跨进程传递仍走 Checkpoint + resume_journal
- 来源任务不存在/已被淘汰 → 提交被拒(`task.error()` 说明)
- `spec.schema` 存在时,继承键同样受 L1 校验(需要在 schema 里声明)
- journal 记录 `blackboard_inherited` 事件(source + keys)
- 框架注入键(`task_id`/`task_type`/`@` 内部键)不进快照——不会污染任务身份

explain 排障时按键查看黑板:`task.explain(true)["blackboard"]`(排除框架键;
RUNNING 中调用随树快照在调度线程内采集,与 `explain()` 同等安全)。

## 21. 外部循环驱动:Qt 事件循环集成(M9)

调度器默认自带线程;GUI 宿主(如 Qt)可停掉它,用自己的事件循环驱动——
全部调度作业与定时器回调改在**宿主线程**串行执行,业务回调天然线程安全,
免去每个异步动作手写 `QMetaObject::invokeMethod` 封送:

```cpp
Engine engine;
engine.setExternalLoop();   // 停掉调度器线程(建议在任何 submit 之前)

// Qt 主线程定时器驱动 poll()(非阻塞;处理排队作业 + 到期定时器)
auto* timer = new QTimer(window);
QObject::connect(timer, &QTimer::timeout, [&engine] { engine.poll(); });
timer->start(10);           // 10ms 粒度足够(兜底 tick 默认 50ms)
```

- `poll()` 返回本轮执行的作业数;必须固定在同一线程轮询(Qt 即主线程)。
  首个 poll 线程被绑定为唯一执行者,其他线程(含析构线程)的 poll/advance
  被拒绝并告警——**Engine 的析构也应在该线程进行**
- 与虚拟时钟组合:`advanceTime` 在调用线程内两相推进(先排空积压作业,
  再物化到期定时器并级联执行完)——`submit` 后直接 `advanceTime` 是受支持
  的用法,不会等待不存在的执行者
- `NebulaCtx::scheduleTimer(delay, job)` 用户定时器同样经此驱动;虚拟时钟
  模式下随 `advanceTime` 推进,异步节点的等待在测试中零真实等待
