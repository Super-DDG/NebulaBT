# M10.5 · 多线程执行池

适合能独立执行的任务，例如不同游戏实体的决策、独立订单的处理。默认 Engine 仍使用一个调度线程。需要虚拟时钟、宿主驱动或确定性帧预算时继续使用单个 Engine。已有的 ThreadPoolExecutor 仍适用于把阻塞动作交给后台线程。

## 快速开始

```cpp
#include <nebulabt/core/engine_pool.hpp>

int main() {
  using namespace nebulabt;
  EnginePool pool(2, [](Engine& e, size_t worker) {
    EngineLimits limits;
    limits.max_active_tasks = 128;
    e.setLimits(limits);
    e.prepareTemplate("work", R"(
      <root BTCPP_format="4">
        <BehaviorTree ID="Main"><AlwaysSuccess/></BehaviorTree>
      </root>)");
  });

  auto a = pool.submitTemplate("work");
  auto b = pool.submitTemplate("work", {}, 1);
  if (!a.task || !b.task) return 1;
  return a.task.wait() == TaskState::Succeeded &&
         b.task.wait() == TaskState::Succeeded ? 0 : 2;
}
```

配置函数按编号在构造线程上依次执行。为每个单元注册相同的动作和模板，保持后台调度模式，不要保存传入的 Engine 引用。配置失败会抛出异常并释放已构造的引擎。每个单元有独立的调度线程、行为树工厂、模板、容量限制和状态。跨单元共享的动作对象、日志输出及业务数据需要自行同步。

## 路由与状态

| 提交条件 | 执行单元 |
| --- | --- |
| resources、requests、resource_phases 或 dedup_key 非空 | 固定为 0，显式指定其他有效单元时拒绝 |
| 其他任务显式指定编号 | 固定到该单元，编号从 0 开始，越界抛出 std::out_of_range |
| 未指定编号且包含 task_id、inherit_blackboard_from 或 resume_journal | 默认 0 |
| 其他提交 | 轮换选择两个候选单元，比较活动任务数和正在创建的任务数之和，同负载时优先第一个 |

- 返回的 RoutedTask 包含 worker 和 task。先检查 task 是否有效，拒绝时读取 task.error()。没有跨单元重试或迁移。固定单元仅约束调度线程，操作系统仍可迁移该线程。
- 显式任务 ID、去重、资源、信号、黑板历史和恢复记录均由各引擎独立管理。相同 ID 在不同单元可以重复。自动分配的父任务可能在非零单元，继承或恢复时须传回原 worker。跨单元的任务没有全局先后顺序。
- 对同一设备的所有操作必须在同一池内一致声明资源。涉及共享资源的任务都在 0 号单元仲裁。独立执行池、其他引擎或未声明的硬件访问不受该仲裁保护。
- activeTaskCount(i) 和 schedulerStats(i) 分别查询某个单元的活动任务和调度指标。负载仅供路由参考，创建和完成并发时可能短暂变化。限额按单元生效。
- 停止生产者后在宿主线程销毁池。需要正常完成的任务先等待终态，析构会取消未完成任务。不要在调度回调中等待同一池的其他任务或销毁池。

## 测试与选型

```bash
cmake --preset release
cmake --build --preset release --target nebulabt_engine_pool nebulabt_engine_pool_bench -j 4
ctest --test-dir build/release -R nebulabt_engine_pool --output-on-failure
./build/release/benchmarks/nebulabt_engine_pool_bench
```

八个生产线程各保留最多 32 个句柄，分别在 1、2、4、8 个执行单元上完成 8,192 个任务。empty 为单个成功节点，integration 为固定 5,000 步数值积分。JSON 记录单元分布、完成吞吐量、提交 P99 和相对单单元的加速比。计时包含生产线程创建和所有任务完成，不含执行池初始化。

单元越多，线程、注册表和模板的内存开销也越大。请在目标 CPU 配额下复测真实任务，优先选择能满足延迟与吞吐要求的最小单元数。
