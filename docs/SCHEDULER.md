# M10.4 · 高并发调度与背压

## 选择提交接口

业务任务继续使用 Engine::submitTemplate，每次提交有独立的任务句柄、校验、资源预留和取消流程。可用 EngineLimits 的 max_active_tasks、max_pending_jobs、max_pending_timers 限制负载。0 表示不限。遇到无效句柄先检查错误原因，容量不足时让上游降速，避免立即重试。

独立使用 Scheduler 的宿主可以批量投递短回调。以下示例可直接编译运行。

```cpp
#include <nebulabt/core/scheduler.hpp>

int main() {
  nebulabt::Scheduler scheduler;
  scheduler.setLimits(256, 128);
  scheduler.start();
  int processed = 0;
  bool accepted = scheduler.postBatch({[&] { ++processed; }, [&] { ++processed; }});
  scheduler.drainAndStop();
  return accepted && processed == 2 ? 0 : 1;
}
```

- 每批只获取一次队列锁。非空批次超过剩余容量、正在排空或已停止时整批拒绝。空批次直接成功。容量下调不会丢弃已入队的作业。
- 同一批次在普通队列中连续排列。定时器可以穿插执行，帧预算可以截断本轮执行。批次没有事务回滚语义。stop 可以丢弃积压作业，要求处理完已接收作业时使用 drainAndStop。
- 调度器保持单线程串行执行，同时存在就绪作业和到期定时器时交替处理。长时间阻塞的回调仍会拖慢调度。批次较大也会延长生产者持锁时间。
- 新作业只在后台执行者可能等待时唤醒。新定时器只在成为最早截止项且执行者可能等待时唤醒。节点定时器按任务 ID 和定时器 ID 排序，任务结束时按范围清理。

## Engine::schedulerStats()

| 字段 | 统计范围 |
| --- | --- |
| pending_jobs / peak_pending_jobs | 当前和历史峰值，计入容量限制的排队作业，不含内部通知和执行中的作业 |
| pending_timers | 当前已登记的定时器，包括周期定时器 |
| dispatched_jobs | 已取出的非定时器作业总数，包括内部通知 |
| fired_timers | 定时器执行次数，重复触发逐次计数 |
| rejected_jobs | 调度层拒绝的普通作业数，任务校验、活动任务上限和单独注册定时器失败不计入 |
| max_queue_delay_ms / max_timer_lateness_ms | 历史最大排队延迟和定时器迟到时间，单位毫秒 |

这些是当前引擎的快照。计算速率时应对相邻快照做差。一次业务任务可能产生多个调度作业。

## 复现

```bash
cmake --preset release
cmake --build --preset release --target nebulabt_scheduler_batch nebulabt_scheduler_bench -j 4
ctest --test-dir build/release -R nebulabt_scheduler_batch --output-on-failure
./build/release/benchmarks/nebulabt_scheduler_bench
```

程序逐行输出 JSON，两个场景均使用四个生产线程。

1. 独立 Scheduler 分别用 post 和 postBatch（每批最多 32 个）累计投递 100,000 个计数回调，计时到排空结束。
2. Engine 通过同一个单节点模板分别累计提交 1,000、10,000、100,000 个任务。每个生产者最多保留 64 个在途句柄。每次提交预留 60 秒超时定时器，成功后取消。关闭日志输出和终态黑板保留。统计每秒成功完成的任务数、提交耗时分位数和队列峰值。

CI 验证任务成功、作业数和超时情况。机器负载会影响速率，不设置跨硬件的固定吞吐量门槛。回调吞吐量不能直接换算为任务吞吐量。多线程创建行为树仍受引擎的工厂锁保护。
