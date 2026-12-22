#pragma once
#include "nebulabt/core/engine.hpp"
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace nebulabt {

struct RoutedTask {
  size_t worker;
  TaskHandle task;
};

/// Independent wall-clock engines. Configure each engine before submitting.
/// Keep the scheduler in background mode. Do not retain the Engine reference.
/// Each engine owns its own scheduler, node registry, templates and blackboards.
/// Destroy on the host thread after all submitters have returned.
class EnginePool {
public:
  using Configure = std::function<void(Engine&, size_t)>;
  explicit EnginePool(size_t workers, Configure configure);
  ~EnginePool();
  EnginePool(const EnginePool&) = delete;
  EnginePool& operator=(const EnginePool&) = delete;
  size_t size() const noexcept;
  /// Affinity selects a logical worker, not an OS CPU. Resource and dedup
  /// requests always use worker zero. Conflicting affinity is rejected.
  RoutedTask submitTemplate(const std::string& name, TaskSpec spec = {},
                            std::optional<size_t> affinity = std::nullopt);
  size_t activeTaskCount(size_t worker) const;
  SchedulerStats schedulerStats(size_t worker) const;

private:
  struct Worker;
  std::vector<std::unique_ptr<Worker>> workers_;
  std::atomic<size_t> cursor_{0};
  size_t chooseWorker();
};
} // namespace nebulabt
