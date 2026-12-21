#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace nebulabt {
/// One job may tick several tree nodes. Wall time is checked between jobs.
/// A zero wall limit disables time checks for deterministic count-only dispatch.
struct FrameBudget {
  std::size_t max_jobs = 128;
  std::chrono::microseconds wall_time{2000};
};

struct FrameStats {
  std::uint64_t game_ms = 0;
  std::size_t jobs = 0;
  std::chrono::microseconds elapsed{};
  bool ready_remaining = false;
};
} // namespace nebulabt
