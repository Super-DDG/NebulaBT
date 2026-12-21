#pragma once
#include <behaviortree_cpp/contrib/json.hpp>
#include <cstdint>
#include <optional>
#include <string>

namespace nebulabt {
enum class EventKind { Notification, Command, Ack };
enum class EventOverflow { DropOldest, RejectNewest };
struct Event {
  uint64_t sequence = 0;
  uint64_t timestamp_ms = 0;
  EventKind kind = EventKind::Notification;
  std::string topic;
  std::string correlation_id;
  nlohmann::json payload;
};
/// Single-reader cursor. Copy for independent broadcast delivery.
struct EventCursor {
  uint64_t after = 0;
  std::string topic;
  std::optional<EventKind> kind;
  std::string correlation_id;
};
enum class ReadStatus { Empty, Ready, Gap };
struct EventRead {
  ReadStatus status = ReadStatus::Empty;
  std::optional<Event> event;
};
struct StateValue {
  nlohmann::json value;
  uint64_t updated_ms;
  uint64_t ttl_ms;
};
} // namespace nebulabt
