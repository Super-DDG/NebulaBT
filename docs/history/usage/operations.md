# 历史手册 · 排障、恢复、树包与测试

[返回索引](../../USAGE.md) · [当前开发手册](../../zh-CN/README.md)

> 此页保留早期版本示例和迁移记录。当前用法请优先查阅开发手册。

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
