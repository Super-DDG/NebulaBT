#include "engine_core.hpp"
#include <utility>
#include <algorithm>
#include <random>

namespace nebulabt {
using Json = nlohmann::json;
namespace detail {
bool EngineCore::wakeEventReadersLocked() {
  // Coalesce scheduler work only. Each reader still sees every retained record.
  if (!event_pending) {
    if (!scheduler.postInternal([this] {
          std::vector<std::shared_ptr<TaskContext>> ready;
          {
            std::lock_guard<std::mutex> lock(mu);
            event_pending = false;
            for (const auto& item : active)
              if (!item.second->event_waits.empty())
                ready.push_back(item.second);
          }
          for (const auto& task : ready)
            requestTick(task);
        }))
      return false;
    event_pending = true;
  }
  return true;
}
void EngineCore::trimEventsLocked() {
  if (limits.max_events && history.size() > limits.max_events)
    wakeEventReadersLocked();
  while (limits.max_events && history.size() > limits.max_events) {
    history.pop_front();
    ++dropped;
  }
}

bool EngineCore::appendEventLocked(Event event) {
  if (shutting_down || event.topic.empty() || sequence == UINT64_MAX)
    return false;
  if (limits.max_events && history.size() >= limits.max_events &&
      limits.event_overflow == EventOverflow::RejectNewest) {
    ++rejected;
    return false;
  }
  if (!wakeEventReadersLocked())
    return false;
  event.timestamp_ms = clock->nowMs();
  event.sequence = sequence + 1;
  history.push_back(std::move(event));
  ++sequence;
  trimEventsLocked();
  return true;
}

EventRead EngineCore::readLocked(EventCursor& cursor) {
  const auto floor = sequence - history.size();
  if (cursor.after < floor || cursor.after > sequence)
    return {ReadStatus::Gap, {}};
  while (cursor.after < sequence) {
    const auto& e = history[cursor.after - floor];
    cursor.after = e.sequence;
    if ((!cursor.kind || *cursor.kind == e.kind) &&
        (cursor.topic.empty() || cursor.topic == e.topic) &&
        (cursor.correlation_id.empty() || cursor.correlation_id == e.correlation_id))
      return {ReadStatus::Ready, e};
  }
  return {};
}

std::optional<std::string> EngineCore::command(std::string topic, Json payload) {
  std::lock_guard<std::mutex> lock(mu);
  if (command_prefix.empty()) {
    std::random_device random;
    for (int i = 0; i < 4; ++i)
      command_prefix += std::to_string(random()) + "-";
  }
  auto id = command_prefix + std::to_string(sequence + 1);
  if (!appendEventLocked({0, 0, EventKind::Command, std::move(topic), id, std::move(payload)}))
    return {};
  return id;
}

std::optional<StateValue> EngineCore::stateLocked(const std::string& key, uint64_t age) {
  auto it = states.find(key);
  if (it == states.end())
    return {};
  auto elapsed = clock->nowMs() - it->second.updated_ms;
  if (it->second.ttl_ms && elapsed >= it->second.ttl_ms) {
    states.erase(it);
    return {};
  }
  if (age && elapsed > age)
    return {};
  return it->second;
}
} // namespace detail

EventCursor Engine::subscribe(std::string topic, std::optional<EventKind> kind,
                              std::string id) const {
  std::lock_guard<std::mutex> lock(core_->mu);
  return {core_->sequence, std::move(topic), kind, std::move(id)};
}
EventRead Engine::readEvent(EventCursor& cursor) const {
  std::lock_guard<std::mutex> lock(core_->mu);
  return core_->readLocked(cursor);
}
bool Engine::publishEvent(std::string topic, Json payload, std::string id) {
  std::lock_guard<std::mutex> lock(core_->mu);
  return core_->appendEventLocked(
      {0, 0, EventKind::Notification, std::move(topic), std::move(id), std::move(payload)});
}
std::optional<std::string> Engine::sendCommand(std::string topic, Json payload) {
  return core_->command(std::move(topic), std::move(payload));
}
bool Engine::acknowledge(const std::string& id, Json payload) {
  std::lock_guard<std::mutex> lock(core_->mu);
  for (const auto& e : core_->history) {
    if (e.correlation_id != id || e.kind == EventKind::Notification)
      continue;
    if (e.kind == EventKind::Ack)
      return false;
    if (std::any_of(core_->history.begin(), core_->history.end(), [&](const Event& item) {
          return item.kind == EventKind::Ack && item.correlation_id == id;
        }))
      return false;
    return core_->appendEventLocked({0, 0, EventKind::Ack, e.topic, id, std::move(payload)});
  }
  return false;
}
void Engine::discardEventsThrough(uint64_t seq) {
  std::lock_guard<std::mutex> lock(core_->mu);
  if (!core_->history.empty() && core_->history.front().sequence <= seq)
    core_->wakeEventReadersLocked();
  while (!core_->history.empty() && core_->history.front().sequence <= seq)
    core_->history.pop_front();
}
Json Engine::eventStats() const {
  std::lock_guard<std::mutex> lock(core_->mu);
  return {{"sequence", core_->sequence},
          {"retained", core_->history.size()},
          {"dropped", core_->dropped},
          {"rejected", core_->rejected}};
}
bool Engine::setState(std::string key, Json value, uint64_t ttl) {
  std::lock_guard<std::mutex> lock(core_->mu);
  if (key.empty() || core_->shutting_down)
    return false;
  auto now = core_->clock->nowMs();
  auto limit = core_->limits.max_state_keys;
  if (limit && !core_->states.count(key) && core_->states.size() >= limit) {
    for (auto it = core_->states.begin(); it != core_->states.end();) {
      const auto& s = it->second;
      if (s.ttl_ms && now - s.updated_ms >= s.ttl_ms)
        it = core_->states.erase(it);
      else
        ++it;
    }
    if (core_->states.size() >= limit)
      return false;
  }
  core_->states.insert_or_assign(std::move(key), StateValue{std::move(value), now, ttl});
  return true;
}
std::optional<StateValue> Engine::getState(const std::string& key, uint64_t age) const {
  std::lock_guard<std::mutex> lock(core_->mu);
  return core_->stateLocked(key, age);
}

namespace detail {
using Status = BT::NodeStatus;
template <class T> void output(BT::TreeNode& node, const char* key, const T& value) {
  if (std::as_const(node).config().output_ports.count(key)) {
    auto result = node.setOutput(key, value);
    if (!result)
      throw BT::RuntimeError(result.error());
  }
}
class CheckState final : public BT::ConditionNode {
  EngineCore* core_;

public:
  CheckState(const std::string& n, const BT::NodeConfig& c, EngineCore* core)
      : BT::ConditionNode(n, c), core_(core) {}
  static BT::PortsList providedPorts() {
    return {BT::InputPort<std::string>("key"), BT::InputPort<std::string>("equals"),
            BT::InputPort<uint64_t>("max_age_ms", 0, "Freshness limit"),
            BT::OutputPort<Json>("value")};
  }
  Status tick() override {
    auto key = getInput<std::string>("key").value();
    auto age = getInput<uint64_t>("max_age_ms").value();
    std::optional<StateValue> state;
    {
      std::lock_guard<std::mutex> lock(core_->mu);
      state = core_->stateLocked(key, age);
    }
    if (!state)
      return Status::FAILURE;
    if (config().input_ports.count("equals") &&
        Json::parse(getInput<std::string>("equals").value()) != state->value)
      return Status::FAILURE;
    output(*this, "value", state->value);
    return Status::SUCCESS;
  }
};
class SendCommand final : public BT::SyncActionNode {
  EngineCore* core_;

public:
  SendCommand(const std::string& n, const BT::NodeConfig& c, EngineCore* core)
      : BT::SyncActionNode(n, c), core_(core) {}
  static BT::PortsList providedPorts() {
    return {BT::InputPort<std::string>("topic"),
            BT::InputPort<std::string>("payload", "null", "JSON literal"),
            BT::OutputPort<std::string>("command_id")};
  }
  Status tick() override {
    if (!config().output_ports.count("command_id"))
      return Status::FAILURE;
    auto id = core_->command(getInput<std::string>("topic").value(),
                             Json::parse(getInput<std::string>("payload").value()));
    if (!id)
      return Status::FAILURE;
    output(*this, "command_id", *id);
    return Status::SUCCESS;
  }
};
template <bool Ack> class WaitRecord final : public BT::StatefulActionNode {
  EngineCore* core_;
  EventCursor cursor_;
  std::weak_ptr<TaskContext> task_;

public:
  WaitRecord(const std::string& n, const BT::NodeConfig& c, EngineCore* core)
      : BT::StatefulActionNode(n, c), core_(core) {}
  static BT::PortsList providedPorts() {
    if constexpr (Ack)
      return {BT::InputPort<std::string>("command_id"), BT::OutputPort<Json>("value")};
    return {BT::InputPort<std::string>("topic"), BT::InputPort<std::string>("correlation_id"),
            BT::InputPort<uint64_t>("after"), BT::OutputPort<uint64_t>("sequence"),
            BT::OutputPort<Json>("value")};
  }
  Status onStart() override {
    std::string id;
    (void)config().blackboard->get("@task_id", id);
    task_ = core_->findTask(id);
    cursor_ = {};
    if constexpr (Ack) {
      cursor_.kind = EventKind::Ack;
      cursor_.correlation_id = getInput<std::string>("command_id").value();
      if (cursor_.correlation_id.empty())
        return Status::FAILURE;
    } else {
      cursor_.kind = EventKind::Notification;
      cursor_.topic = getInput<std::string>("topic").value();
      if (cursor_.topic.empty())
        return Status::FAILURE;
      if (config().input_ports.count("correlation_id")) {
        cursor_.correlation_id = getInput<std::string>("correlation_id").value();
        if (cursor_.correlation_id.empty())
          return Status::FAILURE;
      }
      if (config().input_ports.count("after"))
        cursor_.after = getInput<uint64_t>("after").value();
      else {
        std::lock_guard<std::mutex> lock(core_->mu);
        cursor_.after = core_->sequence;
      }
    }
    return onRunning();
  }
  Status onRunning() override {
    auto task = task_.lock();
    if (!task)
      return Status::FAILURE;
    EventRead result;
    {
      std::lock_guard<std::mutex> lock(core_->mu);
      if constexpr (Ack) {
        // A reply may arrive before the tree enters this node. A retained reply
        // remains usable even when its command has just rolled out of history.
        cursor_.after = core_->sequence - core_->history.size();
        const auto known =
            std::any_of(core_->history.begin(), core_->history.end(), [&](const Event& e) {
              return e.kind != EventKind::Notification &&
                     e.correlation_id == cursor_.correlation_id;
            });
        if (!known)
          result.status = ReadStatus::Gap;
      }
      if (result.status != ReadStatus::Gap)
        result = core_->readLocked(cursor_);
      if (result.status == ReadStatus::Empty) {
        task->event_waits[this] = Ack ? "ack/" + cursor_.correlation_id : cursor_.topic;
        return Status::RUNNING;
      }
      task->event_waits.erase(this);
    }
    if (!result.event) {
      core_->appendJournal(task, "event_gap",
                           {{"node", fullPath()},
                            {"after", cursor_.after},
                            {"topic", cursor_.topic},
                            {"correlation_id", cursor_.correlation_id}});
      return Status::FAILURE;
    }
    output(*this, "value", result.event->payload);
    if constexpr (!Ack)
      output(*this, "sequence", result.event->sequence);
    if (task->trace_nodes)
      core_->appendJournal(task, "event_consumed",
                           {{"node", fullPath()},
                            {"sequence", result.event->sequence},
                            {"topic", result.event->topic},
                            {"correlation_id", result.event->correlation_id}});
    return Status::SUCCESS;
  }
  void onHalted() override {
    if (auto task = task_.lock()) {
      std::lock_guard<std::mutex> lock(core_->mu);
      task->event_waits.erase(this);
    }
  }
};
void EngineCore::registerEvents() {
  factory.registerNodeType<WaitRecord<false>>("WaitForEvent", this);
  factory.registerNodeType<WaitRecord<true>>("WaitForAck", this);
  factory.registerNodeType<CheckState>("CheckState", this);
  factory.registerNodeType<SendCommand>("SendCommand", this);
}
} // namespace detail
} // namespace nebulabt
