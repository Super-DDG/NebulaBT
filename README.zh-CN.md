<p align="center"><img src="docs/images/nebulabt.svg" width="112" alt="星云树标志"></p>

# NebulaBT · 星云树

**用 C++17 编排机器人、嵌入式 Linux、云服务和游戏中的并发任务。** 用 XML 描述执行顺序，用 C++ 连接设备和服务，再用 Studio 查看任务在等什么。

[English](README.md) · [图文入门](docs/START_HERE.md) · [示例库](examples/README.md) · [使用手册](docs/USAGE.md) · [更新记录](CHANGELOG.md)

[![CI](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml/badge.svg)](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml)

![Studio 在 420 毫秒时显示任务依赖、资源等待链和执行时间线](docs/images/studio.png)

**为什么检测工位迟迟没动？** 看右侧的等待链。Inspect 在等 Pick 占用的相机，Pick 在等 Calibrate 占用的机械臂，而 Calibrate 还在等信号。用[离线演示](docs/START_HERE.md#studio)可以逐帧追踪这条链，无需连接设备。

## 第一次运行

> 本页对应 M10.8 开发版。若主分支尚无 inspection 示例，请在克隆后执行 `git switch feature/m10-8-guide`。

在 Linux 上准备 Git、C++17 编译器、Make 和 CMake 3.21+。以下命令使用仓库内的 BehaviorTree.CPP。

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree inspection nebula -j 4
./build/release/examples/hello_tree/hello_tree
./build/release/inspection
./build/release/tools/nebula studio build/release/demo.html
```

第一个程序打印问候和执行报告。第二个程序让同一份巡检模板运行两次，预期先出现 `first: TASK_TIMEOUT`，再出现 `second: SUCCESS`。最后用浏览器打开生成的 `build/release/demo.html`。

![同一模板的两次执行。第一次等到超时，第二次收到信号后成功](docs/images/inspection.svg)

[看完整巡检代码](examples/inspection.cpp) · [把引擎接入自己的工程](docs/START_HERE.md#install) · [从另一台机器连接 Studio](studio/README.md)

## 按业务选择示例

| 场景 | 要解决的问题 | 可运行代码 |
| --- | --- | --- |
| 机器人 | 回充插单时，如何先让出底盘？ | [配送与回充](examples/robot_delivery/main.cpp) · [ROS 2](docs/ROS2.md) |
| 嵌入式 | 主循环每轮最多执行多少工作？ | [模拟 GPIO、UART、CAN](examples/embedded_board.cpp) |
| 云端 | 下游失败时，如何逆序撤销已完成的操作？ | [订单补偿](examples/order_fulfillment/main.cpp) · [HTTP 与 MQTT](docs/CLOUD.md) |
| 游戏 | 如何按游戏时间推进 NPC 的决策？ | [NPC](examples/game_npc/main.cpp) · [帧预算](docs/GAME_LOOP.md) |
| 多工位 | 相机和包装机如何交接同一个工件编号？ | [跨执行单元传递快照](examples/shift_handoff.cpp) |

## 一次任务如何运行

```mermaid
flowchart LR
  A["XML 行为树"] --> C["Engine"]
  B["TaskSpec 参数与策略"] --> C
  C --> D["资源仲裁与调度"]
  D --> E["业务动作"]
  E --> F["设备或服务"]
  F -->|回调| D
  C --> G["任务句柄与日志"]
  G --> H["Studio 诊断"]
```

- **一个进程内的多任务**。先用一个 Engine。等待设备时，异步动作返回 RUNNING，完成后通过回调唤醒。[动作与线程模型](docs/EXECUTORS.md)
- **多个任务争用设备**。按资源声明互斥、共享或容量限制。在安全交接点处理抢占。[调度策略](docs/SCHEDULING.md)
- **多个独立任务并行**。用 EnginePool 分配调度线程，或通过任务组表达先后依赖。[执行池](docs/ENGINE_POOL.md) · [任务组](docs/TASK_GROUPS.md)
- **进程重启后恢复**。从已提交的检查点继续。扣款、开阀等外部操作仍需业务端去重或核对结果。[恢复边界](docs/GROUP_RECOVERY.md)

## 文档导航

| 目标 | 入口 |
| --- | --- |
| 编写任务 | [节点、端口与黑板](docs/USAGE.md) · [模板复用](docs/TEMPLATES.md) · [事件与状态](docs/EVENTS.md) |
| 排查故障 | [Studio](docs/STUDIO.md) · [生命周期](docs/LIFECYCLE.md) · [实时连接](studio/README.md) |
| 部署选型 | [Core / Lite / Full](docs/PROFILES.md) · [内存](docs/MEMORY.md) · [背压](docs/SCHEDULER.md) · [基准](docs/benchmarks.md) |
| 扩展框架 | [适配器](docs/ADAPTERS.md) · [插件工具](docs/PLUGIN_TOOLS.md) · [架构](ARCHITECTURE.md) · [路线图](ROADMAP.md) |

NebulaBT 按 [Apache-2.0](LICENSE) 开源。行为树引擎基于 Davide Faconti 和贡献者开发的 [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP)，随库源码保留其 [MIT 许可](third_party/BehaviorTree.CPP/LICENSE)。
