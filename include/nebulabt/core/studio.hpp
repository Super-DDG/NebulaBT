#pragma once
#include "nebulabt/core/task_group.hpp"
#include <deque>
#include <map>

namespace nebulabt {
class Engine;
/// One recorder per engine. Serialize access on the host, outside scheduler callbacks.
class StudioRecorder {
public:
  explicit StudioRecorder(std::size_t capacity = 120);
  /// Include retained handles for finished tasks. Tree inspection can wait on the scheduler.
  void capture(const Engine& engine, const std::map<std::string, TaskGroupHandle>& groups = {},
               const std::vector<TaskHandle>& retained = {}, bool trees = false);
  nlohmann::json report() const;
  /// Replace a local JSON report atomically for live readers. One writer per path.
  void write(const std::string& path) const;

private:
  std::size_t capacity_;
  std::deque<nlohmann::json> frames_;
  uint64_t dropped_ = 0;
};
} // namespace nebulabt
