#include "engine_core.hpp"

#include <algorithm>
#include <set>
#include <string_view>
#include <utility>

namespace nebulabt::detail {
std::pair<int64_t, uint64_t> EngineCore::queueKey(const TaskContext& ctx) {
  return std::make_pair(-static_cast<int64_t>(ctx.priority), ctx.admission_order);
}

bool EngineCore::claimsResources(const TaskContext& ctx) {
  return !ctx.delayed && !ctx.finished.load() &&
         (!ctx.cancel_pending.load() || ctx.stop_after_reacquire);
}

void EngineCore::enqueueWaiter(const TaskPtr& ctx) {
  ctx->queued_ms = clock->nowMs();
  resource_waiters.emplace(queueKey(*ctx), ctx);
}

std::string EngineCore::reserveTask(const TaskPtr& ctx) {
  // Validate all phases before publishing the first lease.
  if (!ctx->dedup_key.empty()) {
    for (const auto& [id, other] : active)
      if (other->dedup_key == ctx->dedup_key)
        return "duplicate active task: " + id;
  }
  const auto validate = [&](const auto& requests) -> std::string {
    std::set<std::string> names;
    for (const auto& r : requests) {
      if (r.name.empty() || !names.insert(r.name).second)
        return "empty or duplicate resource: " + r.name;
      if (r.mode == ResourceMode::Capacity) {
        const auto it = policy->capacities.find(r.name);
        if (!r.units || it == policy->capacities.end() || r.units > it->second)
          return "invalid resource capacity: " + r.name;
      } else if (r.units != 1 ||
                 (r.mode != ResourceMode::Shared && r.mode != ResourceMode::Exclusive)) {
        return "invalid resource mode or units: " + r.name;
      }
    }
    return {};
  };
  if (auto err = validate(ctx->requests); !err.empty())
    return err;
  for (const auto& [name, requests] : ctx->phases) {
    if (name.empty())
      return "phase name cannot be empty";
    if (auto err = validate(requests); !err.empty())
      return err;
  }
  ctx->resources.clear();
  for (const auto& r : ctx->requests)
    ctx->resources.push_back(r.name);
  std::sort(ctx->resources.begin(), ctx->resources.end());
  ctx->admission_order = ++resource_order;
  ctx->queued_ms = clock->nowMs();
  if (ctx->resource_policy != ResourcePolicy::Reject &&
      (!ctx->resources.empty() || policy->max_running || ctx->delayed)) {
    enqueueWaiter(ctx);
    return {};
  }
  if (!ctx->resources.empty() || policy->max_running) {
    std::map<std::string, std::string> claimed;
    for (const auto& entry : resource_waiters) {
      const auto& waiting = *entry.second;
      if (!claimsResources(waiting))
        continue;
      // A Reject submission must not displace an eligible queued job at the last slot.
      if (policy->max_running && task_resources.size() + 1 >= policy->max_running &&
          conflicts(waiting, claimed).empty())
        return "concurrency queue has prior waiters";
      if (policy->reservation == ReservationMode::Strict)
        for (const auto& name : waiting.resources)
          claimed.emplace(name, waiting.task_id);
    }
    const auto blocked = conflicts(*ctx, claimed);
    if (!blocked.empty()) {
      const auto& b = blocked.front();
      return "resource '" + b.resource + "' unavailable: " + b.reason + " " + b.task;
    }
    task_resources.emplace(ctx->task_id, ctx);
  }
  ctx->runnable.store(true);
  return {};
}

void EngineCore::releaseTaskReservation(const TaskPtr& ctx) {
  resource_waiters.erase(queueKey(*ctx));
  task_resources.erase(ctx->task_id);
  ctx->runnable.store(false);
}

void EngineCore::dispatchResourceQueue() {
  std::vector<TaskPtr> runnable;
  std::vector<std::pair<TaskPtr, TaskPtr>> pauses;
  {
    std::lock_guard<std::mutex> lock(mu);
    if (shutting_down || resource_waiters.empty())
      return;
    const auto now = clock->nowMs();
    std::map<std::string, std::string> claimed;
    for (const auto& candidate : orderedWaiters(now)) {
      auto blocked = conflicts(*candidate, claimed);
      if (blocked.empty()) {
        task_resources.emplace(candidate->task_id, candidate);
        candidate->runnable.store(true);
        runnable.push_back(candidate);
        resource_waiters.erase(queueKey(*candidate));
        continue;
      }
      if (policy->reservation == ReservationMode::Strict)
        for (const auto& name : candidate->resources)
          claimed.emplace(name, candidate->task_id);
      if (candidate->resource_policy != ResourcePolicy::Preempt)
        continue;
      // Never interrupt an unrelated task to free a quota slot. A blocked
      // reservation or quarantine also rules out partial preemption.
      std::set<std::string> owners;
      bool possible = true;
      for (const auto& b : blocked) {
        if (b.resource.empty())
          continue;
        if (std::string_view(b.reason) != "RESOURCE_HELD") {
          possible = false;
          break;
        }
        const auto& owner = *task_resources.at(b.task);
        const auto state = owner.state.load();
        if (!owner.preemptible || owner.priority >= candidate->priority ||
            !precedes(*candidate, owner, now) || owner.cancel_pending.load() ||
            owner.finished.load() || (state != TaskState::Running && state != TaskState::Pausing)) {
          possible = false;
          break;
        }
        owners.insert(b.task);
      }
      if (possible)
        for (const auto& id : owners)
          pauses.emplace_back(task_resources.at(id), candidate);
    }
  }
  for (const auto& [owner, requester] : pauses)
    if (!requester->cancel_pending.load())
      beginPause(owner, requester->task_id);
  for (const auto& ctx : runnable) {
    recordSubmitted(ctx);
    appendJournal(ctx, "resources_acquired", {{"resources", ctx->resources}});
    requestTick(ctx);
  }
}

void EngineCore::changePhase(const TaskPtr& ctx) {
  // A phase boundary is a safe point. Never wait for a new set while holding the old one.
  const auto state = ctx->state.load();
  if (state == TaskState::Stopping) {
    finishTask(ctx, ctx->stop_result, ctx->stop_reason);
    return;
  }
  Notification notify;
  {
    std::lock_guard<std::mutex> lock(mu);
    releaseTaskReservation(ctx);
    ctx->phase = std::exchange(ctx->next_phase, {});
    ctx->requests = ctx->phases.at(ctx->phase);
    ctx->resources.clear();
    for (const auto& r : ctx->requests)
      ctx->resources.push_back(r.name);
    std::sort(ctx->resources.begin(), ctx->resources.end());
    ctx->admission_order = ++resource_order;
    const bool pausing = state == TaskState::Pausing;
    notify =
        transitionLocked(*ctx, pausing ? TaskState::Paused : TaskState::Queued, "resource phase");
    if (!ctx->manual_pause.load())
      enqueueWaiter(ctx);
  }
  if (notify)
    notify();
  appendJournal(ctx, "resource_phase", {{"phase", ctx->phase}, {"resources", ctx->resources}});
  dispatchResourceQueue();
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
  if (ctx->state.load() != TaskState::Running || ctx->finished.load())
    return;
  Notification notify;
  {
    std::lock_guard<std::mutex> lock(mu);
    ctx->requested_by = requestedBy;
    notify = transitionLocked(*ctx, TaskState::Pausing,
                              ctx->manual_pause.load() ? "manual pause" : "preempted");
  }
  if (notify)
    notify();
  appendJournal(ctx, "handoff_requested", {{"requested_by", requestedBy}});
  notifyHandoff(ctx);
}

bool EngineCore::requestPause(const std::shared_ptr<TaskContext>& ctx, bool resume) {
  const auto state = ctx->state.load();
  if (!ctx->preemptible || ctx->finished.load() || ctx->cancel_pending.load())
    return false;
  if (resume ? (state != TaskState::Paused || !ctx->manual_pause.load())
             : (state != TaskState::Running && state != TaskState::Pausing))
    return false;
  if (ctx->pause_request_pending.exchange(true))
    return true;
  if (scheduler.postInternal([this, ctx, resume] {
        ctx->pause_request_pending.store(false);
        if (ctx->finished.load() || ctx->cancel_pending.load())
          return;
        if (resume) {
          {
            std::lock_guard<std::mutex> lock(mu);
            if (shutting_down || ctx->state.load() != TaskState::Paused ||
                !ctx->manual_pause.exchange(false))
              return;
            enqueueWaiter(ctx);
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
      }))
    return true;
  ctx->pause_request_pending.store(false);
  return false;
}

bool EngineCore::yieldAt(const std::string& taskId, const std::string& nodeName) {
  const auto ctx = findTask(taskId);
  if (!ctx || ctx->finished.load())
    return false;
  const auto state = ctx->state.load();
  if (state != TaskState::Pausing && state != TaskState::Stopping)
    return false;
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
    if (!ctx->manual_pause.load())
      enqueueWaiter(ctx);
  }
  if (notify)
    notify();
  appendJournal(ctx, "paused", {{"yield_point", ctx->yield_point}});
  dispatchResourceQueue();
}

void EngineCore::stopTask(const std::shared_ptr<TaskContext>& ctx, TaskState result,
                          const std::string& reason) {
  const auto state = ctx->state.load();
  if (ctx->finished.load() || state == TaskState::Stopping || state == TaskState::Compensating)
    return;

  // A paused task may have armed compensation while it still owned equipment.
  // If it expires while another task holds that equipment, reacquire before
  // running compensation without resuming the interrupted branch.
  if (state == TaskState::Paused && result == TaskState::Failed && !ctx->runnable.load() &&
      (!ctx->resources.empty() || policy->max_running)) {
    Notification notify;
    {
      std::lock_guard<std::mutex> lock(mu);
      if (saga_stacks.count(ctx->task_id)) {
        ctx->stop_result = result;
        ctx->stop_reason = reason;
        ctx->stop_after_reacquire = true;
        ctx->manual_pause.store(false);
        enqueueWaiter(ctx);
        notify = transitionLocked(*ctx, TaskState::Stopping, reason);
      }
    }
    if (notify)
      notify();
    if (ctx->stop_after_reacquire) {
      appendJournal(
          ctx, "stop_requested",
          {{"reason", reason}, {"result", toString(result)}, {"waiting_for_resources", true}});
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
    for (const auto& [id, ctx] : active)
      tasks.push_back(ctx);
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
