#include "engine_core.hpp"

#include <algorithm>

namespace nebulabt::detail {

bool EngineCore::publishSignal(const std::string& name, nlohmann::json value) {
  if (name.empty()) return false;
  std::lock_guard<std::mutex> lock(mu);
  if (shutting_down) return false;
  const auto found = signals.find(name);
  if (found == signals.end() && limits.max_signal_keys &&
      signals.size() >= limits.max_signal_keys) return false;
  if (found != signals.end() && found->second == value) return true;
  if (!signal_job_pending) {
    if (!scheduler.postInternal([this] { dispatchSignals(); })) return false;
    signal_job_pending = true;
  }
  signals.insert_or_assign(name, std::move(value));
  dirty_signals.insert(name);
  return true;
}

void EngineCore::dispatchSignals() {
  std::set<std::string> dirty;
  std::vector<std::shared_ptr<TaskContext>> tasks;
  {
    std::lock_guard<std::mutex> lock(mu);
    dirty.swap(dirty_signals);
    signal_job_pending = false;
    for (const auto& [id, ctx] : active) tasks.push_back(ctx);
  }
  for (const auto& task : tasks) {
    const auto& waits = task->signal_waits;
    if (std::any_of(waits.begin(), waits.end(), [&](const auto& wait) {
          return dirty.count(wait.second) != 0;
        })) {
      requestTick(task);
    }
  }
}

} // namespace nebulabt::detail
