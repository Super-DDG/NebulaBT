#include "engine_core.hpp"

#include <behaviortree_cpp/basic_types.h>
#include <cstdio>
#include <exception>

namespace nebulabt {
namespace detail {

EngineCore::~EngineCore() = default;

void EngineCore::logf(LogLevel lv, const std::string& msg) {
  Engine::LogCallback cb;
  {
    std::lock_guard<std::mutex> lk(mu);
    cb = log;
  }
  // 锁外回调(与 journal_sink/on_finished 同款):logger 内重入
  // Engine API(setLogger/submitTask/…)不死锁
  if (cb) {
    try {
      cb(lv, msg);
    } catch (...) {
      std::fprintf(stderr, "[nebulabt] logger callback threw\n");
    }
  }
}

// ---- journal ----

bool EngineCore::appendJournal(const std::shared_ptr<TaskContext>& ctx,
                               const std::string& event, nlohmann::json data,
                               bool requireDurability) {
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
    if (!persisted) logf(LogLevel::Error, "durable journal write failed for " + event);
  }
  if (requireDurability && !persisted) return false;
  bool capped = false;
  {
    std::lock_guard<std::mutex> lk(ctx->journal_mu);
    if (cap == 0 || ctx->journal.size() < cap) {
      ctx->journal.push_back(e);
    } else {
      capped = true;  // 内存上限:sink 落盘不受影响,丢的只是 explain 视图
    }
  }
  if (capped && !ctx->journal_capped.exchange(true)) {
    // 触顶必须可发现:静默截断会丢检查点事件,恢复时已完成段被重执行
    logf(LogLevel::Warn,
         "task " + ctx->task_id + " in-memory journal capped at " +
             std::to_string(cap) +
             " events (sink still receives all; raise "
             "EngineLimits.max_journal_events if resume matters)");
  }
  if (sink) {
    try {
      sink(e);  // 锁外回调,避免死锁
    } catch (...) {
      logf(LogLevel::Error, "task " + ctx->task_id + " journal sink threw for " + event);
    }
  }
  return persisted;
}

// ---- ICheckpointHost ----

bool EngineCore::checkpointTryResume(const std::string& taskId,
                                     const std::string& id,
                                     nlohmann::json* out) {
  CheckpointSnapshot snapshot;
  if (!restoreCheckpoint(taskId, id, snapshot)) return false;
  checkpointRestored(taskId, id, snapshot);
  *out = std::move(snapshot.values);
  return true;
}

bool EngineCore::restoreCheckpoint(const std::string& taskId, const std::string& id,
                                   CheckpointSnapshot& snapshot) {
  auto ctx = findTask(taskId);
  if (!ctx) return false;
  const auto it = ctx->resume_checkpoints.find(id);
  if (it == ctx->resume_checkpoints.end()) return false;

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
  if (!ctx) return;
  nlohmann::json data{{"id", id}, {"blackboard", snapshot.values}};
  if (!snapshot.types.empty()) data["blackboard_types"] = snapshot.types;
  appendJournal(ctx, "checkpoint", std::move(data));
}

std::shared_ptr<TaskContext> EngineCore::findTask(const std::string& id) {
  std::lock_guard<std::mutex> lk(mu);
  auto it = active.find(id);
  return it != active.end() ? it->second : nullptr;
}

void EngineCore::requestTick(const std::shared_ptr<TaskContext>& ctx) {
  if (!ctx || ctx->finished.load() || ctx->wake_pending.exchange(true)) return;
  auto* self = this;
  if (!scheduler.postInternal([self, ctx] {
        ctx->wake_pending.store(false);
        self->tickTask(ctx);
      })) {
    ctx->wake_pending.store(false);
  }
}

bool EngineCore::requestCancel(const std::shared_ptr<TaskContext>& ctx,
                                const char* reason) {
  const auto state = ctx->state.load();
  if (ctx->finished.load() || state == TaskState::Stopping ||
      state == TaskState::Compensating) return false;
  if (ctx->cancel_pending.exchange(true)) return true;
  auto* self = this;
  if (scheduler.postInternal([self, ctx, reason] {
        self->stopTask(ctx, TaskState::Canceled, reason);
      })) {
    return true;
  }
  ctx->cancel_pending.store(false);
  return false;
}

void EngineCore::recordSubmitted(const std::shared_ptr<TaskContext>& ctx) {
  if (ctx->submitted) return;
  ctx->submitted = true;
  nlohmann::json data{{"task_type", ctx->task_type}, {"pack", ctx->pack_name},
      {"pack_version", ctx->pack_version}, {"recovery_id", ctx->recovery_id},
      {"resumed", ctx->resumed}, {"resources", ctx->resources}, {"priority", ctx->priority}};
  if (!ctx->operations.empty()) {
    auto history = nlohmann::json::array();
    for (const auto& [id, op] : ctx->operations) {
      nlohmann::json record{{"id", id}, {"node", op.node}, {"action", op.action}, {"key", op.key}};
      if (op.committed) record["result"] = op.result;
      history.push_back(std::move(record));
    }
    data["operation_history"] = std::move(history);
  }
  ctx->submission_persisted = appendJournal(ctx, "submitted", std::move(data));
}

void EngineCore::flushNodeTrace(const std::shared_ptr<TaskContext>& ctx) {
  if (!ctx->trace_nodes) return;
  std::vector<nlohmann::json> transitions;
  size_t dropped;
  {
    std::lock_guard<std::mutex> lock(ctx->node_stats->mu);
    transitions.swap(ctx->node_stats->pending_transitions);
    dropped = std::exchange(ctx->node_stats->dropped_transitions, 0);
  }
  for (auto& transition : transitions) appendJournal(ctx, "node_status", std::move(transition));
  if (dropped) appendJournal(ctx, "node_trace_dropped", {{"count", dropped}});
}

void EngineCore::tickTask(const std::shared_ptr<TaskContext>& ctx) {
  if (shutting_down || ctx->finished.load() || !ctx->runnable.load()) return;

  recordSubmitted(ctx);
  if (ctx->state.load() == TaskState::Compensating) {
    advanceCompensation(ctx);
    return;
  }
  if (ctx->stop_after_reacquire) {
    finishTask(ctx, ctx->stop_result, ctx->stop_reason);
    return;
  }
  const auto& id = ctx->task_id;
  const auto previous = ctx->state.load();
  const bool starting = previous == TaskState::Queued || previous == TaskState::Paused;
  if (starting && ctx->cancel_pending.load()) return;
  if (starting) {
    ctx->state.store(TaskState::Running);
    ctx->activity->store(static_cast<int64_t>(clock->nowMs()));
    ctx->watchdog_fired.store(false);
    appendJournal(ctx, previous == TaskState::Queued ? "started" : "resumed",
                  nlohmann::json::object());
  }

  // A YieldPoint can be ticked again after a later lease has been acquired.
  ctx->yield_point.clear();
  BT::NodeStatus status;
  try {
    status = ctx->tree->tickOnce();
    flushNodeTrace(ctx);
  } catch (const std::exception& e) {
    // 结构化记录(此前只进日志):节点构造/校验抛错(如 Compensable
    // 子树数不符)也要可被 explain 检索
    FailureRecord fr;
    fr.code = "TICK_EXCEPTION";
    fr.node = id;
    fr.node_type = "Engine";
    fr.message = e.what();
    fr.timestamp = nowTimestamp();
    ctx->failures->add(std::move(fr));
    logf(LogLevel::Error, "task " + id + " tick exception: " + e.what());
    finishTask(ctx, TaskState::Failed, e.what());
    return;
  }

  if (status == BT::NodeStatus::RUNNING) {
    if (!ctx->yield_point.empty()) {
      onYield(ctx);
      return;
    }
    const auto state = ctx->state.load();
    if (state == TaskState::Pausing || state == TaskState::Stopping) notifyHandoff(ctx);
    if (starting) dispatchResourceQueue();
    armFallbackTick(ctx);
    return;
  }
  if (ctx->state.load() == TaskState::Stopping) {
    finishTask(ctx, ctx->stop_result, ctx->stop_reason);
    return;
  }
  finishTask(ctx,
             status == BT::NodeStatus::SUCCESS ? TaskState::Succeeded
                                               : TaskState::Failed,
             std::string("tree returned ") + BT::toStr(status));
}

void EngineCore::haltTaskTree(const std::shared_ptr<TaskContext>& ctx) {
  try {
    ctx->tree->haltTree();
  } catch (const std::exception& e) {
    logf(LogLevel::Error, "task " + ctx->task_id + " halt failed: " + e.what());
  } catch (...) {
    logf(LogLevel::Error, "task " + ctx->task_id + " halt failed");
  }
  flushNodeTrace(ctx);
}

void EngineCore::armFallbackTick(const std::shared_ptr<TaskContext>& ctx) {
  const uint64_t period = fallback_tick_ms.load();
  if (period == 0) return;
  if (ctx->pending_async.load() != 0 || ctx->pending_wakes.load() != 0) return;
  if (ctx->fallback_armed.exchange(true)) return;
  // 兜底始终武装:混合树(如 Parallel[WaitForSignal, 同步循环])除信号
  // 等待外还有需要推进的 RUNNING 分支,全局短路会让它们静默停摆。
  // 告警仅在"树确实无任何待决事件"时发:
  // - native_polling 树含 BT.CPP 内置定时节点(Delay/Sleep/Timeout),
  //   其内部定时器对本引擎不可见
  // - 信号等待中的树由 publishSignal 唤醒,兜底 tick 只是无害重入
  const bool silent = ctx->native_polling || !ctx->signal_waits.empty();
  if (!scheduler.callLater(std::chrono::milliseconds(period), [this, ctx, silent, period] {
        ctx->fallback_armed.store(false);
        if (shutting_down || ctx->finished.load() || !ctx->runnable.load()) return;
        if (ctx->pending_async.load() != 0 || ctx->pending_wakes.load() != 0) return;
        if (ctx->state.load() != TaskState::Running) return;
        if (!silent && !ctx->fallback_warned.exchange(true)) {
          logf(LogLevel::Warn,
               "task " + ctx->task_id + ": tree RUNNING without pending events; "
               "kept alive by the " + std::to_string(period) +
                   "ms fallback tick (in-tree synchronous loop? prefer ending the "
                   "round with an async action, or submit one task per cycle)");
        }
        tickTask(ctx);
      })) {
    ctx->fallback_armed.store(false);
  }
}

Scheduler::TimerId EngineCore::scheduleTaskTimer(const std::string& task_id,
                                                 Scheduler::TimerSpec spec) {
  const bool repeat = spec.repeat;
  auto job = std::move(spec.job);
  const auto id_holder = std::make_shared<Scheduler::TimerId>(0);
  spec.job = [this, task_id, repeat, job = std::move(job), id_holder] {
    // one-shot:触发即释放登记与计数(repeat 由 cancelTaskTimer 释放)
    if (!repeat) {
      std::lock_guard<std::mutex> lock(mu);
      if (task_timers.erase(*id_holder) != 0) {
        if (const auto it = active.find(task_id); it != active.end()) {
          it->second->pending_wakes.fetch_sub(1);
        }
      }
    }
    job();
  };
  const auto id = scheduler.schedule(std::move(spec));
  if (!id) return 0;
  *id_holder = id;
  std::lock_guard<std::mutex> lock(mu);
  task_timers.emplace(id, task_id);
  if (const auto it = active.find(task_id); it != active.end()) {
    it->second->pending_wakes.fetch_add(1);
  }
  return id;
}

void EngineCore::cancelTaskTimer(const std::string& task_id, Scheduler::TimerId id) {
  if (!id) return;
  std::lock_guard<std::mutex> lock(mu);
  if (task_timers.erase(id) == 0) return;  // 未登记(已触发的 one-shot)
  scheduler.cancelTimer(id);
  if (const auto it = active.find(task_id); it != active.end()) {
    it->second->pending_wakes.fetch_sub(1);
  }
}

std::string EngineCore::mergeInheritedBlackboard(TaskSpec& spec,
                                                 size_t* inherited_count) {
  std::lock_guard<std::mutex> lock(mu);
  if (limits.max_retained_blackboards == 0) {
    return "blackboard inheritance is disabled (max_retained_blackboards = 0)";
  }
  for (const auto& [order, entry] : retained_blackboards) {
    if (entry.first != spec.inherit_blackboard_from) continue;
    size_t merged = 0;
    if (entry.second.is_object()) {
      for (auto it = entry.second.begin(); it != entry.second.end(); ++it) {
        // null = 快照时类型不可导出(anyToJson 兜底),并入会以 dump 的
        // 字符串 "null" 落黑板——跳过,explain 的 null 语义不受影响
        if (!spec.params.contains(it.key()) && !it.value().is_null()) {
          spec.params[it.key()] = it.value();
          ++merged;
        }
      }
    }
    if (inherited_count) *inherited_count = merged;
    return {};
  }
  return "unknown inherit_blackboard_from task '" + spec.inherit_blackboard_from + "'";
}

void EngineCore::finishTask(std::shared_ptr<TaskContext> ctx, TaskState st,
                            const std::string& reason) {
  if (ctx->finished.load()) return;
  const bool compensating = ctx->state.load() == TaskState::Compensating;
  if (st == TaskState::Failed && ctx->compensation_timeout_ms && !compensating && !shutting_down) {
    ctx->compensations = sagaPopAll(ctx->task_id);
    if (!ctx->compensations.empty()) {
      for (const auto id : ctx->timers) scheduler.cancelTimer(id);
      ctx->compensation_reason = reason;
      recordSubmitted(ctx);
      haltTaskTree(ctx);
      ctx->state.store(TaskState::Compensating);
      if (ctx->native_polling) {
        ctx->compensation_poll_timer = scheduler.schedule({std::chrono::milliseconds(5),
            [this, ctx] {
              if (ctx->tree->sleep(std::chrono::milliseconds(0))) advanceCompensation(ctx);
            }, true});
      }
      appendJournal(ctx, "compensation_phase_started", {{"steps", ctx->compensations.size()},
                                                        {"reason", reason}});
      advanceCompensation(ctx);
      return;
    }
  }
  if (ctx->finished.exchange(true)) return;
  for (const auto id : ctx->timers) scheduler.cancelTimer(id);
  // 清理任务级定时器登记(节点 halt 通常已注销;此处兜底防泄漏)
  {
    std::lock_guard<std::mutex> lock(mu);
    for (auto it = task_timers.begin(); it != task_timers.end();) {
      if (it->second == ctx->task_id) {
        scheduler.cancelTimer(it->first);
        it = task_timers.erase(it);
      } else {
        ++it;
      }
    }
  }
  // 跨任务黑板继承(M9):终态捕获黑板快照,供后续任务 inherit 引用。
  // 已终态,直接遍历安全;同 task_id 重提交时淘汰旧快照
  {
    std::lock_guard<std::mutex> lock(mu);
    if (limits.max_retained_blackboards != 0 && ctx->tree) {
      auto snap = snapshotTreeBlackboard(*ctx->tree);
      for (auto it = retained_blackboards.begin(); it != retained_blackboards.end();) {
        if (it->second.first == ctx->task_id) {
          it = retained_blackboards.erase(it);
        } else {
          ++it;
        }
      }
      retained_blackboards.emplace(++retained_order,
                                   std::make_pair(ctx->task_id, std::move(snap)));
      while (retained_blackboards.size() > limits.max_retained_blackboards) {
        retained_blackboards.erase(retained_blackboards.begin());
      }
    }
  }
  scheduler.cancelTimer(ctx->compensation_timer);
  scheduler.cancelTimer(ctx->compensation_poll_timer);
  recordSubmitted(ctx);
  if (ctx->compensation_step_active) {
    settleCompensation(ctx, BT::NodeStatus::FAILURE, "compensation interrupted by engine shutdown");
  }
  haltTaskTree(ctx);
  if (st == TaskState::Failed && !compensating) {
    runCompensations(ctx);
    flushNodeTrace(ctx);
  } else {
    sagaClear(ctx->task_id);
  }

  nlohmann::json outcome{{"state", toString(st)}, {"reason", reason}};
  if (ctx->trace_nodes) {
    auto failures = nlohmann::json::array();
    for (const auto& failure : ctx->failures->snapshot()) {
      failures.push_back({{"code", failure.code}, {"node", failure.node},
                          {"message", failure.message}});
    }
    outcome["failures"] = std::move(failures);
  }
  appendJournal(ctx, "finished", std::move(outcome));
  logf(LogLevel::Info, "task " + ctx->task_id + " " + toString(st) +
                           (reason.empty() ? "" : " (" + reason + ")"));

  {
    std::lock_guard<std::mutex> lk(mu);
    active.erase(ctx->task_id);
    releaseTaskReservation(ctx);
    std::lock_guard<std::mutex> waitLock(ctx->wait_mu);
    ctx->state.store(st);
  }
  ctx->wait_cv.notify_all();
  dispatchResourceQueue();

  Engine::FinishedCallback cb;
  {
    std::lock_guard<std::mutex> lk(mu);
    cb = on_finished;
  }
  if (cb) {
    cb(TaskHandle(ctx, shared_from_this()));
  }
}

// ---- ISagaHost(M5):补偿栈 ----

void EngineCore::sagaPush(const std::string& task_id, CompensableNode* node,
                          const std::string& saga_id) {
  {
    std::lock_guard<std::mutex> lk(mu);
    saga_stacks[task_id].push_back({node, saga_id});
  }
  if (auto ctx = findTask(task_id)) {
    // findTask/sagaPush 均在调度线程(tick 路径)调用,无重入风险
    appendJournal(ctx, "compensation_armed", nlohmann::json{{"id", saga_id}});
  }
}

std::vector<std::pair<CompensableNode*, std::string>> EngineCore::sagaPopAll(
    const std::string& task_id) {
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
  // 武装顺序取出,逆序执行(后完成的先补偿)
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
  appendJournal(ctx, "compensation_done", {{"id", id}, {"status", std::string(BT::toStr(status))},
                                          {"error", error}});
  if (error.empty() && status == BT::NodeStatus::SUCCESS) return;
  FailureRecord failure;
  failure.code = "COMPENSATION_FAILED";
  failure.node = id;
  failure.node_type = "Compensable";
  failure.message = error.empty() ? "compensation returned " + std::string(BT::toStr(status)) : error;
  failure.timestamp = nowTimestamp();
  ctx->failures->add(std::move(failure));
  logf(LogLevel::Warn, "task " + ctx->task_id + " compensation '" + id + "' failed");
}

void EngineCore::settleCompensation(const std::shared_ptr<TaskContext>& ctx,
                                     BT::NodeStatus status, const std::string& error) {
  scheduler.cancelTimer(ctx->compensation_timer);
  ctx->compensation_timer = 0;
  ctx->compensation_step_active = false;
  auto [node, id] = std::move(ctx->compensations.back());
  ctx->compensations.pop_back();
  std::string reason = error;
  try {
    node->haltCompensation();
  } catch (...) {
    if (reason.empty()) reason = "compensation halt threw";
  }
  flushNodeTrace(ctx);
  recordCompensationResult(ctx, id, status, reason);
}

void EngineCore::advanceCompensation(const std::shared_ptr<TaskContext>& ctx) {
  if (shutting_down || ctx->finished.load() || ctx->state.load() != TaskState::Compensating) return;
  while (!ctx->compensations.empty()) {
    auto& [node, id] = ctx->compensations.back();
    if (!ctx->compensation_step_active) {
      ctx->compensation_step_active = true;
      appendJournal(ctx, "compensation_started", {{"id", id}});
      ctx->compensation_timer = scheduler.schedule({
          std::chrono::milliseconds(ctx->compensation_timeout_ms), [this, ctx] {
            if (!ctx->compensation_step_active || ctx->finished.load()) return;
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
      if (status == BT::NodeStatus::RUNNING) return;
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

// ---- IGuardHost(M5)----

void EngineCore::guardViolated(const std::string& task_id,
                               const std::string& node_name,
                               const std::string& guard_key) {
  auto ctx = findTask(task_id);
  if (!ctx) {
    return;
  }
  FailureRecord fr;
  fr.code = "GUARD_VIOLATED";
  fr.node = node_name;
  fr.node_type = "ReactiveGuard";
  fr.message = "guard key '" + guard_key + "' is false or missing";
  fr.timestamp = nowTimestamp();
  ctx->failures->add(std::move(fr));
  appendJournal(ctx, "guard_violated",
                nlohmann::json{{"node", node_name}, {"key", guard_key}});
}

// ---- watchdog(M4):卡死检测 ----
// 巡检定时器周期 = interval;触发条件 = 距最近一次节点状态迁移
// (activity)已静默 >= interval。触发一次后置位 watchdog_fired,
// 直到活动恢复(< interval)重新武装,避免同一静默期反复触发。

void EngineCore::checkWatchdog(const std::shared_ptr<TaskContext>& ctx,
                                uint64_t interval) {
  const auto state = ctx->state.load();
  if ((state != TaskState::Running && state != TaskState::Pausing) || ctx->finished.load()) return;
  const auto lastActivity = static_cast<uint64_t>(ctx->activity->load());
  const auto quiet = clock->nowMs() - lastActivity;
  if (quiet < interval) {
    ctx->watchdog_fired.store(false);
    return;
  }
  if (ctx->watchdog_fired.exchange(true)) return;

  Engine::WatchdogCallback cb;
  bool halt;
  {
    std::lock_guard<std::mutex> lk(mu);
    cb = watchdog_cb;
    halt = watchdog_halt;
  }
  if (cb) {
    try {
      cb(ctx->task_id, quiet);
    } catch (...) {
      logf(LogLevel::Error, "watchdog callback threw");
    }
  }
  const auto why = "no node transition for " + std::to_string(quiet) + " ms";
  logf(LogLevel::Warn, "task " + ctx->task_id + " watchdog: " + why);
  if (halt) {
    FailureRecord fr;
    fr.code = "TASK_WATCHDOG";
    fr.node = "engine";
    fr.node_type = "Engine";
    fr.message = why;
    fr.timestamp = nowTimestamp();
    ctx->failures->add(std::move(fr));
    stopTask(ctx, TaskState::Failed, "task watchdog");
  }
}

void EngineCore::timeoutTask(const std::shared_ptr<TaskContext>& ctx,
                              uint64_t timeoutMs) {
  if (ctx->finished.load() || ctx->state.load() == TaskState::Stopping ||
      ctx->state.load() == TaskState::Compensating) return;
  FailureRecord fr;
  fr.code = "TASK_TIMEOUT";
  fr.node = "engine";
  fr.node_type = "Engine";
  fr.message = "task exceeded " + std::to_string(timeoutMs) + " ms";
  fr.timestamp = nowTimestamp();
  ctx->failures->add(std::move(fr));
  stopTask(ctx, TaskState::Failed, "task timeout");
}

// ---- 树包路由(M3)----

std::array<int, 3> EngineCore::parseVersion(const std::string& v) {
  std::array<int, 3> out{0, 0, 0};
  std::sscanf(v.c_str(), "%d.%d.%d", &out[0], &out[1], &out[2]);
  return out;
}

bool EngineCore::versionLess(const std::string& a, const std::string& b) {
  return parseVersion(a) < parseVersion(b);
}

uint64_t EngineCore::hashId(const std::string& s) {
  uint64_t h = 1469598103934665603ull;
  for (const char c : s) {
    h ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
    h *= 1099511628211ull;
  }
  return h;
}

std::shared_ptr<const EngineCore::PackEntry> EngineCore::resolveTask(
    const std::string& taskType, const std::string& packName,
    const std::string& explicitVersion, const std::string& taskId) {
  std::lock_guard<std::mutex> lk(mu);
  std::shared_ptr<const PackEntry> best;
  std::shared_ptr<const PackEntry> canaryHit;
  for (const auto& p : packs) {
    const auto& manifest = p->manifest;
    if (!manifest.tasks.count(taskType) ||
        (!packName.empty() && manifest.name != packName) ||
        (!explicitVersion.empty() && manifest.version != explicitVersion)) {
      continue;
    }
    if (explicitVersion.empty() && canary.percent > 0 && canary.pack == manifest.name &&
        canary.version == manifest.version &&
        hashId(taskId) % 100 < static_cast<uint64_t>(canary.percent)) {
      canaryHit = p;
    }
    const auto pinned = active_pack_versions.find(manifest.name);
    if (explicitVersion.empty() && pinned != active_pack_versions.end() &&
        pinned->second != manifest.version) continue;
    if (!best || versionLess(best->manifest.version, manifest.version)) best = p;
  }
  return canaryHit ? canaryHit : best;
}

} // namespace detail
} // namespace nebulabt
