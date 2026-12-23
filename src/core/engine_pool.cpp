#include "nebulabt/core/engine_pool.hpp"
#include "engine_core.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace nebulabt {
struct EnginePool::Worker {
  Engine engine;
  std::atomic<size_t> creating{0};
  size_t load() const {
    return engine.core_->routing_load.load(std::memory_order_relaxed) +
           creating.load(std::memory_order_relaxed);
  }
};

EnginePool::EnginePool(size_t workers, Configure configure)
    : EnginePool(workers, std::move(configure), {}) {}
EnginePool::EnginePool(size_t workers, Configure configure, EnginePoolOptions options)
    : state_(std::make_shared<detail::PoolState>()),
      resource_workers_(std::move(options.resource_workers)) {
  state_->limit = options.max_active_tasks;
  for (const auto& item : resource_workers_)
    if (item.first.empty() || item.second >= workers)
      throw std::invalid_argument("invalid resource owner");
  if (!workers || !configure)
    throw std::invalid_argument("EnginePool requires workers and a configurator");
  workers_.reserve(workers);
  for (size_t i = 0; i < workers; ++i) {
    auto worker = std::make_unique<Worker>();
    worker->engine.core_->pool = state_;
    worker->engine.core_->worker_index = i;
    configure(worker->engine, i);
    workers_.push_back(std::move(worker));
  }
}
EnginePool::~EnginePool() { close(); }
size_t EnginePool::size() const noexcept { return workers_.size(); }
size_t EnginePool::activeTaskCount(size_t worker) const {
  return workers_.at(worker)->engine.activeTaskCount();
}
SchedulerStats EnginePool::schedulerStats(size_t worker) const {
  return workers_.at(worker)->engine.schedulerStats();
}

size_t EnginePool::chooseWorker() {
  if (size() == 1)
    return 0;
  // Compare two rotating candidates without locking all engines. The first
  // wins ties, so an idle pool distributes consecutive submissions evenly.
  const size_t ticket = cursor_.fetch_add(1, std::memory_order_relaxed);
  const size_t first = ticket % size();
  const size_t second = (first + 1 + (ticket / size()) % (size() - 1)) % size();
  return workers_[first]->load() <= workers_[second]->load() ? first : second;
}

RoutedTask EnginePool::submitTemplate(const std::string& name, TaskSpec spec,
                                      std::optional<size_t> affinity,
                                      std::optional<size_t> history_worker) {
  if (affinity && *affinity >= size())
    throw std::out_of_range("EnginePool affinity");
  if (history_worker && *history_worker >= size())
    throw std::out_of_range("EnginePool history worker");
  std::optional<size_t> owner;
  if (!spec.dedup_key.empty())
    owner = 0;
  bool conflict = false;
  auto claim = [&](const std::string& resource) {
    auto it = resource_workers_.find(resource);
    size_t id = it == resource_workers_.end() ? 0 : it->second;
    if (owner && *owner != id)
      conflict = true;
    owner = id;
  };
  for (const auto& resource : spec.resources)
    claim(resource);
  for (const auto& request : spec.requests)
    claim(request.name);
  for (const auto& phase : spec.resource_phases)
    for (const auto& request : phase.second)
      claim(request.name);
  if (conflict || (owner && affinity && owner != affinity))
    return {affinity.value_or(*owner), TaskHandle("conflicting pool resource owners or affinity")};
  if (owner)
    affinity = owner;
  // Keep implicit named lineages together. Explicit affinity is caller-owned.
  const bool local = !spec.task_id.empty() || !spec.inherit_blackboard_from.empty() ||
                     !spec.resume_journal.empty();
  const size_t index = affinity ? *affinity : (local ? 0 : chooseWorker());
  auto& worker = *workers_[index];
  // With one worker there is no routing choice and no load observer.
  if (workers_.size() == 1)
    return {0, worker.engine.submitXml(name, std::move(spec), true)};
  struct Reservation {
    std::atomic<size_t>& count;
    explicit Reservation(std::atomic<size_t>& value) : count(value) {
      count.fetch_add(1, std::memory_order_relaxed);
    }
    ~Reservation() { count.fetch_sub(1, std::memory_order_relaxed); }
  } reservation(worker.creating);
  auto* source = history_worker ? workers_[*history_worker]->engine.core_.get() : nullptr;
  return {index, worker.engine.submitXml(name, std::move(spec), true, source)};
}

std::optional<RoutedTask> EnginePool::findTask(const std::string& id) const {
  auto& shard = state_->shard(id);
  std::lock_guard<std::mutex> lock(shard.mu);
  auto it = shard.active.find(id);
  if (it == shard.active.end())
    return std::nullopt;
  const auto& entry = it->second;
  return RoutedTask{entry.worker,
                    TaskHandle(entry.context.lock(), workers_[entry.worker]->engine.core_)};
}
std::vector<RoutedTask> EnginePool::activeTasks() const {
  std::vector<RoutedTask> result;
  auto locks = state_->lockAll();
  result.reserve(state_->active.load());
  for (const auto& shard : state_->shards)
    for (const auto& item : shard.active) {
      const auto& entry = item.second;
      result.push_back(
          {entry.worker, TaskHandle(entry.context.lock(), workers_[entry.worker]->engine.core_)});
    }
  return result;
}
EnginePoolStats EnginePool::stats() const {
  auto locks = state_->lockAll();
  size_t rejected = 0;
  for (const auto& shard : state_->shards)
    rejected += shard.rejected;
  return {state_->active.load(), state_->peak.load(), state_->limit, rejected, state_->closed};
}
namespace {
size_t control(std::vector<RoutedTask> tasks, bool (TaskHandle::*request)()) {
  size_t accepted = 0;
  for (auto& item : tasks)
    if ((item.task.*request)())
      ++accepted;
  return accepted;
}
} // namespace
size_t EnginePool::cancelAll() { return control(activeTasks(), &TaskHandle::cancel); }
size_t EnginePool::pauseAll() { return control(activeTasks(), &TaskHandle::pause); }
size_t EnginePool::resumeAll() { return control(activeTasks(), &TaskHandle::resume); }
void EnginePool::close() {
  auto locks = state_->lockAll();
  state_->closed = true;
}
bool EnginePool::waitIdle(std::chrono::milliseconds timeout) const {
  std::unique_lock<std::mutex> lock(state_->idle_mu);
  return state_->idle.wait_for(lock, timeout, [&] { return state_->active.load() == 0; });
}
std::vector<bool> EnginePool::broadcastSignal(const std::string& name,
                                              const nlohmann::json& value) {
  std::vector<bool> result;
  for (auto& w : workers_)
    result.push_back(w->engine.publishSignal(name, value));
  return result;
}
std::vector<bool> EnginePool::broadcastEvent(const std::string& topic,
                                             const nlohmann::json& payload,
                                             const std::string& correlation_id) {
  std::vector<bool> result;
  for (auto& w : workers_)
    result.push_back(w->engine.publishEvent(topic, payload, correlation_id));
  return result;
}
std::vector<bool> EnginePool::broadcastState(const std::string& key, const nlohmann::json& value,
                                             uint64_t ttl_ms) {
  std::vector<bool> result;
  for (auto& w : workers_)
    result.push_back(w->engine.setState(key, value, ttl_ms));
  return result;
}
std::string EnginePool::enableStudio(size_t worker, uint16_t port) {
  return workers_.at(worker)->engine.enableStudio(port);
}
void EnginePool::disableStudio(size_t worker) { workers_.at(worker)->engine.disableStudio(); }
} // namespace nebulabt
