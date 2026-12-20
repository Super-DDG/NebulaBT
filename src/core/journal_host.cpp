#include "engine_core.hpp"

#include <exception>

namespace nebulabt::detail {

bool EngineCore::appendJournal(const std::shared_ptr<TaskContext>& ctx, const std::string& event,
                               nlohmann::json data, bool requireDurability) {
  if (ctx->trace_nodes && event != "node_status" && event != "node_trace_dropped") {
    flushNodeTrace(ctx);
  }
  JournalEvent e;
  e.timestamp = nowTimestamp();
  e.task_id = ctx->task_id;
  e.task_type = ctx->task_type;
  e.event = event;
  e.data = std::move(data);
  e.sequence = ++ctx->journal_sequence;
  e.elapsed_ms = clock->nowMs() - ctx->submitted_ms;
  Engine::JournalSink sink;
  Engine::DurableJournalSink durable;
  size_t cap = 0;
  {
    std::lock_guard<std::mutex> lk(mu);
    sink = journal_sink;
    durable = durable_journal_sink;
    cap = limits.max_journal_events;
  }
  bool persisted = false;
  if (durable) {
    try {
      persisted = durable(e);
    } catch (...) {
      // A sink exception is handled identically to a refused write.
    }
    if (!persisted)
      logf(LogLevel::Error, "durable journal write failed for " + event);
  }
  if (requireDurability && !persisted)
    return false;
  bool capped = false;
  {
    std::lock_guard<std::mutex> lk(ctx->journal_mu);
    if (cap == 0 || ctx->journal.size() < cap) {
      ctx->journal.push_back(e);
    } else {
      capped = true; // Only the in-memory history is bounded here.
    }
  }
  if (capped && !ctx->journal_capped.exchange(true)) {
    // Report truncation because replaying an incomplete history can repeat work.
    logf(LogLevel::Warn, "task " + ctx->task_id + " in-memory journal capped at " +
                             std::to_string(cap) +
                             " events (sink still receives all; raise "
                             "EngineLimits.max_journal_events if resume matters)");
  }
  if (sink) {
    try {
      sink(e); // Allow observers to reenter the engine.
    } catch (...) {
      logf(LogLevel::Error, "task " + ctx->task_id + " journal sink threw for " + event);
    }
  }
  return persisted;
}

// ---- ICheckpointHost ----

bool EngineCore::checkpointTryResume(const std::string& taskId, const std::string& id,
                                     nlohmann::json* out) {
  CheckpointSnapshot snapshot;
  if (!restoreCheckpoint(taskId, id, snapshot))
    return false;
  checkpointRestored(taskId, id, snapshot);
  *out = std::move(snapshot.values);
  return true;
}

bool EngineCore::restoreCheckpoint(const std::string& taskId, const std::string& id,
                                   CheckpointSnapshot& snapshot) {
  auto ctx = findTask(taskId);
  if (!ctx)
    return false;
  const auto it = ctx->resume_checkpoints.find(id);
  if (it == ctx->resume_checkpoints.end())
    return false;

  snapshot = it->second;
  return true;
}

void EngineCore::checkpointRestored(const std::string& taskId, const std::string& id,
                                    const CheckpointSnapshot& snapshot) {
  if (auto ctx = findTask(taskId)) {
    // Re-emit the checkpoint so the next recovery can use this run's journal alone.
    recordCheckpoint(taskId, id, snapshot);
    appendJournal(ctx, "checkpoint_restored", {{"id", id}});
  }
}

void EngineCore::checkpointRecord(const std::string& taskId, const std::string& id,
                                  const nlohmann::json& snapshot) {
  recordCheckpoint(taskId, id, CheckpointSnapshot{snapshot, nlohmann::json::object()});
}

void EngineCore::recordCheckpoint(const std::string& taskId, const std::string& id,
                                  const CheckpointSnapshot& snapshot) {
  auto ctx = findTask(taskId);
  if (!ctx)
    return;
  nlohmann::json data{{"id", id}, {"blackboard", snapshot.values}};
  if (!snapshot.types.empty())
    data["blackboard_types"] = snapshot.types;
  appendJournal(ctx, "checkpoint", std::move(data));
}

} // namespace nebulabt::detail
