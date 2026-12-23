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

[English](README.md) · [快速开始](#quickstart) · [图文教程](docs/tutorials/zh-CN/README.md) · [示例库](examples/README.md) · [开发手册](docs/zh-CN/README.md) · [文档中心](docs/README.md) · [运行时架构](docs/DESIGN.md)

[![CI](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml/badge.svg)](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml)

## 为什么需要 NebulaBT？

**相机没坏，巡检为什么一直不动？** 巡检任务在等相机，持有相机的抓取任务在等机械臂，持有机械臂的校准任务又在等就绪信号。只查看巡检日志，很难发现真正要检查的是 `arm.ready`。

当一段业务代码既要记录“下一步做什么”，又要处理“谁能用设备、等多久、失败后怎么办”时，可以把这些职责拆开。

| 开发中的问题 | 在 NebulaBT 中如何处理 |
| --- | --- |
| 改一次重试顺序，要改好几个回调 | 用行为树组合顺序、回退和重试，复用[任务模板](docs/TEMPLATES.md) |
| 等待网络或传感器时，其他任务也不动了 | 异步动作返回 RUNNING，用[事件](docs/EVENTS.md)唤醒任务，或将阻塞调用交给[执行器](docs/EXECUTORS.md) |
| 回充和配送同时需要底盘 | 声明互斥资源和优先级，在安全交接点[协作式让出资源](docs/SCHEDULING.md) |
| 多个工位有的能并行，有的必须等上一步 | 用[任务组](docs/TASK_GROUPS.md)表达依赖，用[执行池](docs/ENGINE_POOL.md)分配独立调度线程 |
| 执行到一半失败或进程重启 | 为已完成步骤定义补偿，从已提交的[检查点](docs/GROUP_RECOVERY.md)恢复。扣款和设备指令仍需业务端去重或核对结果 |

## 从回调到行为树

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

## 用 Studio 找到阻塞源

打开快速开始生成的离线演示，在 **420 ms** 选中 Inspect。沿右侧等待链找到 Pick 和 Calibrate，再切换到“资源”确认谁持有机械臂。

![Studio 在 420 毫秒时显示任务依赖、资源等待链和执行时间线](docs/images/studio.png)

| 设计行为树 | 定位失败 |
| --- | --- |
| [![编辑器中的节点库、画布和 XML](docs/images/editor.png)](docs/images/editor.png) | [![Dispatch 超时的时间线](docs/images/failure.png)](docs/images/failure.png) |
| 点 **行为树编辑**，从节点库搭树，核对端口后导出 XML。 | 回到 **运行诊断**，点 **跳到失败**，检查 Dispatch 的应答和截止时间。 |

[离线跟练](docs/tutorials/zh-CN/README.md#studio) · [用 SSH 连接远端设备](studio/README.md) · [运行时架构图](docs/DESIGN.md)

在 Linux 的 Full 构建中，调用一次 `std::cout << engine.enableStudio() << std::endl;`，保持引擎运行，打开打印的私有链接即可。默认监听回环地址的 8765 端口。跨机器时，在开发机运行 `python3 studio/start.py` 并使用 SSH 转发。请勿公开会话链接。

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
| 游戏 AI | 玩家靠近时，守卫如何中断巡逻？ | [守卫 NPC](examples/game_npc/main.cpp) 根据条件变化切换行为，结合[帧预算](docs/GAME_LOOP.md)接入游戏循环 |
| AI 辅助决策 | 模型选择交战后，执行条件又改变了怎么办？ | [模拟模型示例 E](examples/game_npc/main.cpp) 用 ReactiveGuard 持续检查条件，条件失效时停止交战 |

**接入真实系统**　[ROS 2 服务与话题](docs/ROS2.md) · [板级 I/O 适配](docs/EMBEDDED.md) · [HTTP 请求与 MQTT 通知](docs/CLOUD.md)。这些接入有各自的依赖和测试环境。

<details>
<summary>如何把这些示例组合成一条出厂测试线？</summary>

下面是基于示例的设计思路。假设供电检测和通信检测可独立执行，但多个工位共用一台测试仪。

1. 用 [TaskGroup](examples/learning/workflow.cpp) 表达前置条件。两项检测都通过后，才允许写入出厂信息。
2. 需要测试仪的步骤声明同一个独占资源，参考[相机队列](examples/learning/queue.cpp)。每次检测使用独立的关联 ID，避免把上一件产品的应答算到下一件。
3. 通信超时时保留失败记录，先核对设备状态再决定是否复测。用 [Studio](docs/zh-CN/studio/replay.md) 区分“还在排队”和“已经发出命令，正在等应答”。

实际项目还需接入仪器驱动、测试报告存储和设备安全互锁。

</details>

<a id="quickstart"></a>

## 第一次运行

在 Linux 上准备 Git、C++17 编译器、Make 和 CMake 3.21+。以下命令使用仓库内的 BehaviorTree.CPP。

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree inspection order_fulfillment nebula -j 4
./build/release/examples/hello_tree/hello_tree
./build/release/inspection
./build/release/examples/order_fulfillment/order_fulfillment
./build/release/tools/nebula studio build/release/demo.html
```

第一个程序打印问候和执行报告。第二个程序让同一份巡检模板运行两次，预期先出现 `first: TASK_TIMEOUT`，再出现 `second: SUCCESS`。第三个程序验证上面的三个订单场景。最后用浏览器打开生成的 `build/release/demo.html`。订单示例中的发货失败和演示中的 Dispatch 超时都是预设场景。

![同一模板的两次执行。第一次等到超时，第二次收到信号后成功](docs/images/inspection.svg)

[看完整巡检代码](examples/inspection.cpp) · [把引擎接入自己的工程](docs/tutorials/zh-CN/README.md#install) · [从另一台机器连接 Studio](studio/README.md)

## 在 C++ 中提交一棵树

安装 SDK 后，把下面的程序保存为 `main.cpp`。提交时先检查句柄，提交成功后再等待执行结果。这两步可以区分 XML 或注册错误与任务执行失败。

<details>
<summary>展开完整 C++ 程序</summary>

```cpp
#include <nebulabt/core/engine.hpp>
#include <iostream>

int main() {
  nebulabt::Engine engine;
  auto task = engine.submitFromText(R"(
    <root BTCPP_format="4">
      <BehaviorTree ID="Main"><AlwaysSuccess/></BehaviorTree>
    </root>)");
  if (!task) {
    std::cerr << task.error() << '\n';
    return 1;
  }
  return task.wait() == nebulabt::TaskState::Succeeded ? 0 : 2;
}
```

[查看完整 CMake 配置](docs/tutorials/zh-CN/README.md#install) · [将示例节点换成自己的动作](examples/hello_tree/main.cpp)

</details>

## NebulaBT 和 BehaviorTree.CPP 如何分工？

BehaviorTree.CPP 根据控制节点决定一棵树下一步执行什么。NebulaBT 管理多棵树的生命周期、资源准入和唤醒。应用负责驱动和业务动作，Studio 可独立连接或离线回放。

```mermaid
flowchart TD
  A["应用提交 XML 和 TaskSpec"] --> B["NebulaBT Engine"]
  B --> C["资源仲裁与调度"]
  C --> D["BehaviorTree.CPP 推进单棵树"]
  D --> E["C++ 业务动作"]
  E -->|异步完成| C
  B --> F["任务状态与等待链"]
  F --> G["应用查询任务句柄"]
  F --> H["Studio 实时诊断"]
```

**适用范围**。单个 Engine 默认使用一个调度线程，也能由游戏或设备主循环调用 `poll()` 推进。云服务可以在进程内编排订单。跨主机派发和故障转移需要额外的分布式基础设施。硬实时运动控制应留在专用控制器中。只有几步同步调用时，普通函数通常更简单。

## 如何选择构建档位？

| 档位 | 适合场景 | 默认能力 |
| --- | --- | --- |
| Core | 设备端只执行任务 | 行为树、调度、持久化和适配器 SDK |
| Lite | 从开发机观察设备 | Core 加离线录制与 Linux 本机遥测 |
| Full | 开发与调试，默认档位 | Lite 加内嵌 Studio 页面、CLI 和插件工具 |

[构建与安装](docs/PROFILES.md) · [运行时内存测量](docs/MEMORY.md)

## 反复提交同一棵树，模板能节省多少时间？

| 提交方式 | 提交返回 P50 | 任务完成 P50 | 任务完成 P99 |
| --- | ---: | ---: | ---: |
| 每次解析 XML | 56.5 µs | 93.8 µs | 516.1 µs |
| 复用已解析模板 | 18.8 µs | 54.4 µs | 359.7 µs |

本次单机测量使用 Linux、Xeon Platinum 8573C、GCC 14.2、Full Release，基于提交 `01da572`。四节点树，两条路径各预热 100 次、采样 5,000 次，每次等任务结束后再提交。时间从发起提交算起，模板的一次性准备耗时约 179 µs，另计。数据只反映这次串行测试，无法推断并发吞吐或实时上界。

[复现模板基准](docs/TEMPLATES.md) · [调度压力测试](docs/SCHEDULER.md) · [执行池基准](docs/ENGINE_POOL.md)

## 文档导航

| 目标 | 入口 |
| --- | --- |
| 编写任务 | [节点、端口与黑板](docs/zh-CN/tutorials/actions.md) · [模板复用](docs/TEMPLATES.md) · [事件与状态](docs/EVENTS.md) |
| 排查故障 | [Studio](docs/STUDIO.md) · [生命周期](docs/LIFECYCLE.md) · [实时连接](studio/README.md) |
| 部署选型 | [Core / Lite / Full](docs/PROFILES.md) · [内存](docs/MEMORY.md) · [背压](docs/SCHEDULER.md) · [基准](docs/benchmarks.md) |
| 扩展框架 | [适配器](docs/ADAPTERS.md) · [插件工具](docs/PLUGIN_TOOLS.md) · [架构](ARCHITECTURE.md) · [路线图](ROADMAP.md) |

## 参与开发

从[路线图](ROADMAP.md)和[变更记录](CHANGELOG.md)了解当前进度。遇到调度问题时，请在 [Issue](https://github.com/Super-DDG/NebulaBT/issues) 中附上最小行为树、构建档位、预期结果和实际等待状态。提交代码前请阅读[贡献指南](CONTRIBUTING.md)。

## 许可与致谢

NebulaBT 按 [Apache-2.0](LICENSE) 开源。行为树引擎基于 Davide Faconti 和贡献者开发的 [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP)，随库源码保留其 [MIT 许可](third_party/BehaviorTree.CPP/LICENSE)。
