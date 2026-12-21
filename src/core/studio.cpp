#include "nebulabt/core/studio.hpp"
#include "engine_core.hpp"
#include "nebulabt/version.hpp"
#include <filesystem>
#include <future>
#include "nebulabt/core/any_json.hpp"
#include <fstream>
#include <stdexcept>

namespace nebulabt {
namespace {
using Json = nlohmann::json;
const char* statusName(ChildStatus status) {
  switch (status) {
  case ChildStatus::Pending:
    return "PENDING";
  case ChildStatus::Active:
    return "ACTIVE";
  case ChildStatus::Succeeded:
    return "SUCCEEDED";
  case ChildStatus::Failed:
    return "FAILED";
  case ChildStatus::Canceled:
    return "CANCELED";
  case ChildStatus::Skipped:
    return "SKIPPED";
  case ChildStatus::Rejected:
    return "REJECTED";
  }
  return "UNKNOWN";
}
using Contexts = std::map<std::string, std::shared_ptr<detail::TaskContext>>;
Json readDetails(const Contexts& contexts, const StudioOptions& options, bool trees) {
  Json details = Json::object();
  for (const auto& [id, ctx] : contexts) {
    auto tree = ctx->tree;
    if (!tree || !tree->rootNode())
      continue;
    auto& row = details[id] = Json::object();
    if (trees)
      row["tree"] = detail::explainTreeNode(tree->rootNode(), "", ctx->node_stats.get());
    const auto keys = options.blackboard_keys.find(id);
    if (keys == options.blackboard_keys.end())
      continue;
    auto board = tree->rootBlackboard();
    auto& values = row["blackboard"] = Json::object();
    auto& omitted = row["board_omitted"] = Json::array();
    // Look up only selected entries. Never enumerate the rest of the blackboard.
    for (const auto& key : keys->second) {
      auto entry = board->getAnyLocked(key);
      if (!entry || entry->empty())
        continue;
      auto value = anyToJson(entry);
      if (value.is_null() || value.dump(-1, ' ', false, Json::error_handler_t::replace).size() >
                                 options.max_value_bytes) {
        omitted.push_back(key);
      } else
        values[key] = std::move(value);
    }
  }
  return details;
}
Json inspect(const TaskHandle& handle) {
  Json task = handle.snapshot();
  task.erase("reason");
  task.erase("failures");
  auto& errors = task["errors"] = Json::array();
  for (const auto& e : handle.failures())
    errors.push_back({{"node", e.node}, {"code", e.code}, {"attempt", e.attempt}});
  // Never copy arbitrary journal payloads, operation inputs or blackboard values.
  const auto journal = handle.journal();
  auto& log = task["log"] = Json::array();
  auto begin = journal.size() > 64 ? journal.size() - 64 : 0;
  task["log_omitted"] = begin;
  for (size_t i = begin; i < journal.size(); ++i) {
    const auto& e = journal[i];
    Json row = {{"event", e.event}, {"ms", e.elapsed_ms}, {"seq", e.sequence}};
    for (const auto* k : {"path", "node", "from", "to", "topic", "correlation_id", "code"})
      if (e.data.contains(k) && e.data.at(k).is_string())
        row[k] = e.data.at(k);
    log.push_back(std::move(row));
  }
  return task;
}
} // namespace
StudioRecorder::StudioRecorder(std::size_t capacity) : StudioRecorder(capacity, {}) {}
StudioRecorder::StudioRecorder(std::size_t capacity, StudioOptions options)
    : options_(std::move(options)), capacity_(capacity) {
  if (!options_.max_value_bytes || options_.inspection_timeout.count() <= 0)
    throw std::invalid_argument("invalid Studio inspection limits");
  for (const auto& [id, keys] : options_.blackboard_keys) {
    if (id.empty())
      throw std::invalid_argument("missing Studio task ID");
    for (const auto& key : keys)
      if (key.empty() || key.front() == '@' || key == "task_id" || key == "task_type")
        throw std::invalid_argument("invalid Studio blackboard key");
  }
  if (!capacity)
    throw std::invalid_argument("Studio requires at least one frame");
}

void StudioRecorder::capture(const Engine& engine,
                             const std::map<std::string, TaskGroupHandle>& groups,
                             const std::vector<TaskHandle>& retained, bool trees) {
  auto core = engine.core_;
  auto now = core->clock->nowMs();
  Json tasks = Json::array();
  std::map<std::string, TaskHandle> handles;
  auto remember = [&](const TaskHandle& task) {
    if (task.core_ != core)
      throw std::invalid_argument("task belongs to another engine");
    auto [it, inserted] = handles.emplace(task.taskId(), task);
    if (!inserted && it->second.ctx_ != task.ctx_)
      throw std::invalid_argument("ambiguous task ID in Studio frame");
  };
  for (const auto& h : retained)
    if (h)
      remember(h);
  for (const auto& h : engine.activeTasks())
    remember(h);
  Json workflows = Json::array();
  for (const auto& [name, group] : groups) {
    if (!group || name.empty())
      throw std::invalid_argument("invalid Studio group");
    Json children = Json::array();
    for (const auto& child : group.results()) {
      if (child.task)
        remember(child.task);
      children.push_back({{"name", child.name},
                          {"task_id", child.task.taskId()},
                          {"state", statusName(child.status)},
                          {"depends_on", child.depends_on},
                          {"attempt", child.attempt},
                          {"restored", child.restored}});
    }
    workflows.push_back({{"name", name},
                         {"state", toString(group.state())},
                         {"storage_error", !group.persistenceError().empty()},
                         {"children", std::move(children)}});
  }
  // Take one scheduler turn for all active trees. A timeout abandons the
  // response without leaving references into this recorder on the queue.
  Contexts pending, terminal;
  for (const auto& [id, h] : handles) {
    if (!trees && !options_.blackboard_keys.count(id))
      continue;
    (isTerminal(h.state()) ? terminal : pending).emplace(id, h.ctx_);
  }
  auto details = readDetails(terminal, options_, trees);
  std::string unavailable;
  if (!pending.empty()) {
    auto& scheduler = core->scheduler;
    {
      std::lock_guard<std::mutex> guard(scheduler.mu_);
      if (scheduler.manual_ || scheduler.loop_tid_ == std::this_thread::get_id())
        unavailable = "manual loop or scheduler callback";
    }
    if (!pending_inspection_.expired())
      unavailable = "previous inspection pending";
    if (unavailable.empty()) {
      auto expired = std::make_shared<std::atomic<bool>>(false);
      auto work = std::make_shared<std::packaged_task<Json()>>(
          [pending = std::move(pending), options = options_, trees, expired] {
            return expired->load() ? Json::object() : readDetails(pending, options, trees);
          });
      auto result = work->get_future();
      if (!scheduler.post([work] { (*work)(); }))
        unavailable = "scheduler unavailable";
      else if (result.wait_for(options_.inspection_timeout) != std::future_status::ready) {
        expired->store(true);
        pending_inspection_ = work;
        unavailable = "inspection timeout";
      } else
        details.update(result.get());
    }
  }
  for (const auto& [id, h] : handles) {
    auto row = inspect(h);
    if (details.contains(id))
      row.update(details.at(id));
    else if (!unavailable.empty() && (trees || options_.blackboard_keys.count(id)))
      row["inspection_error"] = unavailable;
    tasks.push_back(std::move(row));
  }

  Json messages = Json::array();
  {
    std::lock_guard<std::mutex> lock(core->mu);
    const auto& records = core->history;
    for (size_t i = records.size() > 128 ? records.size() - 128 : 0; i < records.size(); ++i) {
      const auto& e = records[i];
      messages.push_back({{"seq", e.sequence},
                          {"ms", e.timestamp_ms},
                          {"topic", e.topic},
                          {"kind", e.kind == EventKind::Command ? "COMMAND"
                                   : e.kind == EventKind::Ack   ? "ACK"
                                                                : "EVENT"},
                          {"id", e.correlation_id}});
    }
  }
  auto s = engine.schedulerStats();
  Json metrics = {{"max_queue_delay_ms", s.max_queue_delay_ms},
                  {"max_timer_lateness_ms", s.max_timer_lateness_ms},
                  {"max_action_start_ms", s.max_action_start_ms},
                  {"slow_starts", s.slow_starts},
                  {"current_job_ms", s.current_job_ms}};
  frames_.push_back({{"ms", now},
                     {"tasks", std::move(tasks)},
                     {"groups", std::move(workflows)},
                     {"leases", engine.resourceSnapshot()},
                     {"metrics", std::move(metrics)},
                     {"events", std::move(messages)},
                     {"event_stats", engine.eventStats()}});
  if (options_.publish_action_models) {
    // Skip a busy registry instead of blocking tree creation or publishing partial models.
    std::unique_lock<std::mutex> guard(core->create_mu, std::try_to_lock);
    auto& frame = frames_.back();
    if (!guard.owns_lock())
      frame["models_omitted"] = "busy";
    else {
      Json models = Json::array();
      size_t bytes = 0;
      for (const auto& name : core->registered_actions) {
        Json ports = Json::array();
        const auto& manifest = core->factory.manifests().at(name);
        for (const auto& [key, port] : manifest.ports) {
          const auto direction = port.direction() == BT::PortDirection::INPUT    ? "input_port"
                                 : port.direction() == BT::PortDirection::OUTPUT ? "output_port"
                                                                                 : "inout_port";
          ports.push_back(
              {{"name", key}, {"type", port.typeName()}, {"direction", direction}, {"value", ""}});
        }
        Json model = Json::array({name, std::move(ports)});
        bytes += model.dump(-1, ' ', false, Json::error_handler_t::replace).size() + 1;
        if (bytes > 65536)
          break;
        models.push_back(std::move(model));
      }
      if (bytes > 65536)
        frame["models_omitted"] = "size";
      else
        frame["action_models"] = std::move(models);
    }
  }
  if (frames_.size() > capacity_) {
    frames_.pop_front();
    ++dropped_;
  }
}
nlohmann::json StudioRecorder::report() const {
  return {{"format", "nebulabt.studio/1"},
          {"version", kVersion},
          {"dropped", dropped_},
          {"frames", frames_}};
}
void StudioRecorder::stream(std::ostream& output) const {
  if (frames_.empty())
    throw std::logic_error("no Studio frame");
  Json line = {{"format", "nebulabt.studio/1"},
               {"version", kVersion},
               {"frames", Json::array({frames_.back()})}};
  output << line.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n' << std::flush;
  if (!output)
    throw std::runtime_error("Studio stream write failed");
}
void StudioRecorder::write(const std::string& path) const {
  if (path.empty() || frames_.empty())
    throw std::invalid_argument("missing path or Studio frame");
  // Reserve a private staging directory beside the destination. Never truncate
  // another writer's staging file, including after an interrupted export.
  auto dir = std::filesystem::path(path + ".partial");
  if (!std::filesystem::create_directory(dir))
    throw std::runtime_error("Studio staging directory already exists");
  auto temp = dir / "report.json";
  try {
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(temp, std::ios::binary | std::ios::trunc);
    out << report().dump();
    out.close();
    std::filesystem::rename(temp, path);
  } catch (...) {
    std::error_code ec;
    std::filesystem::remove(temp, ec);
    std::filesystem::remove(dir, ec);
    throw;
  }
  std::filesystem::remove(dir);
}
} // namespace nebulabt
