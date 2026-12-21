#include "engine_core.hpp"
#include "group_persistence.hpp"
#include <condition_variable>
#include <deque>
#include <set>
#include <unordered_map>

namespace nebulabt {
namespace detail {
std::string generateTaskId();

struct GroupRun : std::enable_shared_from_this<GroupRun> {
  using Index = std::size_t;
  using S = TaskState;
  using C = ChildStatus;
  struct Node {
    std::vector<Index> successors;
    Index remaining = 0;
    std::string blocker;
    std::shared_ptr<BT::Tree> tree;
  };

  std::shared_ptr<EngineCore> core;
  TaskGroup plan;
  GroupPersistence persistence;
  std::vector<Node> nodes;
  std::deque<Index> ready;
  Index active = 0;
  bool failed = false;
  bool stopping = false;

  // Only the scheduler mutates the graph. Host readers and cancel share this view.
  std::mutex mu;
  std::condition_variable done;
  S state = S::Queued;
  std::vector<ChildResult> results;
  bool canceled = false;

  std::string prepare() {
    const auto count = plan.tasks.size();
    if (!count)
      return "empty task group";
    nodes.resize(count);
    std::unordered_map<std::string, Index> names;
    std::set<std::string> ids;
    for (Index i = 0; i < count; ++i) {
      auto& task = plan.tasks[i];
      if (task.name.empty() || !names.emplace(task.name, i).second)
        return "empty or duplicate group name: " + task.name;
      if (task.spec.task_id.empty())
        task.spec.task_id = generateTaskId();
      if (!ids.insert(task.spec.task_id).second)
        return "duplicate task_id: " + task.spec.task_id;
      results.push_back({task.name, C::Pending, {}, {}});
      results.back().depends_on = task.depends_on;
    }
    std::vector<Index> degrees;
    for (Index i = 0; i < count; ++i) {
      const auto& task = plan.tasks[i];
      std::set<Index> parents;
      for (const auto& key : task.depends_on) {
        auto it = names.find(key);
        if (it == names.end())
          return task.name + ": unknown dependency " + key;
        if (!parents.insert(it->second).second)
          return task.name + ": duplicate dependency " + key;
        nodes[it->second].successors.push_back(i);
      }
      nodes[i].remaining = parents.size();
      degrees.push_back(parents.size());
      if (parents.empty())
        ready.push_back(i);
    }
    // Check a copy so validation cannot consume the live frontier.
    auto frontier = ready;
    Index visited = 0;
    while (!frontier.empty()) {
      auto i = frontier.front();
      frontier.pop_front();
      ++visited;
      for (auto j : nodes[i].successors)
        if (!--degrees[j])
          frontier.push_back(j);
    }
    if (visited != count)
      return "dependency cycle in task group";
    return {};
  }

  // Called with mu held. Skips propagate iteratively, even for long chains.
  void release(Index i, bool success) {
    for (auto j : nodes[i].successors) {
      auto& child = nodes[j];
      if (!success && child.blocker.empty())
        child.blocker = results[i].name;
      if (!--child.remaining)
        ready.push_back(j);
    }
  }

  void restore(const GroupRecovery& options) {
    persistence.initialize(plan, options, results, canceled);
    ready.clear();
    for (Index i = 0; i < results.size(); ++i) {
      const auto status = results[i].status;
      if (status == C::Pending)
        continue;
      const bool success = status == C::Succeeded;
      if (!success)
        failed = true;
      for (auto j : nodes[i].successors) {
        --nodes[j].remaining;
        if (!success)
          nodes[j].blocker = results[i].name;
      }
    }
    for (Index i = 0; i < results.size(); ++i)
      if (results[i].status == C::Pending && nodes[i].remaining == 0)
        ready.push_back(i);
  }

  void finish(Index i, S outcome) {
    std::unique_lock<std::mutex> lock(mu);
    --active;
    auto& r = results[i];
    r.status = outcome == S::Succeeded  ? C::Succeeded
               : outcome == S::Canceled ? C::Canceled
                                        : C::Failed;
    if (outcome != S::Succeeded) {
      r.reason = toString(outcome);
      failed = true;
    }
    persistence.save(results, canceled);
    release(i, outcome == S::Succeeded);
    drive(lock);
  }

  void drive(std::unique_lock<std::mutex>& lock) {
    for (;;) {
      if (core->shutting_down)
        canceled = true;
      if (!persistence.error.empty() || canceled ||
          (failed && plan.failure_policy == GroupFailurePolicy::FailFast)) {
        if (!stopping) {
          stopping = true;
          state = S::Stopping;
          for (auto& r : results) {
            if (r.status == C::Pending) {
              r.status = C::Skipped;
              r.reason = !persistence.error.empty() ? "persistence failure"
                         : canceled                 ? "group canceled"
                                                    : "fail fast";
            } else if (r.status == C::Active)
              r.task.cancel();
          }
        }
        break;
      }
      if (ready.empty() || (plan.max_parallel && active >= plan.max_parallel))
        break;
      auto i = ready.front();
      ready.pop_front();
      auto& r = results[i];
      auto& node = nodes[i];
      if (!node.blocker.empty()) {
        r.status = C::Skipped;
        r.reason = "dependency did not succeed: " + node.blocker;
        release(i, false);
        continue;
      }
      // A crash after this write requires reconciliation, even before first tick.
      ++r.attempt;
      r.status = C::Active;
      if (!persistence.save(results, canceled)) {
        r.status = C::Rejected;
        r.reason = persistence.error;
        continue;
      }
      // Never hold the group mutex across admission (priority hook, logger).
      // A concurrent cancel is observed before admitting another child.
      lock.unlock();
      TaskHandle child;
      try {
        child =
            Engine::submitTree(core, std::move(node.tree), std::move(plan.tasks[i].spec), {}, {},
                               false, [self = shared_from_this(), i](S s) { self->finish(i, s); });
      } catch (const std::exception& e) {
        child = TaskHandle(e.what());
      } catch (...) {
        child = TaskHandle("child admission threw");
      }
      lock.lock();
      if (child) {
        ++active;
        r.task = std::move(child);
        r.status = C::Active;
      } else {
        failed = true;
        r.status = C::Rejected;
        r.reason = child.error();
        persistence.save(results, canceled);
        release(i, false);
      }
    }
    if (!active) {
      persistence.save(results, canceled);
      persistence.session.reset();
      persistence.owner.reset();
      persistence.identity = nullptr;
      state = !persistence.error.empty() ? S::Failed
              : canceled                 ? S::Canceled
              : failed                   ? S::Failed
                                         : S::Succeeded;
      done.notify_all();
      // Destruct unused trees outside the view lock. Keep only the result handles.
      lock.unlock();
      nodes.clear();
      plan.tasks.clear();
      ready.clear();
    }
  }
};
} // namespace detail

TaskGroupHandle Engine::submitGroup(TaskGroup group) {
  return submitGroupImpl(std::move(group), nullptr);
}
TaskGroupHandle Engine::submitGroup(TaskGroup group, GroupRecovery recovery) {
  return submitGroupImpl(std::move(group), &recovery);
}
TaskGroupHandle Engine::submitGroupImpl(TaskGroup group, const GroupRecovery* recovery) {
  if (recovery) {
    for (auto& task : group.tasks)
      if (task.spec.task_id.empty())
        task.spec.task_id = "dag/" + std::to_string(recovery->group_id.size()) + "/" +
                            recovery->group_id + "/" + task.name;
  }
  auto run = std::make_shared<detail::GroupRun>();
  run->core = core_;
  run->plan = std::move(group);
  if (auto error = run->prepare(); !error.empty())
    return TaskGroupHandle(error);
  for (std::size_t i = 0; i < run->nodes.size(); ++i) {
    auto& tree = run->nodes[i].tree;
    const auto& task = run->plan.tasks[i];
    try {
      {
        std::lock_guard<std::mutex> lock(core_->create_mu);
        tree = std::make_shared<BT::Tree>(core_->factory.createTreeFromText(task.xml));
      }
      auto errors = validateTask(*tree, task.spec);
      if (!errors.empty())
        return TaskGroupHandle(task.name + ": " + errors.front());
    } catch (const std::exception& e) {
      return TaskGroupHandle(task.name + ": " + e.what());
    }
  }
  if (recovery) {
    try {
      run->restore(*recovery);
    } catch (const std::exception& e) {
      return TaskGroupHandle(std::string("group recovery: ") + e.what());
    } catch (...) {
      return TaskGroupHandle("group recovery failed");
    }
  }
  if (core_->shutting_down || !core_->scheduler.post([run] {
        std::unique_lock<std::mutex> lock(run->mu);
        if (!run->canceled)
          run->state = TaskState::Running;
        run->drive(lock);
      }))
    return TaskGroupHandle("scheduler queue full or stopped");
  return TaskGroupHandle(std::move(run));
}

TaskState TaskGroupHandle::state() const {
  if (!run_)
    return TaskState::Failed;
  std::lock_guard<std::mutex> lock(run_->mu);
  return run_->state;
}
std::string TaskGroupHandle::persistenceError() const {
  if (!run_)
    return {};
  std::lock_guard<std::mutex> lock(run_->mu);
  return run_->persistence.error;
}
bool TaskGroupHandle::cancel() const {
  if (!run_)
    return false;
  std::lock_guard<std::mutex> lock(run_->mu);
  if (isTerminal(run_->state) || run_->state == TaskState::Stopping)
    return false;
  run_->canceled = true;
  run_->state = TaskState::Stopping;
  run_->persistence.save(run_->results, true);
  for (auto& r : run_->results)
    if (r.status == ChildStatus::Active)
      r.task.cancel();
  return true;
}
TaskState TaskGroupHandle::join() const {
  if (!run_)
    return TaskState::Failed;
  std::unique_lock<std::mutex> lock(run_->mu);
  run_->done.wait(lock, [this] { return isTerminal(run_->state); });
  return run_->state;
}
TaskState TaskGroupHandle::waitFor(std::chrono::milliseconds timeout) const {
  if (!run_)
    return TaskState::Failed;
  std::unique_lock<std::mutex> lock(run_->mu);
  run_->done.wait_for(lock, timeout, [this] { return isTerminal(run_->state); });
  return run_->state;
}
std::vector<ChildResult> TaskGroupHandle::results() const {
  if (!run_)
    return {};
  std::lock_guard<std::mutex> lock(run_->mu);
  return run_->results;
}
} // namespace nebulabt
