#pragma once
/// 引擎核心:调度、任务生命周期、journal、检查点宿主、树包路由。

#include "nebulabt/core/engine.hpp"
#include "nebulabt/core/clock.hpp"
#include "nebulabt/core/scheduler.hpp"
#include "task_context.hpp"
#include "nebulabt/nodes/checkpoint.hpp"
#include "nebulabt/nodes/compensable.hpp"
#include "nebulabt/nodes/reactive_guard.hpp"
#include <behaviortree_cpp/bt_factory.h>
#include <array>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

namespace nebulabt {
namespace detail {

/// 黑板快照:键 -> 当前值(排除 @ 框架键;不支持类型导出 null)。
/// 须在调度线程或任务终态后调用(定义于 task.cpp)
nlohmann::json snapshotTreeBlackboard(BT::Tree& tree);


// Writers take EngineCore::mu and one ID shard, then capacity_mu (bounded
// admission only) or TaskContext::wait_mu (completion). Global readers lock
// shards in ascending order and never invoke an engine while holding them.
struct PoolState {
  struct Entry {
    size_t worker;
    std::weak_ptr<TaskContext> context;
  };
  struct Shard {
    std::mutex mu;
    std::unordered_map<std::string, Entry> active;
    size_t rejected = 0;
  };
  static constexpr size_t shard_count = 16;
  std::array<Shard, shard_count> shards;
  Shard& shard(const std::string& id) {
    return shards[std::hash<std::string>{}(id) % shard_count];
  }
  auto lockAll() {
    std::array<std::unique_lock<std::mutex>, shard_count> locks;
    for (size_t i = 0; i < shard_count; ++i)
      locks[i] = std::unique_lock<std::mutex>(shards[i].mu);
    return locks;
  }
  void admitted() {
    const auto n = active.fetch_add(1) + 1;
    auto high = peak.load();
    while (high < n && !peak.compare_exchange_weak(high, n)) {}
  }
  void completed() {
    if (active.fetch_sub(1) == 1) {
      // Pair the last completion with waitIdle's predicate-to-wait transition.
      std::lock_guard<std::mutex> lock(idle_mu);
      idle.notify_all();
    }
  }
  std::mutex capacity_mu;
  std::mutex idle_mu;
  std::condition_variable idle;
  std::atomic<size_t> active{0};
  std::atomic<size_t> peak{0};
  size_t limit = 0;
  bool closed = false;  // Write under all shards, read under any shard.
};

struct EngineCore : std::enable_shared_from_this<EngineCore>, ICheckpointHost,
                    ISagaHost, IGuardHost {
  // 外联析构(诊断见 engine_core.cpp):隐式内联析构 + 本类成员布局
  // 下,销毁路径曾被编译器折叠,部分注册表存储未被释放(ASan 实证)
  ~EngineCore();
  // ---- 树包注册表(M3)----
  struct PackEntry {
    PackManifest manifest;
    std::string dir;  // manifest 所在目录
  };
  struct Canary {
    std::string pack;
    std::string version;
    int percent = 0;
  };

  std::shared_ptr<PoolState> pool;
  size_t worker_index = 0;
  // Approximate routing hint only. Admission always checks the actual maps.
  std::atomic<size_t> routing_load{0};
  BT::BehaviorTreeFactory factory;
  Scheduler scheduler;
  std::atomic<uint64_t> slow_start_ms{0};
  std::atomic<uint64_t> slow_starts{0};
  std::atomic<uint64_t> max_start_ms{0};
  std::shared_ptr<NebulaClock> clock;  // 真实/虚拟时钟(M6);watchdog/活动戳用
  std::mutex mu;
  // 树创建串行化:BT.CPP factory 内部持有共享 XMLParser(bt_factory.cpp
  // 的 _p->parser),并发 createTreeFromText/FromFile 会竞争它——库未
  // 插桩,TSan/ASan 不可见;并发压测实证(Ok 任务偶发 FAILED)
  std::mutex create_mu;
  // Parsers borrow factory and are accessed only under create_mu.
  std::unordered_map<std::string, std::shared_ptr<BT::Parser>> templates;
  enum class TreeSource { Text, File, Prepared };
  std::shared_ptr<BT::Tree> createTree(const std::string& source, TreeSource kind);
  std::set<std::string> registered_actions; // guarded by create_mu
  std::map<std::string, AdapterInfo> adapters; // guarded by create_mu
  std::unordered_map<std::string, std::shared_ptr<TaskContext>> active;
  std::vector<std::shared_ptr<const PackEntry>> packs;  // mu 保护
  Canary canary;                 // mu 保护
  std::shared_ptr<const Engine::StateCallback> state_callback;
  // Invoke the returned observer only after releasing mu and wait_mu.
  using Notification = std::function<void()>;
  Notification transitionLocked(TaskContext& ctx, TaskState next, const std::string& reason);
  void transition(TaskContext& ctx, TaskState next, const std::string& reason);
  Engine::FinishedCallback on_finished;  // mu 保护
  Engine::DurableJournalSink durable_journal_sink;
  std::map<std::string, nlohmann::json> signals;
  std::set<std::string> dirty_signals;
  bool signal_job_pending = false;
  // Protected by mu. Readers never remove another subscriber's records.
  std::deque<Event> history;
  std::map<std::string, StateValue> states;
  uint64_t sequence = 0, dropped = 0, rejected = 0;
  std::string command_prefix;
  bool event_pending = false;
  void registerEvents();
  bool wakeEventReadersLocked();
  void trimEventsLocked();
  bool appendEventLocked(Event event);
  EventRead readLocked(EventCursor& cursor);
  std::optional<std::string> command(std::string topic, nlohmann::json payload);
  std::optional<StateValue> stateLocked(const std::string& key, uint64_t max_age);
  std::map<std::string, std::string> active_pack_versions;
  Engine::JournalSink journal_sink;      // mu 保护
  Engine::LogCallback log = [](LogLevel, const std::string& msg) {
    std::fprintf(stderr, "[nebulabt] %s\n", msg.c_str());
  };

  // ---- watchdog(M4):任务卡死检测 ----
  uint64_t watchdog_ms = 0;     // mu 保护;0 = off
  bool watchdog_halt = false;   // mu 保护
  Engine::WatchdogCallback watchdog_cb;  // mu 保护

  // ---- 资源上限(M4)----
  EngineLimits limits;          // mu 保护

  // ---- Saga 补偿栈(M5)----
  std::unordered_map<std::string,
                     std::vector<std::pair<CompensableNode*, std::string>>>
      saga_stacks;  // mu 保护

  // ---- 资源仲裁(M5)----
  struct Blocker {
    std::string resource;
    std::string task;
    const char* reason;
  };
  using TaskPtr = std::shared_ptr<TaskContext>;
  std::shared_ptr<const SchedulingOptions> policy = std::make_shared<SchedulingOptions>();
  std::set<std::string> quarantined;
  std::map<std::string, TaskPtr> task_resources;
  std::vector<TaskPtr> orderedWaiters(uint64_t now) const;
  std::vector<Blocker> blockersLocked(const TaskContext& ctx) const;
  std::vector<Blocker> conflicts(const TaskContext& ctx,
                                const std::map<std::string, std::string>& claimed) const;
  int64_t effectivePriority(const TaskContext& ctx, uint64_t now) const;
  bool precedes(const TaskContext& a, const TaskContext& b, uint64_t now) const;
  void changePhase(const TaskPtr& ctx);
  void enqueueWaiter(const TaskPtr& ctx);
  // mu protects current leases and the priority/FIFO waiting queue.
  std::map<std::pair<int64_t, uint64_t>, std::shared_ptr<TaskContext>> resource_waiters;
  uint64_t resource_order = 0;
  std::atomic<bool> shutting_down{false};

  // ---- 失败码登记表(M8)----
  std::shared_ptr<FailureCodeTable> failure_codes =
      std::make_shared<FailureCodeTable>();

  // ---- 兜底 tick(P0)----
  /// 树 RUNNING 且无待决事件时的兜底 tick 周期(0 = 关闭);
  /// 由 EngineLimits::fallback_tick_ms 设置。调度线程无锁读,原子避免
  /// 与任意线程 setLimits 的写竞争
  std::atomic<uint64_t> fallback_tick_ms{50};
  /// 节点级任务定时器登记:按 (task_id, timer_id) 排序(登记期间 ctx->pending_wakes
  /// 保持 +1;one-shot 触发即释放,repeat 仅在显式取消时释放)。mu 保护
  std::set<std::pair<std::string, Scheduler::TimerId>> task_timers;

  /// 树 RUNNING 且无在途异步/节点定时器时,排定一次兜底 tick 并(只发一次)
  /// 结构性告警。调度线程调用
  void armFallbackTick(const std::shared_ptr<TaskContext>& ctx);
  /// 登记任务级定时器:包装 job 使 one-shot 触发自动释放计数与登记
  Scheduler::TimerId scheduleTaskTimer(const std::string& task_id,
                                       Scheduler::TimerSpec spec);
  /// 取消任务级定时器并释放计数;未登记的 id(已触发的 one-shot)是 no-op
  void cancelTaskTimer(const std::string& task_id, Scheduler::TimerId id);

  // ---- 跨任务黑板继承(M9)----
  /// 终态任务的黑板快照(order -> {task_id, snapshot}),mu 保护;
  /// 容量 limits.max_retained_blackboards(0 = 不捕获),按完成顺序淘汰
  std::map<uint64_t, std::pair<std::string, nlohmann::json>> retained_blackboards;
  uint64_t retained_order = 0;
  /// 提交前把 inherit_blackboard_from 指向的快照并入 spec.params
  /// (params 同键覆盖继承值)。返回错误串(空 = 成功),inherited_count
  /// 输出实际并入键数(含被覆盖键不计)
  std::string mergeInheritedBlackboard(TaskSpec& spec, size_t* inherited_count);

  /// 启动任务的 watchdog 巡检定时器(interval>0 时)
  void checkWatchdog(const std::shared_ptr<TaskContext>& ctx, uint64_t interval);
  void timeoutTask(const std::shared_ptr<TaskContext>& ctx, uint64_t timeoutMs);

  void logf(LogLevel lv, const std::string& msg);

  // ---- journal ----
  bool appendJournal(const std::shared_ptr<TaskContext>& ctx,
                     const std::string& event, nlohmann::json data, bool requireDurability = false);
  bool publishSignal(const std::string& name, nlohmann::json value);
  void dispatchSignals();
  void flushNodeTrace(const std::shared_ptr<TaskContext>& ctx);
  void advanceCompensation(const std::shared_ptr<TaskContext>& ctx);
  void settleCompensation(const std::shared_ptr<TaskContext>& ctx, BT::NodeStatus status,
                          const std::string& error = {});
  void recordCompensationResult(const std::shared_ptr<TaskContext>& ctx, const std::string& id,
                                BT::NodeStatus status, const std::string& error);
  void haltTaskTree(const std::shared_ptr<TaskContext>& ctx);

  // ---- ICheckpointHost ----
  bool checkpointTryResume(const std::string& task_id,
                           const std::string& cp_id,
                           nlohmann::json* out_snapshot) override;
  void checkpointRecord(const std::string& task_id, const std::string& cp_id,
                        const nlohmann::json& snapshot) override;
  bool restoreCheckpoint(const std::string& taskId, const std::string& id,
                         CheckpointSnapshot& snapshot) override;
  void recordCheckpoint(const std::string& taskId, const std::string& id,
                        const CheckpointSnapshot& snapshot) override;
  void checkpointRestored(const std::string& taskId, const std::string& id,
                          const CheckpointSnapshot& snapshot) override;

  // ---- ISagaHost(M5:补偿栈,mu 保护)----
  void sagaPush(const std::string& task_id, CompensableNode* node,
                const std::string& saga_id) override;
  std::vector<std::pair<CompensableNode*, std::string>> sagaPopAll(
      const std::string& task_id) override;
  void sagaClear(const std::string& task_id) override;

  /// 任务 FAILED 终态前:逆序执行已武装补偿;失败记 COMPENSATION_FAILED
  /// 并继续(不中断其余补偿)。须在调度线程调用(树 tick 线程模型)。
  void runCompensations(const std::shared_ptr<TaskContext>& ctx);

  // ---- IGuardHost(M5)----
  void guardViolated(const std::string& task_id, const std::string& node_name,
                     const std::string& guard_key) override;

  std::shared_ptr<TaskContext> findTask(const std::string& id);
  void recordSubmitted(const std::shared_ptr<TaskContext>& ctx);
  void tickTask(const std::shared_ptr<TaskContext>& ctx);
  void tickTaskIfActive(const std::string& id) {
    if (auto ctx = findTask(id)) tickTask(ctx);
  }
  void requestTick(const std::shared_ptr<TaskContext>& ctx);
  bool requestCancel(const std::shared_ptr<TaskContext>& ctx, const char* reason);
  bool requestPause(const std::shared_ptr<TaskContext>& ctx, bool resume);
  void prepareShutdown();
  std::string reserveTask(const std::shared_ptr<TaskContext>& ctx); // mu held
  void releaseTaskReservation(const std::shared_ptr<TaskContext>& ctx); // mu held
  static std::pair<int64_t, uint64_t> queueKey(const TaskContext& ctx);
  static bool claimsResources(const TaskContext& ctx);
  void dispatchResourceQueue();
  void notifyHandoff(const std::shared_ptr<TaskContext>& ctx);
  bool yieldAt(const std::string& taskId, const std::string& nodeName);
  void onYield(const std::shared_ptr<TaskContext>& ctx);
  void stopTask(const std::shared_ptr<TaskContext>& ctx, TaskState result,
                const std::string& reason);
  void beginPause(const std::shared_ptr<TaskContext>& ctx, const std::string& requestedBy);
  void finishTask(std::shared_ptr<TaskContext> ctx, TaskState st,
                  const std::string& reason);

  // ---- 树包路由(M3)----
  static std::array<int, 3> parseVersion(const std::string& v);
  static bool versionLess(const std::string& a, const std::string& b);
  static uint64_t hashId(const std::string& s);  // FNV-1a:灰度确定性哈希
  // 按 task_type 选 pack 条目:显式版本 > 灰度 > 最高版本
  std::shared_ptr<const PackEntry> resolveTask(const std::string& taskType,
                                               const std::string& packName,
                                               const std::string& explicitVersion,
                                               const std::string& taskId);
};

} // namespace detail
} // namespace nebulabt
