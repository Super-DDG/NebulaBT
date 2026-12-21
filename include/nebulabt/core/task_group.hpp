#pragma once
#include "nebulabt/core/group_store.hpp"
#include "nebulabt/core/task.hpp"
#include <cstddef>
#include <utility>

namespace nebulabt {
namespace detail {
struct GroupRun;
}

enum class GroupFailurePolicy { FailFast, ContinueIndependent };

struct GroupTask {
  std::string name;
  std::string xml;
  std::vector<std::string> depends_on;
  TaskSpec spec;
};

struct TaskGroup {
  std::vector<GroupTask> tasks;
  GroupFailurePolicy failure_policy = GroupFailurePolicy::FailFast;
  /// Counts admitted children, including those queued for resources. Zero removes this cap.
  std::size_t max_parallel = 0;
};

enum class ChildStatus { Pending, Active, Succeeded, Failed, Canceled, Skipped, Rejected };
struct ChildResult {
  std::string name;
  ChildStatus status = ChildStatus::Pending;
  TaskHandle task;
  std::string reason;
  uint64_t attempt = 0;
  bool restored = false;
  std::vector<std::string> depends_on;
};

class TaskGroupHandle {
public:
  TaskGroupHandle() = default;
  explicit operator bool() const { return static_cast<bool>(run_); }
  const std::string& error() const { return error_; }
  TaskState state() const;
  /// Empty unless the runtime could not persist a transition.
  std::string persistenceError() const;
  /// Request cancellation. Terminal status is published only after all admitted children finish.
  bool cancel() const;
  /// Block only on a host thread. Manual engines need a separate scheduler driver.
  TaskState join() const;
  TaskState waitFor(std::chrono::milliseconds timeout) const;
  /// Stable declaration order, including skipped and rejected children.
  std::vector<ChildResult> results() const;

private:
  friend class Engine;
  explicit TaskGroupHandle(std::string error) : error_(std::move(error)) {}
  explicit TaskGroupHandle(std::shared_ptr<detail::GroupRun> run) : run_(std::move(run)) {}
  std::shared_ptr<detail::GroupRun> run_;
  std::string error_;
};
} // namespace nebulabt
