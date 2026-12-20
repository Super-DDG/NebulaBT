// Measure submit-to-completion latency of an unrelated task during a 100 ms operation.
#include <nebulabt/core/engine.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <iostream>
#include <thread>

using namespace nebulabt;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
std::string tree(const std::string& name) {
  return "<root BTCPP_format=\"4\"><BehaviorTree ID=\"T\"><" + name + "/></BehaviorTree></root>";
}

struct Slow final : NebulaAction {
  std::atomic<bool> started{false};
  BT::PortsList providedPorts() const override { return {}; }
  void block() {
    started.store(true);
    std::this_thread::sleep_for(100ms);
  }
  BT::NodeStatus start(NebulaCtx&, const Done&) override {
    block();
    return BT::NodeStatus::SUCCESS;
  }
};
} // namespace

int main() {
  Engine engine;
  auto slow = std::make_shared<Slow>();
  auto pool = std::make_shared<ThreadPoolExecutor>(1, 4);
  engine.registerAction("Inline", slow);
  engine.registerBlockingAction("Offload", pool, [slow](const WorkContext&) {
    slow->block();
    return WorkResult{};
  });
  for (auto name : {"Inline", "Offload"}) {
    std::array<int64_t, 10> samples{};
    for (auto& us : samples) {
      slow->started.store(false);
      auto first = engine.submitFromText(tree(name));
      const auto limit = Clock::now() + 5s;
      while (!slow->started.load()) {
        if (!first || Clock::now() >= limit)
          return 1;
        std::this_thread::yield();
      }
      const auto now = Clock::now();
      if (engine.submitFromText(tree("AlwaysSuccess")).waitFor(5s) != TaskState::Succeeded)
        return 2;
      us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - now).count();
      if (first.waitFor(5s) != TaskState::Succeeded)
        return 3;
    }
    std::sort(samples.begin(), samples.end());
    std::cout << name << " median_ms=" << (samples[4] + samples[5]) / 2000.0 << " samples_us=";
    for (auto us : samples)
      std::cout << " " << us;
    std::cout << "\n";
  }
}
