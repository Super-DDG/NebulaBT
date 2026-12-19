# NebulaBT · 星云树

**把混沌坍缩成秩序。**

> 星云,是宇宙中最混沌的物质;它坍缩,才成为恒星。
> 业务逻辑也是一团星云——NebulaBT 给它们引力,让混沌坍缩成一棵清晰的树。

NebulaBT 把行为树从游戏 AI 的专属武器,变成所有业务工程师的日常工具——
让复杂业务逻辑以**声明式、可解释、可恢复、可测试**的方式组织。
写业务,不写胶水。

## 为什么

800 行 if-else、看不见的调用链、散落各处的状态——每个大代码库都会长成这样,
直到没人敢动。行为树在游戏和机器人领域已经解决了"结构"问题;
NebulaBT 让其他行业的工程师也能用上这个解法。

| 亮点 | 痛点 → 解法 |
|---|---|
| 写业务,不写胶水 | C++17 回调续传节点,异步原生,零轮询 |
| 错误在加载期爆,不在深夜爆 | 类型化黑板 + 树 ↔ schema 交叉校验 |
| 失败会说人话 | 结构化失败记录(附输入快照)+ `explain(task_id)` 一条命令还原"这单为什么走了这条路";失败码登记表筛出拼写错误 |
| 忘不掉的保险 | 超时/重试预算/**看门狗**/取消级联/**资源上限**由引擎包裹,不靠作者自觉 |
| 崩溃不是终点 | **掉电安全 journal**(长度前缀+CRC,撕裂容错)+ checkpoint + 幂等 → 断点续跑 |
| 补偿忘不掉 | `Compensable`:副作用旁边声明撤销,失败时引擎**逆序自动补偿**(Saga) |
| 守护不松手 | `ReactiveGuard`:子树运行期间持续复查条件,破坏即 halt(e-stop/安全区刚需) |
| 树是资产,不是代码副本 | 模板树 + 实例覆写;树包版本化 |
| 测试即录制 | 同一能力接口生成 Mock 与**故障注入**;**虚拟时钟**;200 轮随机崩溃/恢复性质测试 |
| 受守护的 Agent | `LLMDecision`:LLM 只选分支,幻觉拦在节点边界,守护可中途否决 |
| 零编译新增任务 | `examples/zero_compile`:常驻宿主 + 通用原语,新任务 = 丢一个树包目录进 `packs/`,运行时加载即生效 |
| 一张图讲给产品听 | 树自动生成流程文档 |

## 架构

```
┌─────────────────────────────────────────────────────────────┐
│ 行业接入层   ROS2 │ 游戏引擎 │ HTTP / gRPC / DB                │
├─────────────────────────────────────────────────────────────┤
│ 能力层       NebulaAction 节点 + Mock 生成                    │
├─────────────────────────────────────────────────────────────┤
│ NebulaBT核心  Scheduler(事件驱动调度)                        │
│              Lifecycle(任务状态机)                           │
│              Policy(超时/重试/抢占策略)                       │
│              Failure(结构化失败传播)                          │
│              Journal(事件溯源与恢复)                          │
│              Registry(树包与版本)                             │
├─────────────────────────────────────────────────────────────┤
│ 树引擎       BehaviorTree.CPP v4(不修改源码)                  │
└─────────────────────────────────────────────────────────────┘
```

## 快速上手

见 [README.md](README.md) 的 Quick start(代码即文档,中英通用)。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/examples/hello_tree/hello_tree
```

C++17。精简构建可关闭 Groot2 和 YAML。BehaviorTree.CPP 4.11 已 vendored 于
`third_party/`，构建零网络；`-DNEBULABT_BT_CPP_VENDOR=OFF` 可改用系统安装版本。**平台为 Linux / POSIX**
(journal fsync 与时间处理使用 POSIX 接口,Windows 暂不支持)。

完整使用文档(节点/树/schema/恢复/树包/测试/线程模型/Agent):
[docs/USAGE.md](docs/USAGE.md)。

## 多任务调度

1.2 支持按优先级排队、整组资源预约、协作抢占、手动暂停与恢复。抢占期间，任务到达 `YieldPoint` 确认交接后才释放资源。
运行 `robot_delivery` 可查看配送途中插入回充、等待底盘停稳并恢复原配送的完整流程。见 [使用文档](docs/USAGE.md)。

## 1.4 设备恢复与调试

- `WaitForSignal` 按设备状态推进任务。持久化操作接口为外部调用生成恢复时可复用的操作键。
- 异步补偿保留资源并等待设备结果，日志记录每一步结果。
- `nebula trace` 看执行时间线，`nebula replay` 预览恢复。运行时可以激活已加载的树包版本并检查旧任务的恢复条件。

升级行为见 [版本记录](CHANGELOG.md)，用法见 [使用文档](docs/USAGE.md)。

## 状态

默认配置注册 14 项 CTest，涵盖单测、并发压测、
CLI 冒烟、嵌入树、200 轮随机崩溃/恢复性质测试、fork + `SIGKILL`
进程恢复，以及任务调度与续写回归。历史行覆盖约 90%
([报告](docs/coverage.md)),性能基线已记录(单次 tick ~630ns,
[基准](docs/benchmarks.md))。路线图见 [docs/DESIGN.md](docs/DESIGN.md#roadmap)。

明确的边界:不是 BPMN/人审工作流引擎,不是规则引擎,单进程
(journal 设计为分布式留了门)。

## 致谢

基于 Davide Faconti 的 [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP)(未修改源码,vendored 于 `third_party/`,MIT)
构建——NebulaBT 不修改它,没有它就没有 NebulaBT。

## 许可

Apache-2.0
