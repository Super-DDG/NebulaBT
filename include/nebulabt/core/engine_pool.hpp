#pragma once
#include "nebulabt/core/engine.hpp"
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace nebulabt {

namespace detail {
struct PoolState;
}

struct EnginePoolOptions {
  size_t max_active_tasks = 0;
  /// Each named resource has exactly one owner. Unlisted names use worker zero.
  std::map<std::string, size_t> resource_workers;
};
struct EnginePoolStats {
  size_t active, peak, limit, rejected;
  bool closed;
};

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
  EnginePool(size_t workers, Configure configure, EnginePoolOptions options);
  ~EnginePool();
  EnginePool(const EnginePool&) = delete;
  EnginePool& operator=(const EnginePool&) = delete;
  size_t size() const noexcept;
  /// Affinity selects a logical worker. Resource ownership overrides automatic routing.
  /// history_worker selects the source of a retained blackboard snapshot.
  RoutedTask submitTemplate(const std::string& name, TaskSpec spec = {},
                            std::optional<size_t> affinity = std::nullopt,
                            std::optional<size_t> history_worker = std::nullopt);
  std::optional<RoutedTask> findTask(const std::string& id) const;
  std::vector<RoutedTask> activeTasks() const;
  EnginePoolStats stats() const;
  /// Snapshot operations return the number of accepted requests.
  size_t cancelAll();
  size_t pauseAll();
  size_t resumeAll();
  void close();
  /// Wait on the host thread. Close admission first for a stable drain.
  bool waitIdle(std::chrono::milliseconds timeout) const;
  /// Per-worker acceptance in index order. Delivery is not atomic across engines.
  std::vector<bool> broadcastSignal(const std::string& name, const nlohmann::json& value);
  std::vector<bool> broadcastEvent(const std::string& topic,
                                   const nlohmann::json& payload = nullptr,
                                   const std::string& correlation_id = {});
  std::vector<bool> broadcastState(const std::string& key, const nlohmann::json& value,
                                   uint64_t ttl_ms = 0);
  /// Host-thread controls. Each worker offers a separate read-only Studio session.
  std::string enableStudio(size_t worker, uint16_t port = 0);
  void disableStudio(size_t worker);
  size_t activeTaskCount(size_t worker) const;
  SchedulerStats schedulerStats(size_t worker) const;

private:
  std::shared_ptr<detail::PoolState> state_;
  std::map<std::string, size_t> resource_workers_;
  struct Worker;
  std::vector<std::unique_ptr<Worker>> workers_;
  std::atomic<size_t> cursor_{0};
  size_t chooseWorker();
};
} // namespace nebulabt
