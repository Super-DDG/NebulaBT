# 历史手册 · 动作、XML、提交和校验

[返回索引](../../USAGE.md) · [当前开发手册](../../zh-CN/README.md)

> 此页保留早期版本示例和迁移记录。当前用法请优先查阅开发手册。

## 4. 编写业务节点

继承 `NebulaAction`,实现三个部分。**只写业务逻辑,不感知 tick、线程、轮询。**

### 4.1 端口声明(providedPorts)

端口是节点的类型化输入输出,树 XML 通过 `{key}` 把端口映射到黑板:

```cpp
BT::PortsList providedPorts() const override {
  return {
    BT::InputPort<std::string>("target_item"),   // 必填输入
    BT::InputPort<int>("retry", 3, "重试次数"),   // 带默认值 + 说明
    BT::OutputPort<double>("price"),             // 输出
    BT::InputPort<std::vector<std::string>>("items"),  // 集合输入
  };
}
```

### 4.2 同步动作:直接返回终态

```cpp
BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
  auto item = ctx.in<std::string>("target_item");
  if (!lookup(item)) {
    ctx.fail("UNKNOWN_ITEM", "no prompt mapping for " + item);  // 结构化失败
    return BT::NodeStatus::FAILURE;
  }
  ctx.out("price", 3.14);        // 类型化写输出端口
  return BT::NodeStatus::SUCCESS;
}
```

### 4.3 异步动作:发起调用,回调续传

**关键约定:`start` 返回 RUNNING 表示"已发起",完成时在任意线程调 `done`。**

```cpp
BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
  const std::string point = ctx.in<std::string>("point_id");

  rpcClient->asyncNavigate(point, [done](ErrorCode ec, Result r) {
    if (ec) {
      done(BT::NodeStatus::FAILURE, {});          // 任意线程安全
    } else {
      done(BT::NodeStatus::SUCCESS, {{"duration", r.seconds}});
    }
  });
  return BT::NodeStatus::RUNNING;                 // 引擎挂起此节点,等 done 唤醒
}
```

- `done` 的 `result` JSON 中的键会**按端口声明的类型**写回 Output 端口
- 每次动作激活只接受第一次 `done`。上一轮或已取消动作的回调会被丢弃。
- `start` 和 `halt` 在调度线程执行。设备、网络和 LLM 客户端应发起异步请求并立即返回。
- `start` 内抛异常会被捕获并记录 `ACTION_EXCEPTION` 失败

### 4.4 取消:halt()

任务取消或树被 halt 时,框架回调 `halt(ctx)`。**异步动作必须实现**:取消在途调用,否则资源泄漏/误回调:

```cpp
void halt(NebulaCtx& ctx) override {
  rpcClient->cancelNavigation();   // 取消在途请求;之后的 done 回调会被框架丢弃
}
```

### 4.5 NebulaCtx 全部能力

| 方法 | 说明 |
|---|---|
| `in<T>(port, fallback)` | 读输入端口;缺失/类型不符返回 fallback |
| `out<T>(port, value)` | 写输出端口(须在 ports 中声明) |
| `fail(code, message)` | 记录结构化失败(自动附带节点名/时间戳) |
| `inputsJson()` | 全部输入端口快照(调试/录制用) |
| `inRef(port)` | 端口绑定的黑板键名(动态按键访问;字面量绑定返回空) |
| `peek(key)` | 按名字读黑板键(缺失返回 null;与 inRef 组合支撑 CheckSlot 类原语) |
| `taskId()` / `taskType()` | 当前任务标识 |

---

## 5. 编写行为树

### 5.1 骨架

```xml
<root BTCPP_format="4" main_tree_to_execute="main">
  <BehaviorTree ID="main">
    <Sequence name="root_flow">
      <!-- 步骤按顺序执行;任一失败则整体失败 -->
    </Sequence>
  </BehaviorTree>
</root>
```

- `<root>` 内可放多个 `<BehaviorTree>`,用 `main_tree_to_execute` 指定入口;其余可作为 `<SubTree ID="..."/>` 复用
- 节点标签 = `registerAction` 的注册名,或内置节点名

### 5.2 核心控制节点(BT.CPP 内置)

```xml
<Sequence>            <!-- 顺序:全成功才成功;子节点 RUNNING 则整体 RUNNING -->
<Fallback>            <!-- 选择:第一个成功的分支;常用于"成功路径 + 失败兜底" -->
<ReactiveSequence>    <!-- 每轮重估前置条件(条件变了会重新检查) -->
<Parallel success_count="2" failure_count="1"/>  <!-- 并行 -->
<Inverter><X/></Inverter>
<RetryUntilSuccessful num_attempts="5"><X/></RetryUntilSuccessful>
<Timeout msec="5000"><X/></Timeout>              <!-- 子节点超时则失败 -->
<Delay delay_msec="2000"><X/></Delay>            <!-- 延时启动 -->
<Script code="count := count + 1"/>              <!-- 黑板脚本 -->
<ScriptCondition code="count > 3"/>              <!-- 脚本条件 -->
<SubTree ID="xxx" param="{value}"/>              <!-- 子树复用 -->
```

### 5.3 NebulaBT 增强节点

**ForEach —— 集合遍历(数据驱动,消灭复制粘贴)**

```xml
<ForEach array="{locations}" element="{loc}" continue_on_failure="true">
  <Sequence>
    <NavigateTo point_id="{loc}"/>
    <DetectAt loc="{loc}" count="{count}"/>
    <RequireFound count="{count}"/>
  </Sequence>
</ForEach>
```
- `array`:黑板 `vector<string>`(或 `;` 分隔字符串);每轮把当前元素写入 `element`
- 子节点 FAILURE:默认整体失败;`continue_on_failure="true"` 时跳过该元素继续

**WhileLoop —— 真 while 循环(condition + body,非 reactive)**

```xml
<WhileLoop max_iterations="1000">
  <CheckHasWork/>     <!-- condition:SUCCESS 继续 / FAILURE 正常退出(整体 SUCCESS) -->
  <DoOneUnit/>        <!-- body:SUCCESS 后重估 condition;FAILURE 整体失败 -->
</WhileLoop>
```

**SwitchN —— 可变 case 数分发(比内置 Switch2~6 无上限)**

```xml
<SwitchN variable="{mode}" case_1="fast" case_2="safe">
  <FastPath/>          <!-- case_1 -->
  <SafePath/>          <!-- case_2 -->
  <DefaultPath/>       <!-- 全部未命中时执行 -->
</SwitchN>
```

**RetryWithDelay —— 带延时与墙钟预算的重试**

```xml
<RetryWithDelay attempts="5" delay_ms="3000" budget_ms="120000">
  <GraspStep/>
</RetryWithDelay>
```
- `attempts`:总执行次数(含首次);`delay_ms`:尝试间隔(到期由调度器唤醒,无轮询)
- `budget_ms`:墙钟预算,次数与时间**任一用尽**即失败——防"30 次重试跑半小时"

**Checkpoint —— 断点恢复标记**(见 [§9](operations.md#9-断点恢复))

```xml
<Checkpoint id="grasp_done">
  <GraspStep/>   <!-- 该子树 SUCCESS 后,全量黑板快照入 journal -->
</Checkpoint>
```

---

## 6. 提交任务

### 6.1 TaskSpec 常用字段

```cpp
TaskSpec spec;
spec.task_id   = "order-20261105-001";  // 可选;缺省自动生成
spec.task_type = "DELIVER_ORDER";       // 注入黑板 task_type;pack 路由键
spec.params     = json::object();        // 业务参数(见注入规则)
spec.schema    = json::object();        // 加载期校验(见 §7);空 = 不校验
spec.timeout_ms = 60000;                // 任务级超时;超时 halt + TASK_TIMEOUT
spec.resume_journal = json::array();    // 断点恢复(见 §9)
spec.pack_version = "1.2.0";            // 显式钉住树包版本(可选)
spec.watchdog_ms = 5000;                // 卡死检测(见 6.5);0 = 跟随引擎默认
spec.resources = {"gripper", "bin_3"};  // 声明本任务占用的资源
spec.resource_policy = ResourcePolicy::Queue;
spec.priority = 10;
spec.groot2_port = 1667;                // Groot2 实时可视化(0 = 关,默认)
```

### 6.2 params 注入规则(JSON 键名 "slots")

| params 中的 JSON 类型 | 黑板中的类型 |
|---|---|
| string | string |
| array(全字符串) | `vector<string>`(ForEach 直接可用) |
| bool | **真实 bool**(旧版 dump 为字符串;现无需 schema 即为真实类型) |
| array(含对象/混合) | **真实 json 数组**(结构化黑板;ForEach `element_json` 可消费) |
| int/double | **schema 声明了对应类型时**按真实类型注入;否则 dump 为 string |
| json / json_array(schema 类型) | 真实 json(schema 声明即按结构化存储) |

### 6.3 提交方式

重复运行同一 XML 时，使用 [prepareTemplate 和 submitTemplate](../../TEMPLATES.md)。

```cpp
engine.submitFromText(xml, spec);            // XML 字符串(适合小树/示例)
engine.submitFromFile(path, spec);           // XML 文件
engine.submitTask(spec);                     // 树包路由(推荐,见 §10)
```

### 6.4 任务句柄

```cpp
auto task = engine.submitFromText(xml, spec);

task.wait();                       // 阻塞等终态(测试/示例)
task.waitFor(5s);                  // 带超时;超时返回当前状态(通常仍 RUNNING)
task.state();                      // 包括 PAUSING、PAUSED、STOPPING
task.pause();                      // 请求到交接点后暂停
task.resume();                     // 让手动暂停的任务重新排队
task.cancel();                     // 取消:halt 全树 → 各动作 halt() → CANCELED
task.failures();                   // 结构化失败快照
task.journal();                    // 事件日志快照(可整体作为 resume_journal)
task.explain();                    // 完整执行报告(见 §8)

// 被拒提交:空句柄 + 可编程原因(资源冲突/上限/校验失败等)
if (!task) { std::cerr << task.error() << "\n"; }

engine.onFinished([](TaskHandle t) { /* 终态回调,调度线程执行,应快速返回 */ });
```

`cancel()` 返回 true 表示请求已接收。终态会在动作 halt、失败补偿和已配置的日志回调完成后发布。
同一时刻每个 `task_id` 只允许有一个活动任务。

### 6.5 watchdog:卡死检测(M4)

崩溃可恢复,卡死必须可发现。任务 RUNNING 期间**无任何节点状态迁移**超过阈值
→ 告警回调;可选 halt + `TASK_WATCHDOG` 终态:

```cpp
engine.setWatchdog(std::chrono::milliseconds(5000),
                   /*halt_on_trigger=*/true,            // false = 只告警
                   [](const std::string& task_id, uint64_t quiet_ms) {
                     alertOps("task " + task_id + " stuck for " +
                              std::to_string(quiet_ms) + " ms");
                   });
// 单任务覆盖:spec.watchdog_ms(引擎默认之上的例外)
```

同一静默期只触发一次，活动恢复后自动重新武装。watchdog 与任务超时使用同一调度线程，
适用于异步请求已发出但迟迟没有响应的场景。节点应尽快返回以保证调度线程能执行定时策略。

### 6.6 资源上限、排队与交接

长期运行服务的内存必须可预算:

```cpp
EngineLimits limits;
limits.max_active_tasks   = 64;    // 活动任务上限(超限提交拒绝)
limits.max_pending_jobs   = 1024;  // 调度队列上限(失控回调风暴被拒)
limits.max_pending_timers = 256;   // 定时器上限
limits.max_journal_events = 1000;  // 单任务内存 journal 上限(0=不限;
                                   // 触顶告警,sink 落盘不受影响)
engine.setLimits(limits);
```

一次性获取任务声明的全部资源。队列默认按优先级从高到低排列，同优先级按提交顺序。
队首任务等待资源时，会为自己保留所需资源的排队顺序。使用另一组资源的任务可以继续执行。
`task.explain()` 返回任务声明的资源和 `holds_resources`，便于排查占用和等待。

| 提交策略 | 资源已占用或有排队请求时 |
|---|---|
| `ResourcePolicy::Reject`（默认） | 返回空句柄，`error()` 说明占用或排队原因。 |
| `ResourcePolicy::Queue` | 保持 `QUEUED`，等待整组资源。 |
| `ResourcePolicy::Preempt` | 当所有当前资源持有者都允许抢占且优先级更低时，请求它们交接。 |

#### 为设备动作声明交接点

持有资源的任务设定 `preemptible = true`，并在允许交接的树路径放置 `YieldPoint`。
动作发起设备调用后可以通过 `ctx.onHandoffRequested(handler)` 注册交接回调。
回调在调度线程执行，每次动作激活最多调用一次。设备确认已经停止本次操作后，适配器才调用原来的 `done`，把操作结果写回黑板。

```xml
<Sequence>
  <NavigateToPickup arrived="{arrived}"/>
  <YieldPoint name="drive_base_stopped"/>
  <CheckArrival arrived="{arrived}"/>
</Sequence>
```

如果需要在重新获得资源后重发指令，可以用 `WhileLoop` 检查 `arrived`。
配送示例中，提前停止的导航返回 `arrived=false`，回充完成后原任务继续循环，并从设备当前位置重新发起导航。

- 收到抢占时，原任务进入 `PAUSING`，继续持有全部资源。到达交接点后进入 `PAUSED`，并释放整组资源。
- 自动抢占进入的 `PAUSED` 任务会继续参与优先级排序。手动暂停需要 `resume()` 重新排队。恢复使用原任务句柄、行为树执行位置和黑板。
- 已启用协作交接的任务收到取消或到期时进入 `STOPPING`。到达交接点或树自然结束后才发布终态。等待确认期间保留资源。
- 交接点必须表示该任务的所有声明资源都能移交。需要继续独占夹爪等资源的阶段，应在能完全交接的位置设置交接点。
- 仅允许在保持当前执行位置的控制流下使用 `YieldPoint`。并行或反应式分支内的交接点会在加载或提交时被拒绝。
- 任务超时按提交后的墙钟时间计算，包含排队和暂停时间。暂停中的任务超时且有已登记的补偿时，会重新获取资源后执行补偿。应用关闭设备前，应先完成协作取消并等待终态。析构负责清理运行时任务。
- 暂停位置保留在当前进程内。跨进程恢复仍使用持久化的 `Checkpoint`。

`robot_delivery` 的 F 场景覆盖低电量回充插单、等待停稳、底盘移交和原任务继续运行。

---

## 7. Schema 参数校验

提交时可选携带 schema,**两层校验全部发生在任务启动前**:

```cpp
spec.schema = {
  { "slots", {
      { "target_item",     { { "type", "string" }, { "required", true } } },
      { "target_location", { { "type", "string" }, { "required", false } } },
      { "grasp_retry",     { { "type", "int" },    { "required", false } } },
  }}
};
```

- **L1 提交 ↔ schema**:required 缺失、**未知字段**(拼写错误!)、类型不符 → 提交被拒绝;声明的 int/double/bool 按真实类型注入黑板
- **L2 树 ↔ schema(数据流检查)**:树里每个被读的黑板键,必须是 schema 声明的键、框架注入键(`task_id`/`task_type`)、或树内某节点 Output 写出的键——键名拼错、注入了没人读,加载期报错并精确到节点和端口:

```
error: node 'ForEach' port 'array' reads undeclared blackboard key 'locaitons'
```

不提供 schema = 校验关闭,完全向后兼容。**强烈建议始终提供**。
