# Changelog

All notable changes to NebulaBT are documented here.
Format follows [Keep a Changelog](https://keepachangelog.com/); versioning is [SemVer](https://semver.org/).

## [1.18.7-rc.1] - Unreleased

- Rework both READMEs around runnable examples and a nine-frame Studio recording. Add a Chinese walkthrough and a scenario index.
- Add inspection and shift_handoff to CTest, check rejected Hello Tree submissions, and skip unnecessary routing counters in single-worker pools.

## [1.18.6-rc.1] - Unreleased

- Shard EnginePool task lookups and admission by ID. Use atomic worker load estimates for routing while keeping capacity checks exact. Public APIs are unchanged from M10.6.
- Add queue rejection rollback and concurrent close tests, a two-minute soak mode and a rotating same-host benchmark comparison tool.

## [1.18.5-rc.1] - Unreleased

- EnginePool now enforces pool-wide active task ID uniqueness. Namespace IDs previously reused concurrently on different workers and rebuild clients.
- Add pool limits, lookup, cooperative batch controls, close and timed drain, static resource ownership, data broadcasts, explicit cross-worker snapshot inheritance and separate Studio sessions.

## [1.18.4-rc.1] - Unreleased

- M10.5 introduces an optional EnginePool for prepared templates. Independent engines run tasks in parallel with logical worker affinity and per-worker metrics.
- Route declared resource and deduplication requests through worker zero. The existing Engine and virtual-clock APIs retain their scheduling behavior.
- Exercise the installed SDK and compare throughput at 1, 2, 4 and 8 workers.

## [1.18.3-rc.1] - Unreleased

- M10.4 adds Scheduler::postBatch, bounded whole-batch admission and queue statistics. Rebuild consumers of Scheduler and SchedulerStats after upgrading.
- Share dispatch rules between background and manual execution, coalesce wakeups and index node timers by task.
- Exercise four producers through 100,000 task completions in Release CI.

## [1.18.2-rc.1] - Unreleased

- M10.3 adds engine-local XML templates with explicit preparation, replacement and removal. Each submission creates a fresh tree.
- Compare submission, first-action and completion percentiles against inline XML in Release CI.

## [1.18.1-rc.1] - Unreleased

- M10.2 releases parsed XML after each creation attempt and retains only referenced node manifests per tree. Include required subtrees explicitly in each submission.
- Reducing max_retained_blackboards immediately drops the oldest completed snapshots. Setting it to zero clears history even if no more tasks finish.
- Add a Linux process memory benchmark and per-profile JSON Lines CI reports.

## [1.18.0-rc.1] - Unreleased

- M10.1 adds Core, Lite and Full build profiles. Full remains the default. CMake consumers can require Runtime, StudioRecorder, StudioServer or StudioUI and inspect nebulabt_PROFILE.

## [1.17.5-rc.1] - Unreleased

- M09.6 adds plugin project generation, manifest and dependency checks, and offline Studio plugin groups with typed port validation and workspace persistence.

## [1.17.4-rc.1] - Unreleased

- M09.5 adds nonblocking board callbacks for GPIO, UART and classic CAN, optional engine count limits and an AArch64 Linux cross-build with QEMU tests.

## [1.17.3-rc.1] - Unreleased

- M09.4 adds bounded external frame dispatch, game-time waits, pause and fractional time scaling. Manual polling rejects recursive execution. Rebuild consumers using Scheduler directly because its layout changed.

## [1.17.2-rc.1] - Unreleased

- M09.3 adds optional libcurl actions for bounded HTTP GET/POST, keyed POST retries and single-attempt MQTT QoS 0 publication. The installed-SDK test checks an independent subscriber and in-flight cancellation.

## [1.17.1-rc.1] - Unreleased

- M09.2 adds optional ROS 2 service and topic publishing adapters, per-request cleanup and an installed-SDK Jazzy loopback test.

## [1.17.0-rc.1] - Unreleased

- M09.1 adds named in-process adapters with atomic node registration, executor integration and opt-in Studio port discovery. Rebuild hosts and plugins with the updated SDK.

## [1.16.4-rc.1] - Unreleased

- Studio M08.5 adds sampled wait-cycle and attempt-rate diagnostics, task timelines, baseline comparisons and JSON reports.
- Add opt-in action port discovery through StudioOptions and the configured enableStudio overload. Rebuild C++ consumers for the updated options layout.

## Studio M08.4 - Unreleased

- Save multi-file workspaces, import action and condition port models, navigate subtree references and export validated task dependencies to a host.

## Studio M08.3 - Unreleased

- Add isolated offline simulation, conditional breakpoints, mock outcomes and rewind. Live and recorded observation breakpoints freeze only the viewer.

## Studio M08.2 - Unreleased

- Add a pan and zoom canvas, minimap, subtree folding, box selection, property fields, node filtering, drag-to-connect and undoable layout changes.

## Studio M08.1.3 - Unreleased

- Connect via OpenSSH on POSIX workstations. Keep engine URLs out of viewer history and retain manual forwarding.

## [1.16.3-rc.1] - Unreleased

- Separate Studio into a portable workstation directory. Add a telemetry-only Linux build and independent browser sessions for SSH-forwarded devices.

## [1.16.2-rc.1] - Unreleased

- Add opt-in Linux Engine::enableStudio() with an embedded read-only UI, shared live samples and automatic shutdown. Rebuild C++ consumers after the Engine layout change.


## [1.16.1-rc.1] - Unreleased

- Added a loopback Studio bridge, JSON Lines streaming and opt-in root blackboard fields.
- Added live pause, resume, field pinning, diffs, numeric trends and export controls.
- Active inspections share a scheduler job and a timeout. Rebuild clients using StudioRecorder.

## [1.16.0-rc.1] - Unreleased

- Added StudioRecorder, offline Studio reports, visual XML editing and browser regression tests.
- ChildResult retains dependency names after a group joins. Rebuild C++ consumers.
- The existing Groot2 integration and runtime scheduling policies are unchanged.

## [1.15.0-rc.1] - Unreleased

- Added opt-in DAG recovery, exclusive GroupStore sessions and a POSIX snapshot backend.
- Added stable child IDs, attempt counters and explicit reconciliation of uncertain work.
- Rebuild C++ consumers after the ChildResult layout change. Default groups remain volatile.

## [1.14.0-rc.1] - Unreleased

- Added TaskGroup and Engine::submitGroup for dependency-ordered XML tasks.
- Added bounded admission, fail-fast and independent-branch policies, group cancellation,
  join and per-child results. Existing single-task callbacks remain available.

## [1.13.0-rc.1] - Unreleased

- Added ordered event cursors, bounded retention, gap detection and state freshness.
- Added WaitForEvent, CheckState, SendCommand and WaitForAck with typed, correlated replies.
- Existing signal semantics are unchanged. Rebuild clients after EngineLimits changes.

## [1.12.0-rc.1] - Unreleased

- Added atomic shared, exclusive and capacity requests, concurrency quotas,
  active deduplication, quarantine and runtime resource snapshots.
- Added FIFO, earliest-deadline ranking, optional aging, custom base priority,
  work-conserving bypass, delayed eligibility and periodic callbacks.
- Added sequential ResourcePhase transitions. Rebuild consumers for the extended
  TaskSpec layout. See [scheduling contracts](docs/architecture/SCHEDULING.md).

## [1.11.0-rc.1] - Unreleased

- Added Executor, ThreadPoolExecutor, testkit::ManualExecutor and registerBlockingAction.
  The new path supports bounded admission, cancellation tokens and per-activation deadlines.
- Added schedulerStats(), slow action start warnings and an isolation benchmark.
- Added [execution contracts](docs/architecture/EXECUTORS.md). Rebuild C++ consumers for changed
  Scheduler and NebulaCtx layouts. No changes to the tree or journal format.

## [1.10.0-rc.1] - Unreleased

- Added TaskHandle::snapshot(), Engine::activeTasks() and Engine::onStateChanged().
  TaskHandle::explain() includes the snapshot alongside its existing tree and failures.
- Centralized lifecycle transitions and per-state accounting using the engine clock.
- Distinguished resource holders from prior claimants without changing admission policy.
- Synchronized pending callbacks in the recovery property test after a TSan report.
- See [diagnostics](docs/architecture/LIFECYCLE.md) for JSON fields and observer lifetime.

## [1.9.0-rc.1] - Unreleased

- Fresh builds default to Groot2 OFF. Install ZeroMQ development files and set
  `-DNEBULABT_WITH_GROOT2=ON` to retain live publishing. Existing CMake caches keep their value.
- Extracted journal/checkpoint handling, compensation and pack routing into internal units.
  Public declarations, journal format and scheduling policy are unchanged.
- Added dev/release presets, ARM64 and static checks, and an architecture guide.
- Stopped tracking the host-specific .clangd generated by the vendored dependency.

## [1.8.1] - 2026-12-20

### 修复

- **clang 兼容**:lambda 捕获结构化绑定是 GCC 扩展,clang 拒绝——
  bridge_node.cpp 拷贝为普通局部(TSan 门禁首次编译暴露);全库排查无同类。
- **测试套件慢环境鲁棒化**(TSan CI 首轮 nebulabt_tests/property 失败的
  根因,插桩使执行慢 5-20 倍):
  - 新增 `envScale()`(实测一次提交往返)与 `waitForCondition()`(条件
    轮询 + 宽松上限):语义断言("循环持续推进/告警出现/到达终态")不再
    依赖绝对时间窗;虚拟时钟用例的 `waitFor(50)==Running` 同改
  - `test_retry_budget` 墙钟预算随环境缩放(预算与重试节拍同比例,预算内
    次数关系不变)
  - 恢复性质测试:TSan 构建下轮数 200→40、结算窗 50ms→400ms(编译期
    `__has_feature(thread_sanitizer)` 检测),不变量语义不变
  - 取消路径的 `waitFor(500)==Canceled` 改为阻塞 `wait()`
  - CPU 压载(10 核 40 路)全量复验通过

## [1.8.0] - 2026-12-20

### 变更(行为收紧)

- **嵌套补偿改为加载期错误**:Compensable 的补偿子树内再嵌 Compensable 此前是
  运行期静默陷阱(补偿在弹栈后入栈、条目无人消费),现在 `validateTask`/`nebula
  validate` 直接拒绝。
- **Script 代码串纳入 L2 校验**:`Script`/`ScriptCondition` 的 code 里读取的
  标识符按黑板键处理,与端口引用同规则(schema 声明或树内写出)。赋值目标是
  脚本写入;字符串字面量内容不参与提取。提供 schema 的存量树若在 Script 里读
  未声明键,加载期开始报错。

### 新增

- **`FailureRecord.attempt` 自动填充**:RetryWithDelay 每次子节点失败后回填
  第几次尝试(记录粒度到直接子节点)。
- **并发门禁**:CI 新增 clang-15 TSan job(`NEBULABT_SANITIZE=thread` 全量
  ctest)——GCC 11/12 libtsan 的 timed-cv 误报不影响 clang;ASan job 显式声明
  `detect_leaks=1` 泄漏门禁语义。
- USAGE.md 新增 "BT.CPP 4.9 → 4.11 行为收紧" 存量树迁移检查单。

### 变更

- vendored BT.CPP 瘦身 4.8M → 2.8M(移除上游 tests/fuzzing/examples/tools/
  docs 与打包杂物;构建路径不受影响,全新构建 15/15 全绿验证)。
- `Blackboard::getKeys()`(上游已弃用)迁移至 `getKeyNames()`。

## [1.7.0] - 2026-12-19

### 新增

- **BehaviorTree.CPP 源码随库发布(vendored)**:4.11.0 完整源码入
  `third_party/BehaviorTree.CPP`(未修改,MIT),构建默认零网络依赖;
  BT.CPP 版本与 NebulaBT 验证过的组合钉死。
- 版本解析顺序:`NEBULABT_BT_CPP_SOURCE_DIR` 显式覆盖 > vendored(默认,
  `NEBULABT_BT_CPP_VENDOR=OFF` 关闭)> 系统安装 > git tag(兜底 tag 同步
  升至 4.11.0)。
- 安装导出与 `tests/install_consumer` 消费测试在 vendored 路径下验证通过。

### 变更

- BT.CPP 4.9 → 4.11.0:全量 15 项 CTest 在 vendored 构建下通过;
  公共 API 无变化。

## [1.6.0] - 2026-12-19

### 新增(M9,来自 kitto-cat 集成愿望清单)

- **跨任务黑板继承**:`TaskSpec::inherit_blackboard_from` 指定历史任务,
  提交时其终态黑板快照并入 params(同键由 params 覆盖)。终态自动捕获快照,
  保留容量 `EngineLimits::max_retained_blackboards`(默认 64,0 = 关闭)。
  task-per-cycle 常驻业务不再手工搬运跨轮数据;journal 记录
  `blackboard_inherited`。框架注入键(task_id/task_type/@ 内部键)不入快照。
- **explain 黑板快照**:`TaskHandle::explain(true)` 附带按键列出的黑板
  `blackboard` 对象(排除框架键);RUNNING 中调用随树快照在调度线程内采集。
- **用户定时器接入虚拟时钟**:`NebulaCtx::scheduleTimer(delay, job)` 公开——
  用户异步节点的等待(心跳/截止/类 QTimer 轮询)经引擎调度器,虚拟时钟
  模式下随 `advanceTime` 推进,测试零真实等待。每次激活至多一个在途定时器,
  done/halt 自动注销。
- **外部循环驱动(Qt 集成桥,零 Qt 依赖)**:`Engine::setExternalLoop()` +
  `Engine::poll()`——调度器停掉自带线程,宿主事件循环(QTimer/epoll/loop)
  周期调用 poll() 推进作业与到期定时器,全部回调改在宿主线程串行执行,
  免去每个异步动作手写 `QMetaObject::invokeMethod` 封送。虚拟时钟组合时
  advanceTime 在调用线程内就地物化到期作业(两相推进语义不变)。

### 修复

- `Scheduler::setManualMode` 持锁翻转 `stopped_` 导致工作线程错过停止标志、
  join 永久阻塞(外部循环模式切换死锁)。

## [1.5.0] - 2026-12-19

### 修复

- **树内同步循环不再停摆(P0)**。事件驱动引擎原本在树返回 RUNNING 且无任何
  待决事件时不再调度 tick——`KeepRunningUntilFailure`/`Repeat` 包裹会在单 tick
  内完成的同步子树("resetChild + return RUNNING"式循环)静默卡死;循环内
  `Delay` 第二轮起同样不再唤醒(其定时器要等下一次 tick 才启动)。现在
  `tickTask` 发现树 RUNNING 且无在途异步完成、无节点定时器时,按
  `EngineLimits::fallback_tick_ms`(默认 50ms,0 = 关闭)排定兜底 tick,并发出
  一次结构性告警提示"树内同步循环";含 BT.CPP 内置定时节点(Delay/Sleep/
  Timeout)的树同样获得兜底以重启循环,但因内部定时器对引擎不可见而不告警。
- 兜底判据精确化:节点级定时器(RetryWithDelay 延时、ReactiveGuard 巡检、
  LLM 超时)现经引擎登记(`pending_wakes`),等待此类延时的树不会误触发
  兜底与告警。

### 变更(破坏性)

- **`TaskSpec::slots` 改名 `TaskSpec::params`**。Qt 在 qobjectdefs.h 中
  `#define slots`,任何 Qt 工程包含 `nebulabt/core/task.hpp` 即编译失败
  (字段声明被宏吞掉)。C++ 字段全部改名;**JSON 键名保持 "slots" 不变**
  (pack 清单 schema、zero_compile 宿主协议向后兼容)。kitto-cat 等集成方
  需把 `spec.slots` 写入点改为 `spec.params`。

### 新增

- `EngineLimits::fallback_tick_ms`:兜底 tick 周期(默认 50,0 = 关闭)。
- `tests/test_qt_macro`:在 `slots`/`signals` 宏激活状态下包含全部公共头
  并提交任务,防止未来再次引入宏冲突标识符。

### 文档

- task.hpp:TaskState(Succeeded/Failed/Canceled)与
  BT::NodeStatus(SUCCESS/FAILURE)拼写差异显式提醒。
- USAGE.md/DESIGN.md:树内循环的最佳实践(异步动作结尾或 task-per-cycle)
  与兜底 tick 语义;端口类型锁"同键类型必须完全一致(含符号性)"说明。

## [1.4.0] - 2026-12-07

### 新增

- `Engine::activatePackVersion()` 可把新任务切换或回滚到已加载版本。切换会清除该包当前的灰度规则，显式版本与历史恢复继续精确匹配。
- `TaskSpec.pack_name` 用于选择同名任务所属的树包。`Engine::checkRecoveryPack()` 在提交前检查历史日志标记的包名、版本、任务类型及树文件。
- `TaskSpec.trace_nodes` 可选记录节点状态、重试后的再次进入、已消费的信号与失败摘要。日志增加任务内事件序号和自提交起的毫秒数。
- `nebula trace` 支持离线查看事件，`nebula replay` 支持查看检查点、设备操作与补偿进度。两个命令都支持按任务筛选、按事件截断和 JSON 输出。
- `nebula --version` 输出安装版本。

### 迁移

- 旧的树包、JSONL 和帧格式 journal 继续读取。没有事件序号的旧日志按文件顺序显示。
- 版本激活只影响后续提交。上线新包前，请保留设备上未完成任务引用的旧包版本。
- C++ 动作基类增加了虚方法。升级后应重新编译使用 NebulaBT 的 C++ 模块。

### 验证

- Linux x86-64 上的精简版、Groot2 + YAML 版和 ASan/UBSan 版各通过 14 项 CTest。当前环境下关闭了泄漏检测。
- 安装后以独立 CMake 工程链接运行，并用安装后的 CLI 验证了版本号和设备操作恢复预演。
- 设备恢复和并发压测各重复通过 25 轮。设备操作采用模拟适配器，RK3566 实机验证待进行。

## [1.3.0] - 功能阶段，随 1.4.0 交付

### 新增

- `Engine::publishSignal()` 和 `WaitForSignal`。信号按键保留最新 JSON 值，支持匹配后唤醒等待任务。
- `Engine::setDurableJournalSink()`、`NebulaAction::operationId()`、`recover()` 和 `NebulaCtx::operationKey()`。启用后先持久化意图，再发送设备调用。恢复时回填已提交结果，未提交的意图由适配器用原键核对设备。
- `TaskSpec.compensation_timeout_ms` 启用异步补偿和 `COMPENSATING` 状态。补偿按逆序等待回调，单步超时或失败后记录结果并继续。整个补偿阶段保留任务资源。

### 行为边界

- 信号适合设备状态，等待方读取最新值。应用需要保留每次变化时，应使用自己的事件队列。
- 操作键依赖适配器实现的设备查询或幂等处理。恢复时，适配器通过 `recover()` 明确处理结果未知的调用。
- 异步补偿默认关闭。日志保留补偿进度供诊断，跨进程核对设备副作用使用持久化操作接口。

## [1.2.0] - 2026-12-06

### Added

- Priority/FIFO resource queue with all-or-nothing acquisition and reservations for earlier conflicting requests.
- Cooperative preemption and operator pause/resume. `YieldPoint` releases leases at an explicit tree boundary, and `NebulaCtx::onHandoffRequested` lets a device adapter initiate asynchronous stop.
- `PAUSING`, `PAUSED` and `STOPPING` task states, plus handoff events in the journal.
- Delivery and recharge tree pack demonstrating stop acknowledgement, resource transfer and automatic continuation, with regression coverage.

## [1.1.1] - 2026-12-06

### Fixed

- 保留已接收任务的完成与取消通知，为任务级定时器预留容量，并在终态时回收定时器。
- 拒绝重复活动任务 ID，按每次节点激活隔离异步完成回调。
- 树包恢复精确匹配包名与版本，检查点保留结构化黑板类型，journal 可修复撕裂尾帧后续写。
- 增加 BT.CPP 原生计时节点唤醒适配，修复 JSON schema 与 LLM 超时端口。
- 修复安装后的 CMake 依赖解析、yaml-cpp 0.8 目标链接和无系统 tinyxml2 时的 CLI 构建。
- 新增独立安装消费测试、调度和恢复回归用例，以及配送示例中的超时和取消场景。

### Previous changes in this release

### Fixed

- **失败记录在 gcc-12 下全部静默丢失**(CI 抓获,实参求值顺序未指定的
  UB):BridgeNode::initCtx 把 `findFailures(taskId)` 与
  `std::move(taskId)` 放在同一构造调用——两者求值顺序未指定,gcc-12 下
  move 先行,findFailures 收到空串,failures_ 为 null,所有 ctx.fail
  静默丢弃(执行不受影响,可观测性归零)。改为先取出再 move。
  同批:FetchContent 构建链接失败(BTCPP_GROOT_INTERFACE 裁剪,
  `NEBULABT_WITH_GROOT2` 选项化)、FetchContent tag 修正(4.9.0,
  无 v 前缀)、initCtx 读不到 task_id 时告警而非静默降级。
- **性质测试 exhaustion flake**:恢复轮的完成决策可能连续抽到"不完成",
  8 轮耗尽(CI DIAG round 16 实证)。每轮保证至少完成一个在途 done,
  单调进展使耗尽在结构上不可能;崩溃点多样性保留。
- **Groot2 选项声明顺序**:option 声明晚于使用处,变量为空被当 OFF,
  BT.CPP 仍按无 Groot 编译而库代码已引用(链接失败);选项移至
  FetchContent 之前。同批:CI 编译器矩阵 CC 误设 g++(C 编译器测试挂)。

### Added

- **提交拒绝原因**:`TaskHandle.error()` — 资源冲突/上限/校验失败/解析
  失败等拒绝现在可编程读取(签名不变,`operator bool` 照用)。
- **结构化黑板**:schema 新增 `json` / `json_array` 类型(黑板存真实
  json);`ForEach` 支持 json 数组(array 端口改无类型,按黑板实际类型
  分发),对象元素经 `element_json` 输出端口供下游
  `ctx.in<nlohmann::json>` 结构化消费;无 schema 注入升级:bool 按真实
  类型、含对象的数组按真实 json 存储。
- **LLMDecision 节点级超时**:`timeout_ms` 端口(默认 30s;0 = 关闭)——
  LLM 客户端挂起不再拖死整树,超时记 `LLM_TIMEOUT`。
- **加载期警告**:Compensable/Checkpoint 位于 ReactiveSequence/
  ReactiveFallback 之下时,validateTask 发警告——BT reactive 语义会
  halt 复位重跑已完成节点,副作用随之重复(复现实证 calls 1→2);
  Compensable/Checkpoint 自带终态缓存防御非 halt 类重 tick。

## [1.1.0] - 2026-11-06

M4–M8 五个里程碑 + 三轮质量收尾。核心叙事:**崩溃安全 → 保护自动包裹 →
生产可回放 → 设备可裁剪 → AI 可编排**,每一环有 CI 测试背书(11 个测试
程序,ASan/UBSan 绿,行覆盖 ~90%,性能基线已记录)。

### Added — 稳定地基(M4)

- **Journal 掉电安全**:帧格式持久化 `[u32 len][u32 crc32][payload]`
  (`JournalFileWriter`,可选每事件 fsync);容错读取 `readJournalFile` —
  截断尾帧 / CRC 不符时保留完好前缀并标记 `torn_tail`。
- **资源上限**:`Engine::setLimits(EngineLimits)` — 最大活动任务数、
  scheduler 队列与定时器上限、单任务内存 journal 上限(触顶告警,
  sink 落盘不受影响)。
- **任务 watchdog**:`Engine::setWatchdog(interval, halt_on_trigger, cb)`
  — RUNNING 静默超限即告警,可选 halt + `TASK_WATCHDOG`;
  `TaskSpec.watchdog_ms` 按任务覆盖;同一静默期只触发一次。

### Added — 韧性原语(M5)

- **Compensable(Saga 补偿)**:双子控制节点 `[主工作, 补偿子树]`,任务
  FAILED 时引擎**自动逆序执行**已武装补偿(超时路径同);补偿失败记
  `COMPENSATION_FAILED` 并继续;SUCCEEDED/CANCELED 不触发。
- **ReactiveGuard(运行期守护)**:`while_true` 黑板 bool 键持续巡检,
  破坏即 halt 子树 + `GUARD_VIOLATED`(fail-closed)。
- **资源仲裁**:`TaskSpec.resources` 声明互斥资源,冲突提交拒绝,
  终态自动释放。

### Added — 确定性内核与回放(M6)

- **时钟注入**:`Engine(shared_ptr<VirtualClock>)`;超时/重试延时/watchdog
  统一走 `NebulaClock`;`Engine::advanceTime(ms)` 把到期定时器物化为调度
  作业(单线程 tick 模型不变)。测试零真实等待。
- **故障注入**:`testkit::flaky(action, fail_first, code, msg)` — 注册层
  包装,生产代码零改动,计数跨 Engine 存活。
- **恢复性质测试**(`nebulabt_property`):200 轮随机推进 × 随机完成时机 ×
  随机崩溃 × 恢复重跑,断言副作用恰好一次。
- **`nebula replay` CLI**:恢复态预演(跳过哪些检查点/恢复哪些键);
  journal/explain 同步支持帧格式自适应读取。

### Added — 可观测与便携(M7)

- **Groot2 实时可视化**(`TaskSpec.groot2_port`)。
- **运行中 explain**:RUNNING 时经调度线程快照安全可用。
- **树嵌入二进制**:`nebulabt_embed_trees()` CMake 函数,无文件系统可用。
- **失败自动富化**:`FailureRecord.inputs` 附带激活时刻输入端口快照。

### Added — Agent 骨架(M8)

- **LLMDecision 节点**:LLM 只做"选分支",控制流仍在树里;客户端经
  能力接口注入(核心零 HTTP 依赖);幻觉分支 → `LLM_INVALID_BRANCH`;
  `__fail_code` 保留键约定支持任意线程结构化失败。
- **失败码登记表**:`Engine::declareFailureCodes()` / pack 清单声明;
  未登记码标记 `undeclared_code`;表为空 = 不校验。
- **`nebula validate --json`**:LLM 生成 → 校验 → 修复 → 人审的护栏闭环。
- game_npc 场景 E:"LLM 提议,守护裁决"完整可跑。

### Added — 零编译宿主与可选 YAML 清单

- **pack 清单双格式**:pack.json 保持规范(零依赖不变);
  `-DNEBULABT_WITH_YAML=ON`(yaml-cpp)后 `pack.yaml` 完全等价。
- **零编译宿主**(`examples/zero_compile`):通用原语(Log 支持 `{key}`
  文案插值 / Wait / SetSlot / CheckSlot / Fail)+ REPL(`list` / 提交 /
  `load <dir>`);新任务 = 丢一个 pack 目录,运行时生效,CTest 常驻。
- **SDK**:`ctx.inRef(port)` / `ctx.peek(key)`(动态按键访问);
  `Engine::loadedTaskTypes()`。

### Added — 工程化

- **CI**(GitHub Actions):编译器矩阵、ASan/UBSan job、YAML 清单 job、
  覆盖率报告(artifact + job summary)。
- **消毒器构建**:`NEBULABT_SANITIZE=address|undefined|thread`。
- **性能基准**(`nebulabt_bench`,基线见 docs/benchmarks.md):单次 tick
  ~630ns、任务周转 ~150µs、journal 帧落盘 ~2.5µs/事件。
- **CLI 冒烟 / 并发压测 / 边界单测**:新增 `nebulabt_cli`、`nebulabt_stress`
  及边界用例组;覆盖率报告 docs/coverage.md(~90%)。

### Changed

- engine.cpp 拆分(1168 行 → 7 个文件),公共 API 无变化。
- `TaskHandle::waitFor` 改原子轮询(1ms 粒度;GCC 11 TSan 对 timed cv
  建模不全的误报链随之消除);`wait()` 保留 cv 阻塞。

### Fixed

- **EngineCore 引用环泄漏**(ASan):factory 持有的 wake lambda 捕获
  `shared_ptr<EngineCore>` 自环;改 `weak_ptr` + 外联析构。
- **树创建并发竞争**(并发压测;sanitizer 因库未插桩不可见):BT.CPP
  factory 共享 XMLParser,Engine 以 `create_mu` 串行化创建点。
- **finished 事件竞态**(ASan):终态 journal 事件在唤醒 wait() 之后才落,
  持久化可丢终态记录;顺序改为 补偿 → finished → 唤醒。
- **explain 快照 job 悬垂引用**(UB):改 shared_ptr 共享状态;post 被拒
  立即降级。
- **logf 持锁回调死锁**:用户 logger 重入 Engine API 即死锁;改锁外调用。
- **journal CRC32 惰性表初始化数据竞争**:改编译期 constexpr 表。
- **僵尸任务**:首次 tick 投递被拒时撤销注册,不再占用 active/资源槽位。
- **tick 异常只进日志**:现记 `TICK_EXCEPTION` 结构化失败。
- **pack 失败码登记于 move 之后**(moved-from 为空,从未注册):
  提前到 move 前,补声明/未声明码回归断言。
- **ReactiveGuard 回归**:守护成立路径漏 tick 子节点,异步 done 永不
  应用、任务永久卡 RUNNING。
- **advanceVirtualTime 调度线程自调用自死锁**:拒绝并告警。

## [1.0.0] - 2026-11-05

First tagged release. Core feature set complete and covered by 21 test cases
(2 binaries, incl. a real `SIGKILL` recovery test).

### Added

- **Execution model**: event-driven scheduler (wake on completion callbacks /
  timers / external commands; zero polling); callback-continuation node SDK
  (`NebulaAction` / `NebulaCtx` / `Done`), C++17, built on BehaviorTree.CPP 4.9.
- **Tasks**: lifecycle (submit / wait / cancel / onFinished), typed blackboard
  slots injection, task-level timeout policy (`TASK_TIMEOUT`).
- **Failure as data**: structured `FailureRecord`s, auto-capture of silent
  node failures (`NODE_FAILURE`), `explain()` with per-node
  attempts / running_ms / first_ms / last_ms via full-tree status tracing.
- **Dynamic tree primitives**: `ForEach`, `WhileLoop`, `SwitchN` (unbounded
  cases), `RetryWithDelay` (inter-attempt delay + wall-clock budget).
- **Journal & recovery**: per-task event journal (sink for persistence),
  `Checkpoint` decorator with full-blackboard snapshots, resume via
  `TaskSpec.resume_journal` — completed checkpoints skip their subtree and
  restore state; committed side effects never re-execute. Verified by a
  fork + SIGKILL test.
- **Tree packs**: directory-based versioned assets (`pack.json` + trees);
  load-time validation of every tree (parse + schema dataflow); templates
  with slot-defaults (variants without forks); `requires` dependency checks;
  canary routing by deterministic task-id hash with explicit version pinning.
- **Testing**: `testkit::ScriptedAction` mock with input recording.
- **CLI**: `nebula validate` (CI gate), `nebula journal`, `nebula explain`,
  `nebula doc` (tree → mermaid flowchart).

## [0.1.0] - 2026-11-04

Initial skeleton: scheduler, SDK, bridge, ForEach, failure records, explain,
task lifecycle.
