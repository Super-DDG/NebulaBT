# 如何选择并发模型

[手册目录](../README.md) · [English](../../en/guides/choose.md)

| 我的需求 | 起点 | 约束 |
| --- | --- | --- |
| 多个任务同时等待设备 | 一个 Engine，多次提交 | 每个引擎只有一个调度器，回调尽快返回 |
| 单棵树里多条分支 | Parallel | 共享树上下文，不能靠它隔离阻塞调用 |
| 多个订单步骤各自有结果 | [TaskGroup](../../architecture/TASK_GROUPS.md) | `max_parallel` 限制已接纳的子任务，资源等待也算在内 |
| 调同步 SDK 会卡住其他任务 | [ThreadPoolExecutor](../../architecture/EXECUTORS.md) | 复制输入，工作线程只返回 WorkResult，不能直接改树 |
| 需要多条独立调度线程 | [EnginePool](../../architecture/ENGINE_POOL.md) | 同一资源指定唯一单元，同一任务要求的资源必须归属同一单元 |
| 宿主已有主循环 | [外部驱动](../../integration/GAME_LOOP.md) | 设置后由宿主定期 poll，按帧控制工作量 |

## 如何隔离一次阻塞读取

打开[阻塞调用示例](../../architecture/EXECUTORS.md)，用它的完整 C++ 代码替换[最小工程](../../tutorials/zh-CN/README.md#install)的 main.cpp。两个工作线程、队列上限 32，读取动作返回 42。将 500 ms 截止时间缩短到 1 ms，预期动作先超时。检查 `stopRequested()` 并限制底层 I/O 时间。超时后工作线程仍可能占用设备，重新分配前必须核实停止。

## 如何限制积压

先设置 `EngineLimits::max_active_tasks` 控制全体活动任务，再用 `SchedulingOptions::max_running` 限制获准运行的任务。两者的 0 都表示不限。前者达到上限时检查提交错误并让上游减速。后者不足时用 Queue 等待。容量资源需先配置上限，不能同时用共享读和容量两种语义解释同一个名字。[背压](../../architecture/SCHEDULER.md) · [资源租约](../../architecture/SCHEDULING.md)

## 如何传递结果

```bash
./build/release/shift_handoff
```

预期 `P42: camera[1] -> packer[0]`。在[源码](../../../examples/shift_handoff.cpp)中找到 `inherit_blackboard_from`。目标收到的是副本，源快照应仍然存在，显式目标参数优先。多进程之间需要业务存储或通信协议。

---

← [从等待链定位到失败帧](../studio/replay.md) · [核心 API 速查](../reference/api.md) →
