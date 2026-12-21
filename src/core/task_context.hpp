#pragma once
/// 任务运行时上下文(engine 内部)。

#include "nebulabt/core/failure.hpp"
#include "nebulabt/core/journal.hpp"
#include "nebulabt/core/scheduler.hpp"
#include "nebulabt/core/task.hpp"
#include "nebulabt/nodes/checkpoint.hpp"
#include "node_stats.hpp"
#include <behaviortree_cpp/basic_types.h>
#include <behaviortree_cpp/contrib/json.hpp>
#include <atomic>
#include <array>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace BT {
class Tree;
class StatusChangeLogger;
#ifndef NEBULABT_NO_GROOT2
class Groot2Publisher;
#endif
}

namespace nebulabt {
class CompensableNode;

namespace detail {

class BridgeNode;

struct OperationRecord {
  std::string node;
  std::string action;
  std::string key;
  nlohmann::json result;
  bool committed = false;
};
inline bool isExecuting(TaskState state) {
  return state == TaskState::Running ||
         state == TaskState::Pausing || state == TaskState::Stopping ||
         state == TaskState::Compensating;
}

struct TaskContext {
  std::string task_id;
  std::string task_type;
  std::string recovery_id;
  std::string pack_name;    // 来源树包(M3;直接提交 XML 时为空)
  std::string pack_version;
  std::shared_ptr<BT::Tree> tree;
  std::shared_ptr<NodeStatsMap> node_stats = std::make_shared<NodeStatsMap>();
  std::shared_ptr<ActivityStamp> activity =
      std::make_shared<ActivityStamp>(0);  // 最近节点迁移时刻(watchdog)
  std::shared_ptr<BT::StatusChangeLogger> trace;  // 声明在 tree 之后:先于树析构
#ifndef NEBULABT_NO_GROOT2
  std::shared_ptr<BT::Groot2Publisher> groot2;    // M7:实时可视化(可选)
#endif
  std::shared_ptr<FailureLog> failures = std::make_shared<FailureLog>();
  std::atomic<TaskState> state{TaskState::Queued};
  std::function<void(TaskState)> joined;  // One-shot group continuation on the scheduler.
  std::atomic<bool> finished{false};  // Finalization has won, including cleanup.
  std::atomic<bool> wake_pending{false};
  std::atomic<bool> cancel_pending{false};
  std::atomic<bool> runnable{false};
  std::atomic<bool> manual_pause{false};
  std::atomic<bool> pause_request_pending{false};
  std::vector<std::string> resources;  // Sorted, distinct.
  ResourcePolicy resource_policy = ResourcePolicy::Reject;
  int priority = 0;
  bool preemptible = false;
  uint64_t admission_order = 0;
  uint64_t queued_ms = 0;
  uint64_t deadline_at = 0;
  bool delayed = false;
  std::string dedup_key;
  std::vector<ResourceRequest> requests;
  std::map<std::string, std::vector<ResourceRequest>> phases;
  std::string phase;
  std::string next_phase;  // scheduler thread only

  // Owned by the scheduler thread once the task is admitted.
  std::string yield_point;
  std::string stop_reason;
  TaskState stop_result = TaskState::Canceled;
  bool stop_after_reacquire = false;
  std::map<const BridgeNode*, std::function<void()>> handoff_handlers;
  bool from_file = false;
  bool resumed = false;
  bool submission_persisted = false;
  bool trace_nodes = false;
  bool native_polling = false;
  // 跨任务黑板继承(M9):来源任务与并入键数(仅 journal 记录用)
  std::string inherited_from;
  size_t inherited_keys = 0;
  uint64_t journal_sequence = 0;
  uint64_t submitted_ms = 0;
  // Protected by EngineCore::mu. Durations exclude the current open interval.
  uint64_t entered_ms = 0;
  std::array<uint64_t, static_cast<size_t>(TaskState::Compensating) + 1> durations{};
  std::string state_reason;
  std::string requested_by;
  std::string outcome_code;
  std::string stop_code;  // Scheduler only, retained through async compensation.

  uint64_t compensation_timeout_ms = 0;
  std::string compensation_reason;
  bool compensation_step_active = false;
  Scheduler::TimerId compensation_timer = 0;
  Scheduler::TimerId compensation_poll_timer = 0;
  std::vector<std::pair<CompensableNode*, std::string>> compensations;
  // 信号等待登记(WaitForSignal):仅调度线程读写(tick/halt 路径);
  // armFallbackTick 与 dispatchSignals 的无锁读依赖这一不变式
  std::map<const BT::TreeNode*, std::string> signal_waits;
  std::map<const BT::TreeNode*, std::string> event_waits;
  std::map<std::string, OperationRecord> operations;
  bool submitted = false;  // Scheduler thread only.
  std::vector<Scheduler::TimerId> timers;
  std::atomic<bool> watchdog_fired{false};  // 本轮静默期已触发过(M4)
  std::atomic<bool> journal_capped{false};  // journal 触顶已告警(只报一次)
  // 兜底 tick(P0):事件驱动引擎的"无事件 RUNNING"检测
  std::atomic<int> pending_async{0};   // 在途异步激活(Bridge start 返回 RUNNING 后未落地)
  std::atomic<int> pending_wakes{0};   // 节点级定时器(重试延时/守护巡检/LLM 超时)
  std::atomic<bool> fallback_armed{false};   // 已排定兜底 tick(防叠加)
  std::atomic<bool> fallback_warned{false};  // 结构性告警只发一次
  std::mutex wait_mu;
  std::condition_variable wait_cv;

  // journal(M2):任务事件日志 + 已完成检查点的黑板快照
  // 内存上限由 EngineLimits.max_journal_events 控制(默认 1000)
  std::mutex journal_mu;
  std::vector<JournalEvent> journal;
  // 仅含从 resume_journal 种子的检查点(上一轮的完成历史)。
  // 本 run 新完成的检查点只进 journal,不进此 map——否则循环体内
  // 第二次迭代会被 tryResume 误判"已完成"而跳过工作。
  std::map<std::string, CheckpointSnapshot> resume_checkpoints;
};

} // namespace detail
} // namespace nebulabt
