<p align="center"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/nebulabt-dark.svg"><img src="docs/images/nebulabt.svg" width="112" alt="星云树标志"></picture></p>

# NebulaBT · 星云树

**用 C++17 编排机器人、嵌入式 Linux、云服务和游戏中的并发任务。** 用 XML 描述执行顺序，用 C++ 连接设备和服务，再用 Studio 查看任务在等什么。

[English](README.md) · [图文入门](docs/tutorials/zh-CN/README.md) · [示例库](examples/README.md) · [使用手册](docs/USAGE.md) · [文档中心](docs/README.md) · [更新记录](CHANGELOG.md)

[![CI](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml/badge.svg)](https://github.com/Super-DDG/NebulaBT/actions/workflows/ci.yml)

![Studio 在 420 毫秒时显示任务依赖、资源等待链和执行时间线](docs/images/studio.png)

**为什么检测工位迟迟没动？** 看右侧的等待链。Inspect 在等 Pick 占用的相机，Pick 在等 Calibrate 占用的机械臂，而 Calibrate 还在等信号。用[离线演示](docs/tutorials/zh-CN/README.md#studio)可以逐帧追踪这条链，无需连接设备。

## 第一次运行

> M10.8 预览版。下面的命令会直接检出教程对应的分支。

在 Linux 上准备 Git、C++17 编译器、Make 和 CMake 3.21+。以下命令使用仓库内的 BehaviorTree.CPP。

```bash
git clone --branch feature/m10-8-guide https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree inspection nebula -j 4
./build/release/examples/hello_tree/hello_tree
./build/release/inspection
./build/release/tools/nebula studio build/release/demo.html
```

第一个程序打印问候和执行报告。第二个程序让同一份巡检模板运行两次，预期先出现 `first: TASK_TIMEOUT`，再出现 `second: SUCCESS`。最后用浏览器打开生成的 `build/release/demo.html`。

![同一模板的两次执行。第一次等到超时，第二次收到信号后成功](docs/images/inspection.svg)

[看完整巡检代码](examples/inspection.cpp) · [把引擎接入自己的工程](docs/tutorials/zh-CN/README.md#install) · [从另一台机器连接 Studio](studio/README.md)

## 在 C++ 中提交一棵树

安装 SDK 后，把下面的程序保存为 `main.cpp`。提交时先检查句柄，提交成功后再等待执行结果。这两步可以区分 XML 或注册错误与任务执行失败。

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
flowchart TD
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

## 从编辑到故障回放

| 设计行为树 | 定位失败 |
| --- | --- |
| [![编辑器中的节点库、画布和 XML](docs/images/editor.png)](docs/images/editor.png) | [![Dispatch 超时的时间线](docs/images/failure.png)](docs/images/failure.png) |
| 点 **行为树编辑**，从节点库搭树，核对端口后导出 XML。 | 回到 **运行诊断**，点 **跳到失败**，检查 Dispatch 的应答和截止时间。 |

[离线跟练](docs/tutorials/zh-CN/README.md#studio) · [用 SSH 连接远端设备](studio/README.md) · [运行时架构图](docs/DESIGN.md)

## 文档导航

| 目标 | 入口 |
| --- | --- |
| 编写任务 | [节点、端口与黑板](docs/USAGE.md) · [模板复用](docs/TEMPLATES.md) · [事件与状态](docs/EVENTS.md) |
| 排查故障 | [Studio](docs/STUDIO.md) · [生命周期](docs/LIFECYCLE.md) · [实时连接](studio/README.md) |
| 部署选型 | [Core / Lite / Full](docs/PROFILES.md) · [内存](docs/MEMORY.md) · [背压](docs/SCHEDULER.md) · [基准](docs/benchmarks.md) |
| 扩展框架 | [适配器](docs/ADAPTERS.md) · [插件工具](docs/PLUGIN_TOOLS.md) · [架构](ARCHITECTURE.md) · [路线图](ROADMAP.md) |

NebulaBT 按 [Apache-2.0](LICENSE) 开源。行为树引擎基于 Davide Faconti 和贡献者开发的 [BehaviorTree.CPP](https://github.com/BehaviorTree/BehaviorTree.CPP)，随库源码保留其 [MIT 许可](third_party/BehaviorTree.CPP/LICENSE)。
