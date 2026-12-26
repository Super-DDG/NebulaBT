<p align="center"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/nebulabt-dark.svg"><img src="docs/images/nebulabt.svg" width="112" alt="星云树标志"></picture></p>

# NebulaBT · 星云树

### 让复杂任务编排变得简单

*Orchestrate complex tasks. Keep your code simple.*

**NebulaBT 是一个基于行为树的现代 C++17 任务编排与调度框架，专为复杂业务流程、多任务并发与资源协同而设计。**

它将业务逻辑、执行流程与调度策略解耦，让开发者以声明式方式构建复杂任务，并统一管理任务的执行、调度、交互与故障恢复。

内置事件驱动执行、优先级调度、资源仲裁、任务依赖、检查点恢复与可视化诊断能力，帮助开发者构建高可靠、可扩展、易维护的任务系统。

适用于**机器人、工业自动化、嵌入式设备、自动化测试、云端服务、游戏 AI 和具身智能**等领域。

| 🌳 灵活编排 | ⚡ 并发调度 | 🔄 故障恢复 | 🔍 全程可观测 |
|:---:|:---:|:---:|:---:|
| 声明式行为树 | 多任务并发 | 超时与重试 | 实时运行监控 |
| 可复用业务节点 | 优先级与抢占 | 检查点恢复 | 任务执行回放 |
| 任务依赖与 DAG | 资源仲裁 | 失败补偿 | 可视化故障诊断 |

**你定义业务，NebulaBT 负责协调执行。**

[English](README.md) · [快速开始](#quickstart) · [图文教程](docs/zh-CN/getting-started/README.md) · [示例库](examples/README.md) · [开发手册](docs/zh-CN/README.md) · [文档中心](docs/README.md) · [运行时架构](docs/architecture/DESIGN.md)

[![CI](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml/badge.svg)](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml) [![Apache 2.0](https://img.shields.io/badge/license-Apache%202.0-2563eb)](LICENSE)

## 为什么需要 NebulaBT？

**相机没坏，巡检为什么一直不动？** 巡检任务在等相机，持有相机的抓取任务在等机械臂，持有机械臂的校准任务又在等就绪信号。只查看巡检日志，很难发现真正要检查的是 `arm.ready`。

当一段业务代码既要记录“下一步做什么”，又要处理“谁能用设备、等多久、失败后怎么办”时，可以把这些职责拆开。

| 开发中的问题 | 在 NebulaBT 中如何处理 |
| --- | --- |
| 改一次重试顺序，要改好几个回调 | 用行为树组合顺序、回退和重试，复用[任务模板](docs/architecture/TEMPLATES.md) |
| 等待网络或传感器时，其他任务也不动了 | 异步动作返回 RUNNING，用[事件](docs/architecture/EVENTS.md)唤醒任务，或将阻塞调用交给[执行器](docs/architecture/EXECUTORS.md) |
| 回充和配送同时需要底盘 | 声明互斥资源和优先级，在安全交接点[协作式让出资源](docs/architecture/SCHEDULING.md) |
| 多个工位有的能并行，有的必须等上一步 | 用[任务组](docs/architecture/TASK_GROUPS.md)表达依赖，用[执行池](docs/architecture/ENGINE_POOL.md)分配独立调度线程 |
| 执行到一半失败或进程重启 | 为已完成步骤定义补偿，从已提交的[检查点](docs/architecture/GROUP_RECOVERY.md)恢复。扣款和设备指令仍需业务端去重或核对结果 |

## 用 Studio 追踪一次故障

![18 秒操作演示，连接本机引擎、回放阻塞链、检查资源与失败帧、打开编辑器](docs/images/studio-tour.gif)

前两帧连接本机引擎，随后切换到订单回放。看 **420 ms** 的 Inspect，沿等待链查到 Calibrate，再点“跳到失败”检查 Dispatch 的超时。两者是不同的诊断线索。

[连接本机或远端设备](docs/zh-CN/studio/README.md) · [编辑行为树](docs/zh-CN/studio/editor.md) · [断点调试](docs/zh-CN/studio/debug.md) · [逐帧回放](docs/zh-CN/studio/replay.md)

<details>
<summary>查看高清静态截图</summary>

[等待链](docs/images/studio.png) · [失败帧](docs/images/failure.png) · [编辑器](docs/images/editor.png)

</details>

<a id="quickstart"></a>

## 第一次运行

用 Linux、Git、Make、CMake 3.21+ 和 C++17 编译器，运行一次无硬件巡检。仓库已包含 BehaviorTree.CPP。

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target inspection -j 4
./build/release/inspection
```

看到 `first: TASK_TIMEOUT` 和 `second: SUCCESS`，且退出码为 0，就跑通了。[源程序](examples/inspection.cpp)用虚拟时钟验证两种结果。首轮到达 50 ms 截止时间，第二轮传感器及时应答。

![同一棵巡检树的两次执行](docs/images/inspection.svg)

<details>
<summary>复现上面的 Studio 回放</summary>

```bash
cmake --build --preset release --target nebula -j 4
./build/release/tools/nebula studio build/release/demo.html
```

打开 `build/release/demo.html`。演示中的 Dispatch 超时是预设故障。

</details>

## 从一次提交到三个任务

**1 · 等待传感器。** 这个完整的 SDK 示例给任务 1 秒时限。句柄无效说明提交失败。删去 publishSignal 一行，任务会超时并返回退出码 2。

```cpp
#include <nebulabt/core/engine.hpp>
#include <iostream>

int main() {
  nebulabt::Engine engine;
  nebulabt::TaskSpec spec;
  spec.timeout_ms = 1000;
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4"><BehaviorTree ID="Inspect">
      <WaitForSignal key="part.ready" equals="true"/>
    </BehaviorTree></root>)", spec);
  if (!task) {
    std::cerr << task.error() << '\n';
    return 1;
  }
  engine.publishSignal("part.ready", true);
  return task.wait() == nebulabt::TaskState::Succeeded ? 0 : 2;
}
```

**2 · 声明共享设备的使用规则。** 接下来是[相机队列](examples/learning/queue.cpp)里的两个片段。每个任务独占 camera，冲突时进入等待队列。

```cpp
TaskSpec spec;
spec.task_id = id;
spec.resources = {"camera"};
spec.resource_policy = ResourcePolicy::Queue;
spec.priority = priority;
```

**3 · 同时管理三个任务。** 示例里的 submit 辅助函数为每个任务绑定独立的释放信号。这里由宿主调用 poll 推进调度。

```cpp
auto a = submit("A", 0);
engine.poll();
auto b = submit("B", 1);
auto c = submit("C", 10);
engine.poll();
```

输出 `camera: A -> C -> B`。A 先拿到相机。C 在队列中优先于 B，但不会打断 A。设备必须主动让出资源时，参考[配送回充的协作式抢占](docs/zh-CN/tutorials/scheduling.md)。

<details>
<summary>安装 SDK 并运行相机队列</summary>

在仓库根目录运行。如果当前分支没有 examples/learning，先切换到 `feature/m11-p0-docs`。

```bash
cmake --build --preset release -j 4
cmake --install build/release --prefix "$PWD/build/sdk"
cmake -S examples/learning -B build/learning -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/learning --target queue -j 4
./build/learning/queue
```

</details>

<details>
<summary>从回调到行为树</summary>

以[订单履约](examples/order_fulfillment/main.cpp)为例。手写异步状态机时，支付回调需要保存尝试次数、设置重试定时器、检查时间预算，还要决定何时切换通道。下面是示例中完整的支付分支。

```xml
<Fallback name="payment">
  <RetryWithDelay attempts="3" delay_ms="30" budget_ms="2000">
    <ChargePayment provider="primary"/>
  </RetryWithDelay>
  <ChargePayment provider="backup"/>
</Fallback>
```

主通道最多尝试 **3 次**，重试间隔 30 毫秒，预算 2 秒。主分支失败后，Fallback 才调用备用通道。调整重试策略只需改 XML，支付接口仍由 C++ 节点实现。完整示例用模拟服务验证正常支付、备用通道接管和发货失败后释放库存三条路径。

</details>

## 按业务选择示例

**如果你的程序经常要决定“谁先用设备、等多久、失败后怎么办”，可以从下面最接近的场景开始。** 这些示例使用模拟设备或本地数据，无需购买硬件。[运行示例](examples/README.md) · [编译练习项目](docs/zh-CN/getting-started/README.md)

| 场景 | 业务问题 | 运行后看什么 |
| --- | --- | --- |
| 移动机器人与 AGV | 配送途中电量不足，回充能马上接管底盘吗？ | [配送示例的场景 F](examples/robot_delivery/main.cpp) 等待停止确认，回充后恢复导航，货物只抓取一次 |
| 工业视觉检测 | 三个工单共用相机，紧急件能否优先？ | [相机队列](examples/learning/queue.cpp) 输出 `camera: A -> C -> B`。C 优先于 B，但要等 A 释放相机 |
| 仓储与包装 | 检测和包装分属两个执行单元，怎样传递工件编号？ | [工位交接](examples/shift_handoff.cpp) 将 P42 从 camera[1] 的快照传给 packer[0] |
| 自动化测试 | 如何稳定复现传感器没有应答的情况？ | [巡检](examples/inspection.cpp) 用虚拟时钟推进 50 ms，首轮超时，第二轮收到信号后成功 |
| 嵌入式 Linux | 如何在设备主循环里协调多种接口？ | [模拟板卡](examples/embedded_board.cpp) 用 GPIO 输入控制指示灯，把 UART 数据转发到 CAN |
| 云端订单履约 | 主支付通道不可用，或已扣库存但发货失败，怎么办？ | [订单示例](examples/order_fulfillment/main.cpp) 分别验证备用支付通道接管和失败后释放库存 |
| 游戏 AI | 玩家靠近时，守卫如何中断巡逻？ | [守卫 NPC](examples/game_npc/main.cpp) 根据条件变化切换行为，结合[帧预算](docs/integration/GAME_LOOP.md)接入游戏循环 |
| AI 辅助决策 | 模型选择交战后，执行条件又改变了怎么办？ | [模拟模型示例 E](examples/game_npc/main.cpp) 用 ReactiveGuard 持续检查条件，条件失效时停止交战 |

**接入真实系统**　[ROS 2 服务与话题](docs/integration/ROS2.md) · [板级 I/O 适配](docs/integration/EMBEDDED.md) · [HTTP 请求与 MQTT 通知](docs/integration/CLOUD.md)。这些接入有各自的依赖和测试环境。

<details>
<summary>如何把这些示例组合成一条出厂测试线？</summary>

下面是基于示例的设计思路。假设供电检测和通信检测可独立执行，但多个工位共用一台测试仪。

1. 用 [TaskGroup](examples/learning/workflow.cpp) 表达前置条件。两项检测都通过后，才允许写入出厂信息。
2. 需要测试仪的步骤声明同一个独占资源，参考[相机队列](examples/learning/queue.cpp)。每次检测使用独立的关联 ID，避免把上一件产品的应答算到下一件。
3. 通信超时时保留失败记录，先核对设备状态再决定是否复测。用 [Studio](docs/zh-CN/studio/replay.md) 区分“还在排队”和“已经发出命令，正在等应答”。

实际项目还需接入仪器驱动、测试报告存储和设备安全互锁。

</details>

## 什么时候值得引入 NebulaBT？

| 当前需求 | 建议起点 |
| --- | --- |
| 只有几个同步步骤，状态转换很少 | 保留普通函数或现有状态机 |
| 需要并行执行独立的阻塞调用 | 用有界线程池，并明确超时和取消策略 |
| 只需组合一棵树的节点和控制流 | 直接使用 BehaviorTree.CPP |
| 多个任务争用资源，需要排队、交接、诊断和恢复 | 用 NebulaBT 管理这些任务，复用现有动作 |

NebulaBT 在应用进程内运行。跨机器连接 Studio 只提供监控，不会把任务分发到其他机器。跨主机故障转移需要额外的基础设施，硬实时运动控制应交给专用控制器。

## NebulaBT 和 BehaviorTree.CPP 如何分工？

应用拥有设备和服务客户端。NebulaBT 决定哪些任务可以运行，BehaviorTree.CPP 决定树内下一步执行哪个节点。

```mermaid
flowchart TD
  app["宿主应用"] --> api["TaskSpec + XML"]
  subgraph rt["NebulaBT Runtime"]
    api --> sched["任务调度与资源仲裁"]
    sched --> tree["BehaviorTree.CPP"]
    sched --> state["任务状态"]
    state --> journal["日志与检查点"]
  end
  tree --> actions["NebulaAction / 适配器"]
  actions --> io["设备与服务"]
  io -->|异步完成| sched
  state --> ui["Studio"]
  state --> handle["TaskHandle"]
```

## 接入已有 C++ 工程

先选一个独立流程，例如只读传感器。保留原驱动，在[现有目标中链接 SDK](docs/tutorials/zh-CN/README.md#install)。

```cmake
find_package(nebulabt CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE nebulabt::nebulabt)
```

1. 用 [NebulaAction](docs/zh-CN/tutorials/actions.md) 封装一次读取，注册 XML 标签。原生异步接口在完成时调用 done，阻塞调用交给[执行器](docs/architecture/EXECUTORS.md)。
2. 先使用默认 Engine。已有游戏或设备主循环时，提交前调用 `setExternalLoop()`，之后由宿主定期 `poll()`。
3. 在 Linux Full 构建中调用 `engine.enableStudio()`，用返回的私有链接核对任务状态。验证取消和超时后再接入下一个流程。

## 如何选择构建档位？

| 档位 | 适合场景 | 默认能力 |
| --- | --- | --- |
| Core | 设备端只执行任务 | 行为树、调度、持久化和适配器 SDK |
| Lite | 从开发机观察设备 | Core 加离线录制与 Linux 本机遥测 |
| Full | 开发与调试，默认档位 | Lite 加内嵌 Studio 页面、CLI 和插件工具 |

[构建与安装](docs/operations/PROFILES.md) · [运行时内存测量](docs/operations/MEMORY.md)

## 性能与资源占用

![计算型任务吞吐、活动任务进程内存和三档静态库体积](docs/performance/overview.svg)

| 选型问题 | 本次实测 |
| --- | --- |
| 同一棵树反复提交，值得预解析吗？ | 四节点树的提交 P50 从 55.6 降到 18.6 µs。模板首次准备另需约 459 µs |
| 增加调度线程有何代价？ | 计算型任务从 1 到 8 个执行单元，吞吐从 14,181 升至 75,128 任务/秒，提交 P99 从 227 升至 714 µs |
| 1,000 个 NPC 能保证每帧 2 ms 吗？ | 三轮测试中每轮都有超预算帧，调度预算不能当作实时保证 |

Linux x86-64、Xeon Platinum 8573C、GCC 14.2、Release。运行时数据取 Full 三轮测试的中位数，静态库体积每档测一次，不含外部依赖。内存指单节点等待任务所在进程的 RSS。[测试方法与复现命令](docs/performance/README.md) · [原始结果](docs/performance/results.json)

## 工程质量与可靠性

[CI 工作流](.github/workflows/ci.yml)覆盖 GCC 11/12、ARM64、嵌入式交叉编译、ASan、UBSan、TSan、ROS 2、HTTP/MQTT 回环、Studio 浏览器操作，以及安装后的 SDK 和教程示例。[查看运行记录](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml)

上线前请用实际设备验证三件事。队列满时上游能否[降低提交速率](docs/architecture/SCHEDULER.md)，任务取消后设备是否已[确认停止](docs/zh-CN/tutorials/async.md)，进程[从检查点恢复](docs/architecture/GROUP_RECOVERY.md)后会不会重复执行外部指令。

## 按目标继续学习

| 我想做什么 | 下一步 |
| --- | --- |
| 从零开始 | [安装 SDK](docs/zh-CN/getting-started/README.md) |
| 注册自己的动作 | [端口与黑板](docs/zh-CN/tutorials/actions.md) |
| 接入设备回调 | [超时与取消](docs/zh-CN/tutorials/async.md) |
| 协调多任务 | [优先级与资源交接](docs/zh-CN/tutorials/scheduling.md) |
| 选择线程模型 | [Engine、执行器和执行池](docs/zh-CN/guides/choose.md) |
| 远程监控 | [Studio 操作手册](docs/zh-CN/studio/README.md) |
| 查询接口 | [C++ API](docs/zh-CN/reference/api.md) |
| 编写行为树 | [XML 节点与端口](docs/zh-CN/reference/nodes.md) |
| 任务卡住了 | [按症状排查](docs/zh-CN/troubleshooting/README.md) |

## 参与开发

从[路线图](ROADMAP.md)和[变更记录](CHANGELOG.md)了解当前进度。遇到调度问题时，请在 [Issue](https://github.com/Super-DDG/NebulaBT/issues) 中附上最小行为树、构建档位、预期结果和实际等待状态。提交代码前请阅读[贡献指南](CONTRIBUTING.md)。

## 许可与致谢

NebulaBT 按 [Apache-2.0](LICENSE) 开源。行为树引擎基于 Davide Faconti 和贡献者开发的 [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP)，随库源码保留其 [MIT 许可](third_party/BehaviorTree.CPP/LICENSE)。
