#pragma once
#include "nebulabt/core/task_group.hpp"
#include <deque>
#include <map>
#include <iosfwd>

namespace nebulabt {
class Engine;
struct StudioOptions {
  /// Exact task ID -> allowed root blackboard keys. Empty by default.
  std::map<std::string, std::vector<std::string>> blackboard_keys;
  std::size_t max_value_bytes = 4096;
  std::chrono::milliseconds inspection_timeout{150};
  /// Publish registered action names and port signatures, never descriptions or defaults.
  bool publish_action_models = false;
};
#ifndef NEBULABT_NO_STUDIO_RECORDER
/// One recorder per engine. Serialize access on the host, outside scheduler callbacks.
class StudioRecorder {
public:
  explicit StudioRecorder(std::size_t capacity = 120);
  StudioRecorder(std::size_t capacity, StudioOptions options);
  /// Include retained handles for finished tasks. Tree inspection can wait on the scheduler.
  void capture(const Engine& engine, const std::map<std::string, TaskGroupHandle>& groups = {},
               const std::vector<TaskHandle>& retained = {}, bool trees = false);
  nlohmann::json report() const;
  /// Write the latest frame as one flushed JSON line. Use a dedicated host thread.
  void stream(std::ostream& output) const;
  /// Replace a local JSON report atomically for live readers. One writer per path.
  void write(const std::string& path) const;

private:
  std::weak_ptr<void> pending_inspection_;
  StudioOptions options_;
  std::size_t capacity_;
  std::deque<nlohmann::json> frames_;
  uint64_t dropped_ = 0;
};
#endif
} // namespace nebulabt
