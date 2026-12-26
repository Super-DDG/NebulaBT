# NebulaBT 运行时架构

[English](../en/README.md) · [文档目录](README.md) · [图文教程](../zh-CN/README.md) · [架构决策](adr/)

应用持有设备驱动、服务客户端或游戏对象。Engine 管理任务之间的调度，BehaviorTree.CPP 决定单棵树内的执行顺序。图中的 EngineCore 方框表示同一引擎内的职责划分，每个方框不单独创建线程。

```mermaid
flowchart TD
  app["宿主程序"] -->|XML + TaskSpec| api["Engine"]
  subgraph core["EngineCore"]
    check["校验行为树与端口"] --> queue["资源仲裁"]
    queue -->|准入| drive["调度器"]
    drive -->|推进| tree["BehaviorTree.CPP"]
    tree --> bridge["动作桥接"]
    drive --> state["生命周期与快照"]
    state --> journal["可选日志"]
  end
  api --> check
  bridge --> io["业务动作"]
  io -->|Done| drive
  state --> handle["任务句柄"]
  state --> live["实时会话"]
  live -->|HTTP| studio["Studio"]
  replay["离线记录"] --> studio
```

## 沿一次巡检阅读源码

| 观察点 | 运行时行为 | 对应实现 |
| --- | --- | --- |
| 提交时没有拿到有效句柄 | 检查 XML、注册名和端口，读取 task.error() | [入口](../../src/core/engine.cpp) · [校验](../../src/core/tree_check.cpp) |
| 任务在等相机 | 先检查资源持有者和队列，再判断是否需要调整策略 | [资源队列](../../src/core/resource_queue.cpp) · [调度策略](SCHEDULING.md) |
| 动作返回 RUNNING | 调度器可推进其他任务。异步完成回调或信号可让等待中的任务再次就绪 | [动作桥接](../../src/core/bridge_node.cpp) · [信号](../../src/core/signals.cpp) |
| 截止时间已到 | 查看状态快照和失败原因。调度线程若被业务代码阻塞，超时处理也会延迟 | [调度器](../../src/core/scheduler.cpp) · [阻塞工作](EXECUTORS.md) |
| 进程重启 | 根据已提交的检查点恢复，单独核对设备或服务上的副作用 | [日志](../../src/core/journal_host.cpp) · [恢复边界](GROUP_RECOVERY.md) |

## 部署时如何划分线程与进程

单个 Engine 默认由一个调度线程驱动。游戏或设备主循环可自行调用 poll()。需要多个独立调度线程时，按资源归属划分 [EnginePool](ENGINE_POOL.md)。有先后依赖的任务可用[任务组](TASK_GROUPS.md)表达。

Studio 可以运行在另一台电脑。实时模式经 SSH 转发访问引擎的本地会话，离线模式只读取录制内容。关闭页面不会停止宿主任务。参见[连接步骤](../studio/README.md)。

---

[历史设计草案](../README.md)保留早期取舍。当前功能请查阅[专题参考](README.md)和[更新记录](../../CHANGELOG.md)。
