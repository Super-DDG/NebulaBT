#include "group_persistence.hpp"
#include <stdexcept>

namespace nebulabt::detail {
namespace {
using Json = nlohmann::json;
using C = ChildStatus;
Json requests(const std::vector<ResourceRequest>& list) {
  auto out = Json::array();
  for (const auto& item : list)
    out.push_back({item.name, item.mode, item.units});
  return out;
}
// Persist the complete execution contract. Changing an action implementation
// also requires a new application-supplied workflow identity.
Json definition(const TaskGroup& plan, const std::string& id) {
  Json tasks = Json::array();
  for (const auto& task : plan.tasks) {
    const auto& s = task.spec;
    if (!s.inherit_blackboard_from.empty())
      throw std::invalid_argument("durable groups cannot inherit volatile blackboards");
    Json phases = Json::object();
    for (const auto& item : s.resource_phases)
      phases[item.first] = requests(item.second);
    tasks.push_back(Json::array({task.name,
                                 task.xml,
                                 task.depends_on,
                                 s.task_id,
                                 s.task_type,
                                 s.params,
                                 s.schema,
                                 s.timeout_ms,
                                 s.watchdog_ms,
                                 s.resume_journal,
                                 s.pack_version,
                                 s.resources,
                                 s.groot2_port,
                                 s.resource_policy,
                                 s.priority,
                                 s.preemptible,
                                 s.compensation_timeout_ms,
                                 s.trace_nodes,
                                 s.pack_name,
                                 requests(s.requests),
                                 phases,
                                 s.dedup_key,
                                 s.deadline_ms,
                                 s.delay_ms}));
  }
  return Json{{"format", 1},
              {"group_id", id},
              {"tasks", tasks},
              {"policy", plan.failure_policy},
              {"parallel", plan.max_parallel}};
}
const char* label(C status) {
  switch (status) {
  case C::Pending:
    return "pending";
  case C::Active:
    return "intent";
  case C::Succeeded:
    return "succeeded";
  case C::Failed:
    return "failed";
  case C::Canceled:
    return "canceled";
  case C::Skipped:
    return "skipped";
  case C::Rejected:
    return "rejected";
  }
  throw std::runtime_error("invalid child status");
}
C parse(const Json& status) {
  for (auto c :
       {C::Pending, C::Active, C::Succeeded, C::Failed, C::Canceled, C::Skipped, C::Rejected})
    if (status == label(c))
      return c;
  throw std::runtime_error("invalid persisted child status");
}
} // namespace

bool GroupPersistence::save(const std::vector<ChildResult>& results, bool canceled) {
  if (!session)
    return true;
  if (!error.empty())
    return false;
  try {
    Json rows = Json::array();
    for (const auto& r : results)
      rows.push_back({{"name", r.name},
                      {"status", label(r.status)},
                      {"attempt", r.attempt},
                      {"reason", r.reason}});
    session->save({{"definition", identity}, {"canceled", canceled}, {"children", rows}});
    return true;
  } catch (const std::exception& e) {
    error = "group snapshot failed: " + std::string(e.what());
  } catch (...) {
    error = "group snapshot failed";
  }
  return false;
}

void GroupPersistence::initialize(const TaskGroup& plan, const GroupRecovery& options,
                                  std::vector<ChildResult>& results, bool& canceled) {
  if (!options.store || options.group_id.empty())
    throw std::invalid_argument("group store and group_id required");
  identity = definition(plan, options.group_id);
  owner = options.store;
  session = owner->open();
  if (!session)
    throw std::runtime_error("cannot open group store");
  auto data = session->load();
  if (options.mode == RecoveryMode::Create) {
    if (data)
      throw std::runtime_error("group snapshot already exists");
  } else {
    if (!data)
      throw std::runtime_error("missing group snapshot");
    if (data->at("definition").dump() != identity.dump())
      throw std::runtime_error("group definition mismatch");
    canceled = data->at("canceled").get<bool>();
    const auto& rows = data->at("children");
    if (!rows.is_array() || rows.size() != results.size())
      throw std::runtime_error("invalid group snapshot size");
    std::map<std::string, C> statuses;
    for (size_t i = 0; i < results.size(); ++i) {
      auto& r = results[i];
      const auto& row = rows.at(i);
      if (row.at("name") != r.name || !row.at("attempt").is_number_unsigned())
        throw std::runtime_error("invalid group child record");
      r.attempt = row.at("attempt").get<uint64_t>();
      r.status = parse(row.at("status"));
      r.reason = row.at("reason").get<std::string>();
      if ((!r.attempt && r.status != C::Pending && r.status != C::Skipped) ||
          r.attempt == UINT64_MAX)
        throw std::runtime_error("invalid group attempt");
      statuses.emplace(r.name, r.status);
    }
    for (size_t i = 0; i < results.size(); ++i) {
      auto& r = results[i];
      if (r.status == C::Pending || r.status == C::Skipped)
        continue;
      for (const auto& parent : plan.tasks[i].depends_on)
        if (statuses.at(parent) != C::Succeeded)
          throw std::runtime_error("invalid dependency history");
    }
    for (size_t i = 0; i < results.size(); ++i) {
      auto& r = results[i];
      if (r.status == C::Active) {
        const UncertainChild child{options.group_id, r.name, plan.tasks[i].spec.task_id, r.attempt};
        auto decision = options.reconcile ? options.reconcile(child) : Resolution::Unknown;
        if (decision == Resolution::Succeeded)
          r.status = C::Succeeded;
        else if (decision == Resolution::Failed)
          r.status = C::Failed;
        else if (decision == Resolution::Retry && !canceled)
          r.status = C::Pending;
        else
          throw std::runtime_error("UNKNOWN_OUTCOME: " + child.name + " task_id=" + child.task_id +
                                   " attempt=" + std::to_string(child.attempt));
        r.reason = r.status == C::Pending ? "" : "reconciled";
      }
      r.restored = r.status != C::Pending;
    }
  }
  if (!save(results, canceled))
    throw std::runtime_error(error);
}
} // namespace nebulabt::detail
