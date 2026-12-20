#include "engine_core.hpp"

#include <algorithm>
#include <limits>

namespace nebulabt::detail {

int64_t EngineCore::effectivePriority(const TaskContext& ctx, uint64_t now) const {
  const uint64_t interval = policy->aging_interval_ms;
  if (!interval || ctx.delayed || ctx.runnable.load() || isTerminal(ctx.state.load()) ||
      ctx.manual_pause.load() || now <= ctx.queued_ms)
    return ctx.priority;
  const auto bonus =
      std::min<uint64_t>((now - ctx.queued_ms) / interval, std::numeric_limits<uint32_t>::max());
  return static_cast<int64_t>(ctx.priority) + static_cast<int64_t>(bonus);
}

bool EngineCore::precedes(const TaskContext& a, const TaskContext& b, uint64_t now) const {
  if (policy->order == QueueOrder::EarliestDeadline && a.deadline_at != b.deadline_at) {
    if (!a.deadline_at || !b.deadline_at)
      return a.deadline_at != 0;
    return a.deadline_at < b.deadline_at;
  }
  if (policy->order != QueueOrder::Fifo) {
    auto first = effectivePriority(a, now);
    auto second = effectivePriority(b, now);
    if (first != second)
      return first > second;
  }
  return a.admission_order < b.admission_order;
}

std::vector<EngineCore::TaskPtr> EngineCore::orderedWaiters(uint64_t now) const {
  std::vector<TaskPtr> result;
  for (const auto& entry : resource_waiters)
    if (claimsResources(*entry.second))
      result.push_back(entry.second);
  if (policy->order != QueueOrder::Priority || policy->aging_interval_ms)
    std::sort(result.begin(), result.end(),
              [&](const auto& a, const auto& b) { return precedes(*a, *b, now); });
  return result;
}

// mu protects the complete lease set. Dispatch and diagnostics use the same conflict rules.
std::vector<EngineCore::Blocker>
EngineCore::conflicts(const TaskContext& ctx,
                      const std::map<std::string, std::string>& claimed) const {
  std::vector<Blocker> result;
  for (const auto& req : ctx.requests) {
    if (quarantined.count(req.name)) {
      result.push_back({req.name, {}, "RESOURCE_QUARANTINED"});
      continue;
    }
    const auto reservation = claimed.find(req.name);
    if (reservation != claimed.end()) {
      result.push_back({req.name, reservation->second, "RESOURCE_RESERVED"});
      continue;
    }
    uint64_t total = req.units;
    std::vector<std::string> contributors;
    for (const auto& [id, owner] : task_resources) {
      const auto it = std::find_if(owner->requests.begin(), owner->requests.end(),
                                   [&](const auto& held) { return held.name == req.name; });
      if (it == owner->requests.end())
        continue;
      if (req.mode == ResourceMode::Shared && it->mode == ResourceMode::Shared)
        continue;
      if (req.mode == ResourceMode::Capacity && it->mode == ResourceMode::Capacity) {
        total += it->units;
        contributors.push_back(id);
      } else {
        result.push_back({req.name, id, "RESOURCE_HELD"});
      }
    }
    if (!contributors.empty() && total > policy->capacities.at(req.name))
      for (const auto& id : contributors)
        result.push_back({req.name, id, "RESOURCE_HELD"});
  }
  if (policy->max_running && task_resources.size() >= policy->max_running)
    result.push_back({{}, {}, "CONCURRENCY_LIMIT"});
  return result;
}

std::vector<EngineCore::Blocker> EngineCore::blockersLocked(const TaskContext& ctx) const {
  std::map<std::string, std::string> claimed;
  for (const auto& prior : orderedWaiters(clock->nowMs())) {
    if (prior.get() == &ctx)
      return conflicts(ctx, claimed);
    if (policy->reservation == ReservationMode::Strict)
      for (const auto& name : prior->resources)
        claimed.emplace(name, prior->task_id);
  }
  return {};
}
} // namespace nebulabt::detail

namespace nebulabt {
bool Engine::configureScheduling(SchedulingOptions options) {
  for (const auto& [name, limit] : options.capacities)
    if (name.empty() || !limit)
      return false;
  if (options.order == QueueOrder::Fifo && options.aging_interval_ms)
    return false;
  auto next = std::make_shared<const SchedulingOptions>(std::move(options));
  std::lock_guard<std::mutex> lock(core_->mu);
  if (core_->shutting_down || !core_->active.empty())
    return false;
  core_->policy.swap(next);
  return true;
}

bool Engine::setResourceQuarantine(const std::string& name, bool isolated) {
  if (name.empty())
    return false;
  std::lock_guard<std::mutex> lock(core_->mu);
  if (core_->shutting_down)
    return false;
  if (isolated) {
    core_->quarantined.insert(name);
    return true;
  }
  if (!core_->quarantined.count(name))
    return true;
  if (!core_->scheduler.postInternal([core = core_.get()] { core->dispatchResourceQueue(); }))
    return false;
  core_->quarantined.erase(name);
  return true;
}

nlohmann::json Engine::resourceSnapshot() const {
  using Json = nlohmann::json;
  Json resources = Json::object();
  std::lock_guard<std::mutex> lock(core_->mu);
  const auto& policy = *core_->policy;
  auto resource = [&](const std::string& name) -> Json& {
    auto& item = resources[name];
    if (item.is_null())
      item = {{"quarantined", core_->quarantined.count(name) != 0},
              {"owners", Json::array()},
              {"waiters", Json::array()},
              {"used_units", 0}};
    return item;
  };
  for (const auto& name : core_->quarantined)
    resource(name);
  for (const auto& [name, limit] : policy.capacities)
    resource(name)["capacity"] = limit;
  for (const auto& [id, owner] : core_->task_resources) {
    for (const auto& r : owner->requests) {
      auto& item = resource(r.name);
      const auto* mode = r.mode == ResourceMode::Shared      ? "shared"
                         : r.mode == ResourceMode::Exclusive ? "exclusive"
                                                             : "capacity";
      item["owners"].push_back({{"task_id", id}, {"mode", mode}, {"units", r.units}});
      if (r.mode == ResourceMode::Capacity)
        item["used_units"] = item["used_units"].get<uint64_t>() + r.units;
    }
  }
  for (const auto& task : core_->orderedWaiters(core_->clock->nowMs()))
    for (const auto& name : task->resources)
      resource(name)["waiters"].push_back(task->task_id);
  size_t running = 0;
  for (const auto& entry : core_->active)
    if (entry.second->runnable.load())
      ++running;
  return {{"resources", std::move(resources)},
          {"running", running},
          {"max_running", policy.max_running}};
}

std::function<void()> Engine::every(std::chrono::milliseconds period,
                                    std::function<void()> submit) {
  if (!submit || period.count() <= 0)
    return {};
  auto live = std::make_shared<std::atomic<bool>>(true);
  auto id = core_->scheduler.schedule({period,
                                       [live, submit = std::move(submit)] {
                                         if (live->load())
                                           submit();
                                       },
                                       true});
  if (!id)
    return {};
  return [weak = core_->weak_from_this(), live, id] {
    if (!live->exchange(false))
      return;
    if (auto core = weak.lock())
      core->scheduler.cancelTimer(id);
  };
}
} // namespace nebulabt
