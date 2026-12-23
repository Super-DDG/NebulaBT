#include "nebulabt/core/engine.hpp"

#include "bridge_node.hpp"
#include "engine_core.hpp"
#include "manifest_io.hpp"
#include "node_stats.hpp"
#include "tree_check.hpp"
#include "nebulabt/core/schema.hpp"
#include "nebulabt/nodes/checkpoint.hpp"
#include "nebulabt/nodes/compensable.hpp"
#include "nebulabt/nodes/for_each.hpp"
#include "nebulabt/nodes/reactive_guard.hpp"
#include "nebulabt/nodes/retry_with_delay.hpp"
#include "nebulabt/nodes/switch_n.hpp"
#include "nebulabt/nodes/while_loop.hpp"

#include <behaviortree_cpp/blackboard.h>
#include <behaviortree_cpp/xml_parsing.h>
#include <behaviortree_cpp/behavior_tree.h>
#ifndef NEBULABT_NO_GROOT2
#include <behaviortree_cpp/loggers/groot2_publisher.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace nebulabt {

namespace detail {

std::string generateTaskId() {
  static std::atomic<uint64_t> counter{0};
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::system_clock::now().time_since_epoch())
                      .count();
  return "task-" + std::to_string(ms) + "-" +
         std::to_string(counter.fetch_add(1));
}

// XMLParser bypasses the factory wrapper. Give each tree ownership of just
// its referenced manifests so even a retained handle can outlive the factory.
static std::shared_ptr<BT::Tree> instantiatePrepared(BT::Parser& parser,
                                                     BT::BehaviorTreeFactory& factory) {
  auto board = BT::Blackboard::create();
  board->setPolymorphicCastRegistry(factory.polymorphicCastRegistryPtr());
  auto tree = std::make_shared<BT::Tree>(parser.instantiateTree(board, {}));
  for (const auto& subtree : tree->subtrees) {
    for (const auto& node : subtree->nodes) {
      // BT.CPP 4.11 exposes only a const view of the mutable NodeConfig.
      // Mirror Tree::remapManifestPointers before publishing this new tree.
      auto& config = const_cast<BT::NodeConfig&>(static_cast<const BT::TreeNode&>(*node).config());
      if (auto* manifest = config.manifest) {
        auto entry = tree->manifests.try_emplace(manifest->registration_ID, *manifest);
        config.manifest = &entry.first->second;
      }
    }
  }
  return tree;
}

std::shared_ptr<BT::Tree> EngineCore::createTree(const std::string& source, TreeSource kind) {
  std::lock_guard<std::mutex> lock(create_mu);
  if (kind == TreeSource::Prepared) {
    auto it = templates.find(source);
    if (it == templates.end()) throw std::invalid_argument("unknown template: " + source);
    return instantiatePrepared(*it->second, factory);
  }
  // A submission owns its XML (including explicit includes), never the previous
  // submission's tree IDs. Clear failed parses as well as successful ones.
  std::shared_ptr<BT::Tree> tree;
  try {
    tree = std::make_shared<BT::Tree>(kind == TreeSource::File
        ? factory.createTreeFromFile(source) : factory.createTreeFromText(source));
  } catch (...) {
    factory.clearRegisteredBehaviorTrees();
    throw;
  }
  factory.clearRegisteredBehaviorTrees();

  // BT.CPP copies the entire factory registry into each instance. Keep entries
  // referenced by any subtree. Erasing other elements does not move live manifests.
  std::set<std::string> used;
  for (const auto& subtree : tree->subtrees) {
    for (const auto& node : subtree->nodes) {
      used.insert(node->registrationName());
      const auto* manifest = static_cast<const BT::TreeNode&>(*node).config().manifest;
      if (manifest) used.insert(manifest->registration_ID);
    }
  }
  for (auto it = tree->manifests.begin(); it != tree->manifests.end();) {
    if (used.count(it->first)) ++it;
    else it = tree->manifests.erase(it);
  }
  tree->manifests.rehash(0);
  return tree;
}

bool needsNativeWakePolling(const BT::Tree& tree) {
  for (const auto& subtree : tree.subtrees) {
    for (const auto& node : subtree->nodes) {
      const auto& id = node->registrationName();
      if (id == "Sleep" || id == "Delay" || id == "Timeout" ||
          id == "TestNode" || dynamic_cast<const BT::ThreadedAction*>(node.get())) {
        return true;
      }
    }
  }
  return false;
}

class YieldPointNode final : public BT::StatefulActionNode {
public:
  YieldPointNode(const std::string& name, const BT::NodeConfig& config, EngineCore* core)
      : BT::StatefulActionNode(name, config), core_(core) {}

  static BT::PortsList providedPorts() { return {}; }

private:
  BT::NodeStatus onStart() override { return onRunning(); }
  BT::NodeStatus onRunning() override {
    std::string id;
    if (config().blackboard) (void)config().blackboard->get("@task_id", id);
    return core_->yieldAt(id, name()) ? BT::NodeStatus::RUNNING : BT::NodeStatus::SUCCESS;
  }
  void onHalted() override {}

  EngineCore* core_;
};

class ResourcePhaseNode final : public BT::StatefulActionNode {
public:
  ResourcePhaseNode(const std::string& name, const BT::NodeConfig& config, EngineCore* core)
      : BT::StatefulActionNode(name, config), core_(core) {}
  static BT::PortsList providedPorts() { return {BT::InputPort<std::string>("phase")}; }
private:
  BT::NodeStatus onStart() override {
    std::string id;
    (void)config().blackboard->get("@task_id", id);
    const auto task = core_->findTask(id);
    const auto phase = getInput<std::string>("phase").value_or("");
    if (!task || !task->phases.count(phase)) return BT::NodeStatus::FAILURE;
    task_ = task;
    task->next_phase = phase;
    return BT::NodeStatus::RUNNING;
  }
  BT::NodeStatus onRunning() override {
    // BT.CPP may deliver a wakeup before the outer tick returns to the scheduler.
    const auto task = task_.lock();
    if (!task) return BT::NodeStatus::FAILURE;
    return task->next_phase.empty() ? BT::NodeStatus::SUCCESS : BT::NodeStatus::RUNNING;
  }
  void onHalted() override {}
  std::weak_ptr<TaskContext> task_;
  EngineCore* core_;
};

class WaitForSignalNode final : public BT::StatefulActionNode {
public:
  WaitForSignalNode(const std::string& name, const BT::NodeConfig& config, EngineCore* core)
      : BT::StatefulActionNode(name, config), core_(core) {}
  static BT::PortsList providedPorts() {
    return {BT::InputPort<std::string>("key"),
            BT::InputPort<std::string>("equals", "Optional JSON literal"),
            BT::OutputPort<nlohmann::json>("value")};
  }

private:
  BT::NodeStatus onStart() override {
    key_ = getInput<std::string>("key").value_or("");
    if (key_.empty()) throw BT::RuntimeError("WaitForSignal requires a key");
    auto equals = getInput<std::string>("equals");
    expected_ = equals ? std::optional<nlohmann::json>(nlohmann::json::parse(*equals)) : std::nullopt;
    std::string id;
    (void)config().blackboard->get("@task_id", id);
    task_ = core_->findTask(id);
    return onRunning();
  }

  BT::NodeStatus onRunning() override {
    const auto task = task_.lock();
    if (!task) return BT::NodeStatus::FAILURE;
    std::optional<nlohmann::json> value;
    {
      std::lock_guard<std::mutex> lock(core_->mu);
      const auto it = core_->signals.find(key_);
      if (it != core_->signals.end() && (!expected_ || *expected_ == it->second)) value = it->second;
      if (!value) {
        task->signal_waits.insert_or_assign(this, key_);
        return BT::NodeStatus::RUNNING;
      }
      task->signal_waits.erase(this);
    }
    if (config().output_ports.count("value")) {
      if (auto output = setOutput("value", *value); !output) throw BT::RuntimeError(output.error());
    }
    if (task->trace_nodes) {
      core_->appendJournal(task, "signal_consumed", {{"key", key_}, {"value", *value},
                                                      {"node", fullPath()}});
    }
    return BT::NodeStatus::SUCCESS;
  }

  void onHalted() override {
    if (auto task = task_.lock()) {
      std::lock_guard<std::mutex> lock(core_->mu);
      task->signal_waits.erase(this);
    }
  }

  EngineCore* core_;
  std::weak_ptr<TaskContext> task_;
  std::string key_;
  std::optional<nlohmann::json> expected_;
};

std::string readOperationRecord(TaskContext& ctx, const nlohmann::json& data, bool committed) {
  if (!data.is_object() ||
      !data.contains("id") || !data["id"].is_string() ||
      !data.contains("node") || !data["node"].is_string() ||
      !data.contains("action") || !data["action"].is_string() ||
      !data.contains("key") || !data["key"].is_string() ||
      (committed && (!data.contains("result") || !data["result"].is_object()))) {
    return "invalid durable operation record in resume journal";
  }
  const auto id = data["id"].get<std::string>();
  OperationRecord op{data.value("node", ""), data.value("action", ""),
      data.value("key", ""), data.value("result", nlohmann::json::object()), committed};
  if (ctx.recovery_id.empty() || id.empty() ||
      op.key != nlohmann::json::array({ctx.recovery_id, id}).dump()) {
    return "durable operation key does not match the recovery lineage";
  }
  auto [it, added] = ctx.operations.emplace(id, op);
  if (!added) {
    if (it->second.node != op.node || it->second.action != op.action) {
      return "conflicting durable operation identities in resume journal";
    }
    if (op.committed || !it->second.committed) it->second = std::move(op);
  }
  return {};
}

struct ResumeSource {
  std::string pack;
  std::string version;
  std::string type;
  std::string recoveryId;
  bool hasSubmission = false;
};

ResumeSource resumeSource(const nlohmann::json& journal) {
  if (!journal.is_array()) return {};
  for (auto it = journal.rbegin(); it != journal.rend(); ++it) {
    if (!it->is_object() || !it->contains("event") || (*it)["event"] != "submitted") continue;
    if (!it->contains("data") || !(*it)["data"].is_object()) {
      throw std::invalid_argument("invalid submitted event in resume journal");
    }
    const auto& data = (*it)["data"];
    return {data.value("pack", ""), data.value("pack_version", ""),
            data.value("task_type", ""), data.value("recovery_id", ""), true};
  }
  return {};
}

} // namespace detail

// ============================================================================
// Engine
// ============================================================================

Engine::Engine(std::shared_ptr<VirtualClock> vclock)
  : core_(std::make_shared<detail::EngineCore>()) {
  // 时钟(M6):虚拟或真实;watchdog/活动戳与调度器定时器必须同源
  if (vclock) {
    core_->clock = vclock;
    core_->scheduler.setVirtualClock(vclock);
  } else {
    core_->clock = std::make_shared<SteadyClock>();
  }

  // 内置动态树原语与策略节点
  core_->factory.registerNodeType<ForEachNode>("ForEach");
  core_->factory.registerNodeType<WhileLoopNode>("WhileLoop");
  core_->factory.registerNodeType<SwitchNNode>("SwitchN");
  core_->factory.registerNodeType<detail::ResourcePhaseNode>("ResourcePhase", core_.get());
  core_->factory.registerNodeType<detail::YieldPointNode>("YieldPoint", core_.get());
  core_->factory.registerNodeType<detail::WaitForSignalNode>("WaitForSignal", core_.get());
  core_->registerEvents();

  // RetryWithDelay 需要延时唤醒:注入调度器与任务唤醒函数。
  // 必须用 weak_ptr:factory 是 EngineCore 的成员,捕获 shared_ptr 会形成
  // EngineCore→factory→lambda→EngineCore 引用环,每个引擎实例整体泄漏
  // (ASan 泄漏报告抓到的真问题)。树创建时引擎必然存活,lock 失败即 no-op
  auto weak = std::weak_ptr<detail::EngineCore>(core_);
  core_->factory.registerNodeType<RetryWithDelayNode>(
      "RetryWithDelay", &core_->scheduler,
      [weak](const std::string& taskId) {
        if (auto core = weak.lock()) {
          core->tickTaskIfActive(taskId);
        }
      },
      core_.get());

  // Checkpoint 需要读写任务的检查点历史与 journal:注入宿主(EngineCore)
  core_->factory.registerNodeType<CheckpointNode>("Checkpoint",
                                                  core_.get());

  // M5:Compensable 补偿原语(宿主管理任务的补偿栈)
  core_->factory.registerNodeType<CompensableNode>("Compensable",
                                                   core_.get());

  // M5:ReactiveGuard 运行期守护(定时巡检经调度器,宿主记录违规)
  // wake 同样用 weak_ptr 防 factory 引用环(见上)
  core_->factory.registerNodeType<ReactiveGuardNode>(
      "ReactiveGuard", &core_->scheduler,
      [weak](const std::string& taskId) {
        if (auto core = weak.lock()) {
          core->tickTaskIfActive(taskId);
        }
      },
      core_.get(), core_.get());

  core_->scheduler.start();
}

Engine::~Engine() {
  disableStudio();
  core_->prepareShutdown();
  core_->scheduler.drainAndStop();
}

void Engine::registerAction(const std::string& registrationId,
                            NebulaActionPtr action) {
  if (!action) {
    throw std::invalid_argument("Engine::registerAction: null action");
  }
  // 端口来自 action 实例,BT.CPP 支持注册期显式传入 PortsList
  auto ports = action->providedPorts();
  std::lock_guard<std::mutex> lk(core_->create_mu);
  core_->factory.registerNodeType<detail::BridgeNode>(
      registrationId, std::move(ports), action, core_.get());
  core_->registered_actions.insert(registrationId);
}

void Engine::prepareTemplate(const std::string& name, const std::string& xmlText) {
  if (name.empty()) throw std::invalid_argument("empty template name");
  std::lock_guard<std::mutex> lock(core_->create_mu);
  auto parser = std::make_shared<BT::XMLParser>(core_->factory);
  parser->loadFromText(xmlText);
  // Resolve subtree references and ports before replacing a working definition.
  detail::instantiatePrepared(*parser, core_->factory);
  core_->templates.insert_or_assign(name, std::move(parser));
}

bool Engine::removeTemplate(const std::string& name) {
  std::lock_guard<std::mutex> lock(core_->create_mu);
  return core_->templates.erase(name) != 0;
}

TaskHandle Engine::submitTemplate(const std::string& name, TaskSpec spec) {
  return submitXml(name, std::move(spec), true);
}

TaskHandle Engine::submitFromText(const std::string& xmlText, TaskSpec spec) {
  return submitXml(xmlText, std::move(spec), false);
}

TaskHandle Engine::submitXml(const std::string& source, TaskSpec spec, bool prepared,
                             detail::EngineCore* history) {
  if (spec.task_id.empty()) {
    spec.task_id = detail::generateTaskId();
  }
  std::shared_ptr<BT::Tree> tree;
  try {
    using Source = detail::EngineCore::TreeSource;
    tree = core_->createTree(source, prepared ? Source::Prepared : Source::Text);
  } catch (const std::exception& e) {
    const std::string reason = "create tree failed: " + std::string(e.what());
    core_->logf(LogLevel::Error, reason);
    return TaskHandle(reason);
  }
  const auto errors = validateTask(*tree, spec);
  if (!errors.empty()) {
    return TaskHandle("validation failed (" + std::to_string(errors.size()) +
                      " error(s), first: " + errors.front() + ")");
  }
  return submitTree(core_, std::move(tree), std::move(spec), {}, {}, false, {}, history);
}

TaskHandle Engine::submitFromFile(const std::string& xmlPath, TaskSpec spec) {
  return submitFromFile(xmlPath, std::move(spec), "", "");
}

TaskHandle Engine::submitFromFile(const std::string& xmlPath, TaskSpec spec,
                                  const std::string& packName,
                                  const std::string& packVersion) {
  if (spec.task_id.empty()) {
    spec.task_id = detail::generateTaskId();
  }
  std::shared_ptr<BT::Tree> tree;
  try {
    tree = core_->createTree(xmlPath, detail::EngineCore::TreeSource::File);
  } catch (const std::exception& e) {
    const std::string reason = "create tree failed: " + std::string(e.what());
    core_->logf(LogLevel::Error, reason);
    return TaskHandle(reason);
  }
  const auto errors = validateTask(*tree, spec);
  if (!errors.empty()) {
    return TaskHandle("validation failed (" + std::to_string(errors.size()) +
                      " error(s), first: " + errors.front() + ")");
  }
  return submitTree(core_, std::move(tree), std::move(spec), packName, packVersion, true);
}

std::vector<Engine::TaskTypeInfo> Engine::loadedTaskTypes() const {
  std::vector<TaskTypeInfo> out;
  std::lock_guard<std::mutex> lk(core_->mu);
  for (const auto& p : core_->packs) {
    for (const auto& [taskType, task] : p->manifest.tasks) {
      out.push_back(TaskTypeInfo{taskType, p->manifest.name, p->manifest.version});
    }
  }
  return out;
}

void Engine::loadPack(const std::string& manifestDir) {
  // pack.json(规范)或 pack.yaml(可选,YAML 支持编译启用时)
  nlohmann::json j;
  std::string manifestFormat;
  {
    std::string err;
    if (!detail::readManifestFile(manifestDir, &j, &manifestFormat, &err)) {
      throw std::runtime_error("loadPack: " + err);
    }
  }
  auto manifest = parsePackManifest(j);

  // requires:依赖 pack 必须已加载且版本达标(拆包有依赖顺序保障)
  {
    std::lock_guard<std::mutex> lk(core_->mu);
    for (const auto& req : manifest.requires) {
      bool satisfied = false;
      for (const auto& p : core_->packs) {
        if (p->manifest.name != req.pack) continue;
        if (req.min_version.empty() ||
            !detail::EngineCore::versionLess(p->manifest.version,
                                             req.min_version)) {
          satisfied = true;
          break;
        }
      }
      if (!satisfied) {
        throw std::runtime_error(
            "loadPack[" + manifest.name + "]: requires pack '" + req.pack +
            "' >= " + (req.min_version.empty() ? "any" : req.min_version) +
            " (load dependencies first)");
      }
    }
  }

  // 加载即校验:每棵树可解析、schema 数据流通过——CI 加载全部 pack 即门禁
  for (const auto& [taskType, task] : manifest.tasks) {
    const std::string path = manifestDir + "/" + manifest.trees_dir + "/" +
                             task.tree + ".xml";
    std::shared_ptr<BT::Tree> tree;
    try {
      tree = core_->createTree(path, detail::EngineCore::TreeSource::File);
    } catch (const std::exception& e) {
      throw std::runtime_error("loadPack[" + manifest.name + " v" +
                               manifest.version + "] task '" + taskType +
                               "': " + e.what());
    }
    std::vector<std::string> errors;
    const auto defs = parseSlotSchema(task.schema, errors);
    detail::validateTreeKeys(*tree, defs, errors);
    detail::validateYieldPoints(*tree, errors);
    detail::validatePhases(*tree, nullptr, errors);
    detail::validateCompensableNesting(*tree, errors);
    if (!errors.empty()) {
      std::string joined;
      for (const auto& e : errors) joined += "\n  - " + e;
      throw std::runtime_error("loadPack[" + manifest.name + " v" +
                               manifest.version + "] task '" + taskType +
                               "':" + joined);
    }
  }

  // 先取出 move 后仍需要的字段(push_back 会 move 掉 manifest)
  const std::string packName = manifest.name;
  const std::string packVersion = manifest.version;
  {
    std::lock_guard<std::mutex> lk(core_->mu);
    for (const auto& p : core_->packs) {
      if (p->manifest.name == packName && p->manifest.version == packVersion) {
        throw std::runtime_error("loadPack: pack '" + packName + "' v" +
                                 packVersion + " already loaded");
      }
    }
    for (const auto& [taskType, task] : manifest.tasks) {
      for (const auto& [code, desc] : task.failure_codes) {
        core_->failure_codes->declare(code, desc);
      }
    }
    core_->packs.push_back(std::make_shared<const detail::EngineCore::PackEntry>(
        detail::EngineCore::PackEntry{std::move(manifest), manifestDir}));
  }
  core_->logf(LogLevel::Info, "pack '" + packName + "' v" + packVersion +
                                 " loaded (" + manifestFormat + ")");
}

TaskHandle Engine::submitTask(TaskSpec spec) {
  if (spec.task_id.empty()) {
    spec.task_id = detail::generateTaskId();
  }
  detail::ResumeSource source;
  try {
    source = detail::resumeSource(spec.resume_journal);
  } catch (const std::exception& e) {
    return TaskHandle("invalid resume journal: " + std::string(e.what()));
  }
  if ((!source.type.empty() && source.type != spec.task_type) ||
      (!source.pack.empty() && !spec.pack_name.empty() && source.pack != spec.pack_name) ||
      (!source.version.empty() && !spec.pack_version.empty() &&
       source.version != spec.pack_version)) {
    return TaskHandle("resume journal task type or pack version mismatch");
  }
  if (!source.version.empty()) spec.pack_version = source.version;
  if ((source.hasSubmission && (source.pack.empty() || source.version.empty())) ||
      (!spec.resume_journal.empty() && spec.pack_version.empty())) {
    return TaskHandle("resume requires the original pack identity and version");
  }
  const auto& packName = source.pack.empty() ? spec.pack_name : source.pack;
  const auto entry = core_->resolveTask(spec.task_type, packName,
                                        spec.pack_version, spec.task_id);
  if (!entry) {
    std::string reason = "no loaded pack provides task_type '" + spec.task_type + "'";
    if (!spec.pack_version.empty()) reason += " at version '" + spec.pack_version + "'";
    if (!packName.empty()) reason += " in pack '" + packName + "'";
    core_->logf(LogLevel::Error, "submitTask: " + reason);
    return TaskHandle(reason);
  }
  const auto& task = entry->manifest.tasks.at(spec.task_type);
  if (!spec.params.is_object()) return TaskHandle("params must be a JSON object");
  if (spec.schema.empty()) spec.schema = task.schema;
  if (spec.timeout_ms == 0) {
    spec.timeout_ms = task.timeout_ms;
  }
  // slot_defaults:提交未给的键用 pack 声明的默认值(变体不 fork 的机制)
  for (auto it = task.slot_defaults.begin(); it != task.slot_defaults.end();
       ++it) {
    if (!spec.params.contains(it.key())) {
      spec.params[it.key()] = it.value();
    }
  }
  const std::string path = entry->dir + "/" + entry->manifest.trees_dir +
                           "/" + task.tree + ".xml";
  return submitFromFile(path, std::move(spec), entry->manifest.name,
                        entry->manifest.version);
}

bool Engine::activatePackVersion(const std::string& pack, const std::string& version) {
  std::lock_guard<std::mutex> lock(core_->mu);
  const auto exists = std::any_of(core_->packs.begin(), core_->packs.end(), [&](const auto& entry) {
    return entry->manifest.name == pack && entry->manifest.version == version;
  });
  if (!exists) return false;
  core_->active_pack_versions.insert_or_assign(pack, version);
  if (core_->canary.pack == pack) core_->canary = {};
  return true;
}

std::string Engine::checkRecoveryPack(const nlohmann::json& journal) const {
  try {
    const auto source = detail::resumeSource(journal);
    if (source.pack.empty() || source.version.empty() || source.type.empty()) {
      return "recovery journal must identify the original pack, version and task type";
    }
    const auto entry = core_->resolveTask(source.type, source.pack, source.version, "");
    if (!entry) {
      return "original pack unavailable: '" + source.pack + "' v" + source.version +
             " for task '" + source.type + "'";
    }
    const auto& spec = entry->manifest.tasks.at(source.type);
    const auto path = entry->dir + "/" + entry->manifest.trees_dir + "/" + spec.tree + ".xml";
    auto tree = core_->createTree(path, detail::EngineCore::TreeSource::File);
    std::vector<std::string> errors;
    const auto defs = parseSlotSchema(spec.schema, errors);
    detail::validateTreeKeys(*tree, defs, errors);
    detail::validateYieldPoints(*tree, errors);
    detail::validatePhases(*tree, nullptr, errors);
    detail::validateCompensableNesting(*tree, errors);
    return errors.empty() ? std::string() : errors.front();
  } catch (const std::exception& error) {
    return error.what();
  }
}

void Engine::setCanary(const std::string& packName, const std::string& version,
                       int percent) {
  std::lock_guard<std::mutex> lk(core_->mu);
  core_->canary = {packName, version, std::clamp(percent, 0, 100)};
}

std::vector<std::string> Engine::validateTask(BT::Tree& tree,
                                              const TaskSpec& spec) const {
  std::vector<std::string> errors;
  const auto defs = parseSlotSchema(spec.schema, errors);
  if (!spec.params.is_object()) {
    errors.push_back("params must be a JSON object");
  } else if (spec.params.contains("task_id") || spec.params.contains("@task_id") ||
             spec.params.contains("task_type") || spec.params.contains("@task_type")) {
    errors.push_back("task_id and task_type are reserved blackboard keys");
  }
  auto slotErrors = validateSlotsAgainstSchema(defs, spec.params);
  errors.insert(errors.end(), slotErrors.begin(), slotErrors.end());
  if (!defs.empty()) {
    // schema 未启用时跳过 L2 数据流检查(向后兼容既有任务)
    detail::validateTreeKeys(tree, defs, errors);
  }
  if (!detail::validateYieldPoints(tree, errors) && spec.preemptible) {
    errors.emplace_back("a preemptible task requires at least one YieldPoint");
  }
  detail::validatePhases(tree, &spec, errors);
  detail::validateCompensableNesting(tree, errors);
  // 加载期警告(不阻断):副作用装饰器位于 reactive 父层下会被 halt
  // 复位并重跑(BT reactive 语义),副作用随之重复
  for (const auto& w : detail::warnSideEffectsUnderReactive(tree)) {
    core_->logf(LogLevel::Warn, "validation warning: " + w);
  }
  for (const auto& e : errors) {
    core_->logf(LogLevel::Error, "validation: " + e);
  }
  return errors;
}

std::vector<std::string> Engine::validate(const std::string& xmlText,
                                          const nlohmann::json& schema) {
  std::vector<std::string> errors;
  std::shared_ptr<BT::Tree> tree;
  try {
    tree = core_->createTree(xmlText, detail::EngineCore::TreeSource::Text);
  } catch (const std::exception& e) {
    errors.push_back(std::string("parse error: ") + e.what());
    return errors;
  }
  const auto defs = parseSlotSchema(schema, errors);
  detail::validateTreeKeys(*tree, defs, errors);
  detail::validateYieldPoints(*tree, errors);
  detail::validatePhases(*tree, nullptr, errors);
  detail::validateCompensableNesting(*tree, errors);
  return errors;
}

void Engine::setLimits(const EngineLimits& limits) {
  // Transfer ownership under the lock, free potentially large JSON snapshots outside it.
  decltype(core_->retained_blackboards) evicted;
  {
    std::lock_guard<std::mutex> lk(core_->mu);
    core_->limits = limits;
    auto& history = core_->retained_blackboards;
    while (history.size() > limits.max_retained_blackboards)
      evicted.insert(history.extract(history.begin()));
    core_->trimEventsLocked();
    core_->fallback_tick_ms = limits.fallback_tick_ms;
  }
  core_->scheduler.setLimits(limits.max_pending_jobs,
                             limits.max_pending_timers);
}

void Engine::advanceTime(uint64_t ms) {
  if (!core_->scheduler.advanceVirtualTime(ms)) {
    core_->logf(LogLevel::Warn,
                "advanceTime ignored: engine is not in virtual-clock mode");
  }
}

void Engine::setExternalLoop(bool enable) {
  core_->scheduler.setManualMode(enable);
}

FrameStats Engine::advanceFrame(uint64_t delta_ms, FrameBudget budget) {
  return core_->scheduler.advanceFrame(delta_ms, budget);
}

size_t Engine::poll() {
  return core_->scheduler.poll();
}

void Engine::declareFailureCodes(
    const std::map<std::string, std::string>& codes) {
  for (const auto& [code, desc] : codes) {
    core_->failure_codes->declare(code, desc);
  }
}

void Engine::setWatchdog(std::chrono::milliseconds interval,
                         bool halt_on_trigger, WatchdogCallback cb) {
  std::lock_guard<std::mutex> lk(core_->mu);
  core_->watchdog_ms = static_cast<uint64_t>(std::max<int64_t>(0, interval.count()));
  core_->watchdog_halt = halt_on_trigger;
  core_->watchdog_cb = std::move(cb);
}

TaskHandle Engine::submitTree(const std::shared_ptr<detail::EngineCore>& core_,
                              std::shared_ptr<BT::Tree> tree, TaskSpec spec,
                              const std::string& packName,
                              const std::string& packVersion, bool fromFile,
                              std::function<void(TaskState)> joined, detail::EngineCore* history) {
  std::optional<std::pair<std::string, size_t>> inheritedInfo;
  if (spec.resume_journal.is_null()) spec.resume_journal = nlohmann::json::array();
  if (!spec.resume_journal.is_array()) return TaskHandle("resume_journal must be an array");
  detail::ResumeSource source;
  try {
    source = detail::resumeSource(spec.resume_journal);
    if ((!source.pack.empty() && source.pack != packName) ||
        (!source.version.empty() && source.version != packVersion) ||
        (!source.type.empty() && source.type != spec.task_type)) {
      return TaskHandle("resume journal does not match the requested task or tree pack");
    }
  } catch (const std::exception& e) {
    return TaskHandle("invalid resume journal: " + std::string(e.what()));
  }
  constexpr uint64_t maxDelay = std::chrono::milliseconds::max().count();
  if (spec.delay_ms > maxDelay || spec.deadline_ms > maxDelay || spec.timeout_ms > maxDelay || spec.watchdog_ms > maxDelay ||
      spec.compensation_timeout_ms > maxDelay) {
    return TaskHandle("task timeout or watchdog exceeds the supported duration");
  }
  std::vector<std::string> parseErrors;  // schema 格式问题已在 validateTask 上报
  const auto defs = parseSlotSchema(spec.schema, parseErrors);
  // 跨任务黑板继承(M9):先并入历史快照再校验/注入(params 同键覆盖)
  if (!spec.inherit_blackboard_from.empty()) {
    size_t inheritedKeys = 0;
    const auto inheritError = (history ? history : core_.get())->mergeInheritedBlackboard(spec, &inheritedKeys);
    if (!inheritError.empty()) return TaskHandle(inheritError);
    // 继承键与 params 同受 L1 校验(未声明/类型不符同样拒绝):
    // validateTask 在合并前已跑过,对合并后的 params 需补跑
    const auto l1 = validateSlotsAgainstSchema(defs, spec.params);
    if (!l1.empty()) return TaskHandle(l1.front());
    inheritedInfo = std::make_pair(spec.inherit_blackboard_from, inheritedKeys);
  }
  detail::injectSlots(*tree, spec, defs);
  auto ctx = std::make_shared<detail::TaskContext>();
  ctx->joined = std::move(joined);
  ctx->task_id = spec.task_id;
  ctx->task_type = spec.task_type;
  if (inheritedInfo) {
    ctx->inherited_from = inheritedInfo->first;
    ctx->inherited_keys = inheritedInfo->second;
  }
  std::shared_ptr<const SchedulingOptions> policy;
  {
    std::lock_guard<std::mutex> lock(core_->mu);
    policy = core_->policy;
  }
  try {
    ctx->priority = policy->priority_for ? policy->priority_for(spec) : spec.priority;
  } catch (...) {
    return TaskHandle("priority policy threw");
  }
  ctx->requests = std::move(spec.requests);
  ctx->phases = std::move(spec.resource_phases);
  ctx->dedup_key = std::move(spec.dedup_key);
  ctx->delayed = spec.delay_ms != 0;
  if (ctx->delayed && spec.resource_policy == ResourcePolicy::Reject)
    return TaskHandle("delayed tasks require Queue or Preempt");
  ctx->resources = std::move(spec.resources);
  std::sort(ctx->resources.begin(), ctx->resources.end());
  ctx->resources.erase(std::unique(ctx->resources.begin(), ctx->resources.end()), ctx->resources.end());
  if (!ctx->resources.empty() && ctx->resources.front().empty()) {
    return TaskHandle("resource names must not be empty");
  }
  for (const auto& name : ctx->resources) ctx->requests.push_back({name});
  ctx->resource_policy = spec.resource_policy;
  ctx->preemptible = spec.preemptible;
  ctx->compensation_timeout_ms = spec.compensation_timeout_ms;
  ctx->trace_nodes = spec.trace_nodes;
  ctx->node_stats->trace_enabled = spec.trace_nodes;
  ctx->submitted_ms = ctx->entered_ms = core_->clock->nowMs();
  if (spec.deadline_ms) ctx->deadline_at = ctx->submitted_ms + spec.deadline_ms;
  ctx->native_polling = detail::needsNativeWakePolling(*tree);
  // Legacy logs have no lineage. Keep compatibility when extending one,
  // including when a restart was interrupted before re-emitting its checkpoints.
  ctx->recovery_id = spec.resume_journal.empty() ? detail::generateTaskId()
                                                 : source.recoveryId;
  ctx->from_file = fromFile;
  ctx->pack_name = packName;
  ctx->pack_version = packVersion;
  ctx->tree = tree;
  ctx->resumed = !spec.resume_journal.empty();
  // 节点计时:订阅全树状态迁移(相对任务提交时刻);迁移同时刷新活动戳
  ctx->activity->store(
      static_cast<int64_t>(core_->clock->nowMs()));
  ctx->trace = std::make_shared<detail::TaskTraceLogger>(
      tree->rootNode(), ctx->node_stats, ctx->activity, core_->clock);
  // Groot2 实时可视化(M7):端口被占用等异常只告警,不影响任务执行。
  // BT.CPP 以 BTCPP_GROOT_INTERFACE 编译期开关裁剪 Groot2Publisher 符号
  // (无导出宏,库无法探测),由 NEBULABT_WITH_GROOT2 同步决定
#ifndef NEBULABT_NO_GROOT2
  if (spec.groot2_port != 0) {
    try {
      ctx->groot2 = std::make_shared<BT::Groot2Publisher>(*tree,
                                                          spec.groot2_port);
    } catch (const std::exception& e) {
      core_->logf(LogLevel::Warn, "groot2 publisher on port " +
                     std::to_string(spec.groot2_port) + " failed: " + e.what());
    }
  }
#else
  if (spec.groot2_port != 0) {
    core_->logf(LogLevel::Warn,
                "groot2_port ignored: built without Groot2 support "
                "(-DNEBULABT_WITH_GROOT2=ON to enable)");
  }
#endif
  std::unordered_map<std::string, bool> relevantAttempt;
  for (const auto& e : spec.resume_journal) {
    if (!e.is_object() || !e.contains("event")) continue;
    if (!source.recoveryId.empty()) {
      if (!e.contains("task_id") || !e["task_id"].is_string()) continue;
      const auto& id = e["task_id"].get_ref<const std::string&>();
      if (e["event"] == "submitted") {
        const auto data = e.find("data");
        const bool sameRun = data != e.end() && data->is_object() &&
                             data->contains("recovery_id") &&
                             (*data)["recovery_id"] == source.recoveryId;
        relevantAttempt[id] = sameRun;
      }
      if (!relevantAttempt[id]) continue;
    }
    const auto dataIt = e.find("data");
    if (e["event"] == "submitted" && dataIt != e.end() &&
        dataIt->is_object() && dataIt->contains("operation_history")) {
      const auto& history = (*dataIt)["operation_history"];
      if (!history.is_array()) return TaskHandle("invalid durable operation history");
      for (const auto& operation : history) {
        if (auto error = detail::readOperationRecord(*ctx, operation, operation.contains("result"));
            !error.empty()) return TaskHandle(error);
      }
    }
    const bool committed = e["event"] == "operation_committed";
    if (committed || e["event"] == "operation_intent") {
      if (dataIt == e.end()) return TaskHandle("missing durable operation record");
      if (auto error = detail::readOperationRecord(*ctx, *dataIt, committed); !error.empty()) {
        return TaskHandle(error);
      }
      continue;
    }
    if (e["event"] != "checkpoint") continue;
    if (!e.contains("data") || !e["data"].is_object()) {
      return TaskHandle("invalid checkpoint event in resume journal");
    }
    const auto& data = e["data"];
    if (!data.contains("id") || !data["id"].is_string() ||
        !data.contains("blackboard") || !data["blackboard"].is_object() ||
        (data.contains("blackboard_types") && !data["blackboard_types"].is_object())) {
      return TaskHandle("invalid checkpoint identity or snapshot in resume journal");
    }
    ctx->resume_checkpoints[data["id"].get<std::string>()] =
        {data["blackboard"], data.value("blackboard_types", nlohmann::json::object())};
  }
  auto* core = core_.get();
  std::vector<Scheduler::TimerSpec> timers;
  if (spec.timeout_ms > 0) {
    const auto timeoutMs = spec.timeout_ms;
    timers.push_back({std::chrono::milliseconds(timeoutMs),
                      [core, ctx, timeoutMs] { core->timeoutTask(ctx, timeoutMs); }});
  }
  if (spec.delay_ms) {
    timers.push_back({std::chrono::milliseconds(spec.delay_ms), [core, ctx] {
      {
        std::lock_guard<std::mutex> lock(core->mu);
        if (ctx->finished.load()) return;
        ctx->delayed = false;
        ctx->queued_ms = core->clock->nowMs();
      }
      core->dispatchResourceQueue();
    }});
  }
  if (ctx->native_polling) {
    timers.push_back({std::chrono::milliseconds(5), [core, ctx] {
      if (detail::isExecuting(ctx->state.load()) &&
          ctx->tree->sleep(std::chrono::milliseconds(0))) {
        core->tickTask(ctx);
      }
    }, true});
  }

  std::string rejectReason;
  {
    std::lock_guard<std::mutex> lk(core->mu);
    std::unique_lock<std::mutex> poolLock, capacityLock;
    detail::PoolState::Shard* shard = nullptr;
    auto* pool = core->pool.get();
    if (core->shutting_down) {
      rejectReason = "engine is shutting down";
    } else if (policy != core->policy) {
      rejectReason = "scheduling configuration changed during submission";
    } else if (!pool && core->active.count(spec.task_id)) {
      rejectReason = "task_id '" + spec.task_id + "' is already active";
    } else if (ctx->resumed && !ctx->recovery_id.empty() &&
               std::any_of(core->active.begin(), core->active.end(), [&](const auto& active) {
                 return active.second->recovery_id == ctx->recovery_id;
               })) {
      rejectReason = "a recovery attempt for this lineage is already active";
    } else if (core->limits.max_active_tasks &&
               core->active.size() >= core->limits.max_active_tasks) {
      rejectReason = "max_active_tasks=" + std::to_string(core->limits.max_active_tasks) +
                     " reached";
    } else {
      if (pool) {
        shard = &pool->shard(spec.task_id);
        poolLock = std::unique_lock<std::mutex>(shard->mu);
        if (pool->limit) capacityLock = std::unique_lock<std::mutex>(pool->capacity_mu);
        if (pool->closed) rejectReason = "engine pool closed";
        else if (shard->active.count(spec.task_id)) rejectReason = "duplicate active pool task ID";
        else if (pool->limit && pool->active.load() >= pool->limit)
          rejectReason = "pool active task limit reached";
        if (!rejectReason.empty()) ++shard->rejected;
      }
      if (rejectReason.empty()) rejectReason = core->reserveTask(ctx);
    }
    if (rejectReason.empty()) {
      const auto watchdogMs = spec.watchdog_ms > 0 ? spec.watchdog_ms : core->watchdog_ms;
      if (watchdogMs > 0) {
        timers.push_back({std::chrono::milliseconds(watchdogMs), [core, ctx, watchdogMs] {
          core->checkWatchdog(ctx, watchdogMs);
        }, true});
      }
      // Stage the index before scheduling. Readers cannot see a rejected task.
      if (shard)
        shard->active.emplace(spec.task_id, detail::PoolState::Entry{core->worker_index, ctx});
      core->active.emplace(spec.task_id, ctx);
      if (!core->scheduler.postTask([core, ctx] {
            if (!ctx->inherited_from.empty()) {
              core->appendJournal(ctx, "blackboard_inherited",
                                  {{"source", ctx->inherited_from},
                                   {"keys", ctx->inherited_keys}});
            }
            core->recordSubmitted(ctx);
            if (ctx->runnable.load()) {
              core->tickTask(ctx);
            } else {
              core->appendJournal(ctx, "resource_queued", {{"resources", ctx->resources},
                                                         {"priority", ctx->priority}});
              core->dispatchResourceQueue();
            }
          }, std::move(timers), ctx->timers)) {
        if (shard) shard->active.erase(spec.task_id);
        core->active.erase(spec.task_id);
        core->releaseTaskReservation(ctx);
        rejectReason = "scheduler queue full or stopped, or timer capacity exceeded";
      } else if (pool) {
        core->routing_load.store(core->active.size(), std::memory_order_relaxed);
        pool->admitted();
      }
    }
  }
  if (!rejectReason.empty()) {
    core->logf(LogLevel::Error, "submit rejected: " + rejectReason +
                                " (task '" + spec.task_id + "')");
    return TaskHandle(rejectReason);
  }
  return TaskHandle(ctx, core_);
}

size_t Engine::activeTaskCount() const {
  std::lock_guard<std::mutex> lock(core_->mu);
  return core_->active.size();
}

std::vector<TaskHandle> Engine::activeTasks() const {
  std::vector<TaskHandle> handles;
  {
    std::lock_guard<std::mutex> lock(core_->mu);
    handles.reserve(core_->active.size());
    for (const auto& entry : core_->active) handles.push_back(TaskHandle(entry.second, core_));
  }
  std::sort(handles.begin(), handles.end(), [](const TaskHandle& a, const TaskHandle& b) {
    return a.taskId() < b.taskId();
  });
  return handles;
}

void Engine::onStateChanged(StateCallback cb) {
  auto replacement = cb ? std::make_shared<const StateCallback>(std::move(cb)) : nullptr;
  std::lock_guard<std::mutex> lock(core_->mu);
  core_->state_callback.swap(replacement);
}

void Engine::onFinished(FinishedCallback cb) {
  std::lock_guard<std::mutex> lk(core_->mu);
  core_->on_finished = std::move(cb);
}

void Engine::setJournalSink(JournalSink cb) {
  std::lock_guard<std::mutex> lk(core_->mu);
  core_->journal_sink = std::move(cb);
}

void Engine::setDurableJournalSink(DurableJournalSink cb) {
  std::lock_guard<std::mutex> lock(core_->mu);
  core_->durable_journal_sink = std::move(cb);
}

bool Engine::publishSignal(const std::string& name, nlohmann::json value) {
  return core_->publishSignal(name, std::move(value));
}

void Engine::setLogger(LogCallback cb) {
  std::lock_guard<std::mutex> lk(core_->mu);
  core_->log = std::move(cb);
}

} // namespace nebulabt
