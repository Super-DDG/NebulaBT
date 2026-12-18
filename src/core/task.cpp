#include "nebulabt/core/task.hpp"

#include "engine_core.hpp"
#include "node_stats.hpp"
#include <behaviortree_cpp/basic_types.h>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace nebulabt {

const char* toString(TaskState s) {
  switch (s) {
    case TaskState::Queued:    return "QUEUED";
    case TaskState::Running:   return "RUNNING";
    case TaskState::Succeeded: return "SUCCEEDED";
    case TaskState::Failed:    return "FAILED";
    case TaskState::Canceled:  return "CANCELED";
    case TaskState::Pausing:   return "PAUSING";
    case TaskState::Paused:    return "PAUSED";
    case TaskState::Stopping:  return "STOPPING";
    case TaskState::Compensating: return "COMPENSATING";
  }
  return "UNKNOWN";
}

// ============================================================================
// TaskHandle
// ============================================================================

TaskHandle::TaskHandle(std::shared_ptr<detail::TaskContext> ctx,
                       std::shared_ptr<detail::EngineCore> core)
  : ctx_(std::move(ctx)), core_(std::move(core)) {}

std::string TaskHandle::taskId() const {
  return ctx_ ? ctx_->task_id : std::string();
}

TaskState TaskHandle::state() const {
  return ctx_ ? ctx_->state.load() : TaskState::Failed;
}

TaskState TaskHandle::wait() {
  if (!ctx_) {
    return TaskState::Failed;
  }
  std::unique_lock<std::mutex> lk(ctx_->wait_mu);
  ctx_->wait_cv.wait(lk, [this] { return isTerminal(ctx_->state.load()); });
  return ctx_->state.load();
}

TaskState TaskHandle::waitFor(std::chrono::milliseconds timeout) const {
  if (!ctx_) {
    return TaskState::Failed;
  }
  // 原子轮询而非 cv.wait_for:语义相同(1ms 粒度),但 GCC 11 TSan 对
  // timed cv wait 建模不全,会把跨线程锁序误报成 double-lock/race
  // (20 行标准库最小复现实证);wait() 无超时版保留 cv 阻塞
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (true) {
    const TaskState s = ctx_->state.load(std::memory_order_acquire);
    if (isTerminal(s) || std::chrono::steady_clock::now() >= deadline) {
      return s;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

bool TaskHandle::cancel() {
  return ctx_ && core_->requestCancel(ctx_, "canceled by request");
}

bool TaskHandle::pause() {
  return ctx_ && core_->requestPause(ctx_, false);
}

bool TaskHandle::resume() {
  return ctx_ && core_->requestPause(ctx_, true);
}

std::vector<FailureRecord> TaskHandle::failures() const {
  if (ctx_ && ctx_->failures) {
    return ctx_->failures->snapshot();
  }
  return {};
}

std::vector<JournalEvent> TaskHandle::journal() const {
  if (!ctx_) {
    return {};
  }
  std::lock_guard<std::mutex> lk(ctx_->journal_mu);
  return ctx_->journal;
}

// 黑板快照(M9):键 -> 当前值,排除 @ 框架键。必须在调度线程或任务终态后
// 调用(与树快照同一约束);不支持的黑板类型经 anyToJson 导出 null
namespace detail {
nlohmann::json snapshotTreeBlackboard(BT::Tree& tree) {
  nlohmann::json bb = nlohmann::json::object();
  auto root = tree.rootBlackboard();
  if (!root) {
    return bb;
  }
  for (const auto key_view : root->getKeys()) {
    const std::string key(key_view);
    // 框架键不对外:任务身份(injectSlots 以普通键注入 task_id/task_type)
    // 与 @ 内部键。绝不能进快照/快照继承——否则下个任务的 task_id 被
    // 覆盖成来源任务的身份
    if (key.empty() || key.front() == '@' || key == "task_id" || key == "task_type") {
      continue;
    }
    if (auto entry = root->getAnyLocked(key)) {
      bb[key] = nebulabt::anyToJson(entry);
    }
  }
  return bb;
}
} // namespace detail

nlohmann::json TaskHandle::explain(bool include_blackboard) const {
  if (!ctx_) {
    return nlohmann::json();
  }
  nlohmann::json j;
  j["task_id"] = ctx_->task_id;
  j["task_type"] = ctx_->task_type;
  if (!ctx_->pack_name.empty()) {
    j["pack"] = ctx_->pack_name;
    j["pack_version"] = ctx_->pack_version;
  }
  j["state"] = toString(ctx_->state.load());
  if (!ctx_->resources.empty()) {
    j["resources"] = ctx_->resources;
    j["holds_resources"] = ctx_->runnable.load();
    j["priority"] = ctx_->priority;
  }

  // 树遍历无锁,与 tick 并发读 BT.CPP 内部状态不安全:
  // 终态后直接遍历;RUNNING 中向调度线程投递快照 job,在 tick 线程
  // 内完成遍历(M7:排障恰好在任务卡住时最需要 explain)
  if (ctx_->tree && ctx_->tree->rootNode()) {
    if (isTerminal(ctx_->state.load())) {
      j["tree"] = detail::explainTreeNode(ctx_->tree->rootNode(), "",
                                          ctx_->node_stats.get());
      if (include_blackboard) {
        j["blackboard"] = detail::snapshotTreeBlackboard(*ctx_->tree);
      }
    } else if (core_) {
      // 快照状态必须共享:explain() 超时返回后 job 仍会(迟到)执行,
      // 栈上引用会悬垂成 UB;job 与等待方经 shared_ptr 安全交接。
      // 等待用原子标志 + 轮询(1ms),不用 condition_variable::wait_for:
      // GCC 11 TSan 对 timed cv 建模不全,会对该模式整链误报
      struct SnapState {
        std::mutex mu;                    // 只保护 snap
        nlohmann::json snap;
        nlohmann::json blackboard = nlohmann::json::object();
        std::atomic<bool> done{false};
      };
      auto ctx = ctx_;
      auto st = std::make_shared<SnapState>();
      if (core_->scheduler.post([ctx, st, include_blackboard] {
            nlohmann::json snap;
            nlohmann::json bb = nlohmann::json::object();
            if (ctx->tree && ctx->tree->rootNode()) {
              snap = detail::explainTreeNode(ctx->tree->rootNode(), "",
                                             ctx->node_stats.get());
              if (include_blackboard) {
                bb = detail::snapshotTreeBlackboard(*ctx->tree);
              }
            }
            {
              std::lock_guard<std::mutex> lk(st->mu);
              st->snap = std::move(snap);
              st->blackboard = std::move(bb);
            }
            st->done.store(true, std::memory_order_release);
          })) {
        // 2s 上限:从调度线程自身调用时 job 无法执行(返回无树快照)
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!st->done.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (st->done.load(std::memory_order_acquire)) {
          std::lock_guard<std::mutex> lk(st->mu);
          j["tree"] = std::move(st->snap);
          if (include_blackboard) {
            j["blackboard"] = std::move(st->blackboard);
          }
        } else {
          j["tree_snapshot"] =
              "unavailable (scheduler busy or called from scheduler thread)";
        }
      } else {
        // 投递被拒(队列满/已停止):立即降级,不再白等 2s
        j["tree_snapshot"] = "unavailable (scheduler queue full or stopped)";
      }
    }
  }

  j["failures"] = failures();
  return j;
}

} // namespace nebulabt
