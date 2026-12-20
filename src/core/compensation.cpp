#include "engine_core.hpp"

#include <exception>

namespace nebulabt::detail {

void EngineCore::sagaPush(const std::string& task_id, CompensableNode* node,
                          const std::string& saga_id) {
  {
    std::lock_guard<std::mutex> lk(mu);
    saga_stacks[task_id].push_back({node, saga_id});
  }
  if (auto ctx = findTask(task_id)) {
    // Release mu before looking up the task and notifying journal observers.
    appendJournal(ctx, "compensation_armed", nlohmann::json{{"id", saga_id}});
  }
}

std::vector<std::pair<CompensableNode*, std::string>>
EngineCore::sagaPopAll(const std::string& task_id) {
  std::lock_guard<std::mutex> lk(mu);
  auto it = saga_stacks.find(task_id);
  if (it == saga_stacks.end()) {
    return {};
  }
  auto out = std::move(it->second);
  saga_stacks.erase(it);
  return out;
}

void EngineCore::sagaClear(const std::string& task_id) {
  std::lock_guard<std::mutex> lk(mu);
  saga_stacks.erase(task_id);
}

void EngineCore::runCompensations(const std::shared_ptr<TaskContext>& ctx) {
  // Run the last armed compensation first.
  const auto entries = sagaPopAll(ctx->task_id);
  for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
    const std::string& id = it->second;
    appendJournal(ctx, "compensation_started", nlohmann::json{{"id", id}});
    BT::NodeStatus st = BT::NodeStatus::FAILURE;
    std::string err;
    try {
      st = it->first->executeCompensation();
    } catch (const std::exception& e) {
      err = e.what();
    }
    recordCompensationResult(ctx, id, st, err);
  }
}

void EngineCore::recordCompensationResult(const std::shared_ptr<TaskContext>& ctx,
                                          const std::string& id, BT::NodeStatus status,
                                          const std::string& error) {
  appendJournal(ctx, "compensation_done",
                {{"id", id}, {"status", std::string(BT::toStr(status))}, {"error", error}});
  if (error.empty() && status == BT::NodeStatus::SUCCESS)
    return;
  FailureRecord failure;
  failure.code = "COMPENSATION_FAILED";
  failure.node = id;
  failure.node_type = "Compensable";
  failure.message =
      error.empty() ? "compensation returned " + std::string(BT::toStr(status)) : error;
  failure.timestamp = nowTimestamp();
  ctx->failures->add(std::move(failure));
  logf(LogLevel::Warn, "task " + ctx->task_id + " compensation '" + id + "' failed");
}

void EngineCore::settleCompensation(const std::shared_ptr<TaskContext>& ctx, BT::NodeStatus status,
                                    const std::string& error) {
  scheduler.cancelTimer(ctx->compensation_timer);
  ctx->compensation_timer = 0;
  ctx->compensation_step_active = false;
  auto [node, id] = std::move(ctx->compensations.back());
  ctx->compensations.pop_back();
  std::string reason = error;
  try {
    node->haltCompensation();
  } catch (...) {
    if (reason.empty())
      reason = "compensation halt threw";
  }
  flushNodeTrace(ctx);
  recordCompensationResult(ctx, id, status, reason);
}

void EngineCore::advanceCompensation(const std::shared_ptr<TaskContext>& ctx) {
  if (shutting_down || ctx->finished.load() || ctx->state.load() != TaskState::Compensating)
    return;
  while (!ctx->compensations.empty()) {
    auto& [node, id] = ctx->compensations.back();
    if (!ctx->compensation_step_active) {
      ctx->compensation_step_active = true;
      appendJournal(ctx, "compensation_started", {{"id", id}});
      ctx->compensation_timer = scheduler.schedule(
          {std::chrono::milliseconds(ctx->compensation_timeout_ms), [this, ctx] {
             if (!ctx->compensation_step_active || ctx->finished.load())
               return;
             settleCompensation(ctx, BT::NodeStatus::FAILURE, "compensation deadline exceeded");
             advanceCompensation(ctx);
           }});
      if (!ctx->compensation_timer) {
        settleCompensation(ctx, BT::NodeStatus::FAILURE, "compensation timer unavailable");
        continue;
      }
    }
    try {
      const auto status = node->tickCompensation();
      flushNodeTrace(ctx);
      if (status == BT::NodeStatus::RUNNING)
        return;
      settleCompensation(ctx, status);
    } catch (const std::exception& error) {
      settleCompensation(ctx, BT::NodeStatus::FAILURE, error.what());
    } catch (...) {
      settleCompensation(ctx, BT::NodeStatus::FAILURE, "compensation threw");
    }
  }
  // Copy the reason before calling finishTask, which publishes the final state.
  const auto reason = ctx->compensation_reason;
  finishTask(ctx, TaskState::Failed, reason);
}

} // namespace nebulabt::detail
