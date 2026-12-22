# NebulaBT · 星云树

**面向机器人、嵌入式 Linux、云端服务和游戏的 C++17 任务编排运行时。**

在一个进程里并发管理行为树任务，协调共享资源，记录失败原因，并从已提交的检查点恢复。
导航、支付等外部操作需要适配器提供幂等执行或结果核对。

[架构](ARCHITECTURE.md) · [开发路线](ROADMAP.md) · [使用指南](docs/USAGE.md)

## 从业务场景开始

- [配送机器人](examples/robot_delivery) 展示底盘停稳、回充插单和恢复配送。
- [订单履约](examples/order_fulfillment) 展示失败后的逆序补偿。
- [游戏 NPC](examples/game_npc) 展示决策与运行期守护。

## 主要能力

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
./build/examples/robot_delivery/robot_delivery
(cd build && ctest --output-on-failure)
```

[构建档位](docs/PROFILES.md) 提供 Core 纯运行时、Lite 独立 Studio 连接和 Full 完整工具链。默认使用 Full。
[运行时内存基准](docs/MEMORY.md) 对比三档构建、万任务运行和释放句柄后的内存。

[命名模板](docs/TEMPLATES.md) 支持一次解析、多次提交，每个任务独立执行。

[调度与背压](docs/SCHEDULER.md) 介绍批量入队、队列指标和四线程压测。

[多线程执行池](docs/ENGINE_POOL.md) 支持全局限额、资源归属、批量控制、跨单元快照继承和分单元 Studio 监控。

C++17、CMake 3.16+。新构建默认关闭 Groot2 和 YAML。安装 ZeroMQ 开发包并加上
`-DNEBULABT_WITH_GROOT2=ON` 可启用实时视图。BehaviorTree.CPP 4.11 已 vendored 于
`third_party/`，构建零网络；`-DNEBULABT_BT_CPP_VENDOR=OFF` 可改用系统安装版本。**平台为 Linux / POSIX**
(journal fsync 与时间处理使用 POSIX 接口,Windows 暂不支持)。

完整使用文档(节点/树/schema/恢复/树包/测试/线程模型/Agent):
[docs/USAGE.md](docs/USAGE.md)。

## NebulaBT Studio

推荐将 [studio/](studio/) 单独复制到开发电脑，运行 `python3 studio/start.py`。支持离线编辑、本机连接和 SSH 隧道多设备监控。

Linux 应用在主线程创建引擎后开启只读监控，之后照常启动业务程序即可。

```cpp
nebulabt::Engine engine;
std::cout << engine.enableStudio() << std::endl;
```

打开打印的完整链接。默认监听 `127.0.0.1:8765`，一个引擎的所有活动任务共用一个端口。
链接包含随机会话路径，请勿写入共享日志。示例可直接运行 `./build/dev/studio_host`。

以下为可选的 Python 演示和离线模式。

运行 `nebula-live --demo`，打开终端打印的本地网址即可观察实时黑板。
也可执行 `nebula studio board.html --sample` 生成离线示例。[实时接入指南](docs/USAGE.md#m081-live-studio)

执行 `nebula studio demo.html`，用浏览器打开生成的文件。示例直接定位到一条跨任务等待链。
[使用指南](docs/USAGE.md#m08-studio)包含离线回放、录制和行为树编辑。

## 任务组恢复

[恢复指南](docs/USAGE.md#m07-group-recovery)介绍执行意图、故障恢复和结果未知时的对账。

## 任务组与 DAG

[任务组合指南](docs/USAGE.md#m06-task-groups)介绍并行分支、汇合、取消和失败隔离。

## 事件与状态

[事件使用指南](docs/USAGE.md#m05-events)介绍消息订阅、状态有效期和命令回执匹配。

## 多任务调度

1.2 支持按优先级排队、整组资源预约、协作抢占、手动暂停与恢复。抢占期间，任务到达 `YieldPoint` 确认交接后才释放资源。
运行 `robot_delivery` 可查看配送途中插入回充、等待底盘停稳并恢复原配送的完整流程。见 [使用文档](docs/USAGE.md)。

## 1.4 设备恢复与调试

- `WaitForSignal` 按设备状态推进任务。持久化操作接口为外部调用生成恢复时可复用的操作键。
- 异步补偿保留资源并等待设备结果，日志记录每一步结果。
- `nebula trace` 看执行时间线，`nebula replay` 预览恢复。运行时可以激活已加载的树包版本并检查旧任务的恢复条件。

升级行为见 [版本记录](CHANGELOG.md)，用法见 [使用文档](docs/USAGE.md)。

## 多个任务如何共享设备和算力？

[资源调度指南](docs/USAGE.md#m04-scheduling)介绍读共享、容量配额、优先级老化和阶段切换。
使用 `engine.resourceSnapshot()` 检查资源占用和队列。默认保留原有的严格预约策略。

## 如何复用设备或服务节点？

用 [适配器 SDK](docs/ADAPTERS.md) 为同一插件安装多个实例。[双传感器示例](examples/adapter_plugin.cpp) 无需硬件即可运行。
运行 `nebula plugin init Camera` 生成 C++ 插件工程。参见[清单校验与 Studio 插件目录](docs/PLUGIN_TOOLS.md)。

[ROS 2 适配器](docs/ROS2.md) 复用宿主的服务客户端和话题发布器，核心库无需安装 ROS。参见 [Jazzy 回环示例](examples/ros2/main.cpp)。

[云端适配器](docs/CLOUD.md) 使用可选的 libcurl 接入 HTTP 和 MQTT。[订单回环示例](examples/cloud) 验证重试上限、幂等键、消息收取和取消。

[游戏帧循环](docs/GAME_LOOP.md) 支持暂停、倍速、分级更新和每帧调度预算。参见 [千个 NPC 基准](benchmarks/bench_game.cpp)。

[嵌入式 Linux](docs/EMBEDDED.md) 可接入 GPIO、UART 和经典 CAN 驱动。[模拟板示例](examples/embedded_board.cpp) 无需硬件。

## 阻塞调用怎么处理？

使用 [registerBlockingAction](docs/USAGE.md#m03-executors) 将可能阻塞的操作交给有界线程池。
可以为 I/O 和计算任务分别设置并发预算。取消采用协作机制，调用方需检查取消令牌。

## 任务为什么在等？

```cpp
for (const auto& task : engine.activeTasks()) {
  std::cout << task.snapshot().dump(2) << "\n";
}
```

相机即使空闲，也可能已被等待底盘的高优先级任务预约。顺着 `blocked_by`
逐个查看直接阻塞者，结合 `waiting_for` 区分实际持有和排队预约。
详见[生命周期诊断](docs/USAGE.md#lifecycle)。

## 状态

默认配置注册 29 项 CTest，涵盖单测、并发压测、
CLI 冒烟、嵌入树、200 轮随机崩溃/恢复性质测试、fork + `SIGKILL`
进程恢复，以及任务调度与续写回归。历史行覆盖约 90%
([报告](docs/coverage.md)),性能基线已记录(单次 tick ~630ns,
[基准](docs/benchmarks.md))。路线图见 [ROADMAP.md](ROADMAP.md)。

明确的边界:不是 BPMN/人审工作流引擎,不是规则引擎,单进程
(journal 设计为分布式留了门)。

## 致谢

基于 Davide Faconti 的 [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP)(未修改源码,vendored 于 `third_party/`,MIT)
构建——NebulaBT 不修改它,没有它就没有 NebulaBT。

## 许可

Apache-2.0
