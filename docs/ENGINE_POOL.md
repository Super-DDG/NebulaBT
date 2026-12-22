# M10.6 · 多线程执行池与跨单元协同

适合能独立执行的任务，例如不同游戏实体的决策、独立订单的处理。默认 Engine 仍使用一个调度线程。需要虚拟时钟、宿主驱动或确定性帧预算时继续使用单个 Engine。已有的 ThreadPoolExecutor 仍适用于把阻塞动作交给后台线程。

## 快速开始

```cpp
#include <nebulabt/core/engine_pool.hpp>

int main() {
  using namespace nebulabt;
  EnginePoolOptions options;
  options.max_active_tasks = 200;
  options.resource_workers["camera"] = 1;
  EnginePool pool(2, [](Engine& e, size_t worker) {
    EngineLimits limits;
    limits.max_active_tasks = 128;
    e.setLimits(limits);
    e.prepareTemplate("work", R"(
      <root BTCPP_format="4">
        <BehaviorTree ID="Main"><AlwaysSuccess/></BehaviorTree>
      </root>)");
  }, options);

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
| 声明资源或 dedup_key | 按所有资源的固定归属路由，未配置的资源和去重键归 0 号，归属冲突或与指定编号不符时拒绝 |
| 其他任务显式指定编号 | 固定到该单元，编号从 0 开始，越界抛出 std::out_of_range |
| 未指定编号且包含 task_id、inherit_blackboard_from 或 resume_journal | 默认 0 |
| 其他提交 | 轮换选择两个候选单元，比较活动任务数和正在创建的任务数之和，同负载时优先第一个 |

- 返回的 RoutedTask 包含 worker 和 task。先检查 task 是否有效，拒绝时读取 task.error()。没有跨单元重试或迁移。固定单元仅约束调度线程，操作系统仍可迁移该线程。
- **升级注意**，同一池内活动任务 ID 必须唯一，已有任务终态后可复用。之前依赖不同单元同时使用相同 ID 的业务应给 ID 添加设备或租户前缀。重新编译使用 EnginePool 的应用。
- 启动时在 resource_workers 指定资源归属，并在对应单元配置容量。普通资源、类型化请求以及所有阶段的资源都在提交时检查。若机械臂和相机必须由同一个任务使用，请将两者配置到同一单元。不同池或未声明资源的操作不受保护。
- stats() 提供 active、peak、limit、rejected、closed。全局限制与各单元的 EngineLimits 同时生效，0 表示不限制。rejected 仅统计池级活动 ID 冲突、全局容量上限和关闭入口导致的拒绝。activeTaskCount(i) 和 schedulerStats(i) 查询单个执行单元。

## 查询、控制和关闭

findTask(id) 返回可选的 RoutedTask，activeTasks() 返回无序快照。终态任务会移出索引，需留存结果时保留句柄。pauseAll()、resumeAll()、cancelAll() 对调用时的快照发起请求，返回接受请求的任务数。暂停要求 preemptible 和 YieldPoint，实际交接可能稍后发生。

```cpp
using namespace std::chrono_literals;
pool.close();
if (!pool.waitIdle(5s)) {
  pool.cancelAll();
  if (!pool.waitIdle(5s)) {
    // 检查仍在运行的动作和补偿，避免强制终止设备操作。
  }
}
```

close() 幂等且不可逆。已接收任务仍可完成，信号和事件仍可送达。waitIdle 只等待活动任务进入终态，不等待完成回调或生产线程退出。先停止并汇合所有生产线程，再由宿主线程销毁池。析构将取消未完成任务。不要在调度回调里等待池排空或销毁池。

## 跨单元传递数据

```cpp
auto parent = pool.submitTemplate("work", {}, 1);
if (parent.task && parent.task.wait() == TaskState::Succeeded) {
  nebulabt::TaskSpec next;
  next.inherit_blackboard_from = parent.task.taskId();
  auto child = pool.submitTemplate("work", next, 0, parent.worker);
}
```

第四个参数指定快照所在单元，省略时使用目标单元的历史。源单元必须仍保留该快照。继承按值复制可导出的键，显式参数优先，目标任务照常校验 schema。复用 ID 时请确认源单元和所需历史版本。恢复日志仍应交给原单元。

broadcastEvent、broadcastSignal 和 broadcastState 向各单元投递事件、信号和带可选 TTL 的状态，按编号返回布尔结果。各单元独立接受，部分失败时已投递的数据会保留。广播不提供原子提交或全局顺序，重试事件前应处理重复消费。

## Studio 实时监控

在支持 Studio 服务的 Linux Lite 或 Full 构建中，宿主线程可以调用 pool.enableStudio(i) 获取第 i 个单元的独立只读地址。默认自动分配空闲端口，可用第二个参数指定端口。分别打开地址即可同时观察不同单元，调用 pool.disableStudio(i) 单独停止。地址包含会话凭据，避免写入公共日志。当前没有合并多个单元的时间线。

## 测试与选型

```bash
cmake --preset release
cmake --build --preset release --target nebulabt_engine_pool nebulabt_engine_pool_bench -j 4
ctest --test-dir build/release -R nebulabt_engine_pool --output-on-failure
./build/release/benchmarks/nebulabt_engine_pool_bench
```

八个生产线程各保留最多 32 个句柄，分别在 1、2、4、8 个执行单元上完成 8,192 个任务。empty 为单个成功节点，integration 为固定 5,000 步数值积分。JSON 记录单元分布、完成吞吐量、提交 P99 和相对单单元的加速比。计时包含生产线程创建和所有任务完成，不含执行池初始化。

单元越多，线程、注册表和模板的内存开销也越大。请在目标 CPU 配额下复测真实任务，优先选择能满足延迟与吞吐要求的最小单元数。
