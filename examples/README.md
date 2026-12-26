# NebulaBT 示例库 · Examples

[中文手册](../docs/zh-CN/README.md) · [English handbook](../docs/en/README.md)

[图文教程](../docs/tutorials/zh-CN/README.md) · [English](../README.md) · [中文](../README.zh-CN.md)

从仓库根目录执行。默认示例不需要真实机器人、开发板或外部服务。ROS 2 和云端回环有单独的依赖说明。

```bash
cmake --preset release
cmake --build --preset release -j 4
ctest --test-dir build/release -R '^(hello_tree|inspection|shift_handoff|embedded_board|robot_delivery|order_fulfillment|game_npc|adapter_plugin|zero_compile)$' --output-on-failure
```

## 先选一个问题

下面的程序路径相对于 `build/release/`。例如从仓库根目录直接运行 `./build/release/inspection`。

| 目标 | 源码 | 程序 | 观察点 |
| --- | --- | --- | --- |
| 第一个节点 | [Hello tree](hello_tree/main.cpp) | `examples/hello_tree/hello_tree` | user 如何映射到 who，异步价格如何回写 |
| 重现超时 | [Inspection](inspection.cpp) | `inspection` | 虚拟时间推进 50 ms 后失败，下一轮收到信号后成功 |
| 跨线程交接 | [Shift handoff](shift_handoff.cpp) | `shift_handoff` | 编号 P42 从 1 号单元复制到 0 号 |
| 机器人插单 | [Robot delivery](robot_delivery/main.cpp) | `examples/robot_delivery/robot_delivery` | 回充前先交还底盘 |
| 订单补偿 | [Order fulfillment](order_fulfillment/main.cpp) | `examples/order_fulfillment/order_fulfillment` | 下游失败后，已完成步骤如何逆序撤销 |
| 游戏 NPC | [Game NPC](game_npc/main.cpp) | `examples/game_npc/game_npc` | 运行中的条件变化怎样影响决策 |
| 嵌入式主循环 | [Simulated board](embedded_board.cpp) | `embedded_board` | GPIO 输入驱动指示灯，UART 数据转发到 CAN，返回 0 表示校验通过 |
| 复用设备能力 | [Adapter plugin](adapter_plugin.cpp) | `adapter_plugin` | 同一个适配器注册为多个实例 |
| 实时监控 | [Studio host](studio_host.cpp) | `studio_host` | 打开打印的私有地址，观察两个等待事件的任务 |

## 换成自己的业务

- **只改流程**。看 [zero_compile](zero_compile/demo.sh) 如何在运行时加载新树包。用 `ctest --test-dir build/release -R zero_compile -V` 查看演示。新增底层设备能力仍要由宿主提供。
- **接入 ROS 2**。先跑 [Jazzy 回环](../docs/integration/ROS2.md)，再替换[服务客户端和发布端](ros2/main.cpp)。
- **接入云端**。按 [HTTP/MQTT 回环](../docs/integration/CLOUD.md) 准备 libcurl 与测试服务，查看[订单请求和应答](cloud/main.cpp)。
- **接入游戏帧循环**。使用[虚拟时钟和帧预算](../docs/integration/GAME_LOOP.md)，通过[千个 NPC 基准](../benchmarks/bench_game.cpp)观察帧耗时。
- **移植到板端**。先替换[模拟 I/O 回调](../docs/integration/EMBEDDED.md)，再根据是否需要实时诊断选择 [Core 或 Lite](../docs/operations/PROFILES.md)。
