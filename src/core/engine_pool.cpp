#include "nebulabt/core/engine_pool.hpp"
#include <stdexcept>
#include <utility>

namespace nebulabt {
struct EnginePool::Worker {
  Engine engine;
  std::atomic<size_t> creating{0};
  size_t load() const {
    return engine.activeTaskCount() + creating.load(std::memory_order_relaxed);
  }
};

EnginePool::EnginePool(size_t workers, Configure configure) {
  if (!workers || !configure)
    throw std::invalid_argument("EnginePool requires workers and a configurator");
  workers_.reserve(workers);
  for (size_t i = 0; i < workers; ++i) {
    auto worker = std::make_unique<Worker>();
    configure(worker->engine, i);
    workers_.push_back(std::move(worker));
  }
}
EnginePool::~EnginePool() = default;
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
                                      std::optional<size_t> affinity) {
  if (affinity && *affinity >= size())
    throw std::out_of_range("EnginePool affinity");
  // A resource set can overlap several other sets. Hashing individual keys
  // could execute conflicting hardware operations on independent engines.
  const bool coordinated = !spec.resources.empty() || !spec.requests.empty() ||
                           !spec.resource_phases.empty() || !spec.dedup_key.empty();
  if (coordinated && affinity && *affinity != 0)
    return {*affinity, TaskHandle("resource and dedup requests require worker 0")};
  // Keep implicit named lineages together. Explicit affinity is caller-owned.
  const bool local = !spec.task_id.empty() || !spec.inherit_blackboard_from.empty() ||
                     !spec.resume_journal.empty();
  const size_t index = affinity ? *affinity : (coordinated || local ? 0 : chooseWorker());
  auto& worker = *workers_[index];
  struct Reservation {
    std::atomic<size_t>& count;
    explicit Reservation(std::atomic<size_t>& value) : count(value) {
      count.fetch_add(1, std::memory_order_relaxed);
    }
    ~Reservation() { count.fetch_sub(1, std::memory_order_relaxed); }
  } reservation(worker.creating);
  return {index, worker.engine.submitTemplate(name, std::move(spec))};
}
} // namespace nebulabt
