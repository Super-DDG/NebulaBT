#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace nebulabt {
struct TaskSpec;

enum class ResourceMode { Exclusive, Shared, Capacity };

struct ResourceRequest {
  std::string name;
  ResourceMode mode = ResourceMode::Exclusive;
  uint32_t units = 1;
};

enum class QueueOrder { Priority, Fifo, EarliestDeadline };
enum class ReservationMode { Strict, WorkConserving };

struct SchedulingOptions {
  QueueOrder order = QueueOrder::Priority;
  ReservationMode reservation = ReservationMode::Strict;
  uint64_t aging_interval_ms = 0;
  size_t max_running = 0;
  std::map<std::string, uint32_t> capacities;
  /// Optional base priority computed once per submission outside runtime locks.
  std::function<int(const TaskSpec&)> priority_for;
};
} // namespace nebulabt
