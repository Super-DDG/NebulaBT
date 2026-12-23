#pragma once

#include "nebulabt/sdk/action.hpp"
#include <atomic>
#include <cstdint>

namespace nebulabt {

enum class Admission { Accepted, Full, Closed };

/// Accepted jobs must execute exactly once, off the scheduler, even during drain.
class Executor {
public:
  using Job = std::function<void()>;
  virtual ~Executor() = default;
  /// Never wait for a worker or queue space. Rejected jobs must not run.
  virtual Admission trySubmit(Job job) = 0;
};

struct ExecutorStats {
  size_t queued = 0;
  size_t running = 0;
  uint64_t accepted = 0;
  uint64_t rejected = 0;
  uint64_t completed = 0;
  uint64_t exceptions = 0;
  bool closed = false;
};

/// Fixed concurrency, bounded FIFO. Capacity counts waiting jobs only.
class ThreadPoolExecutor final : public Executor {
public:
  ThreadPoolExecutor(size_t workers, size_t capacity);
  ~ThreadPoolExecutor() override;
  ThreadPoolExecutor(const ThreadPoolExecutor&) = delete;
  ThreadPoolExecutor& operator=(const ThreadPoolExecutor&) = delete;
  Admission trySubmit(Job job) override;
  /// Reject future jobs. Already accepted jobs drain before destruction returns.
  void close();
  ExecutorStats stats() const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

class CancellationToken {
public:
  bool stopRequested() const noexcept;

private:
  friend class detail::BlockingAction;
  explicit CancellationToken(std::shared_ptr<std::atomic<bool>> flag);
  std::shared_ptr<std::atomic<bool>> flag_;
};

/// Per-activation values. No references into the tree or task blackboard.
struct WorkContext {
  std::string task_id;
  std::string task_type;
  nlohmann::json inputs;
  CancellationToken cancellation;
};

struct WorkResult {
  BT::NodeStatus status = BT::NodeStatus::SUCCESS;
  nlohmann::json outputs = nlohmann::json::object();
};

using BlockingWork = std::function<WorkResult(const WorkContext&)>;

struct SchedulerStats {
  uint64_t max_queue_delay_ms = 0;
  uint64_t max_timer_lateness_ms = 0;
  uint64_t max_action_start_ms = 0;
  uint64_t slow_starts = 0;
  uint64_t current_job_ms = 0;
  /// Counted queue only. Dispatch totals also include internal work.
  uint64_t pending_jobs = 0;
  uint64_t peak_pending_jobs = 0;
  uint64_t pending_timers = 0;
  uint64_t dispatched_jobs = 0;
  uint64_t fired_timers = 0;
  uint64_t rejected_jobs = 0;
};

} // namespace nebulabt
