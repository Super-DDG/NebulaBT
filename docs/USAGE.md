# NebulaBT 开发参考

首次使用请先读[图文入门](tutorials/zh-CN/README.md)，或直接运行[示例库](../examples/README.md)。本页按主题保留节点、黑板、树包和恢复细节。本文含历史版本的迁移说明，当前字段以[公开头文件](../include/nebulabt/core/)为准。

[多线程执行池](ENGINE_POOL.md) · [模板](TEMPLATES.md) · [构建档位](PROFILES.md) · [Studio 连接](../studio/README.md) · [架构](../ARCHITECTURE.md)

## 目录

1. [核心概念](#1-核心概念)
2. [安装与构建](#2-安装与构建)
3. [快速上手](#3-快速上手)
4. [编写业务节点(NebulaAction)](#4-编写业务节点)
5. [编写行为树(XML)](#5-编写行为树)
6. [提交任务](#6-提交任务)
7. [Schema 参数校验](#7-schema-参数校验)
8. [观测与排障](#8-观测与排障)
9. [断点恢复](#9-断点恢复)
10. [树包(Tree Pack)与灰度](#10-树包与灰度)
11. [树级测试(ScriptedAction)](#11-树级测试)
12. [内置节点参考](#12-内置节点参考)
13. [线程模型](#13-线程模型)
14. [错误码约定](#14-错误码约定)
15. [最佳实践与反模式](#15-最佳实践与反模式)
16. [Agent 骨架:LLM 提议,守护裁决](#16-agent-骨架llm-提议守护裁决)
17. [0 编译新增任务:通用宿主](#17-0-编译新增任务通用宿主)

---

## 1. 核心概念

| 概念 | 是什么 | 类比 |
|---|---|---|
| **行为树(XML)** | 业务流程的声明式描述;节点返回 SUCCESS/FAILURE/RUNNING | "业务流程图"本身 |
| **NebulaAction** | 你写的业务节点:一段异步/同步业务逻辑 | 流程图里的一个步骤 |
| **Engine** | 引擎:注册节点、加载树包、提交任务、事件驱动调度 | 运行时 |
| **Task** | 一次任务执行:一棵树 + 一份黑板;有生命周期 | 一张订单的处理过程 |
| **Blackboard(黑板)** | 任务级共享数据;端口通过 `{key}` 读写 | 订单上下文 |
| **Journal** | 任务事件日志(提交/启动/检查点/终态);观测与恢复的数据源 | 流水 |
| **Checkpoint** | 断点恢复原语:子树完成后拍黑板快照入 journal | 业务安全点 |
| **Tree Pack** | 树 + schema + 默认策略的带版本打包资产 | 一个服务版本 |
| **explain()** | 整棵树的执行报告:每节点状态/耗时/尝试次数/失败原因 | "这单为什么走了这条路" |

一句话心智模型:**你写"一段段业务逻辑"(节点)和"一张流程图"(树),引擎负责驱动、超时、取消、记录、恢复、灰度。**

---

## 2. 安装与构建

### 依赖

- C++17 编译器(GCC ≥ 9 / Clang ≥ 8;**仅 Linux/POSIX**,Windows 暂不支持)
- CMake ≥ 3.16.3，使用预设时需要 3.21+
- BehaviorTree.CPP 4.11(**随库 vendored** 于 `third_party/BehaviorTree.CPP`,构建零网络;
  `-DNEBULABT_BT_CPP_VENDOR=OFF` 或 `-DNEBULABT_BT_CPP_SOURCE_DIR=<路径>` 可改用系统安装/指定源码)
- (可选)yaml-cpp 0.7+,启用 `NEBULABT_WITH_YAML` 时需要

### BT.CPP 4.9 → 4.11 行为收紧(存量树迁移检查单)

NebulaBT v1.7.0 起随库发布 BT.CPP 4.11。若你的树在 4.9 下能加载,以下收紧项
可能让它在 4.11 下**加载期报错或行为变化**——多为"以前静默容错,现在显式报错":

1. **Script 字面量是字符串**:`"1" + "2"` 得 `"12"`(拼接),`"10" < "2"` 按文本比较。
   做算术/数值比较必须用显式数字(`x = 1; y = 2; x + y`)。复合赋值/一元负号/位运算
   作用在字符串字面量上会直接抛错
2. **数值转换严格化**:JSON 里的分数/NaN/越界值出现在整数端口(如 int 数组元素、
   `async_delay`)会抛异常,不再静默截断;double→float 溢出同样抛错
3. **黑板写入类型规则收紧**:经 SubTree 重映射的写入遵循与本地写入相同的类型规则,
   不可转换的字符串写入强类型父键现在抛异常(不再存成 string)
4. **SubTree 字面量默认值的创建期规则**:模型端口带字面量默认值且未显式重映射时,
   创建树时就把默认值写进 SubTree 黑板——**父黑板里运行时才出现的同名键会被默认值
   遮蔽**(如 Script 在运行期才写的键)
5. **保留名扩大**:`Finally` 成为内置节点 ID;`_onlyIf`/`_onStart` 成为保留属性——
   自注册同名节点/同属性会报错
6. **显式节点语法按模型名校验**:`<Action ID="My.Action"/>` 这类带非法字符或保留名
   (`Root`)的显式 ID,以前能加载,现在抛错
7. **Reactive 组合校验**:ReactiveSequence 下两个及以上直接子节点为 AsyncSequence/
   AsyncFallback(其中至少一个 AsyncFallback)时加载失败

自查方法:`nebula validate <tree.xml>`(加载期校验即 BT.CPP 解析,以上问题当场暴露)
+ `nebula doc <tree.xml>`(能出流程图 = 能加载)。

### 集成到你的项目

方式一，使用 FetchContent。将 `<commit-sha>` 替换成已验证的完整提交哈希。

```cmake
include(FetchContent)
FetchContent_Declare(nebulabt
  GIT_REPOSITORY https://github.com/Super-DDG/NebulaBT.git
  GIT_TAG <commit-sha>)
FetchContent_MakeAvailable(nebulabt)

target_link_libraries(your_app PRIVATE nebulabt::nebulabt)
```

方式二:安装后 `find_package`

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cmake --install build --prefix /opt/nebulabt
```

```cmake
find_package(nebulabt CONFIG REQUIRED)   # -DCMAKE_PREFIX_PATH=/opt/nebulabt
target_link_libraries(your_app PRIVATE nebulabt::nebulabt)
```

### 构建本项目自身

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cd build && ctest --output-on-failure
```

可选开关:`NEBULABT_BUILD_EXAMPLES` / `NEBULABT_BUILD_TESTS` /
`NEBULABT_BUILD_TOOLS` / `NEBULABT_BUILD_BENCH`(默认 ON);
`NEBULABT_BT_CPP_SOURCE_DIR` 指向本地 BehaviorTree.CPP 源码(离线构建);
`NEBULABT_SANITIZE=address|undefined|thread` 出消毒器构建(测试加固,
性能基线见 [benchmarks.md](benchmarks.md))。

---

## 3. 快速上手

最小可运行示例(完整代码见 [examples/hello_tree](../examples/hello_tree/main.cpp)):

```cpp
#include <iostream>
#include <nebulabt/core/engine.hpp>
#include <nebulabt/sdk/action.hpp>
using namespace nebulabt;

// ① 一个同步业务节点
class Greet : public NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return { BT::InputPort<std::string>("who") };
  }
  BT::NodeStatus start(NebulaCtx& ctx, const Done&) override {
    std::cout << "hello, " << ctx.in<std::string>("who") << "\n";
    return BT::NodeStatus::SUCCESS;
  }
};

int main() {
  Engine engine;                                       // ② 引擎
  engine.registerAction("Greet", std::make_shared<Greet>());  // ③ 注册

  // ④ 定义行为树
  const char* xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="hello">
      <Greet who="{user}"/>
    </BehaviorTree>
  </root>)";

  TaskSpec spec;
  spec.params["user"] = "nebula";                        // ⑤ params 注入黑板
  auto task = engine.submitFromText(xml, spec);         // ⑥ 提交
  if (!task) { std::cerr << task.error() << "\n"; return 1; }
  return task.wait() == TaskState::Succeeded ? 0 : 2;   // ⑦ 检查终态
}
```

七个步骤就是全部骨架:**定义节点 → 注册 → 写树 → 提交 → 等结果**。

---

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

**Checkpoint —— 断点恢复标记**(见 [§9](#9-断点恢复))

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

重复运行同一 XML 时，使用 [prepareTemplate 和 submitTemplate](TEMPLATES.md)。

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

---

## 8. 观测与排障

### 8.1 explain():一条命令还原"为什么"

```json
{
  "task_id": "task-1793-0", "task_type": "DELIVER_ORDER",
  "pack": "pick_and_deliver", "pack_version": "1.0.0",
  "state": "FAILED",
  "tree": {
    "name": "deliver_main", "type": "Sequence", "status": "IDLE",
    "children": [
      { "name": "GraspItem", "type": "GraspItem", "status": "IDLE",
        "attempts": 3, "running_ms": 96.4, "first_ms": 120.1, "last_ms": 500.2,
        "children": [] }
    ]
  },
  "failures": [
    { "code": "GRASP_FAILED", "node": "GraspItem", "node_type": "GraspItem",
      "message": "gripper timeout, attempt 2", "timestamp": "..." }
  ]
}
```

> M7 起任务 **RUNNING 期间调用 explain() 也安全**:树遍历经调度线程
> 快照完成(2s 上限,调度线程自调用或队列满时降级为
> `tree_snapshot: unavailable`)——排障恰好发生在任务卡住时最需要它。

### 8.2 结构化失败

- 节点里 `ctx.fail(code, msg)`;忘了调?框架自动兜底记 `NODE_FAILURE`
- 失败自动富化(M7):每条记录附带激活时刻的**输入端口快照**,排障不用猜"当时参数是什么"
- 异步回调线程无法安全访问 ctx?done 结果携带保留键
  `{"__fail_code": "...", "__fail_message": "..."}`,桥在调度线程代记——
  见 LlmDecision 的用法
- 建议错误码全大写下划线:`NAV_TIMEOUT` / `PAY_DECLINED`;同一框架内保持词表一致

### 8.2.1 失败码登记表(M8)

失败码是接口,先声明后使用:

```cpp
engine.declareFailureCodes({
  {"NAV_TIMEOUT",     "navigation exceeded time budget"},
  {"PAY_DECLINED",    "payment provider declined the charge"},
});
// pack 清单也可声明:task_types.XXX.failure_codes = { "NAV_TIMEOUT": "..." }
```

登记表启用后,`ctx.fail` 用了未登记的码 → 该条 FailureRecord 标记
`undeclared_code: true`(explain 可筛出拼写错误)。表为空 = 不校验。

### 8.3 journal

事件类型:`submitted → started → checkpoint → finished`(恢复时含
`checkpoint_restored`,失败含 `compensation_*` / `guard_violated`)。

**落盘推荐走帧格式**(M4,掉电安全):每事件一帧
`[u32 len][u32 crc32][payload]`,崩溃瞬间最多损坏最后一帧,读取容错
截断到完好前缀并标记 `torn_tail`:

```cpp
#include <nebulabt/core/journal_file.hpp>

nebulabt::JournalFileWriter w;
w.open("run.bin", /*append=*/false,
       nebulabt::JournalFsync::PerEvent);       // Never = 只 fflush(flash 友好)
engine.setJournalSink([&w](const JournalEvent& e) { w.append(e); });

// 恢复侧:读回完好前缀,直接作为 resume_journal
nlohmann::json events;
nebulabt::JournalFileReadStats st;
nebulabt::readJournalFile("run.bin", events, &st);   // st.torn_tail = 掉电窗口
```

裸 JSONL sink(逐行 `dump()`)仍可用,但掉电窗口内的半行只能靠解析容错。

### 8.4 CLI

```bash
nebula validate <tree.xml> [schema.json] [--json]  # 加载期校验 → CI 门禁;
                                                   # --json 机器可读(LLM 反馈闭环)
nebula journal  <file>            # 检查落盘 journal(帧/JSONL 自适应;
                                  # 坏行统计/事件分布/检查点清单)
nebula replay   <file> [--until N] # 恢复态预演:哪些检查点会被跳过、
                                   # 恢复哪些黑板键、上轮终态;--until 时间旅行
nebula explain  <file> [task_id]  # 事后分析:时间线+终态+崩溃识别
nebula doc      <tree.xml>        # 树 → mermaid 流程图(评审/交接)
```

### 8.5 Groot2 实时可视化(M7)

```cpp
spec.groot2_port = 1667;   // 提交时开启;端口被占用只告警不影响任务
```
用 [Groot2](https://www.behaviortree.cc/) 连接即可实时观看树执行。从 1.9 起新构建默认关闭此功能。安装 ZeroMQ 开发包并配置 `-DNEBULABT_WITH_GROOT2=ON`。使用系统 BT.CPP 时，该库也需启用 Groot2。

---

## 9. 断点恢复

### 9.1 用法

```xml
<Sequence>
  <Checkpoint id="search_done"><SearchStep/></Checkpoint>
  <Checkpoint id="grasp_done"><GraspStep/></Checkpoint>
  <HandoverStep/>                      <!-- 可能失败的后续段 -->
</Sequence>
```

规则:**Checkpoint 包住"一段已完成的副作用"**;它是装饰器,恰好一个子节点。

```cpp
// 第一轮:失败在 Checkpoint 之后 → FAILED;journal 已含检查点
auto t1 = engine.submitTask(spec);
t1.wait();

// 第二轮:带 journal 恢复(注意:恢复自动钉住原 pack 版本)
spec.resume_journal = t1.journal();          // 或从落盘文件读回
auto t2 = engine.submitTask(spec);
// search_done/grasp_done 命中 → 子树整体跳过、黑板快照恢复 → 只重跑失败段
```

### 9.2 语义与前提

- 恢复时命中的检查点:**子节点不执行**(上轮副作用不重复),黑板恢复为快照值
- 断电可能发生在外部动作成功与检查点落盘之间。抓取、扣款等动作应使用稳定的业务幂等键，或在重试前查询设备或服务的执行结果。
- 树包任务恢复按包名与版本精确匹配。原版本缺失或显式版本与日志冲突时，提交返回错误。
- 检查点保留 JSON 对象、数组、标量和 null 的类型，也支持原有字符串数组和基础类型。
- 多次恢复可以使用单次任务的 journal，或包含多次执行的文件。新版日志通过恢复标识关联同一任务的执行历史。
- 跨进程恢复由 sink 落盘。新进程读回有效帧并传入 `resume_journal`。使用 `JournalFileWriter` 续写时，已识别的损坏尾帧会先截掉。
- 恢复轮建议同时保留原 `task_id`(便于审计串联)

---

## 10. 树包与灰度

### 10.1 pack.json 完整参考

```
mypack/
├── pack.json          # 规范格式(零依赖)
└── trees/*.xml
```

**YAML 清单(可选)**:`-DNEBULABT_WITH_YAML=ON`(需 yaml-cpp)后,
`pack.yaml` 与 pack.json 完全等价、字段一致——注释即文档,ROS 生态友好:

```yaml
# mypack/pack.yaml —— 注释随配置走,新增任务加一条即可
name: delivery
version: "1.0.0"
task_types:
  DELIVER_ORDER:
    tree: deliver_order
    schema:
      slots:
        target: { type: string, required: true }
    failure_codes:
      LOCKER_BUSY: 目标柜格被占用
```

引用规范(pack.json 优先;二者并存时 JSON 胜出)。

```json
{
  "name": "delivery",
  "version": "1.2.0",
  "trees_dir": "trees",
  "requires": [ {"pack": "common", "min_version": "1.0.0"} ],
  "templates": {
    "deliver": { "tree": "deliver_item", "schema": {...}, "timeout_ms": 60000 }
  },
  "task_types": {
    "DELIVER_ORDER":      { "template": "deliver" },
    "DELIVER_ORDER_FAST": { "template": "deliver", "slot_defaults": {"grasp_retry": 1} }
  }
}
```

- **模板 + slot_defaults**:变体是模板的实例(改默认参数),不是 fork 一棵新树
- **requires**:依赖 pack 未加载或版本不达标时 loadPack 抛异常

### 10.2 加载与路由

```cpp
engine.registerAction("NavigateTo", ...);   // 先注册节点
engine.loadPack("packs/delivery/1.2.0");    // 加载即校验全部树(失败抛异常)
// CI 中加载所有 pack = 最强回归门禁

TaskSpec spec; spec.task_type = "DELIVER_ORDER";
engine.submitTask(spec);                    // schema/timeout/slot_defaults 自动合并

engine.setCanary("delivery", "1.3.0", 10);  // 10% 新任务走灰度版本
```

- 路由优先级:**pack_version 显式钉住 > 灰度命中 > 最高版本**
- 恢复重跑自动钉住原版本(防灰度翻转导致检查点失配)
- 同名同版本重复加载抛异常

---

## 11. 树级测试

用 `testkit::ScriptedAction` 替换真实适配器,让整棵树在 CI 里跑:

```cpp
#include <nebulabt/testkit/mock.hpp>

auto nav = std::make_shared<testkit::ScriptedAction>(
    BT::PortsList{ BT::InputPort<std::string>("point_id") });
nav->thenFail("NAV_TIMEOUT", "no route")                       // 第 1 次:失败
    .then(BT::NodeStatus::SUCCESS, {{"arrived", true}});       // 第 2 次:成功
engine.registerAction("Nav", nav);

// ... 提交树,断言:
CHECK(task.wait() == TaskState::Succeeded);      // 重试挽回
CHECK(nav->calls().size() == 2);                 // 输入快照被录制
CHECK(nav->calls()[0]["point_id"] == "kitchen");
```

建议的最小测试矩阵:金路径 / 每个失败分支的兜底 / 重试挽回 / 取消 / 超时 / 恢复重跑副作用不重复。

### 11.1 故障注入(M6):不改生产代码

```cpp
#include <nebulabt/testkit/inject.hpp>

engine.registerAction("ChargePayment",
    nebulabt::testkit::flaky(realPaymentAction, /*fail_first=*/2));
// 前 2 次激活失败(INJECTED_FAILURE),之后透传真实动作;
// 计数跨 Engine 存活——同一实例可用于"崩溃 → 恢复多轮"的故障贯穿
```

### 11.2 虚拟时钟(M6):时间敏感场景零等待

```cpp
auto clock = std::make_shared<nebulabt::VirtualClock>();
nebulabt::Engine engine(clock);        // 虚拟时钟模式
auto task = engine.submitFromText(retryXml, spec);   // RetryWithDelay delay_ms=1000
engine.advanceTime(1000);              // 重试即刻到期,测试不真睡
```

超时/watchdog/重试延时/活动戳全部走注入时钟;journal 时间戳仍为真实墙钟。
配套 `tests/test_property_recovery`:随机虚拟时间推进 × 崩溃 × 恢复 ×
200 轮,断言检查点副作用恰好一次——恢复逻辑的混沌测试。

---

## 12. 内置节点参考

### NebulaBT 提供

| 节点 | 端口 | 语义 |
|---|---|---|
| `ForEach` | array, element(out), element_json(out), continue_on_failure | 集合遍历;vector<string>、json 数组或 ';' 字符串;json 数组的对象元素经 `element_json`(真实 json)供下游结构化消费 |
| `WhileLoop` | max_iterations(默认 1000) | condition+body 真 while;body SUCCESS 后重估条件;condition FAILURE = 正常退出(SUCCESS) |
| `SwitchN` | variable, case_1..case_32 | 分发;default 恒为最后一个子节点 |
| `RetryWithDelay` | attempts, delay_ms, budget_ms | 重试;次数与墙钟任一用尽即失败 |
| `Checkpoint` | id | 子节点成功后拍全量黑板快照;恢复时跳过并还原 |
| `Compensable` | id | **双子:[主工作, 补偿]**。主工作 SUCCESS 即武装;任务 FAILED 时引擎**逆序自动执行**已武装补偿(超时路径同,取消不触发);补偿失败记 `COMPENSATION_FAILED` 并继续逆序 |
| `ReactiveGuard` | while_true, period_ms(默认 100) | 运行期守护:进入前与子树 RUNNING 期间持续检查黑板 bool 键;false/缺失(fail-closed)→ halt 子树 + `GUARD_VIOLATED` + FAILURE。安全区/e-stop 刚需 |
| `LLMDecision` | prompt, branches, branch(out), reason(out) | LLM 只做"选分支":客户端经能力接口注入(核心零 HTTP 依赖);输出不在 branches 集合内 → `LLM_INVALID_BRANCH`(幻觉拦在节点边界)。见 §16 |

`Compensable` 用法(Saga:扣了 A、B 失败,忘补偿 A 在结构上不可能发生):

```xml
<Sequence>
  <Compensable id="reserve">
    <ReserveStock/>          <!-- 主工作(有副作用) -->
    <ReleaseStock/>          <!-- 补偿:正常运行永不执行;声明即生效 -->
  </Compensable>
  <Ship/>                    <!-- 这里失败 → 引擎自动逆序补偿 -->
</Sequence>
```

### BT.CPP 4.11 内置(常用子集)

| 类别 | 节点 |
|---|---|
| 控制 | Sequence, Fallback, Parallel, ReactiveSequence, ReactiveFallback, IfThenElse, WhileDoElse, Switch2~6, SubTree |
| 装饰 | Inverter, Timeout(msec), Delay(delay_msec), RetryUntilSuccessful(num_attempts), Repeat, RunOnce, ForceSuccess, ForceFailure, Precondition |
| 动作/条件 | Script(code), ScriptCondition(code), SetBlackboard, Sleep(msec), AlwaysSuccess, AlwaysFailure, WasEntryUpdated |

---

## 13. 线程模型

- **调度线程**负责树的 tick、节点 `start`/`halt` 和 journal 回调。
- 树包含 BT.CPP 的 `Sleep`、`Delay` 或 `Timeout` 时，调度器每 5 ms 检查其原生唤醒信号，只在收到信号时推进树。这些原生节点的计时由 BT.CPP 提供。
- **`done` 回调**:可在**任意线程**调用;框架自动投递唤醒,结果类型化写回端口;
  跨线程失败走 `__fail_code` 保留键,不要在回调线程里触碰 ctx
- **不需要锁**:节点内部状态只在调度线程被触碰(除非你在自己的异步线程里读写共享业务对象——那是你的锁)
- **线程安全承诺**:TaskHandle 的 state/failures/journal/explain、
  Engine 的注册与提交(内部已串行化树创建;多引擎实例之间天然并行)
- **explain()**:RUNNING 期间安全(M7 调度线程快照);唯调度线程自调用
  会降级为无树快照
- **Engine 析构**:自动取消全部活动任务并排空调度器,`wait()` 不会挂死

---

## 14. 错误码约定

| 错误码 | 来源 | 含义 |
|---|---|---|
| `NODE_FAILURE` | 框架 | 动作返回 FAILURE 但未调 `ctx.fail()`(兜底) |
| `ACTION_EXCEPTION` | 框架 | `start` 内抛出未捕获异常 |
| `TICK_EXCEPTION` | 框架 | 树 tick 抛出异常(如 Compensable 子树数不符) |
| `TASK_TIMEOUT` | 框架 | 任务级超时触发 |
| `TASK_WATCHDOG` | 框架 | watchdog 静默超限且 halt_on_trigger 开启 |
| `GUARD_VIOLATED` | 框架 | ReactiveGuard 条件破坏(fail-closed) |
| `COMPENSATION_FAILED` | 框架 | 补偿子树未成功;不影响其余补偿继续 |
| `LLM_INVALID_BRANCH` | 框架 | LLM 输出不在允许分支集(幻觉拦截) |
| `LLM_TIMEOUT` | 框架 | LLM 客户端超过 `timeout_ms` 未响应(节点级超时) |
| `LLM_NO_BRANCHES` | 框架 | LLMDecision 的 branches 端口为空 |
| `PORT_OUTPUT_ERROR` | SDK | `ctx.out` 写端口失败(端口未声明等) |
| 你的业务码 | 你 | 全大写下划线;**建议进登记表**(见 8.2.1) |

终态 reason 参照:`tree returned FAILURE` / `task timeout` /
`task watchdog` / `canceled by request`。

---

## 15. 最佳实践与反模式

**做:**

1. **树里只有业务编排**——重试/超时/降级交给装饰器与策略,不写业务 if-else
2. **失败必须可解释**——`ctx.fail` 带上业务上下文("no water bottle at shelf_b" 优于 "failed")
3. **每个 Checkpoint 对应一个真实业务安全点**——副作用已落库/已物理完成的位置
4. **pack + schema 常态化**——提交校验 + CI validate 是你的回归防线
5. **异步动作必实现 halt**——取消路径的资源清理由此驱动
6. **循环体记得 max_iterations 兜底**(WhileLoop 有默认 1000,够用但要知道)

**不做:**

1. **不在 `start` 里阻塞**(sleep/同步 RPC)——返回 RUNNING + done,让引擎保持响应
2. **不轮询**——需要等待就 `done` 或 `RetryWithDelay`;黑轮询会让事件驱动失效
3. **不把一棵树写成 300 行**——层级化:子树 + 端口参数化,单屏能读完一棵树
4. **不用黑板当全局变量转储**——键要进 schema,数据流要能从树上读出来
5. **不让非幂等节点裸露在 Checkpoint 之外**再谈恢复
6. **不手写补偿分支**——用 `Compensable` 声明,让引擎逆序执行
7. **不在回调线程里触碰 ctx**——跨线程失败走 `__fail_code` 保留键
8. **不用 `KeepRunningUntilFailure`/`Repeat` 包裹纯同步子树做无限循环**——
   "子树同步完成 + resetChild + return RUNNING"的循环需要"下一次 tick"推进,
   事件驱动模型里那次 tick 原本只能由异步事件触发。引擎现在有兜底:树 RUNNING
   而无任何待决事件(无在途异步完成、无节点定时器)时按
   `EngineLimits::fallback_tick_ms`(默认 50ms)兜底 tick 并告警一次,树不会
   停摆——但循环节奏被兜底周期粗化、且每次推进都是全树重 tick。正解仍是以
   **异步动作结尾**(事件驱动)或 **task-per-cycle**(`onFinished` 里提交下一轮,
   `spec.params` 手动携带跨轮数据)

### 15.1 同键黑板端口类型必须完全一致(含符号性)

黑板键被首次写入时锁定类型(BT.CPP 行为):同键先被 `OutputPort<int>` 写入、
再被 `OutputPort<unsigned>` 读取会报
`port was initially created with type [int] and later [unsigned int]`。
叠加 params 注入规则(schema 声明 int 注入真实 int)后更容易意外触发。
同键的所有读写端口声明**完全一致的类型**;将被内置节点以 `unsigned`
读取(如某些 BT.CPP 节点的计数端口)的键,注入与写出端同样用 `unsigned`。

---

## 16. Agent 骨架:LLM 提议,守护裁决(M8)

LLM 决策纳入结构化控制流——**LLM 只做"选分支",控制流仍在树里**:

```cpp
#include <nebulabt/nodes/llm_decision.hpp>

// 能力接口注入你的 LLM 客户端(核心库零 HTTP 依赖)
LlmDecision::Client client = [](const nlohmann::json& req, Done done) {
  myLlm.complete(req.dump(), [done](std::string text) {   // 任意线程
    done(BT::NodeStatus::SUCCESS, nlohmann::json::parse(text));
  });
};
engine.registerAction("LLMDecision", std::make_shared<LlmDecision>(client));
```

```xml
<Sequence>
  <SenseWorld situation="{situation}" in_combat="{in_combat}"/>
  <LLMDecision prompt="{situation}" branches="patrol,engage,retreat"
               branch="{decision}" reason="{why}"/>
  <SwitchN variable="{decision}" case_1="patrol" case_2="engage" case_3="retreat">
    <WhileLoop>...</WhileLoop>
    <ReactiveSequence>                                  <!-- 守护段 -->
      <SenseWorld in_combat="{in_combat}"/>             <!-- 每 tick 刷新感知 -->
      <ReactiveGuard while_true="{in_combat}" period_ms="30">
        <Engage/>                                       <!-- 条件破坏即 halt -->
      </ReactiveGuard>
    </ReactiveSequence>
    <Retreat/>
  </SwitchN>
</Sequence>
```

这个组合的性质(完整可跑示例见 `examples/game_npc` 场景 E):

- **幻觉拦截**:输出不在 branches 集合 → `LLM_INVALID_BRANCH`,污染不了控制流
- **守护裁决**:决策不可信的前提是守护条件持续成立——玩家撤离时
  ReactiveGuard 否决 LLM 的 engage 决策、halt 在途工作(`GUARD_VIOLATED`)
- **可恢复/可审计**:Checkpoint 让长 agent 任务崩溃后续跑;explain 输出
  决策 + 违规的完整证据链(LLM 决策不可复现,轨迹是唯一审计依据)
- **生成护栏**:`nebula validate --json` 输出机器可读错误——
  LLM 生成树草稿 → 校验 → 错误回灌修复 → 人审入库

---

## 17. 0 编译新增任务:通用宿主(参考 examples/zero_compile)

任务类型 = **通用原语动作的组合 + pack 资产**。宿主只编译一次,新增任务
不改代码、不重编译:

```bash
./build/examples/zero_compile/task_host examples/zero_compile/packs
# REPL:
#   list                        列出已加载的任务类型
#   {"task_type": "PATROL_AREA", "slots": {...}}   提交任务
#   load <dir>                  运行时加载新树包(丢进 packs/ 即生效)
```

宿主内置的通用原语:`Log`(支持 `{key}` 文案插值)/ `Wait` / `SetSlot` /
`CheckSlot`(eq/ne/gt/lt/contains)/ `Fail` + 全部内置节点(Checkpoint/
Compensable/ReactiveGuard/RetryWithDelay/ForEach/WhileLoop/SwitchN)。

配套 SDK 能力:`ctx.inRef(port)` 取端口绑定的键名、`ctx.peek(key)` 按名
读黑板——支撑"按键名检查任意槽位"的条件原语。

要点(来自 [examples/zero_compile](../examples/zero_compile)):
- 新任务 = `packs/` 下一个目录(pack.json 或 pack.yaml)+ 一棵树,
  `load` 即时生效,加载期校验照常把关
- 通用原语是你的**能力面**:需要新能力(如 HTTP 调用、话题发布)时
  才写一次 C++,之后所有任务复用
- demo 的 CTest(`zero_compile`)在 CI 常驻:运行中 `load` 新包 →
  新任务类型端到端跑通(含失败路径的重试 + 自动补偿)

---

## 附:常见问题

**Q: 任务卡在 RUNNING 不动?**
`nebula explain <journal>` —— 无 finished 事件即中途崩溃;检查是否有节点既不返回终态也不调 done。

**Q: 恢复后某段还是重跑了?**
确认该段是否在 Checkpoint 之内、检查点 id 是否与上轮一致、resume 时 pack_version 是否被钉住(框架自动,但显式覆盖会失效)。

**Q: 端口值是空的?**
开 L2 校验:键名拼写、是否被某个 Output 写出、params 是否真的传了——加载期全都会告诉你。

---

版本变化见[更新记录](../CHANGELOG.md)。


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

<a id="lifecycle"></a>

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
详情见[状态迁移表和示例](LIFECYCLE.md)。

<a id="m03-executors"></a>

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

完整示例和测试方法见 [EXECUTORS.md](EXECUTORS.md)。

<a id="m04-scheduling"></a>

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

详见[可编译示例与调度约定](SCHEDULING.md)。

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
详见[接口说明](EVENTS.md)。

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
详见[完整示例和接口语义](TASK_GROUPS.md)。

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
详见[恢复示例与限制](GROUP_RECOVERY.md)。

## M08 Studio

执行 `nebula studio demo.html`，直接在浏览器打开。无需启动服务。
默认停在第 420 毫秒。Inspect 等待相机，Pick 预留了相机，但仍需要
Calibrate 持有的机械臂。点击右侧持有者可追到 arm.ready 信号。

点击“跳到失败”，再点“回看这一帧”，查看 Dispatch 超时前的回执等待。
在“事件”中通过同一 ID 对照命令和回执。窗口中没有回执不能单独证明命令失败。
时间线按采样帧回放，可能错过短暂状态。“指标”支持导出 CSV。

接入业务时包含 nebulabt/core/studio.hpp，在引擎外部的单一宿主线程周期性调用。

```cpp
nebulabt::StudioRecorder studio(120);
// 每次采样复用同一个 recorder
studio.capture(engine, {{"delivery", groupHandle}}, {retainedTask}, true);
studio.write("run.json");
```

通过 `nebula studio report.html run.json` 生成报告，也可在页面打开 JSON。
支持文件选择 API 的 Chromium 浏览器可以点击“跟踪文件”，每秒读取一次更新。
最后一个参数开启行为树详情，运行任务共用一次调度检查，默认等待上限 150 毫秒。
手动轮询模式和低延迟场景请用默认 false。每帧最多导出每任务 64 条近期日志和
128 条事件头。任务标识、节点名、主题和关联 ID 仍需按业务要求处理。

“行为树编辑”支持导入 XML、缩放平移、框选、折叠、节点属性表单、撤销和重做。
拖动卡片只改变布局，从父节点底部圆点拖到子节点才修改树结构。[画布操作示例](../studio/README.md)
编辑的是独立文档，修改后务必导出。页面只做基础结构检查，
导出后使用 `nebula validate tree.xml` 及业务宿主验证自定义节点。
详见[完整接入示例](STUDIO.md)。

## M08.5 诊断与性能对比

在“运行诊断”→“诊断”查看等待环、高频尝试、异常记录、节点排行和执行甘特图。可加载基线、导出诊断报告，也可由宿主显式发布业务节点模型。见[操作指南和采样限制](../studio/README.md)。

## M08.4 工程工作区

选择“行为树编辑”→“工程”，使用双任务模板，导入节点模型，编辑多个 XML 并导出任务组。详见[工程与 DAG 使用说明](../studio/README.md)。

## M08.3 可视化调试

编辑器的离线调试支持模拟动作、条件断点和回退。监控与回放中的观察断点只冻结画面，设备继续运行。详见[调试示例与支持范围](../studio/README.md)。

## M08.1 Live Studio

Linux 应用在主线程创建引擎后开启只读监控，之后照常启动业务程序即可。

```cpp
nebulabt::Engine engine;
std::cout << engine.enableStudio() << std::endl;
```

打开打印的完整链接。默认监听 `127.0.0.1:8765`，一个引擎的所有活动任务共用一个端口。
链接包含随机会话路径，请勿写入共享日志。示例可直接运行 `./build/dev/studio_host`。

不调用就不会启动监听或监控线程。重复调用返回原链接。端口冲突会抛出
`std::system_error`，可在程序中捕获后继续业务，或用 `engine.enableStudio(0)` 自动选端口。
在宿主线程调用 `engine.disableStudio()` 释放端口，引擎析构时也会自动停止。
嵌入式精简构建可设 `-DNEBULABT_WITH_STUDIO=OFF`。本模式只采样当前活动任务，
不自动保留已结束的任务、任务组依赖或黑板字段。需要这些数据时使用下方录制接口。

### 可选的 Python 桥接模式

构建工具后，在 Linux 或 macOS 上运行以下命令。实时查看服务使用 Python 3 标准库。

```sh
./build/dev/tools/nebula-live --demo
```

打开终端打印的网址，选择“黑板”，观察传送带位置和工件编号。点击星号置顶字段，
开启“只看变化”过滤未变化的字段。“暂停画面”只冻结视图，业务仍在运行。
拖动时间线也会暂停画面。“回到实时”跳到最新帧。按 Ctrl+C 停止服务。
离线示例可用 `nebula studio board.html --sample` 生成。

业务接入时给任务设置稳定、唯一的 task_id。以下示例只允许查看 Conveyor 的两个根黑板键。

```cpp
nebulabt::StudioOptions options;
options.blackboard_keys["Conveyor"] = {"station", "reading"};
nebulabt::StudioRecorder recorder(60, options);
// 在独立宿主线程中周期调用以下两行
recorder.capture(engine, {}, {task}, true);
recorder.stream(std::cout);
```

以 `./your_host | nebula-live` 启动。标准输出只写采样数据，普通日志走标准错误。
管道可能阻塞，避免从调度回调或实时控制线程写入。请在宿主中处理管道关闭和 SIGPIPE。
每条记录上限 1 MiB，服务保留最近 120 帧且总量不超过 16 MiB。断线重连仅限
同一次服务会话，重启服务后需要打开新网址。只支持本机只读查看，不向设备下发命令。

黑板默认关闭，按任务和键名精确选择。允许某个 JSON 根键意味着导出它的整棵子树。
单值默认限制为序列化后 4096 字节，超限和不支持的值会标注。浏览器导出时可排除
黑板数据。原始管道和 C++ 报告仍包含已选字段，请勿采集敏感内容。
手动循环模式下仅采集非终态任务的基础信息。详见[协议和完整示例](STUDIO_LIVE.md)。

## M09.1 适配器

参见[适配器 SDK](ADAPTERS.md)，通过 installAdapter 安装多个设备或服务实例。
