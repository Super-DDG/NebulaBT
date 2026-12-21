#include "nebulabt/sdk/adapter.hpp"
#include "bridge_node.hpp"
#include "engine_core.hpp"
#include <set>
#include <stdexcept>

namespace nebulabt {
namespace {
// Match Studio's portable registration IDs without depending on process locale.
bool identifier(const std::string& value) {
  auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
  if (value.empty() || value.size() > 80 || !letter(value.front()))
    return false;
  for (char c : value)
    if (!letter(c) && !(c >= '0' && c <= '9') && c != '_')
      return false;
  return true;
}
} // namespace

void AdapterBuilder::action(std::string name, NebulaActionPtr implementation) {
  if (!implementation || !identifier(name))
    throw std::invalid_argument("invalid adapter action: " + name);
  actions_.emplace_back(std::move(name), std::move(implementation));
}

AdapterInfo Engine::installAdapter(const AdapterPlugin& plugin, std::string instance) {
  if (instance.empty())
    instance = plugin.id;
  if (!identifier(plugin.id) || !identifier(instance) || plugin.version.empty() || !plugin.bind)
    throw std::invalid_argument("invalid adapter descriptor");
  AdapterInfo info{plugin.id, plugin.version, instance, {}};
  AdapterBuilder staged(instance);
  // User code may query the engine or throw. Complete all callbacks before publication.
  plugin.bind(staged);
  if (staged.actions_.empty())
    throw std::invalid_argument("empty adapter: " + instance);
  std::vector<BT::PortsList> ports;
  std::set<std::string> names;
  for (const auto& [local, action] : staged.actions_) {
    auto tag = instance + "_" + local;
    if (!identifier(tag) || !names.insert(tag).second)
      throw std::invalid_argument("invalid or duplicate adapter tag: " + tag);
    info.nodes.push_back(tag);
    ports.push_back(action->providedPorts());
  }

  std::lock_guard<std::mutex> lock(core_->create_mu);
  if (core_->adapters.count(instance))
    throw std::invalid_argument("adapter instance already installed: " + instance);
  for (const auto& tag : info.nodes)
    if (core_->factory.builders().count(tag))
      throw std::invalid_argument("node already registered: " + tag);

  // The same lock serializes tree parsing, direct registration and Studio discovery.
  // Preflight guarantees these tags were absent, including a partially inserted builder.
  try {
    core_->adapters.emplace(instance, info);
    for (size_t i = 0; i < info.nodes.size(); ++i) {
      const auto& tag = info.nodes[i];
      core_->factory.registerNodeType<detail::BridgeNode>(tag, ports[i], staged.actions_[i].second,
                                                          core_.get());
      core_->registered_actions.insert(tag);
    }
  } catch (...) {
    for (const auto& tag : info.nodes) {
      core_->factory.unregisterBuilder(tag);
      core_->registered_actions.erase(tag);
    }
    core_->adapters.erase(instance);
    throw;
  }
  return info;
}

std::vector<AdapterInfo> Engine::adapters() const {
  std::lock_guard<std::mutex> lock(core_->create_mu);
  std::vector<AdapterInfo> result;
  for (const auto& entry : core_->adapters)
    result.push_back(entry.second);
  return result;
}
} // namespace nebulabt
