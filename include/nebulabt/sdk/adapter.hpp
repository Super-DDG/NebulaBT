#pragma once

#include "nebulabt/core/executor.hpp"
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace nebulabt {

class Engine;

/// A staging area scoped to one installAdapter call. Never retain a reference to it.
class AdapterBuilder final {
public:
  AdapterBuilder(const AdapterBuilder&) = delete;
  AdapterBuilder& operator=(const AdapterBuilder&) = delete;

  /// The action can be shared by concurrent tasks. Keep activation state in NebulaCtx.
  void action(std::string name, NebulaActionPtr implementation);

  /// Same admission, cooperative cancellation and deadline semantics as registerBlockingAction.
  void blocking(std::string name, std::shared_ptr<Executor> executor, BlockingWork work,
                BT::PortsList ports = {}, std::chrono::milliseconds deadline = {});

  const std::string& instance() const noexcept { return instance_; }

private:
  friend class Engine;
  explicit AdapterBuilder(std::string instance) : instance_(std::move(instance)) {}
  std::string instance_;
  std::vector<std::pair<std::string, NebulaActionPtr>> actions_;
};

/// Trusted in-process plugin. The host links the plugin and supplies its dependencies.
/// bind runs synchronously once per installation attempt, outside engine locks.
struct AdapterPlugin {
  std::string id;
  std::string version;
  std::function<void(AdapterBuilder&)> bind;
};

/// Snapshot of an installed instance. Contains no callbacks or configuration values.
struct AdapterInfo {
  std::string id;
  std::string version;
  std::string instance;
  std::vector<std::string> nodes;
};

} // namespace nebulabt
