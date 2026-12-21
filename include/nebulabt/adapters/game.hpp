#pragma once
#include "nebulabt/core/engine.hpp"
#include <stdexcept>
#include <thread>

namespace nebulabt::game {
namespace detail {
class Wait final : public NebulaAction {
public:
  BT::PortsList providedPorts() const override { return {BT::InputPort<int>("ms")}; }
  BT::NodeStatus start(NebulaCtx& ctx, const Done& done) override {
    int ms = ctx.in<int>("ms", 0);
    if (ms <= 0) {
      ctx.fail("GAME_INTERVAL", "expected positive game milliseconds");
      return BT::NodeStatus::FAILURE;
    }
    if (!ctx.scheduleTimer(std::chrono::milliseconds(ms),
                           [done] { done(BT::NodeStatus::SUCCESS, {}); })) {
      ctx.fail("GAME_TIMER_UNAVAILABLE", "no timer capacity");
      return BT::NodeStatus::FAILURE;
    }
    return BT::NodeStatus::RUNNING;
  }
};
} // namespace detail

/// Install separately when integrating with an existing virtual external loop.
inline AdapterPlugin cadence() {
  return {"Game", "1",
          [](AdapterBuilder& b) { b.action("Wait", std::make_shared<detail::Wait>()); }};
}

/// Construct, drive and destroy on the host game thread. The host owns the frame rate.
class GameLoop final {
public:
  GameLoop() {
    engine_.setExternalLoop();
    engine_.installAdapter(cadence());
  }
  GameLoop(const GameLoop&) = delete;
  GameLoop& operator=(const GameLoop&) = delete;
  Engine& engine() noexcept { return engine_; }
  uint64_t nowMs() const { return clock_->nowMs(); }
  void setPaused(bool paused) {
    checkThread();
    paused_ = paused;
  }
  /// Integer thousandths: 500 = half speed, 1000 = real time.
  void setScale(unsigned permille) {
    checkThread();
    if (!permille || permille > 16000)
      throw std::invalid_argument("game scale must be 1..16000");
    scale_ = permille;
  }
  FrameStats tick(std::chrono::microseconds delta, FrameBudget budget = {}) {
    checkThread();
    if (delta.count() < 0 || delta > std::chrono::hours(1))
      throw std::invalid_argument("invalid frame delta");
    // Paused frames neither accrue time nor dispatch callbacks.
    if (paused_)
      return {nowMs(), 0, {}, false};
    const auto units = static_cast<uint64_t>(delta.count()) * scale_ + fraction_;
    auto result = engine_.advanceFrame(units / 1000000, budget);
    fraction_ = units % 1000000;
    return result;
  }

private:
  void checkThread() const {
    if (owner_ != std::this_thread::get_id())
      throw std::logic_error("game loop called from another thread");
  }
  const std::thread::id owner_ = std::this_thread::get_id();
  std::shared_ptr<VirtualClock> clock_ = std::make_shared<VirtualClock>();
  uint64_t fraction_ = 0;
  unsigned scale_ = 1000;
  bool paused_ = false;
  Engine engine_{clock_};
};
} // namespace nebulabt::game
