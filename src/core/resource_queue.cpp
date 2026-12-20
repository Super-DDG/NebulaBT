#include "engine_core.hpp"

#include <algorithm>
#include <set>

namespace nebulabt::detail {
std::pair<int64_t, uint64_t> EngineCore::queueKey(const TaskContext& ctx) {
  return std::make_pair(-static_cast<int64_t>(ctx.priority), ctx.admission_order);
}

bool EngineCore::claimsResources(const TaskContext& ctx) {
  return !ctx.finished.load() && (!ctx.cancel_pending.load() || ctx.stop_after_reacquire);
}

namespace {
bool overlaps(const std::vector<std::string>& first,
              const std::vector<std::string>& second) {
  return std::any_of(first.begin(), first.end(), [&](const auto& resource) {
    return std::binary_search(second.begin(), second.end(), resource);
  });
}

} // namespace

std::string EngineCore::reserveTask(const std::shared_ptr<TaskContext>& ctx) {
  // The caller holds mu until the scheduler accepts or the reservation is rolled back.
  ctx->admission_order = ++resource_order;
  if (ctx->resource_policy != ResourcePolicy::Reject && !ctx->resources.empty()) {
    resource_waiters.emplace(queueKey(*ctx), ctx);
    return {};
  }

  for (const auto& [owner, held] : task_resources) {
    for (const auto& resource : ctx->resources) {
      if (std::binary_search(held.begin(), held.end(), resource)) {
        return "resource '" + resource + "' held by task '" + owner + "'";
      }
    }
  }
  for (const auto& [key, waiting] : resource_waiters) {
    if (overlaps(ctx->resources, waiting->resources)) {
      return "resource claimed by queued task '" + waiting->task_id + "'";
    }
  }
  if (!ctx->resources.empty()) task_resources.emplace(ctx->task_id, ctx->resources);
  ctx->runnable.store(true);
  return {};
}

void EngineCore::releaseTaskReservation(const std::shared_ptr<TaskContext>& ctx) {
  resource_waiters.erase(queueKey(*ctx));
  task_resources.erase(ctx->task_id);
  ctx->runnable.store(false);
}

void EngineCore::dispatchResourceQueue() {
  std::vector<std::shared_ptr<TaskContext>> runnable;
  struct Preemption {
    std::shared_ptr<TaskContext> owner;
    std::shared_ptr<TaskContext> requester;
  };
  std::vector<Preemption> pauses;
  {
    std::lock_guard<std::mutex> lock(mu);
    if (shutting_down || resource_waiters.empty()) return;

    // A higher-ranked waiter claims all its resources together. Later tasks
    // may still start if they need a disjoint set.
    std::set<std::string> claimed;
    for (auto it = resource_waiters.begin(); it != resource_waiters.end();) {
      const auto& candidate = it->second;
      if (!claimsResources(*candidate)) {
        ++it;
        continue;
      }
      const bool priorClaim = std::any_of(candidate->resources.begin(), candidate->resources.end(),
                                         [&](const auto& r) { return claimed.count(r) != 0; });
      claimed.insert(candidate->resources.begin(), candidate->resources.end());
      if (priorClaim) {
        ++it;
        continue;
      }

      std::vector<std::shared_ptr<TaskContext>> owners;
      for (const auto& [id, held] : task_resources) {
        if (overlaps(candidate->resources, held)) owners.push_back(active.at(id));
      }

      if (owners.empty()) {
        task_resources.emplace(candidate->task_id, candidate->resources);
        candidate->runnable.store(true);
        runnable.push_back(candidate);
        it = resource_waiters.erase(it);
        continue;
      }

      const bool canPreempt = candidate->resource_policy == ResourcePolicy::Preempt &&
          std::all_of(owners.begin(), owners.end(), [&](const auto& owner) {
            const auto state = owner->state.load();
            return owner->preemptible && owner->priority < candidate->priority &&
                   !owner->cancel_pending.load() && !owner->finished.load() &&
                   (state == TaskState::Running || state == TaskState::Pausing);
          });
      if (canPreempt) {
        for (auto& owner : owners) pauses.push_back({std::move(owner), candidate});
      }
      ++it;
    }
  }

  for (const auto& [owner, requester] : pauses) {
    if (!requester->cancel_pending.load()) beginPause(owner, requester->task_id);
  }
  for (const auto& ctx : runnable) {
    recordSubmitted(ctx);
    appendJournal(ctx, "resources_acquired", {{"resources", ctx->resources}});
    requestTick(ctx);
  }
}

void EngineCore::notifyHandoff(const std::shared_ptr<TaskContext>& ctx) {
  decltype(ctx->handoff_handlers) handlers;
  handlers.swap(ctx->handoff_handlers);
  for (auto& [node, handler] : handlers) {
    try {
      handler();
    } catch (...) {
      logf(LogLevel::Error, "task " + ctx->task_id + " handoff handler threw");
    }
  }
}

void EngineCore::beginPause(const std::shared_ptr<TaskContext>& ctx,
                            const std::string& requestedBy) {
  if (ctx->state.load() != TaskState::Running || ctx->finished.load()) return;
  Notification notify;
  {
    std::lock_guard<std::mutex> lock(mu);
    ctx->requested_by = requestedBy;
    notify = transitionLocked(*ctx, TaskState::Pausing,
                              ctx->manual_pause.load() ? "manual pause" : "preempted");
  }
  if (notify) notify();
  appendJournal(ctx, "handoff_requested", {{"requested_by", requestedBy}});
  notifyHandoff(ctx);
}

bool EngineCore::requestPause(const std::shared_ptr<TaskContext>& ctx, bool resume) {
  const auto state = ctx->state.load();
  if (!ctx->preemptible || ctx->finished.load() || ctx->cancel_pending.load()) return false;
  if (resume ? (state != TaskState::Paused || !ctx->manual_pause.load())
             : (state != TaskState::Running && state != TaskState::Pausing)) return false;
  if (ctx->pause_request_pending.exchange(true)) return true;
  if (scheduler.postInternal([this, ctx, resume] {
        ctx->pause_request_pending.store(false);
        if (ctx->finished.load() || ctx->cancel_pending.load()) return;
        if (resume) {
          {
            std::lock_guard<std::mutex> lock(mu);
            if (shutting_down || ctx->state.load() != TaskState::Paused ||
                !ctx->manual_pause.exchange(false)) return;
            resource_waiters.emplace(queueKey(*ctx), ctx);
          }
          dispatchResourceQueue();
          return;
        }
        const auto current = ctx->state.load();
        if (current == TaskState::Running || current == TaskState::Pausing) {
          ctx->manual_pause.store(true);
          beginPause(ctx, "operator");
        } else if (current == TaskState::Paused && !ctx->runnable.load()) {
          std::lock_guard<std::mutex> lock(mu);
          ctx->manual_pause.store(true);
          resource_waiters.erase(queueKey(*ctx));
        }
      })) return true;
  ctx->pause_request_pending.store(false);
  return false;
}

bool EngineCore::yieldAt(const std::string& taskId, const std::string& nodeName) {
  const auto ctx = findTask(taskId);
  if (!ctx || ctx->finished.load()) return false;
  const auto state = ctx->state.load();
  if (state != TaskState::Pausing && state != TaskState::Stopping) return false;
  ctx->yield_point = nodeName;
  return true;
}

void EngineCore::onYield(const std::shared_ptr<TaskContext>& ctx) {
  const auto state = ctx->state.load();
  appendJournal(ctx, "handoff_acknowledged", {{"yield_point", ctx->yield_point}});
  if (state == TaskState::Stopping) {
    finishTask(ctx, ctx->stop_result, ctx->stop_reason);
    return;
  }

  Notification notify;
  // The tree is suspended exactly at YieldPoint, with all control and blackboard
  // state intact. Only the lease is relinquished.
  {
    std::lock_guard<std::mutex> lock(mu);
    releaseTaskReservation(ctx);
    notify = transitionLocked(*ctx, TaskState::Paused, ctx->state_reason);
    if (!ctx->manual_pause.load()) resource_waiters.emplace(queueKey(*ctx), ctx);
  }
  if (notify) notify();
  appendJournal(ctx, "paused", {{"yield_point", ctx->yield_point}});
  dispatchResourceQueue();
}

void EngineCore::stopTask(const std::shared_ptr<TaskContext>& ctx, TaskState result,
                          const std::string& reason) {
  const auto state = ctx->state.load();
  if (ctx->finished.load() || state == TaskState::Stopping ||
      state == TaskState::Compensating) return;

  // A paused task may have armed compensation while it still owned equipment.
  // If it expires while another task holds that equipment, reacquire before
  // running compensation without resuming the interrupted branch.
  if (state == TaskState::Paused && result == TaskState::Failed &&
      !ctx->runnable.load() && !ctx->resources.empty()) {
    Notification notify;
    {
      std::lock_guard<std::mutex> lock(mu);
      if (saga_stacks.count(ctx->task_id)) {
        ctx->stop_result = result;
        ctx->stop_reason = reason;
        ctx->stop_after_reacquire = true;
        ctx->manual_pause.store(false);
        resource_waiters.emplace(queueKey(*ctx), ctx);
        notify = transitionLocked(*ctx, TaskState::Stopping, reason);
      }
    }
    if (notify) notify();
    if (ctx->stop_after_reacquire) {
      appendJournal(ctx, "stop_requested", {{"reason", reason}, {"result", toString(result)},
                                             {"waiting_for_resources", true}});
      dispatchResourceQueue();
      return;
    }
  }

  if (!ctx->preemptible || !isExecuting(state)) {
    finishTask(ctx, result, reason);
    return;
  }
  ctx->stop_result = result;
  ctx->stop_reason = reason;
  transition(*ctx, TaskState::Stopping, reason);
  appendJournal(ctx, "stop_requested", {{"reason", reason}, {"result", toString(result)}});
  notifyHandoff(ctx);
}

void EngineCore::prepareShutdown() {
  std::vector<std::shared_ptr<TaskContext>> tasks;
  {
    std::lock_guard<std::mutex> lock(mu);
    shutting_down = true;
    for (const auto& [id, ctx] : active) tasks.push_back(ctx);
  }
  scheduler.postInternal([this, tasks = std::move(tasks)] {
    for (const auto& ctx : tasks) {
      try {
        ctx->stop_code = "ENGINE_SHUTDOWN";
        finishTask(ctx, TaskState::Canceled, "engine destroyed");
      } catch (const std::exception& error) {
        logf(LogLevel::Error, "task cleanup failed: " + std::string(error.what()));
      } catch (...) {
        logf(LogLevel::Error, "task cleanup failed");
      }
    }
  });
}

} // namespace nebulabt::detail
