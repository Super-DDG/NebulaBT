#include "engine_core.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace nebulabt {
namespace {
using S = TaskState;
using Json = nlohmann::json;

bool allowed(S from, S to) {
  if (isTerminal(from) || from == to)
    return false;
  if (to == S::Canceled || to == S::Failed)
    return true;
  switch (from) {
  case S::Queued:
    return to == S::Running;
  case S::Running:
    return to == S::Pausing || to == S::Stopping || to == S::Succeeded || to == S::Compensating;
  case S::Pausing:
    return to == S::Paused || to == S::Stopping || to == S::Succeeded || to == S::Compensating;
  case S::Paused:
    return to == S::Running || to == S::Stopping || to == S::Compensating;
  case S::Stopping:
    return to == S::Compensating;
  default:
    return false;
  }
}

struct Blocker {
  std::string resource;
  std::string task;
  const char* reason;
};

// Match dispatchResourceQueue: even a blocked earlier waiter claims its whole set.
// Report the first claim on each resource so clients can follow direct dependencies.
std::vector<Blocker> blockersLocked(const detail::EngineCore& core,
                                    const detail::TaskContext& ctx) {
  std::vector<Blocker> result;
  auto self = core.resource_waiters.find(core.queueKey(ctx));
  if (self == core.resource_waiters.end() || self->second.get() != &ctx)
    return result;
  for (const auto& resource : ctx.resources) {
    bool claimed = false;
    for (auto it = core.resource_waiters.begin(); it != self; ++it) {
      const auto& prior = *it->second;
      if (!core.claimsResources(prior))
        continue;
      if (std::binary_search(prior.resources.begin(), prior.resources.end(), resource)) {
        result.push_back({resource, prior.task_id, "RESOURCE_RESERVED"});
        claimed = true;
        break;
      }
    }
    if (claimed)
      continue;
    for (const auto& [id, held] : core.task_resources) {
      if (std::binary_search(held.begin(), held.end(), resource)) {
        result.push_back({resource, id, "RESOURCE_HELD"});
        break;
      }
    }
  }
  return result;
}
} // namespace

namespace detail {
EngineCore::Notification EngineCore::transitionLocked(TaskContext& ctx, S next,
                                                      const std::string& reason) {
  const auto previous = ctx.state.load();
  if (!allowed(previous, next)) {
    throw std::logic_error(std::string("Illegal task transition ") + toString(previous) + " -> " +
                           toString(next));
  }
  const auto now = clock->nowMs();
  ctx.durations[static_cast<size_t>(previous)] += now - ctx.entered_ms;
  ctx.entered_ms = now;
  ctx.state_reason = reason;
  if (next != S::Pausing && next != S::Paused)
    ctx.requested_by.clear();
  if (isTerminal(next)) {
    if (next == S::Succeeded)
      ctx.outcome_code = "SUCCESS";
    else if (next == S::Canceled)
      ctx.outcome_code =
          ctx.stop_code == "ENGINE_SHUTDOWN" ? "ENGINE_SHUTDOWN" : "CANCEL_REQUESTED";
    else
      ctx.outcome_code = ctx.stop_code.empty() ? "TREE_FAILURE" : ctx.stop_code;
  }
  ctx.state.store(next);
  if (!state_callback)
    return {};
  TaskTransition edge{ctx.task_id, previous, next, now - ctx.submitted_ms, reason};
  return [this, cb = state_callback, edge = std::move(edge)] {
    try {
      (*cb)(edge);
    } catch (...) {
      logf(LogLevel::Error, "state observer threw for " + edge.task_id);
    }
  };
}

void EngineCore::transition(TaskContext& ctx, S next, const std::string& reason) {
  Notification notify;
  {
    std::lock_guard<std::mutex> lock(mu);
    notify = transitionLocked(ctx, next, reason);
  }
  if (notify)
    notify();
}
} // namespace detail

Json TaskHandle::snapshot() const {
  if (!ctx_ || !core_)
    return nullptr;
  const auto& ctx = *ctx_;
  std::vector<Blocker> blockers;
  std::set<std::string> signals;
  std::string reason, requester, outcome;
  S state;
  bool held, manual, cancel;
  uint64_t elapsed, current;
  decltype(ctx.durations) durations;
  {
    std::lock_guard<std::mutex> lock(core_->mu);
    state = ctx.state.load();
    held = !ctx.resources.empty() && ctx.runnable.load();
    manual = ctx.manual_pause.load();
    cancel = ctx.cancel_pending.load();
    const auto now = isTerminal(state) ? ctx.entered_ms : core_->clock->nowMs();
    elapsed = now - ctx.submitted_ms;
    current = now - ctx.entered_ms;
    durations = ctx.durations;
    durations[static_cast<size_t>(state)] += current;
    reason = ctx.state_reason;
    requester = ctx.requested_by;
    outcome = ctx.outcome_code;
    if (!isTerminal(state)) {
      if (!ctx.runnable.load())
        blockers = blockersLocked(*core_, ctx);
      for (const auto& entry : ctx.signal_waits)
        signals.insert(entry.second);
    }
  }
  Json waits = Json::array();
  std::set<std::string> ids;
  for (const auto& b : blockers) {
    ids.insert(b.task);
    waits.push_back({{"resource", b.resource}, {"blocked_by", b.task}, {"reason", b.reason}});
  }
  std::string wait = "NONE";
  if (!isTerminal(state)) {
    if (cancel && state != S::Stopping && state != S::Compensating)
      wait = "CANCEL_PENDING";
    else if (state == S::Paused && manual)
      wait = "MANUAL_RESUME";
    else if (!blockers.empty())
      wait = "RESOURCES";
    else if (state == S::Queued || state == S::Paused)
      wait = "DISPATCH";
    else if (state == S::Stopping || state == S::Pausing)
      wait = "HANDOFF";
    else if (state == S::Compensating)
      wait = "COMPENSATION";
    else if (!signals.empty())
      wait = "SIGNAL";
  }
  Json times = Json::object();
  for (size_t i = 0; i < durations.size(); ++i) {
    auto phase = static_cast<S>(i);
    if (!isTerminal(phase))
      times[toString(phase)] = durations[i];
  }
  Json j = {{"task_id", ctx.task_id},     {"task_type", ctx.task_type}, {"state", toString(state)},
            {"priority", ctx.priority},   {"resources", ctx.resources}, {"holds_resources", held},
            {"elapsed_ms", elapsed},      {"state_ms", current},        {"durations_ms", times},
            {"wait_reason", wait},        {"waiting_for", waits},       {"blocked_by", ids},
            {"waiting_signals", signals}, {"reason", reason},           {"outcome_code", outcome}};
  j["source"] = !ctx.pack_name.empty() ? "PACK" : (ctx.from_file ? "FILE" : "TEXT");
  j["recovered"] = ctx.resumed;
  if (!ctx.inherited_from.empty())
    j["inherited_from"] = ctx.inherited_from;
  if (!requester.empty())
    j["requested_by"] = requester;
  if (!ctx.pack_name.empty()) {
    j["pack"] = ctx.pack_name;
    j["pack_version"] = ctx.pack_version;
  }
  return j;
}
} // namespace nebulabt
